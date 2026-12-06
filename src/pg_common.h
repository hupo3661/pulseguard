/*
 * pg_common.h — PulseGuard shared protocol + platform-independent
 * monitoring logic (header-only).
 *
 * The state machine here is the same logic validated on the host by
 * src/pulseguard.c (see host-run-2026-11-24.txt); it is extracted
 * verbatim so the QNX processes and the host prototype cannot drift.
 *
 * Processes (QNX build):
 *   sensor_sim  -- MsgSend(pg_frame_msg_t)  --> monitor
 *   monitor     -- write(pg_event_t)        --> watchdog (/dev/pulseguard)
 *   monitor     -- MsgReply(pg_reply_t)     --> sensor_sim
 */
#ifndef PG_COMMON_H
#define PG_COMMON_H

#include <stdint.h>
#include <string.h>
#include <math.h>

/* ---- timing / safety constants ------------------------------------ */
#define PG_PERIOD_NS        10000000L   /* 10 ms frame period (100 Hz) */
#define PG_DEADLINE_NS      2000000L    /* 2 ms processing deadline    */
#define PG_WINDOW_FRAMES    100         /* 1 s sliding window @100 Hz    */
#define PG_MISS_WARN        1
#define PG_MISS_CRIT        3
#define PG_MISS_SAFE        5
#define PG_RECOVER_FRAMES   500         /* 5 clean seconds to recover    */
#define PG_HEARTBEAT_FRAMES 10          /* monitor->watchdog every 100ms */
#define PG_WATCHDOG_TIMEOUT_MS 500      /* silence longer than this = dead monitor */

/* ---- shared state machine ------------------------------------------ */
typedef enum { PG_NORMAL = 0, PG_WARNING, PG_CRITICAL, PG_SAFE_MODE } pg_state_t;

static inline const char *pg_state_name(pg_state_t s)
{
    switch (s) {
    case PG_NORMAL:    return "NORMAL";
    case PG_WARNING:   return "WARNING";
    case PG_CRITICAL:  return "CRITICAL";
    case PG_SAFE_MODE: return "SAFE_MODE";
    }
    return "?";
}

typedef struct {
    uint64_t frames;
    uint64_t misses_total;
    int      misses_window[PG_WINDOW_FRAMES];
    int      window_pos;
    int      misses_in_window;
    int64_t  jitter_max_ns;
    double   jitter_sum_ns;
    int      clean_streak;
    pg_state_t state;
} pg_mon_t;

static inline void pg_mon_init(pg_mon_t *m)
{
    memset(m, 0, sizeof *m);
    m->state = PG_NORMAL;
}

/*
 * Feed one frame outcome into the state machine.
 *   lateness_ns: how late the frame completed vs its tick (queueing
 *                delay + processing time); > PG_DEADLINE_NS is a miss.
 * Returns 1 if the state changed (caller should notify the watchdog).
 */
static inline int pg_mon_update(pg_mon_t *m, int64_t lateness_ns)
{
    int64_t aj = lateness_ns < 0 ? -lateness_ns : lateness_ns;
    if (aj > m->jitter_max_ns) m->jitter_max_ns = aj;
    m->jitter_sum_ns += (double)aj;

    int missed = (lateness_ns > PG_DEADLINE_NS);
    m->misses_in_window -= m->misses_window[m->window_pos];
    m->misses_window[m->window_pos] = missed;
    m->misses_in_window += missed;
    m->window_pos = (m->window_pos + 1) % PG_WINDOW_FRAMES;

    pg_state_t prev = m->state;
    if (missed) {
        m->misses_total++;
        m->clean_streak = 0;
        if (prev == PG_SAFE_MODE) {
            m->state = PG_SAFE_MODE; /* latched until recovery completes */
        } else if (m->misses_in_window >= PG_MISS_SAFE) m->state = PG_SAFE_MODE;
        else if (m->misses_in_window >= PG_MISS_CRIT)  m->state = PG_CRITICAL;
        else if (m->misses_in_window >= PG_MISS_WARN)  m->state = PG_WARNING;
    } else {
        m->clean_streak++;
        if (m->state == PG_SAFE_MODE && m->clean_streak >= PG_RECOVER_FRAMES) {
            m->state = PG_NORMAL;
        } else if (m->state != PG_SAFE_MODE && m->misses_in_window == 0) {
            m->state = PG_NORMAL;
        }
    }
    m->frames++;
    return m->state != prev;
}

/* Deterministic synthetic patient (same generator as the host build). */
static inline void pg_gen_frame_values(uint64_t seq, double *hr, double *spo2, double *resp)
{
    double t = (double)seq / 100.0;
    *hr   = 72.0 + 4.0 * sin(t * 0.5) + (seq % 977 == 0 ? 18.0 : 0.0);
    *spo2 = 98.0 - 0.6 * fabs(sin(t * 0.23));
    *resp = 14.0 + 1.5 * sin(t * 0.31);
}

/* ---- wire protocol: sensor_sim -> monitor (MsgSend) ----------------- */
#define PG_MSG_FRAME   0x1000
#define PG_MSG_REPLY   0x1001

typedef struct {
    uint16_t type;              /* PG_MSG_FRAME */
    uint16_t artefact;          /* 1 = sensor artefact burst frame */
    uint64_t seq;
    int64_t  t_send_ns;         /* sender CLOCK_MONOTONIC timestamp */
    double   hr, spo2, resp;
} pg_frame_msg_t;

typedef struct {
    uint16_t type;              /* PG_MSG_REPLY */
    uint16_t state;             /* pg_state_t after this frame */
    int64_t  proc_ns;           /* monitor processing time for the frame */
    int64_t  lateness_ns;       /* queue delay + processing time */
} pg_reply_t;

/* ---- wire protocol: monitor -> watchdog (write to /dev/pulseguard) -- */
#define PG_EV_STATE     1u      /* state transition */
#define PG_EV_HEARTBEAT 2u      /* periodic liveness + stats */
#define PG_EV_SHUTDOWN  3u      /* clean exit */

typedef struct {
    uint32_t type;              /* PG_EV_* */
    uint32_t state;             /* pg_state_t */
    uint64_t seq;               /* frame seq at time of event */
    uint64_t misses_total;
    int64_t  jitter_max_ns;
    char     note[64];
} pg_event_t;

#define PG_MONITOR_NAME "pulseguard/monitor"
#define PG_WATCHDOG_PATH "/dev/pulseguard"
#define PG_MONITOR_PRIORITY 52  /* SCHED_FIFO, above sensor/display/load */

#endif /* PG_COMMON_H */
