# Codelab: Your first QNX 8.0 resource manager, running in QEMU

*Target bonus: Best Codelab / Tutorial — QNX Global Hackathon.*
*Code excerpts are taken from PulseGuard's working watchdog
(`src/watchdog.c`); the status snapshot in Step 2 is the real output
captured from the QNX 8.0 QEMU run on 2026-11-25.*

## What you'll build

A QNX **resource manager**: a user-space process that owns a pathname
— `/dev/pulseguard` — and answers `open/read/write` from any other
process. Along the way you'll use the three ideas that make QNX
different from a monolithic kernel:

1. **Everything is message passing.** A `read()` on your device is a
   message to your process; you reply with the data.
2. **Drivers live in user space.** Your "driver" is a normal process —
   if it crashes, the kernel and the rest of the system keep running.
3. **Pathnames are services.** Clients need no library and no ioctl
   folklore: `cat /dev/pulseguard` is a valid client.

By the end, your resource manager will accept status events via
`write()`, serve a live status snapshot via `read()`, and notice on
its own when its client goes silent.

## Prerequisites

- QNX SDP 8.0 installed via QNX Software Center (free QNX Everywhere
  non-commercial license), environment sourced:
  `source ~/qnx800/qnxsdp-env.sh`
- A QEMU x86_64 QNX 8.0 image (see the project README / BUILD_QNX.md)
  or any QNX 8.0 target you can log into.
- PulseGuard source: `git clone https://github.com/hupo3661/pulseguard`

## Step 1 — The skeleton: claim a pathname

A resource manager is three calls: create a dispatch context, attach
a pathname, then block forever handing messages to the framework.

```c
dispatch_t *dpp = dispatch_create();

resmgr_attr_t rattr;
memset(&rattr, 0, sizeof rattr);
rattr.nparts_max = 1;
rattr.msg_max_size = 2048;

iofunc_attr_t attr;
iofunc_attr_init(&attr, S_IFNAM | 0664, 0, 0);

int id = resmgr_attach(dpp, &rattr, "/dev/pulseguard", _FTYPE_ANY, 0,
                       &connect_funcs, &io_funcs, &attr);

dispatch_context_t *ctp = dispatch_context_alloc(dpp);
for (;;) {
    if ((ctp = dispatch_block(ctp)) == NULL) continue;
    dispatch_handler(ctp);
}
```

Notice what is *not* here: no kernel module, no `insmod`, no reboot.
If this process exits, the pathname simply disappears.

## Step 2 — Answer reads: `io_read`

`iofunc_func_init` fills the function tables with safe defaults; you
override only what you implement. For `read`, verify the request with
`iofunc_read_verify`, then `MsgReply` straight from your status
buffer and return `_RESMGR_NOREPLY` (you already replied):

```c
static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int status, nparts;
    if ((status = iofunc_read_verify(ctp, msg, ocb, &nparts)) != EOK)
        return status;
    if (msg->i.xtype & _IO_XTYPE_OFFSET)
        return ENOSYS;
    /* render status snapshot into buf (see watchdog.c) */
    int nbytes = min(msg->i.nbytes, strlen(buf) - ocb->offset);
    if (nbytes > 0) {
        MsgReply(ctp->rcvid, nbytes, buf + ocb->offset, nbytes);
        ocb->offset += nbytes;
    }
    _IO_SET_READ_NBYTES(ctp, nbytes > 0 ? nbytes : 0);
    return _RESMGR_NOREPLY;
}
```

Register it (`io_funcs.read = io_read;`), rebuild, run the manager in
your QEMU guest, and from a second shell `cat /dev/pulseguard` prints
the live snapshot. This is the real closing snapshot from PulseGuard's
1400-frame demo run (the monitor had just exited cleanly, so the
watchdog already reports it silent — Step 4 explains why):

```sh
$ cat /dev/pulseguard
PulseGuard watchdog
monitor: SILENT
state: NORMAL
alarm_latched: no
last_seq: 1400
misses_total: 9
jitter_max_ms: 2.61
note: monitor exited cleanly
```

That `cat` just did an `open`, a `read` message to your process, and
a reply — the full client side is the C library.

## Step 3 — Accept events: `io_write`

Writers send a fixed-size struct. `iofunc_write_verify` checks the
request; `resmgr_msgread` pulls the payload out of the message
(skipping the `io_write_t` header):

```c
static int io_write(resmgr_context_t *ctp, io_write_t *msg, iofunc_ocb_t *ocb)
{
    int status;
    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;
    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);
    if (msg->i.nbytes >= sizeof(pg_event_t)) {
        pg_event_t ev;
        resmgr_msgread(ctp, &ev, sizeof ev, sizeof(msg->i));
        /* update latched state, re-render the read snapshot */
    }
    return _RESMGR_NPARTS(0);
}
```

PulseGuard's monitor writes one `pg_event_t` per state transition
plus a heartbeat every 100 ms — plain `open()` + `write()` on its
side, no special API.

## Step 4 — Notice silence

A watchdog that only records what it is told is a log file. Add a
checker thread that latches the alarm when heartbeats stop (> 500 ms
in PulseGuard):

```c
static void *timeout_thread(void *arg)
{
    for (;;) {
        nanosleep(&(struct timespec){ 0, 50 * 1000 * 1000 }, NULL);
        /* lock; if last_event older than 500 ms and monitor was alive:
           monitor_alive = 0; alarm_latched = 1; re-render status */
    }
}
```

Now the failure drill that makes the demo: start all three processes,
then `slay monitor`. Within about half a second,
`cat /dev/pulseguard` shows `monitor: SILENT` and
`alarm_latched: YES` — the watchdog caught a dead client with no help
from the kernel beyond ordinary scheduling.

## Step 5 — Where to go next

- Add a `devctl` handler for structured commands instead of raw
  structs.
- Split the manager per device (`/dev/pulseguard/alarm`,
  `/dev/pulseguard/stats`) with one OCB per open.
- Read the QNX *Building Embedded Systems* guide's resource-manager
  chapter for connect-func overrides (e.g. per-client state).

## What you learned

You claimed a pathname from user space, answered `read`/`write` as
messages, and built failure detection into the service itself — the
three moves behind almost every QNX driver and system service,
including the one guarding PulseGuard's monitor.
