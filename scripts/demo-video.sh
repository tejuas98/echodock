#!/usr/bin/env bash
# Scripted terminal demo for the public video.
#
# The script boots a fresh QNX 8.0 image, waits for SSH, then walks through
# the safe-state scenarios with readable pauses.  Run it in a 1280x720
# terminal while screen recording; see docs/demo.md.
#
#   scripts/demo-video.sh [VM_DIR]
#
# It kills any QEMU already listening on port 2222, and stops its own QEMU on
# exit.  The boot console is streamed into the terminal so the recording shows
# a real QNX boot, not a replay.
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VM="${1:-$HOME/qnx/echodock-vm}"
KEY="${QNX_SSH_KEY:-$VM/echodock_qnx_key}"
PORT="${QNX_SSH_PORT:-2222}"
CONSOLE="$VM/demo-console.log"
MARKS="$ROOT/evidence/demo-marks.txt"
SSH=(ssh -q -i "$KEY" -p "$PORT" -o StrictHostKeyChecking=no
     -o UserKnownHostsFile=/dev/null -o ConnectTimeout=4 root@127.0.0.1)

BOLD=$'\033[1m'
DIM=$'\033[2m'
CYAN=$'\033[1;36m'
GREEN=$'\033[1;32m'
YELLOW=$'\033[1;33m'
RESET=$'\033[0m'

mkdir -p "$ROOT/evidence"
: > "$MARKS"
mark() {
    printf '%s %s\n' "$(date +%s.%N)" "$1" >> "$MARKS"
}

banner() {
    printf '%s\n' "${CYAN}+--------------------------------------------------------------+${RESET}"
    printf '%s\n' "${CYAN}|${RESET}  ${BOLD}EchoDock${RESET}  QNX 8.0 robotic ultrasound probe holder    ${CYAN}|${RESET}"
    printf '%s\n' "${CYAN}|${RESET}  1 kHz force control  |  independent safety  |  fail-safe ${CYAN}|${RESET}"
    printf '%s\n' "${CYAN}+--------------------------------------------------------------+${RESET}"
}

section() {
    mark "$1"
    printf '\n%s\n' "${YELLOW}== $2 ==${RESET}"
    sleep 1.2
}

say_cmd() {
    printf '\n%s\n' "${GREEN}\$ $*${RESET}"
    sleep 0.7
}

rsh() {
    "${SSH[@]}" "$@"
}

clear
printf '\033]0;EchoDock - QNX 8.0 live demo\007'
banner
printf '\n%s\n' "${DIM}Booting the QNX 8.0 image under QEMU. No physical robot is required.${RESET}"
mark "boot"

# Free the forwarded port from a previous run.
OLD_PIDS="$(lsof -nP -iTCP:"$PORT" -sTCP:LISTEN -t 2>/dev/null || true)"
if [ -n "$OLD_PIDS" ]; then
    kill $OLD_PIDS 2>/dev/null || true
    sleep 2
fi

: > "$CONSOLE"
"$ROOT/scripts/run-qnx-qemu.sh" aarch64le "$VM" >"$CONSOLE" 2>&1 &
QPID=$!
trap 'kill "$QPID" 2>/dev/null || true' EXIT

# Stream the real boot console until QNX reports startup complete.
N=0
for _ in $(seq 1 600); do
    if [ -f "$CONSOLE" ]; then
        LINES=$(wc -l < "$CONSOLE" | tr -d ' ')
        if [ "${LINES:-0}" -gt "$N" ]; then
            sed -n "$((N + 1)),${LINES}p" "$CONSOLE"
            N=$LINES
        fi
        grep -q "Startup complete" "$CONSOLE" && break
    fi
    kill -0 "$QPID" 2>/dev/null || break
    sleep 0.15
done

if ! grep -q "Startup complete" "$CONSOLE"; then
    printf '\n%s\n' "${BOLD}Boot failed; last console lines:${RESET}"
    tail -20 "$CONSOLE"
    exit 1
fi

# Wait for the SSH daemon, then give the 1 kHz loops a few seconds to settle.
for _ in $(seq 1 60); do
    if rsh true >/dev/null 2>&1; then
        break
    fi
    sleep 0.5
done
sleep 2

# Hold the boot console long enough for the intro narration.
sleep 6

clear
banner
section "identity" "1. Target identity and scheduling"
say_cmd "uname -a"
rsh "uname -a"
sleep 2

say_cmd "pidin -F '%N %b %p' | grep -E 'probe_drv|safety_sup|force_ctrl|scan_planner|telemetry'"
rsh "pidin -F '%N %b %p' | grep -E 'probe_drv|safety_sup|force_ctrl|scan_planner|telemetry'"
sleep 6.5

mark "normal"
say_cmd "/system/echodock/bin/echodockctl status"
rsh "/system/echodock/bin/echodockctl status"
sleep 7

clear
banner
section "ctrl" "2. Freeze the controller (SIGSTOP)"
say_cmd "/system/echodock/bin/echodockctl scenario ctrl-hang"
rsh "/system/echodock/bin/echodockctl scenario ctrl-hang"
sleep 2
say_cmd "tail -n 4 /data/echodock/log/probe_drv.err"
rsh "tail -n 4 /data/echodock/log/probe_drv.err"
sleep 4

clear
banner
section "safety" "3. Freeze the safety supervisor (SIGSTOP)"
say_cmd "/system/echodock/bin/echodockctl scenario safety-hang"
rsh "/system/echodock/bin/echodockctl scenario safety-hang"
sleep 2
say_cmd "tail -n 4 /data/echodock/log/probe_drv.err"
rsh "tail -n 4 /data/echodock/log/probe_drv.err"
sleep 3.5

clear
banner
section "stale" "4. Stale sensor timestamp"
say_cmd "/system/echodock/bin/echodockctl scenario stale"
rsh "/system/echodock/bin/echodockctl scenario stale"
sleep 3

clear
banner
section "overforce" "5. Injected over-force"
say_cmd "/system/echodock/bin/echodockctl scenario overforce"
rsh "/system/echodock/bin/echodockctl scenario overforce"
sleep 3

clear
banner
section "recovery" "6. Recovery and the same core on the host"
say_cmd "/system/echodock/bin/echodockctl status"
rsh "/system/echodock/bin/echodockctl status"
sleep 3
mark "host"
say_cmd "make test"
( cd "$ROOT" && make test ) 2>&1 | tail -4
sleep 9

mark "outro"
clear
banner
printf '\n%s\n' "${BOLD}EchoDock${RESET} holds 6 N, finds the vessel, and latches a safe"
printf '%s\n' "state on controller, supervisor, sensor and force faults."
printf '\n%s\n' "Source, build steps and evidence:"
printf '%s\n' "${CYAN}https://github.com/tejuas98/echodock${RESET}"
printf '\n%s\n' "QNX 8.0 aarch64le in QEMU  |  MIT license  |  2556 host assertions"
printf '\n%s\n' "${DIM}Demo ends. QEMU shuts down.${RESET}"
sleep 10.5

mark "end"
