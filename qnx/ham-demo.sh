#!/bin/sh
# Optional HAM demonstration.
#
# Start HAM, then the guardian that registers force_ctrl and safety_sup as
# monitored entities.  HAM restarts a killed process.  The driver does not
# wait for HAM: a killed supervisor still causes a retract through the permit
# watchdog, and a restarted supervisor comes up disarmed.
BASE=/system/echodock
BIN=$BASE/bin
LOG=/data/echodock/log
mkdir -p "$LOG"

HAM="$BIN/ham"
[ -x "$HAM" ] || HAM=ham

if ! pidin | grep -q "ham"; then
    "$HAM" >> "$LOG/ham.out" 2>> "$LOG/ham.err" &
    sleep 1
fi

"$BIN/ham_guard" >> "$LOG/ham_guard.out" 2>> "$LOG/ham_guard.err" &
echo "HAM guardian started"
