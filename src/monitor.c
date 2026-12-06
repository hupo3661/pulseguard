/*
 * monitor.c — PulseGuard monitoring process (QNX 8.0 only).
 *
 * - Publishes a message channel under the name "pulseguard/monitor"
 *   (name_attach) so sensor_sim can find it with name_open().
 * - Runs at fixed SCHED_FIFO priority 52: on a microkernel the monitor
 *   preempts the sensor, the display and any load threads the moment a
 *   frame arrives — that is the determinism story of this project.
 * - Driven by a kernel timer pulse (SIGEV_PULSE) for housekeeping;
 *   frames arrive as typed messages from sensor_sim (MsgSend/MsgReply
 *   gives natural back-pressure: the sensor cannot run ahead).
 * - Reports state transitions and 100 ms heartbeats to the watchdog
 *   resource manager by writing pg_event_t records to /dev/pulseguard.
 *   The watchdog latches alarms independently, so if this process dies
 *   the alarm still fires (see watchdog.c).
 *
 * Deadline accounting: a frame is late if (receive_time - t_send) +
 * processing_time exceeds the 2 ms deadline. Artefact frames force an
 * expensive signal-cleaning pass so overruns are real, measured work —
 * not bookkeeping tricks.
 */
#ifdef __QNX__

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>
#include <sys/siginfo.h>
#include "pg_common.h"

#define PG_PULSE_TICK _PULSE_CODE_MINAVAIL

static int64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* Expensive per-frame signal cleaning; artefact frames cost more.
 * Stands in for the filtering a real monitor runs on a noisy channel.
 *
 * The iteration counts are calibrated once at startup (see
 * calibrate_workload()) so a normal frame costs ~PG_CLEAN_TARGET_NS
 * of real computation and an artefact frame ~15x that — enough to
 * overrun the 2 ms deadline — on whatever CPU runs the monitor.
 * Fixed counts cannot do this portably: the same 60k-iteration pass
 * that takes ~0.1 ms on a native core takes ~4.4 ms under QEMU/TCG
 * emulation (measured 2026-11-25), which made *every* frame miss and
 * latched SAFE_MODE from frame 4. The work itself is unchanged (the
 * same sqrt loop); only its length is sized to the machine, the way
 * a real product sizes its filter to the target CPU. */
#define PG_CLEAN_TARGET_NS 150000L      /* ~0.15 ms per normal frame */
static int g_iters_normal   = 60000;    /* pre-calibration defaults */
static int g_iters_artefact = 900000;

static int64_t clean_signal(const pg_frame_msg_t *f)
{
    int64_t t0 = now_ns();
    volatile double x = f->hr;
    int iters = f->artefact ? g_iters_artefact : g_iters_normal;
    for (int i = 0; i < iters; i++) x = sqrt(x + (i & 0xff));
    (void)x;
    return now_ns() - t0;
}

static void calibrate_workload(void)
{
    const int bench = 200000;
    volatile double x = 72.0;
    int64_t t0 = now_ns();
    for (int i = 0; i < bench; i++) x = sqrt(x + (i & 0xff));
    (void)x;
    int64_t per_iter = (now_ns() - t0) / bench;
    if (per_iter < 1) per_iter = 1;
    int n = (int)(PG_CLEAN_TARGET_NS / per_iter);
    if (n < 2000) n = 2000;
    if (n > 900000) n = 900000;
    g_iters_normal = n;
    g_iters_artefact = n * 15;
    printf("monitor: workload calibrated: %lld ns/iter, normal=%d iters, artefact=%d iters\n",
           (long long)per_iter, g_iters_normal, g_iters_artefact);
    fflush(stdout);
}

static int watchdog_open(void)
{
    for (int i = 0; i < 50; i++) {
        int fd = open(PG_WATCHDOG_PATH, O_WRONLY);
        if (fd >= 0) return fd;
        struct timespec ts = { 0, 100 * 1000 * 1000 }; /* retry: resmgr may start after us */
        nanosleep(&ts, NULL);
    }
    return -1;
}

static void watchdog_send(int fd, const pg_mon_t *m, uint32_t type,
                          uint64_t seq, const char *note)
{
    if (fd < 0) return;
    pg_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type = type;
    ev.state = (uint32_t)m->state;
    ev.seq = seq;
    ev.misses_total = m->misses_total;
    ev.jitter_max_ns = m->jitter_max_ns;
    if (note) snprintf(ev.note, sizeof ev.note, "%s", note);
    ssize_t n = write(fd, &ev, sizeof ev);
    (void)n; /* watchdog loss must never block the monitor */
}

int main(int argc, char **argv)
{
    int total_frames = (argc > 1) ? atoi(argv[1]) : 0; /* 0 = run until sensor stops */

    /* Fixed high priority, FIFO: the core real-time guarantee. */
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = PG_MONITOR_PRIORITY;
    if (SchedSet(0, 0, SCHED_FIFO, &sp) == -1)
        perror("SchedSet(FIFO 52) — continuing at inherited priority");

    name_attach_t *na = name_attach(NULL, PG_MONITOR_NAME, 0);
    if (!na) { perror("name_attach"); return 1; }

    /* Housekeeping timer pulse on our own channel (10 ms). */
    int coid = ConnectAttach(0, 0, na->chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, PG_MONITOR_PRIORITY, PG_PULSE_TICK, 0);
    timer_t timerid;
    if (timer_create(CLOCK_MONOTONIC, &ev, &timerid) == -1) { perror("timer_create"); return 1; }
    struct itimerspec it = { { 0, PG_PERIOD_NS }, { 0, PG_PERIOD_NS } };
    timer_settime(timerid, 0, &it, NULL);

    int wfd = watchdog_open();
    if (wfd < 0) fprintf(stderr, "monitor: watchdog not reachable, continuing standalone\n");

    calibrate_workload();

    pg_mon_t m; pg_mon_init(&m);
    printf("PulseGuard monitor up: chid=%d prio=%d deadline=%ld ns\n",
           na->chid, PG_MONITOR_PRIORITY, PG_DEADLINE_NS);
    fflush(stdout);

    union { pg_frame_msg_t frame; struct _pulse pulse; } msg;
    struct _msg_info info;
    uint64_t frames_seen = 0;

    for (;;) {
        int rcvid = MsgReceive(na->chid, &msg, sizeof msg, &info);
        if (rcvid == -1) { if (errno == EINTR) continue; perror("MsgReceive"); break; }
        if (rcvid == 0) continue; /* timer pulse: housekeeping only for now */

        if (msg.frame.type != PG_MSG_FRAME) { MsgError(rcvid, ENOSYS); continue; }

        int64_t t_recv = now_ns();
        int64_t proc = clean_signal(&msg.frame);
        int64_t lateness = (t_recv - msg.frame.t_send_ns) + proc;
        int changed = pg_mon_update(&m, lateness);
        frames_seen++;

        if (changed) {
            char note[64];
            snprintf(note, sizeof note, "state -> %s (frame %llu)",
                     pg_state_name(m.state), (unsigned long long)msg.frame.seq);
            printf("[monitor] %s lateness=%.2f ms misses=%llu\n", note,
                   lateness / 1e6, (unsigned long long)m.misses_total);
            fflush(stdout);
            watchdog_send(wfd, &m, PG_EV_STATE, msg.frame.seq, note);
        }
        if (frames_seen % PG_HEARTBEAT_FRAMES == 0)
            watchdog_send(wfd, &m, PG_EV_HEARTBEAT, msg.frame.seq, "hb");

        pg_reply_t rep;
        memset(&rep, 0, sizeof rep);
        rep.type = PG_MSG_REPLY;
        rep.state = (uint16_t)m.state;
        rep.proc_ns = proc;
        rep.lateness_ns = lateness;
        MsgReply(rcvid, EOK, &rep, sizeof rep);

        if (total_frames > 0 && (int)frames_seen >= total_frames) break;
    }

    watchdog_send(wfd, &m, PG_EV_SHUTDOWN, frames_seen, "monitor exit");
    printf("DONE frames=%llu misses=%llu jitter_max=%.2f ms final_state=%s\n",
           (unsigned long long)m.frames, (unsigned long long)m.misses_total,
           m.jitter_max_ns / 1e6, pg_state_name(m.state));
    if (wfd >= 0) close(wfd);
    name_detach(na, 0);
    return 0;
}

#else
#include <stdio.h>
int main(void) { fprintf(stderr, "monitor: QNX-only process (build with qcc)\n"); return 1; }
#endif
