#!/bin/sh
# Stop the EchoDock demo and remove the shared-memory object.
BASE=/system/echodock
BIN=$BASE/bin

if [ -x "$BIN/echodockctl" ]; then
    "$BIN/echodockctl" shutdown >/dev/null 2>&1
fi
sleep 1
for p in probe_drv safety_sup force_ctrl scan_planner telemetry ham_guard; do
    slay -f "$p" >/dev/null 2>&1
done
rm -f /dev/shmem/echodock_shm
echo "EchoDock stopped"
