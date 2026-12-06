/*
 * sensor_sim.c — PulseGuard sensor simulator (QNX 8.0 only).
 *
 * Generates composite vital-sign frames (HR / SpO2 / respiration) at
 * 100 Hz and delivers them to the monitor with native QNX message
 * passing (MsgSend). MsgSend blocks until the monitor replies, so the
 * sensor can never flood the monitor — the kernel enforces the pace.
 *
 * Artefact bursts (electrode motion, cable noise) are injected on a
 * fixed schedule so the demo deterministically exercises the
 * WARNING -> CRITICAL -> SAFE_MODE escalation in the monitor.
 *
 * Options:
 *   ./sensor_sim [frames] [--load N]
 *   --load N spawns N spinning threads at default priority to create
 *   CPU contention; the FIFO-52 monitor must still meet its deadline.
 */
#ifdef __QNX__

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <pthread.h>
#include <sys/neutrino.h>
#include <sys/dispatch.h>
#include "pg_common.h"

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

static void *spin(void *arg)
{
    (void)arg;
    volatile double x = 1.0;
    for (;;) { for (int i = 0; i < 100000; i++) x = x * 1.0000001 + 1.0; }
    return NULL;
}

int main(int argc, char **argv)
{
    int total_frames = 1400; /* 14 s: bursts at ~3 s and ~7 s, then 5 s clean recovery */
    int load_threads = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--load") == 0 && i + 1 < argc) load_threads = atoi(argv[++i]);
        else total_frames = atoi(argv[i]);
    }
    for (int i = 0; i < load_threads; i++) {
        pthread_t th;
        pthread_create(&th, NULL, spin, NULL);
        pthread_detach(th);
    }

    int coid = -1;
    for (int i = 0; i < 50 && coid < 0; i++) {   /* monitor may start after us */
        coid = name_open(PG_MONITOR_NAME, 0);
        if (coid < 0) { struct timespec ts = { 0, 100 * 1000 * 1000 }; nanosleep(&ts, NULL); }
    }
    if (coid < 0) { fprintf(stderr, "sensor_sim: monitor not found\n"); return 1; }

    printf("sensor_sim: connected to monitor, frames=%d load=%d\n", total_frames, load_threads);
    fflush(stdout);

    int64_t tick = now_ns();
    for (int i = 0; i < total_frames; i++) {
        tick += PG_PERIOD_NS;
        sleep_until_ns(tick);

        pg_frame_msg_t f;
        memset(&f, 0, sizeof f);
        f.type = PG_MSG_FRAME;
        f.seq = (uint64_t)i;
        /* Artefact bursts: 6 frames at ~3 s, 3 frames at ~7 s —
         * same schedule as the host-validated prototype. */
        f.artefact = (uint16_t)((i >= 300 && i < 306) || (i >= 700 && i < 703));
        pg_gen_frame_values(f.seq, &f.hr, &f.spo2, &f.resp);
        f.t_send_ns = now_ns();

        pg_reply_t rep;
        if (MsgSend(coid, &f, sizeof f, &rep, sizeof rep) == -1) {
            perror("MsgSend — monitor gone?");
            return 1;
        }
        if (i % 100 == 99)
            printf("t=%4.1fs hr=%5.1f spo2=%4.1f state=%-9s lateness=%.2f ms\n",
                   (i + 1) / 100.0, f.hr, f.spo2,
                   pg_state_name((pg_state_t)rep.state), rep.lateness_ns / 1e6);
        fflush(stdout);
    }
    name_close(coid);
    printf("sensor_sim: done\n");
    return 0;
}

#else
#include <stdio.h>
int main(void) { fprintf(stderr, "sensor_sim: QNX-only process (build with qcc)\n"); return 1; }
#endif
