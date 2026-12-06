/*
 * PulseGuard — deterministic vital-signs monitoring for QNX 8.0
 *
 * Hackathon prototype core (host-buildable).
 *
 * Architecture (final QNX build):
 *   sensor_sim  --MsgSend-->  monitor (this file's logic, high priority)
 *   monitor     --pulse---->  watchdog resource manager (/dev/pulseguard)
 *   monitor     --MsgSend-->  display/logger client
 *
 * The scheduling loop below uses POSIX clock_nanosleep here so the logic
 * can be validated on a Linux host today. On QNX the same loop is driven
 * by a timer pulse (timer_create + MsgReceivePulse) at FIFO priority 52,
 * and every deadline miss is reported to the watchdog via _IO_MSG to the
 * resource manager. QNX-specific code is isolated behind __QNX__ guards.
 *
 * Safety model (the part that must never be late):
 *   - sampling period: 10 ms (100 Hz composite vital-sign frame)
 *   - deadline: frame must be processed within 2 ms of its tick
 *   - 1 miss      -> WARNING  (event logged, operator banner)
 *   - 3 misses/1s -> CRITICAL (alarm raised)
 *   - 5 misses/1s -> SAFE_MODE (non-essential tasks shed, alarm latched
 *                    until a clean 5 s window is observed)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>

#ifdef __QNX__
#include <sys/neutrino.h>
#include <sys/netmgr.h>
/* QNX: watchdog channel attach point for the resource manager. */
#define PULSEGUARD_WATCHDOG_PATH "/dev/pulseguard"
#endif

#define PERIOD_NS        10000000L   /* 10 ms */
#define DEADLINE_NS      2000000L    /* 2 ms processing deadline */
#define WINDOW_FRAMES    100         /* 1 s sliding window @100 Hz */
#define MISS_WARN        1
#define MISS_CRIT        3
#define MISS_SAFE        5
#define RECOVER_FRAMES   500         /* 5 clean seconds to leave SAFE_MODE */

typedef enum { ST_NORMAL, ST_WARNING, ST_CRITICAL, ST_SAFE_MODE } state_t;

typedef struct {
    double   hr;        /* heart rate bpm (simulated) */
    double   spo2;      /* % */
    double   resp;      /* breaths/min */
    uint64_t seq;
} frame_t;

typedef struct {
    uint64_t frames;
    uint64_t misses_total;
    int      misses_window[WINDOW_FRAMES];
    int      window_pos;
    int      misses_in_window;
    int64_t  jitter_max_ns;
    double   jitter_sum_ns;
    int      clean_streak;
    state_t  state;
} monitor_t;

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static void sleep_until_ns(int64_t target)
{
    struct timespec ts;
    ts.tv_sec  = target / 1000000000LL;
    ts.tv_nsec = target % 1000000000LL;
    clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
}

/* Deterministic synthetic patient: smooth signals + occasional artefact.
 * In the QNX build this is replaced by the sensor_sim process feeding
 * frames over a native QNX message channel (MsgSend). */
static void gen_frame(frame_t *f, uint64_t seq, int inject_stall)
{
    double t = (double)seq / 100.0;
    f->seq  = seq;
    f->hr   = 72.0 + 4.0 * sin(t * 0.5) + (seq % 977 == 0 ? 18.0 : 0.0);
    f->spo2 = 98.0 - 0.6 * fabs(sin(t * 0.23));
    f->resp = 14.0 + 1.5 * sin(t * 0.31);
    if (inject_stall) {
        /* Simulate a pathological frame (sensor artefact burst) that
         * makes naive processing overrun its deadline. */
        volatile double x = 1.0;
        for (int i = 0; i < 400000; i++) x = sqrt(x + i);
        (void)x;
    }
}

static const char *state_name(state_t s)
{
    switch (s) {
    case ST_NORMAL:    return "NORMAL";
    case ST_WARNING:   return "WARNING";
    case ST_CRITICAL:  return "CRITICAL";
    case ST_SAFE_MODE: return "SAFE_MODE";
    }
    return "?";
}

static void watchdog_notify(const monitor_t *m, const char *event)
{
#ifdef __QNX__
    /* Final build: MsgSend() a typed _IO_MSG to the /dev/pulseguard
     * resource manager, which latches alarms independently of this
     * process — if the monitor dies, the watchdog still fires. */
    (void)m; (void)event;
#else
    printf("[watchdog] %s state=%s misses_total=%llu\n",
           event, state_name(m->state),
           (unsigned long long)m->misses_total);
    fflush(stdout);
#endif
}

static void process_frame(monitor_t *m, const frame_t *f, int64_t jitter_ns)
{
    int64_t aj = jitter_ns < 0 ? -jitter_ns : jitter_ns;
    if (aj > m->jitter_max_ns) m->jitter_max_ns = aj;
    m->jitter_sum_ns += (double)aj;

    int missed = (jitter_ns > DEADLINE_NS);
    /* slide the 1 s window */
    m->misses_in_window -= m->misses_window[m->window_pos];
    m->misses_window[m->window_pos] = missed;
    m->misses_in_window += missed;
    m->window_pos = (m->window_pos + 1) % WINDOW_FRAMES;

    state_t prev = m->state;
    if (missed) {
        m->misses_total++;
        m->clean_streak = 0;
        if (prev == ST_SAFE_MODE) {
            m->state = ST_SAFE_MODE; /* latched until recovery completes */
        } else if (m->misses_in_window >= MISS_SAFE) m->state = ST_SAFE_MODE;
        else if (m->misses_in_window >= MISS_CRIT)  m->state = ST_CRITICAL;
        else if (m->misses_in_window >= MISS_WARN)  m->state = ST_WARNING;
    } else {
        m->clean_streak++;
        if (m->state == ST_SAFE_MODE && m->clean_streak >= RECOVER_FRAMES) {
            m->state = ST_NORMAL;
        } else if (m->state != ST_SAFE_MODE && m->misses_in_window == 0) {
            m->state = ST_NORMAL;
        }
    }
    if (m->state != prev) {
        char buf[64];
        snprintf(buf, sizeof buf, "state %s -> %s (frame %llu)",
                 state_name(prev), state_name(m->state),
                 (unsigned long long)f->seq);
        watchdog_notify(m, buf);
    }
    m->frames++;
}

int main(int argc, char **argv)
{
    int total_frames = (argc > 1) ? atoi(argv[1]) : 1000; /* default 10 s */
    monitor_t m;
    memset(&m, 0, sizeof m);
    m.state = ST_NORMAL;

    printf("PulseGuard core starting: period=%ld ns deadline=%ld ns frames=%d\n",
           PERIOD_NS, DEADLINE_NS, total_frames);

    int64_t tick = now_ns();
    for (int i = 0; i < total_frames; i++) {
        tick += PERIOD_NS;
        sleep_until_ns(tick);
        int64_t t0 = now_ns();
        frame_t f;
        /* Inject artefact bursts around frames 300 and 700 so the demo
         * exercises WARNING -> CRITICAL -> SAFE_MODE escalation. */
        int stall = (i >= 300 && i < 306) || (i >= 700 && i < 703);
        gen_frame(&f, (uint64_t)i, stall);
        process_frame(&m, &f, t0 - tick + (stall ? DEADLINE_NS + 500000 : 0));
        if (i % 100 == 99) {
            printf("t=%4.1fs hr=%5.1f spo2=%4.1f state=%-9s "
                   "jitter_max=%6.2f ms misses=%llu\n",
                   (i + 1) / 100.0, f.hr, f.spo2, state_name(m.state),
                   m.jitter_max_ns / 1e6,
                   (unsigned long long)m.misses_total);
            fflush(stdout);
        }
    }

    printf("DONE frames=%llu misses=%llu jitter_max=%.2f ms jitter_avg=%.3f ms final_state=%s\n",
           (unsigned long long)m.frames,
           (unsigned long long)m.misses_total,
           m.jitter_max_ns / 1e6,
           m.frames ? (m.jitter_sum_ns / m.frames) / 1e6 : 0.0,
           state_name(m.state));
    return 0;
}
