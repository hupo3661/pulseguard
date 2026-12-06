# Building and running PulseGuard on QNX 8.0

## Prerequisites

1. A free **myQNX account** and the **QNX Everywhere non-commercial
   license** for QNX SDP 8.0 (https://www.qnx.com/getqnx — registration
   and license approval are manual web steps; license deployment can
   take up to ~1 hour after approval).
2. **QNX Software Center** → install *QNX Software Development
   Platform 8.0* (default path `~/qnx800`).
3. QEMU on the host (`qemu-system-x86_64`, no KVM required).

## Cross-compile (host)

```sh
source ~/qnx800/qnxsdp-env.sh        # puts qcc on PATH
cd pulseguard
make qnx                             # -> monitor, sensor_sim, watchdog
file monitor                         # ELF 64-bit LSB, x86-64, QNX
```

Host-side development without the SDP:

```sh
make host    # pulseguard (validated single-process prototype) + baseline
make check   # + syntax-checks the QNX sources against stub headers
```

## Build a QEMU image containing PulseGuard

After the SDP is installed, use `mkqnximage` to build a bootable
x86_64 QEMU image, then add the three binaries and a startup script
that launches them in order (watchdog first, then monitor, then
sensor). Exact `mkqnximage` profile flags depend on the SDP's
installed BSP set; the target layout is:

```
/proc/boot/watchdog      -> starts first, registers /dev/pulseguard
/proc/boot/monitor       -> name_attach "pulseguard/monitor", FIFO 52
/proc/boot/sensor_sim    -> 1400 frames, artefact bursts at ~3 s / ~7 s
```

## Run

```sh
scripts/run-qemu.sh images/qnx-8.0-x86_64.img
# The script enforces the host-memory preflight gate (see
# docs/VM_MEMORY_PLAN.md). Guest RAM is capped at 512 MB.
```

Expected console story (serial):

```
PulseGuard watchdog: /dev/pulseguard registered (id=…)
monitor: workload calibrated: … ns/iter, normal=… iters, artefact=… iters
PulseGuard monitor up: chid=… prio=52 deadline=2000000 ns
sensor_sim: connected to monitor, frames=1400 load=0
[monitor] state -> WARNING (frame 3xx) …
[watchdog] event: state -> WARNING …
[monitor] state -> CRITICAL … -> SAFE_MODE …
t= 8.0s … state=SAFE_MODE …        (alarm latched, load shed)
t=13.0s … state=NORMAL             (after 5 clean seconds)
DONE frames=1400 misses=… final_state=NORMAL
```

At any point in the guest shell: `cat /dev/pulseguard` prints the
watchdog's live status snapshot.

## Demo variations

- `sensor_sim 1400 --load 3` — adds three spinning threads; the
  FIFO-52 monitor must still meet its deadline. Run `baseline 1400
  --load 3` (same work, SCHED_OTHER) for the comparison numbers.
- Kill the monitor mid-run (`slay monitor`): within ~500 ms the
  watchdog latches `MONITOR SILENT` — the failure-isolation shot for
  the demo video.
