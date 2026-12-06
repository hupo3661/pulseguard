# VM memory plan for running the QNX 8.0 QEMU target (measured 2026-11-25)

## Measured facts

- Host VM: Ubuntu 24.04 x86_64, 4 vCPU (1.5 shared vCPU effective —
  the cell is CPU-throttled), 7,934 MB RAM total, 1,023 MB swap.
- Available memory across the day: ~0.7–1.15 GB (`MemAvailable`
  1,150,392 kB at the time of writing). The bulk of "used" memory
  belongs to other tenants/processes outside this workspace's view;
  the largest visible local process is the runtime daemon (~460 MB
  RSS) and it must not be killed.
- `/proc/sys/vm/drop_caches` is **read-only** in this environment —
  the page cache cannot be flushed to free memory.
- No `/dev/kvm`: QEMU runs in pure emulation (TCG). Fine for the demo,
  but boot and builds are slow; no microsecond latency claims.

## Plan (agreed approach)

1. **Guest RAM ceiling: 512 MB.** QNX 8.0 QEMU images from
   `mkqnximage` run comfortably in 512 MB; PulseGuard's three
   processes need only a few MB. Never raise the guest to 1–2 GB on
   this host.
2. **Preflight gate:** `scripts/run-qemu.sh` refuses to start unless
   `MemAvailable >= 768 MB` (512 guest + ~150 MB QEMU overhead +
   margin). If the gate fails, wait for a quieter window instead of
   forcing it — an OOM would take down unrelated work on this VM.
3. **SMP 2** (not 4): leaves host CPU for the runtime; the demo's
   priority story works on 1–2 cores.
4. **Serial console** (`-serial mon:stdio`, display `none` by
   default) for build/test iterations — no VGA memory/CPU cost.
   Switch `PG_QEMU_DISPLAY=vnc=:0` only for the video-recording
   session.
5. Swap (805 MB free) is a cushion, not a plan: if QEMU starts
   swapping, stop and retry later.

## What we do NOT do

- Kill or restart the runtime/other tenants' processes to free RAM.
- Raise guest RAM, enable KVM workarounds, or balloon tricks.
- Run QEMU concurrently with other heavy jobs (make.fun batches etc.).
