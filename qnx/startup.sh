#!/bin/sh
# EchoDock target startup.
#
# Runs from /system/echodock/startup.sh after the QNX image has mounted the
# system and data partitions.  It starts the five processes at fixed FIFO
# priorities, then arms the cell.
#
# If the optional APS utility is present, it also creates four Adaptive
# Partitioning budgets; the free QNX Everywhere image does not ship it, so the
# normal path here is fixed-priority scheduling.
#
#   /system/echodock  read-only binaries, scripts and SLM config
#   /data/echodock    writable logs and operator marker files

BASE=/system/echodock
BIN=$BASE/bin
STATE=/data/echodock
LOG=$STATE/log
mkdir -p "$LOG"

# Truncate per-boot logs: /data survives reboots, and mixed logs make target
# evidence ambiguous.
: > "$LOG/startup.log"
rm -f "$LOG"/*.err "$LOG"/*.out "$LOG"/echodockctl.log \
      "$LOG"/scenario-all.log "$LOG"/telemetry.csv 2>/dev/null

echo "EchoDock startup $(date)" >> "$LOG/startup.log"
rm -f /dev/shmem/echodock_shm 2>/dev/null

# Clean up a previous run, if any.
for p in probe_drv force_ctrl safety_sup scan_planner telemetry; do
    slay -f "$p" >/dev/null 2>&1
done
sleep 1

APS=0
# Remove partitions left over from a previous startup, then create four
# budgets that sum to 100 percent.  Driver and supervisor get the largest
# budgets; the planner and telemetry share the background partition.
for part in echodock_drv echodock_safety echodock_ctrl echodock_bg; do
    aps destroy "$part" >/dev/null 2>&1
done
if aps create -b 40 echodock_drv >/dev/null 2>&1; then
    aps create -b 20 echodock_safety >/dev/null 2>&1
    aps create -b 25 echodock_ctrl >/dev/null 2>&1
    aps create -b 15 echodock_bg >/dev/null 2>&1
    APS=1
    echo "EchoDock: APS partitions 40/20/25/15 created" >> "$LOG/startup.log"
else
    echo "EchoDock: APS unavailable, using FIFO priorities" >> "$LOG/startup.log"
fi

start() {
    name=$1
    prio=$2
    part=$3
    shift 3
    if [ "$APS" = 1 ]; then
        # APS sets the CPU budget, not the thread priority: keep -p as well.
        if ! on -d -X aps="$part" -p "${prio}f" "$BIN/$name" "$@" \
                >"$LOG/$name.out" 2>"$LOG/$name.err"; then
            echo "APS launch failed for $name; falling back to FIFO" \
                >> "$LOG/startup.log"
            on -d -p "${prio}f" "$BIN/$name" "$@" \
                >"$LOG/$name.out" 2>"$LOG/$name.err"
        fi
    else
        on -d -p "${prio}f" "$BIN/$name" "$@" \
            >"$LOG/$name.out" 2>"$LOG/$name.err"
    fi
    echo "started $name" >> "$LOG/startup.log"
    sleep 1
}

start probe_drv    60 echodock_drv
start safety_sup   55 echodock_safety
start force_ctrl   50 echodock_ctrl
start scan_planner 20 echodock_bg

rm -f "$LOG/telemetry.out"
start telemetry    10 echodock_bg
ln -sf telemetry.out "$LOG/telemetry.csv"

# Wait for the resource manager to appear, then arm the cell.
i=0
while [ ! -e /dev/echodock/probe ] && [ $i -lt 10 ]; do
    sleep 1
    i=$((i + 1))
done

if [ -e "$STATE/DISARM" ]; then
    echo "EchoDock: DISARM file present, not arming" >> "$LOG/startup.log"
else
    "$BIN/echodockctl" arm > "$LOG/echodockctl.log" 2>&1
    echo "EchoDock: armed" >> "$LOG/startup.log"
fi

# Optional unattended evidence run.  Touch this file before rebooting, or
# create it on a running target, to exercise every injected fault.
if [ -e "$STATE/AUTODEMO" ]; then
    (
        sleep 2
        "$BIN/echodockctl" scenario all >> "$LOG/scenario-all.log" 2>&1
        echo "AUTODEMO finished" >> "$LOG/startup.log"
    ) &
fi

echo "EchoDock startup complete" >> "$LOG/startup.log"
