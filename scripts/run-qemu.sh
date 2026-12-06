#!/bin/sh
# Preflight + launcher for the QNX 8.0 QEMU target.
#
# Host reality (measured 2026-11-25): 8 GB total RAM shared with other
# tenants, only ~1.0-1.15 GB available, /proc/sys/vm is read-only (no
# drop_caches), no /dev/kvm (pure emulation). The QNX guest therefore
# runs with 512 MB, and we refuse to start unless the host has at
# least 768 MB available (512 guest + QEMU overhead + margin) so we
# never OOM the host's other workloads.
#
# Usage: scripts/run-qemu.sh [path-to-qnx-image.img]
# Env:   PG_QEMU_MEM=512M  PG_QEMU_SMP=2  PG_QEMU_DISPLAY=none|vnc=:0
set -eu

IMG="${1:-$HOME/workspace/qnx-hackathon/images/qnx-8.0-x86_64.img}"
MEM="${PG_QEMU_MEM:-512M}"
SMP="${PG_QEMU_SMP:-2}"
DISPLAY_OPT="${PG_QEMU_DISPLAY:-none}"

AVAIL_KB=$(awk '/MemAvailable/ {print $2}' /proc/meminfo)
NEED_KB=786432
echo "host MemAvailable: ${AVAIL_KB} kB (need >= ${NEED_KB} kB)"
if [ "$AVAIL_KB" -lt "$NEED_KB" ]; then
    echo "NOT ENOUGH HOST MEMORY — wait for a quieter window and retry." >&2
    echo "Do NOT raise the guest RAM; 512M is the agreed ceiling on this VM." >&2
    exit 2
fi

if [ ! -f "$IMG" ]; then
    echo "QNX image not found: $IMG" >&2
    echo "Build it after the SDP is installed, e.g.:" >&2
    echo "  mkqnximage --type=qemu --output=$IMG ... (see docs/BUILD_QNX.md)" >&2
    exit 3
fi

exec qemu-system-x86_64 \
    -m "$MEM" -smp "$SMP" \
    -cpu max \
    -drive file="$IMG",if=ide,format=raw \
    -netdev user,id=net0 -device e1000,netdev=net0 \
    -display "$DISPLAY_OPT" \
    -serial mon:stdio
