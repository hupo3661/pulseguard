# PulseGuard build
#
# Host targets (Linux, today):
#   make host        pulseguard (validated prototype) + baseline
#   make check       host build + syntax-check the QNX sources against
#                    the minimal stub headers in host-stubs/ (catches
#                    typos before the SDP is installed; NOT a QNX build)
#
# QNX targets (after QNX SDP 8.0 is installed and qnxsdp-env sourced):
#   make qnx         monitor, sensor_sim, watchdog for nto x86_64

CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra
QCC     ?= qcc
QNXCFG  ?= -Vgcc_ntox86_64

.PHONY: host check qnx clean

host: pulseguard baseline

pulseguard: src/pulseguard.c
	$(CC) $(CFLAGS) -o $@ src/pulseguard.c -lm

baseline: src/baseline.c src/pg_common.h
	$(CC) $(CFLAGS) -o $@ src/baseline.c -lm -lpthread

check: host
	$(CC) -fsyntax-only -D__QNX__ -Isrc/host-stubs -Isrc src/monitor.c
	$(CC) -fsyntax-only -D__QNX__ -Isrc/host-stubs -Isrc src/sensor_sim.c
	$(CC) -fsyntax-only -D__QNX__ -Isrc/host-stubs -Isrc src/watchdog.c
	@echo "QNX sources: syntax OK (stub headers — full build needs the SDP)"

qnx: monitor sensor_sim watchdog

monitor: src/monitor.c src/pg_common.h
	$(QCC) $(QNXCFG) -o $@ src/monitor.c -lm

sensor_sim: src/sensor_sim.c src/pg_common.h
	$(QCC) $(QNXCFG) -o $@ src/sensor_sim.c -lm

watchdog: src/watchdog.c src/pg_common.h
	$(QCC) $(QNXCFG) -o $@ src/watchdog.c -lm

clean:
	rm -f pulseguard baseline monitor sensor_sim watchdog
