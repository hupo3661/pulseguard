# PulseGuard — deterministic vital-signs monitoring for QNX 8.0

A real-time patient-monitor core that treats *lateness itself* as a fault.

Three isolated processes on the QNX microkernel:

- **sensor_sim** — generates composite vital-sign frames (HR / SpO2 / resp)
  at 100 Hz and delivers them with native QNX message passing (`MsgSend`).
- **monitor** — fixed-priority (FIFO 52) consumer with a hard 2 ms
  processing deadline per 10 ms frame. Tracks jitter statistics and
  deadline misses in a 1 s sliding window and escalates:
  `NORMAL → WARNING → CRITICAL → SAFE_MODE` (non-essential work shed,
  alarm latched until 5 clean seconds are observed).
- **watchdog resource manager** (`/dev/pulseguard`) — receives state
  transitions as typed messages and latches alarms independently, so a
  dead monitor still raises the alarm.

Category: **Robotics & Medical** — QNX Global Hackathon (Devpost).
Bonus targets: Best Use of QNX-specific Technologies (native message
passing, resource manager, microkernel isolation) and Best Codelab.

## Status

- Host-side core logic: implemented and validated on Linux
  (`src/pulseguard.c`, POSIX build; see `host-run-2026-11-24.txt`).
- QNX three-process implementation: **built and run on QNX 8.0**
  (2026-11-25) — `src/monitor.c`, `src/sensor_sim.c`,
  `src/watchdog.c`, sharing the validated state machine via
  `src/pg_common.h`. Cross-compiled with `qcc` (QNX SDP 8.0,
  `-Vgcc_ntox86_64`, zero warnings under `-Wall -Wextra -O2`) and run
  end-to-end in a 512 MB QEMU guest (pure TCG, no KVM): 1400 frames
  at 100 Hz, artefact bursts escalated
  `NORMAL → WARNING` (frame 300) `→ CRITICAL` (302) `→ SAFE_MODE`
  (304), recovery to `NORMAL` at frame 1202 after the clean period,
  finishing `DONE frames=1400 misses=9 jitter_max=2.61 ms
  final_state=NORMAL`. The watchdog snapshot at the end read
  `state: NORMAL`, `alarm_latched: no`, `misses_total: 9`.
- Non-RT comparison baseline: `src/baseline.c` (portable POSIX).
- Docs: `docs/BUILD_QNX.md` (build/run), `docs/VM_MEMORY_PLAN.md`
  (host-memory constraints + QEMU preflight gate), `docs/codelab.md`
  (tutorial), `docs/DEVPOST_DRAFT.md` (submission text).

## Build (host prototype + checks)

```sh
make host        # pulseguard prototype + baseline
make check       # host build + QNX-source syntax check (stub headers)
./pulseguard 1000        # 10 s run, artefact bursts at ~3 s and ~7 s
./baseline 1400 --load 3 # non-RT comparison under CPU load
```

## Build (QNX 8.0)

```sh
source ~/qnx800/qnxsdp-env.sh   # qnxsdp-env.sh from QNX SDP 8.0
make qnx                        # qcc -Vgcc_ntox86_64: monitor sensor_sim watchdog
scripts/run-qemu.sh images/qnx-8.0-x86_64.img   # 512 MB guest, preflight-gated
```

License: MIT (see LICENSE).
