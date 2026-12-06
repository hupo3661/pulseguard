# Devpost submission draft — QNX Global Hackathon
# (updated 2026-12-05 with the measured QEMU run; only the repo and
# video links below remain to fill at submission)

## Project name
PulseGuard

## Tagline
A patient-monitor core for QNX 8.0 that treats *lateness itself* as a
fault — and keeps alarming even if the monitor process dies.

## Category
Robotics & Medical

## Bonus categories targeted
- Best Use of QNX-specific Technologies (native message passing,
  resource manager, microkernel process isolation, fixed-priority
  real-time scheduling, kernel timer pulses)
- Best Codelab / Tutorial ("Your first QNX 8.0 resource manager,
  running in QEMU" — see docs/codelab.md)

## Inspiration
Patient monitors fail dangerously in a quiet way: not with wrong
numbers, but with *late* numbers nobody notices. A heart-rate value
that arrives 200 ms late is a historical document, not a measurement.
We wanted a monitor whose central design rule is that a missed
deadline is a first-class fault — detected, escalated, and latched by
an independent watchdog that survives the monitor itself.

## What it does
PulseGuard is a three-process vital-signs monitoring core:

- **sensor_sim** generates composite frames (HR / SpO2 / respiration)
  at 100 Hz and delivers them with native QNX message passing
  (`MsgSend`). The blocking send gives kernel-enforced pacing — the
  sensor physically cannot flood the monitor.
- **monitor** consumes frames at fixed SCHED_FIFO priority 52 with a
  hard 2 ms deadline per 10 ms frame. It tracks jitter and deadline
  misses in a 1 s sliding window and escalates through a four-state
  safety machine: `NORMAL → WARNING (1 miss) → CRITICAL (3 misses/s)
  → SAFE_MODE (5 misses/s)`: non-essential work is shed, the alarm
  latches, and recovery requires 5 consecutive clean seconds.
- **watchdog** is a QNX resource manager at `/dev/pulseguard`. The
  monitor reports transitions and 100 ms heartbeats by `write()`; any
  process can `cat /dev/pulseguard` for a live status snapshot. If
  heartbeats stop for more than 500 ms, the watchdog latches the
  alarm itself — a hung or dead monitor still alarms.

The demo injects sensor artefact bursts and (optionally) CPU load
threads: you watch the state machine escalate, latch, shed load, and
recover — and you can kill the monitor mid-run and watch the watchdog
catch the silence.

## How we built it
C on the QNX 8.0 microkernel, three isolated processes:
`name_attach`/`name_open` service discovery, typed `MsgSend`/`MsgReply`
frame channel, kernel timer pulses (`SIGEV_PULSE`) for housekeeping,
`SchedSet` SCHED_FIFO priority, and a `resmgr_attach` resource manager
with `io_read`/`io_write` handlers plus a heartbeat-timeout thread.
The safety state machine is platform-independent C, validated on a
Linux host before the QNX port (same logic, same artefact schedule).
A SCHED_OTHER baseline binary runs the identical workload so the
jitter comparison (RT vs non-RT under load) is measured, not asserted.

## Measured run (QNX 8.0 in QEMU, 2026-11-25)
Cross-compiled with `qcc` from QNX SDP 8.0 (zero warnings under
`-Wall -Wextra -O2`), booted in a 512 MB QEMU x86_64 guest under pure
TCG emulation (no KVM). One 1400-frame run at 100 Hz:

```
monitor: workload calibrated: 295 ns/iter, normal=2000 iters, artefact=30000 iters
[monitor] state -> WARNING (frame 300) lateness=2.28 ms misses=1
[monitor] state -> CRITICAL (frame 302) lateness=2.22 ms misses=3
[monitor] state -> SAFE_MODE (frame 304) lateness=2.30 ms misses=5
[monitor] state -> NORMAL (frame 1202) lateness=0.23 ms misses=9
DONE frames=1400 misses=9 jitter_max=2.61 ms final_state=NORMAL
```

Normal frames landed at 0.20–0.43 ms lateness against the 2 ms
deadline; only the injected artefact bursts missed, the alarm latched
through the second burst, and recovery came only after the clean
period. The watchdog's closing snapshot agreed independently:
`state: NORMAL`, `alarm_latched: no`, `misses_total: 9`,
`jitter_max_ms: 2.61`.

## Challenges
- QEMU-only target on a memory-constrained host: the guest runs in
  512 MB with a preflight memory gate; no KVM, so all latency claims
  are stated as relative behaviour, never absolute microseconds.
- Making deadline misses *real*: artefact frames trigger a genuinely
  expensive signal-cleaning pass, so overruns are measured work.
- The first QEMU run missed every frame: a fixed cleaning workload
  sized for native CPU took ~4.4 ms under TCG emulation, over the
  2 ms deadline, and SAFE_MODE latched from frame 4 with no recovery.
  The fix was startup calibration — measure ns/iteration on the
  actual target, then size normal work to ~0.15 ms and artefact work
  to ~15x that — the same reason real firmware sizes filter lengths
  per target CPU. Algorithm, state machine and deadline unchanged.

## What's next
Real sensor drivers via a second resource manager, priority-inheritance
audit of the frame channel, and a display client process.

## Built with
QNX SDP 8.0, C, qcc, QEMU x86_64, native message passing,
resource manager framework.

## Links (to fill at submission)
- Public repo: github.com/hupo3661/pulseguard (MIT)
- Demo video: YouTube, ≤ 3 min, public
