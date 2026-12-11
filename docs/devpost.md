# Devpost submission — EchoDock

## Project name

EchoDock

## Tagline

A real-time robotic ultrasound probe holder that cannot outrun its own safety
supervisor. QNX 8.0, 1 kHz force control, independent safety, and a vessel
search that sees pixels — with a trained model that is allowed to say no, but
never to move the probe.

## Category

Robotics & Medical

## Inspiration

Hand-held ultrasound is operator-dependent. Probe pressure, tremor and fatigue
change the image, and a long scan is physically tiring. A robot can hold the
probe steadier, but a robot that pushes on a patient must fail safe. The hard
problem is not the force loop; it is proving that a software fault cannot turn
into an uncontrolled push.

We built EchoDock to answer a narrow question: can a robotic ultrasound probe
holder run a fast control loop and still have an independent, testable safety
case on QNX?

## What it does

EchoDock holds an ultrasound probe against tissue at a controlled 6 N contact
force, searches laterally for a vessel, and locks onto it. The force loop runs
at 1 kHz. A separate safety supervisor, with its own timer and its own copy of
the sensor state, decides whether motion is permitted. If the controller
crashes or freezes, the probe retracts. If the supervisor itself freezes, the
driver's permit watchdog retracts without any cooperation from it. A fault
latches the safe state; only an explicit operator reset re-arms the cell.

The QNX target includes:

- a resource manager at `/dev/echodock/probe`;
- five processes at different rates and FIFO priorities;
- fixed FIFO priorities per process, with an optional APS path probed at
  startup;
- lock-free seqlocks on the 1 kHz path;
- a process-shared priority-inheritance mutex for the slow planner;
- fault injection and a scenario runner (`echodockctl`);
- HAM and SLM configurations;
- a synthetic ultrasound phantom and B-mode renderer so the planner closes the
  loop on image pixels, not ground truth;
- a trained vessel-confidence model (8 features, logistic regression, 96.9%
  validation accuracy) confined to the 5 Hz planner as a veto.

## How it was built

The project is split into a portable C11 core and a thin QNX 8.0 integration
layer. The same core runs in a host simulator and on the target, so host tests
exercise the code QNX executes.

- **Control:** bounded PI force loop plus a lateral velocity loop, 1 kHz.
- **Safety:** over-force, stale-sensor, controller-lost, force-rate,
  lost-contact, workspace and watchdog monitors. A permit heartbeat gates the
  driver; a fault latches the retract state.
- **Driver:** QNX resource manager, 1 kHz plant/actuator, devctl API, permit
  and command watchdogs.
- **Planner:** 5 Hz template match on a synthetic B-mode frame, an 8-feature
  learned confidence check, sweep/step/lock search, target published under a PI
  mutex. The model can veto a weak detection but cannot raise a weak template
  score, command force, or override safety.
- **Evidence:** deterministic host scenarios, CSV telemetry, 2556 host
  assertions, a multi-million-operation seqlock stress test, and on-target
  evidence capture over SSH.

We used QNX 8.0 in QEMU. No physical robot was required; the actuator and
ultrasound front end are simulated behind the same interfaces a physical build
would use.

## Challenges

1. **Making “independent” real.** It is easy to draw two boxes and call it
   independent. We gave the supervisor its own process, timer, state copy and
   fault pulse path, then tested the case where it is `SIGSTOP`ped, not killed.
2. **A fast path that cannot block.** Seqlocks let the 1 kHz producer publish
   without waiting for a slow consumer. The planner handoff is the opposite
   case, so it uses a process-shared PI mutex and a `trylock` on the control
   side.
3. **QNX image plumbing.** The SDP 8.0 image template omits the OpenSSH 10
   `sshd-auth` helper, and `mkqnximage` silently prefers local snippets over
   extra-directory snippets with the same name. We inject `.guard` snippets
   through `--extra-dirs`, install the SSH helper, and document the trap.
4. **Honest numbers.** Host-simulator latency is not QNX target latency. We
   label them separately and capture target evidence with `uname`, `pidin`,
   the APS probe, status and logs instead of mixing the two.

## Accomplishments

- 1 kHz closed-loop force control with mean 6.02 N and 0.67 N RMS error in the
  host simulator.
- Host simulator: controller killed, retract decision in 6 ms, probe clear in
  80 ms; supervisor frozen, 10 ms and 81 ms; stale sensor, 6 ms; +6 N bias,
  82 ms trip.
- QNX 8.0 target under QEMU: five FIFO priorities, zero driver overruns,
  controller-lost and watchdog retracts in about 10 ms, and clean recovery
  after an explicit reset and re-arm.
- Vessel search locks at x = 10.96 mm with image quality 1.00.
- Learned vessel model: 96.9% validation accuracy, 0.88 precision, 0.95 recall
  on 3,878 held-out synthetic patches; it only ever vetoes a detection.
- 2556 host assertions pass; the seqlock stress test passes with tens of
  millions of concurrent reads and writes.
- A complete QNX 8.0 QEMU image build, boot, startup, FIFO scheduling,
  optional APS probe, HAM/SLM configs and evidence path.

## What we learned

- Safety is an architecture property, not a check in the control loop.
- A watchdog that only detects process exit is not enough; a frozen process is
  the harder case.
- Lock-free code is only worth it when the writer must never wait. The slow
  path is better with a PI mutex.
- Emulator timing is not hardware timing. Label evidence accordingly.
- QNX's resource manager, pulses and fixed-priority scheduling map naturally
  onto a medical device with a fast loop and a slow planner.

## What's next

- A physical probe holder with a force sensor, a fail-safe brake and a hardware
  watchdog.
- Real ultrasound acquisition, then recollect the eight features from a real
  probe and retrain the vessel model; the bounded slow-path interface does not
  change.
- A clinical hazard analysis and bench testing with a tissue phantom.
- Security hardening: secpol, signed images, measured boot.
- Multi-node telemetry and a remote operator console.

## Built with

QNX 8.0, QNX Everywhere, QEMU, C11, POSIX threads, POSIX timers, QNX resource
managers, QNX pulses, FIFO scheduling, optional APS, HAM/SLM configs,
OpenSSH, Make, Git,
Python (offline model training only), macOS/Linux host simulator.

## Links

- Repository: **https://github.com/tejuas98/echodock**
- Demo video: **[YouTube link — pending upload]** (1:43, live QNX 8.0 target)
- License: MIT
- QNX version and target: **QNX SDP 8.0, aarch64le in QEMU** (x86_64 also
  supported)

## Notes for judges

- This is a research prototype, not a medical device and not clinically
  validated.
- Host-simulator numbers and QNX-target numbers are labelled separately.
- The demo is a 1:43 live recording of the QNX target booting in QEMU, the
  live status, and four real fault scenarios.
- The 2 s SIGSTOP is deliberate. Cumulative jitter/overrun counters include
  that pause; the driver itself logs 0 overruns.
- Every scenario ends with an explicit reset and re-arm by the scenario
  harness. The system never self-clears a fault.
- All source, build scripts, snippets and a captured target-evidence snapshot
  are in the repository; no QNX binaries or license files are redistributed.
