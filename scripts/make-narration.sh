#!/usr/bin/env bash
# Generate the narration tracks for the EchoDock demo.
#
#   scripts/make-narration.sh [OUT_DIR]
#
# macOS only: uses the built-in `say` voice.  The final video places these
# tracks at the section marks written by scripts/demo-video.sh.  The text is
# kept here so the narration is reproducible and reviewable.
set -euo pipefail

OUT="${1:-$HOME/qnx/echodock-vm/video/vo2}"
VOICE="${VOICE:-Samantha}"
RATE="${RATE:-172}"
mkdir -p "$OUT"

line() {
    local name="$1" text="$2"
    printf '%s\n' "== $name"
    say -v "$VOICE" -r "$RATE" -o "$OUT/$name.aiff" "$text"
    afinfo "$OUT/$name.aiff" | awk -F': ' '/estimated duration/ {printf "   %.2f s\n", $2}'
}

line 00-intro \
    "Ultrasound is operator-dependent. Pressure, tremor and fatigue change the image. EchoDock holds the probe at six newtons, finds the vessel, and cannot outrun its own safety supervisor."
line 01-identity \
    "QNX 8.0 on aarch64. Five processes. The one-kilohertz workers run at FIFO sixty, fifty-five and fifty; planner twenty, telemetry ten."
line 02-normal \
    "The cell is armed. Six newtons of contact, vessel locked near eleven millimetres, and zero driver overruns."
line 03-ctrl \
    "I freeze the real controller with SIGSTOP. Its memory remains, but its heartbeat stops. The command watchdog retracts the probe in about ten milliseconds. Only an explicit reset re-arms it."
line 04-safety \
    "The harder case: freeze the safety supervisor. Its permit heartbeat stops. The driver does not wait. It detects the missing heartbeat and latches safe. Only an explicit reset re-arms it."
line 05a-stale \
    "A stale timestamp is a failed sensor. The permit is removed, the probe retracts, and the fault stays latched until an explicit reset."
line 05b-overforce \
    "An injected six-newton bias trips over-force in three milliseconds. The probe retracts and stays latched until an explicit reset."
line 06-host \
    "After an explicit reset and re-arm, the cell recovers. The same C eleven core passes twenty-five hundred and fifty-six host assertions, and the seqlock stress test passes. Counters include the injected two-second stop; driver overruns are zero."
line 07-outro \
    "EchoDock: a real-time robotic ultrasound holder where safety is a separate process, not a promise. Code, build scripts and evidence are in the public repository."

echo
echo "Narration written to $OUT"
