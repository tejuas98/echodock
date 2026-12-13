# Judge's guide

A two-minute reading path for the QNX Global Hackathon 2026, Robotics & Medical
category.

## 60-second summary

EchoDock is a robotic ultrasound probe holder. It presses a probe against tissue
at a controlled **6 N**, searches laterally for a vessel, and locks on. The
force loop runs at **1 kHz**. A separate process, with its own timer and its own
copy of the sensor state, decides whether motion is allowed. If the controller
freezes, the supervisor freezes, the sensor goes stale or the force exceeds the
limit, the probe retracts and the safe state latches. Only an explicit operator
reset re-arms it.

The submission is a **1:43 live recording** of a QNX 8.0 `aarch64le` target
booting and running in QEMU, followed by the same C11 core passing the host
test suite.

- Demo: [docs/EchoDock-demo.mp4](EchoDock-demo.mp4) (YouTube link in the
  submission)
- Project page: <https://tejuas98.github.io/echodock/>
- Repository: <https://github.com/tejuas98/echodock>
- Target evidence: [../evidence/qnx/](../evidence/qnx/)

## What is real

- Five QNX processes at FIFO 60/55/50/20/10, built with `qcc` for QNX SDP 8.0
  `aarch64le` and booted in QEMU.
- A QNX resource manager at `/dev/echodock/probe`, 1 kHz POSIX timer pulses,
  lock-free seqlocks on the fast path, a process-shared priority-inheritance
  mutex for the slow plan, HAM and SLM configs, and an APS probe with a FIFO
  fallback on the free image.
- Deterministic fault injection against the live target: `SIGSTOP` on
  `force_ctrl`, `SIGSTOP` on `safety_sup`, a frozen sensor timestamp, and a
  +6 N sensor bias.
- **2,556 host assertions**, 0 failed, plus a multi-million-operation seqlock
  stress test.
- A checked-in target snapshot with `uname`, `pidin`, status, scenarios, CSV
  telemetry and logs.

## What is simulated

- The actuator, force sensor and ultrasound front end are simulated behind the
  same interfaces a physical build would use. There is no physical probe holder
  in this submission.
- The B-mode image is a synthetic tissue phantom. The vessel-confidence model
  is trained and validated on synthetic patches.
- QEMU timing is not hardware timing. The target numbers show the software path
  works on QNX; they are not a certification or a clinical measurement.
- The system is a research prototype. It is not a medical device and is not
  clinically validated.

## Where to look

| Question | File |
|---|---|
| How is the safety argument structured? | [safety-case.md](safety-case.md) |
| How do the processes and IPC fit together? | [architecture.md](architecture.md) |
| How do I build the host simulator and the QNX image? | [build-and-run.md](build-and-run.md) |
| What exactly does the demo show? | [demo.md](demo.md) |
| What are the model's limits? | [model-card.md](model-card.md) |
| What prior art exists? | [prior-art.md](prior-art.md) |
| What did the target actually print? | [../evidence/qnx/](../evidence/qnx/) |
| How does the code use QNX? | [../src/qnx/](../src/qnx/), [../qnx/](../qnx/) |

## Reproduce in five minutes (host)

```sh
git clone https://github.com/tejuas98/echodock
cd echodock
make
./build/host/eg_host --seconds 6 --scenario all
make test
```

The host simulator needs a C11 compiler and `make`. It does not need QNX.

## Reproduce on QNX 8.0

The full path is in [build-and-run.md](build-and-run.md):

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx
# build the image with scripts/build-qnx-image.sh, then boot with
# scripts/run-qnx-qemu.sh; SSH is forwarded to 127.0.0.1:2222
```

The target must be QNX SDP **8.0** (QNX Everywhere is fine) and the target is
**aarch64le in QEMU**. The build uses `qcc`. The free image does not ship the
optional `aps` utility, so startup logs `APS unavailable, using FIFO
priorities` and uses the fixed FIFO priorities above.

## The safety claim in one paragraph

The controller cannot enable motion by itself. Only `safety_sup` publishes
`permit=true`, and the driver requires a fresh permit and a fresh controller
command before it moves. The supervisor watches the driver's monotonic sample
timestamp, so a frozen force value is detected as stale. The driver watches the
supervisor's permit heartbeat, so a dead or stopped supervisor is detected
without its cooperation. A trip latches the safe state; a restarted supervisor
comes up disarmed. The planner is outside the control path and the learned
model can only veto a weak vessel detection. See [safety-case.md](safety-case.md)
for the full argument and the host measurements.

## Honest limitations

- No physical robot, force sensor or ultrasound probe was used.
- No clinical validation, phantom trial or regulatory work was performed.
- No ASIL / IEC 62304 certification; the safety case is a design argument plus
  fault-injection evidence.
- Emulator scheduling is not hardware scheduling.
- The model is a small logistic regression trained on synthetic patches; it is
  a bounded second opinion, not a diagnostic classifier.
- The free QNX Everywhere image lacks APS; the demo runs the FIFO fallback and
  says so on screen.

These limits are also stated in the README, the Devpost text and the demo
narration. The goal is a credible, reproducible QNX reference design, not an
overclaim.
