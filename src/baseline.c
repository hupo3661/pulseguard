/*
 * baseline.c — non-real-time baseline for the PulseGuard comparison.
 *
 * Same synthetic patient, same artefact schedule, same deadline math
 * as the monitor — but a plain SCHED_OTHER loop with no fixed priority
 * and no kernel message passing. Under identical CPU load it misses
 * deadlines the FIFO-priority QNX monitor still meets; the jitter
 * numbers from the two runs are the Innovation/Impact evidence chart.
 *
 * Portable POSIX: builds and runs on the Linux host today (methodology
 * rehearsal) and unchanged under QNX later.
 *
 *   ./baseline [frames] [--load N]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <math.h>
#include <pthread.h>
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
    int total_frames = 1400;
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

    pg_mon_t m; pg_mon_init(&m);
    printf("baseline (SCHED_OTHER, no RT priority): frames=%d load=%d\n",
           total_frames, load_threads);

    int64_t tick = now_ns();
    for (int i = 0; i < total_frames; i++) {
        tick += PG_PERIOD_NS;
        sleep_until_ns(tick);
        int64_t t0 = now_ns();

        int artefact = (i >= 300 && i < 306) || (i >= 700 && i < 703);
        volatile double x = 72.0;
        int iters = artefact ? 900000 : 60000;   /* same work as monitor */
        for (int k = 0; k < iters; k++) x = sqrt(x + (k & 0xff));
        (void)x;

        int64_t proc = now_ns() - t0;
        int64_t lateness = (t0 - tick) + proc;
        pg_mon_update(&m, lateness);
    }

    printf("BASELINE DONE frames=%llu misses=%llu jitter_max=%.2f ms jitter_avg=%.3f ms final_state=%s\n",
           (unsigned long long)m.frames,
           (unsigned long long)m.misses_total,
           m.jitter_max_ns / 1e6,
           m.frames ? (m.jitter_sum_ns / m.frames) / 1e6 : 0.0,
           pg_state_name(m.state));
    return 0;
}
