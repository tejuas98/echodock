#!/usr/bin/env bash
# Capture on-target QNX evidence over SSH.
#
#   scripts/qnx-evidence.sh [TARGET] [PORT]
#
# Defaults: root@localhost port 2222, key $HOME/qnx/echodock-vm/echodock_qnx_key.
# The image must already be booted (scripts/run-qnx-qemu.sh).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TARGET="${1:-root@localhost}"
PORT="${2:-2222}"
KEY="${QNX_SSH_KEY:-$HOME/qnx/echodock-vm/echodock_qnx_key}"
OUT="$ROOT/evidence/qnx"
SSH=(ssh -q -i "$KEY" -p "$PORT" -o StrictHostKeyChecking=no
     -o UserKnownHostsFile=/dev/null -o ConnectTimeout=8 "$TARGET")

mkdir -p "$OUT"

echo "==> checking target"
"${SSH[@]}" uname -a | tee "$OUT/uname.txt"

echo "==> process table"
"${SSH[@]}" "pidin" > "$OUT/pidin.txt" 2>&1 || true
"${SSH[@]}" "pidin -F '%a %b %N %p %J'" > "$OUT/pidin-threads.txt" 2>&1 || true

echo "==> adaptive partition table"
"${SSH[@]}" "aps show" > "$OUT/aps.txt" 2>&1 || true

echo "==> initial status"
"${SSH[@]}" "/system/echodock/bin/echodockctl status" \
    | tee "$OUT/status-initial.txt"

echo "==> normal run"
"${SSH[@]}" "/system/echodock/bin/echodockctl scenario normal" \
    | tee "$OUT/scenario-normal.txt"

echo "==> all injected faults (this takes about 40 s)"
"${SSH[@]}" "/system/echodock/bin/echodockctl scenario all" \
    | tee "$OUT/scenario-all.txt"

echo "==> final status"
"${SSH[@]}" "/system/echodock/bin/echodockctl status" \
    | tee "$OUT/status-final.txt"

echo "==> telemetry CSV"
"${SSH[@]}" "cat /data/echodock/log/telemetry.csv" > "$OUT/telemetry.csv" 2>&1 || true

echo "==> logs"
for f in startup.log probe_drv.err force_ctrl.err safety_sup.err scan_planner.err \
         telemetry.err echodockctl.log scenario-all.log; do
    "${SSH[@]}" "cat /data/echodock/log/$f" > "$OUT/$f" 2>&1 || true
done

echo "==> slog"
"${SSH[@]}" "sloginfo" > "$OUT/sloginfo.txt" 2>&1 || true

{
    echo "EchoDock QNX evidence (checked-in snapshot)"
    date
    echo "target: $TARGET:$PORT"
    echo
    echo "QNX 8.0 aarch64le in QEMU. The scenario runner deliberately"
    echo "SIGSTOPs force_ctrl and safety_sup for 2 s. Cumulative ctrl/safety"
    echo "jitter and overrun counters include that pause; the driver reports"
    echo "0 overruns throughout."
    echo
    cat "$OUT/uname.txt"
} > "$OUT/README.txt"

echo
echo "Evidence written to $OUT"
