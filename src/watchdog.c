/*
 * watchdog.c — PulseGuard watchdog resource manager (QNX 8.0 only).
 *
 * Registers /dev/pulseguard as a QNX resource manager. The monitor
 * write()s pg_event_t records (state transitions + 100 ms heartbeats);
 * any process can read() a human-readable status snapshot, e.g.
 *   cat /dev/pulseguard
 *
 * Why a separate process: on a microkernel the watchdog survives the
 * monitor. A checker thread latches the alarm if heartbeats stop for
 * more than 500 ms — a dead or hung monitor still raises the alarm,
 * which is exactly the failure mode a monolithic monitor cannot cover.
 */
#ifdef __QNX__

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/neutrino.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include "pg_common.h"

typedef struct {
    pthread_mutex_t lock;
    int      monitor_seen;      /* at least one event received */
    int      monitor_alive;     /* heartbeat within timeout */
    int      alarm_latched;     /* stays set until a clean NORMAL heartbeat */
    uint32_t state;
    uint64_t last_seq;
    uint64_t misses_total;
    int64_t  jitter_max_ns;
    int64_t  last_event_ms;     /* CLOCK_MONOTONIC ms of last event */
    char     note[64];
    char     status[512];       /* rendered snapshot for io_read */
} wd_t;

static wd_t g_wd;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void render_status(void) /* caller holds g_wd.lock */
{
    snprintf(g_wd.status, sizeof g_wd.status,
             "PulseGuard watchdog\n"
             "monitor: %s\n"
             "state: %s\n"
             "alarm_latched: %s\n"
             "last_seq: %llu\n"
             "misses_total: %llu\n"
             "jitter_max_ms: %.2f\n"
             "note: %s\n",
             !g_wd.monitor_seen ? "never seen" : (g_wd.monitor_alive ? "alive" : "SILENT"),
             pg_state_name((pg_state_t)g_wd.state),
             g_wd.alarm_latched ? "YES" : "no",
             (unsigned long long)g_wd.last_seq,
             (unsigned long long)g_wd.misses_total,
             g_wd.jitter_max_ns / 1e6,
             g_wd.note);
}

static void *timeout_thread(void *arg)
{
    (void)arg;
    for (;;) {
        struct timespec ts = { 0, 50 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        pthread_mutex_lock(&g_wd.lock);
        if (g_wd.monitor_seen && g_wd.monitor_alive &&
            now_ms() - g_wd.last_event_ms > PG_WATCHDOG_TIMEOUT_MS) {
            g_wd.monitor_alive = 0;
            g_wd.alarm_latched = 1;
            snprintf(g_wd.note, sizeof g_wd.note,
                     "MONITOR SILENT > %d ms — alarm latched by watchdog",
                     PG_WATCHDOG_TIMEOUT_MS);
            render_status();
            printf("[watchdog] %s\n", g_wd.note);
            fflush(stdout);
        }
        pthread_mutex_unlock(&g_wd.lock);
    }
    return NULL;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int status, nparts;
    if ((status = iofunc_read_verify(ctp, msg, ocb, &nparts)) != EOK)
        return status;
    if (msg->i.xtype & _IO_XTYPE_OFFSET)
        return ENOSYS;
    if (msg->i.nbytes <= 0) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }

    char buf[sizeof g_wd.status];
    pthread_mutex_lock(&g_wd.lock);
    render_status();
    memcpy(buf, g_wd.status, sizeof buf);
    pthread_mutex_unlock(&g_wd.lock);

    int nleft = (int)strlen(buf) - ocb->offset;
    int nbytes = msg->i.nbytes < (uint32_t)nleft ? (int)msg->i.nbytes : nleft;
    if (nbytes > 0) {
        MsgReply(ctp->rcvid, nbytes, buf + ocb->offset, nbytes);
        ocb->offset += nbytes;
        ocb->attr->flags |= IOFUNC_ATTR_ATIME;
    }
    _IO_SET_READ_NBYTES(ctp, nbytes > 0 ? nbytes : 0);
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb)
{
    int status;
    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;
    if (msg->i.xtype & _IO_XTYPE_OFFSET)
        return ENOSYS;

    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);
    if (msg->i.nbytes >= sizeof(pg_event_t)) {
        pg_event_t ev;
        resmgr_msgread(ctp, &ev, sizeof ev, sizeof(msg->i));

        pthread_mutex_lock(&g_wd.lock);
        g_wd.monitor_seen = 1;
        g_wd.monitor_alive = (ev.type != PG_EV_SHUTDOWN);
        g_wd.last_event_ms = now_ms();
        g_wd.state = ev.state;
        g_wd.last_seq = ev.seq;
        g_wd.misses_total = ev.misses_total;
        g_wd.jitter_max_ns = ev.jitter_max_ns;
        if (ev.type == PG_EV_STATE) {
            snprintf(g_wd.note, sizeof g_wd.note, "%s", ev.note);
            if (ev.state == PG_CRITICAL || ev.state == PG_SAFE_MODE)
                g_wd.alarm_latched = 1;
            printf("[watchdog] event: %s (misses=%llu)\n", ev.note,
                   (unsigned long long)ev.misses_total);
            fflush(stdout);
        }
        if (ev.type == PG_EV_HEARTBEAT && ev.state == PG_NORMAL &&
            g_wd.monitor_alive)
            g_wd.alarm_latched = 0; /* clean heartbeat clears a stale latch */
        if (ev.type == PG_EV_SHUTDOWN) {
            snprintf(g_wd.note, sizeof g_wd.note, "monitor exited cleanly");
            printf("[watchdog] monitor exited cleanly\n");
            fflush(stdout);
        }
        render_status();
        pthread_mutex_unlock(&g_wd.lock);

        ocb->attr->flags |= IOFUNC_ATTR_MTIME | IOFUNC_ATTR_CTIME;
    }
    return _RESMGR_NPARTS(0);
}

int main(void)
{
    memset(&g_wd, 0, sizeof g_wd);
    pthread_mutex_init(&g_wd.lock, NULL);
    g_wd.state = PG_NORMAL;
    snprintf(g_wd.note, sizeof g_wd.note, "watchdog started");
    pthread_mutex_lock(&g_wd.lock); render_status(); pthread_mutex_unlock(&g_wd.lock);

    dispatch_t *dpp = dispatch_create();
    if (!dpp) { perror("dispatch_create"); return 1; }

    resmgr_attr_t rattr;
    memset(&rattr, 0, sizeof rattr);
    rattr.nparts_max = 1;
    rattr.msg_max_size = 2048;

    iofunc_attr_t attr;
    iofunc_attr_init(&attr, S_IFNAM | 0664, 0, 0);

    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t io_funcs;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;

    int id = resmgr_attach(dpp, &rattr, PG_WATCHDOG_PATH, _FTYPE_ANY, 0,
                           &connect_funcs, &io_funcs, &attr);
    if (id == -1) { perror("resmgr_attach"); return 1; }

    pthread_t th;
    pthread_create(&th, NULL, timeout_thread, NULL);
    pthread_detach(th);

    printf("PulseGuard watchdog: %s registered (id=%d)\n", PG_WATCHDOG_PATH, id);
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        if ((ctp = dispatch_block(ctp)) == NULL) {
            if (errno == EINTR) continue;
            perror("dispatch_block");
            continue;
        }
        dispatch_handler(ctp);
    }
    return 0;
}

#else
#include <stdio.h>
int main(void) { fprintf(stderr, "watchdog: QNX-only process (build with qcc)\n"); return 1; }
#endif
