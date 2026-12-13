# EchoDock

**A real-time robotic ultrasound probe holder that cannot outrun its own safety
supervisor.** Built with QNX 8.0 for the QNX Global Hackathon 2026, Robotics &
Medical category.

EchoDock holds an ultrasound probe against the body at a controlled contact
force, searches for a vessel by moving laterally, and locks onto it. The force
loop runs at **1 kHz**. A separate process, with its own timer, its own copy of
the sensor state and its own path to the actuator, decides whether motion is
allowed. If the controller crashes, freezes or starts lying, the probe retracts.

> Research prototype only. Not a medical device, not clinically validated, and
> not for diagnostic use.

[![EchoDock status on the QNX 8.0 target](docs/thumbnail.png)](https://youtu.be/5rm0HUaq2GY)

**[Watch the 1:43 live demo on YouTube →](https://youtu.be/5rm0HUaq2GY)** ·
[Project page](https://tejuas98.github.io/echodock/) ·
[Judge's guide](docs/judges.md) ·
[Target evidence](evidence/qnx/) ·
[Architecture](docs/architecture.md)

![QNX 8.0](https://img.shields.io/badge/QNX-8.0-4cc9f0)
![host tests](https://img.shields.io/badge/host_tests-2556_passed-7ee787)
![license](https://img.shields.io/badge/license-MIT-f4b942)

## Why

Hand-held ultrasound is operator-dependent: probe pressure, tremor and fatigue
change image quality, and a long scan is physically tiring. A robot can hold
the probe steadier, but a robot that holds a probe against a patient must fail
safe. The interesting problem is not the force loop. It is proving that a
software fault cannot turn into an uncontrolled push.

EchoDock is a complete, runnable QNX target that demonstrates:

- **1 kHz contact-force control** with a bounded PI loop and lateral vessel
  search.
- **Independent safety supervision** in a separate process, with a permit
  heartbeat, over-force / stale-sensor / lost-contact / force-rate / workspace
  monitoring, and a driver-side watchdog that retracts even if the supervisor
  is `SIGSTOP`ped.
- **QNX-native IPC**: a resource manager at `/dev/echodock/probe`, lock-free
  seqlocks on the high-rate path, a process-shared priority-inheritance mutex
  for the slow planner, pulses and 1 kHz POSIX timers.
- **Fixed FIFO priorities, optional APS detection, HAM and SLM configs**, plus
  fault injection and deterministic scenarios that make the safety claims
  testable.
- **A synthetic ultrasound phantom and B-mode renderer** so the vessel-search
  planner closes the loop using image pixels only.
- **A trained vessel-confidence model** (8-feature logistic regression, 96.9%
  validation accuracy) that acts as a second opinion on the slow path and
  cannot command force or bypass safety.

## Demo

The public demo is a **1:43 live recording** of the QNX 8.0 target booting and
running in QEMU, followed by the same C11 core passing the host test suite:

- normal 6 N contact and vessel lock;
- controller frozen (`SIGSTOP`) -> command watchdog retract in about 10 ms;
- supervisor frozen (`SIGSTOP`) -> driver watchdog retract in about 10 ms;
- stale sensor and over-force faults -> retract and latch;
- explicit reset/re-arm, live QNX status, FIFO priorities and 2,556 host
  assertions.

Video: **[Watch on YouTube](https://youtu.be/5rm0HUaq2GY)** (local mirror:
[docs/EchoDock-demo.mp4](docs/EchoDock-demo.mp4))

See [docs/demo.md](docs/demo.md) for the shot list, timestamps, recording
notes and upload metadata.

## Architecture

![EchoDock architecture: five QNX processes, seqlocks on the 1 kHz path, a PI mutex on the 5 Hz plan, an independent permit heartbeat and a retract latch](docs/architecture.svg)

*Rendered diagram. Text version below.*

```text
                    slow path (5 Hz)                     fast path (1 kHz)
  +---------------------+   plan (PI mutex)   +---------------------------+
  |   scan_planner      |-------------------->|      force_ctrl           |
  | B-mode -> vessel    |                     |  PI force + lateral loop  |
  | template + ML check |                     |                           |
  +---------------------+                     +-------------+-------------+
                                                            | cmd (seqlock)
                                                            v
  +---------------------+   state (seqlock)   +---------------------------+
  |     probe_drv       |<--------------------|      force_ctrl           |
  | resource manager    |                     +---------------------------+
  | 1 kHz plant/actuator|
  | permit watchdog     |
  +----------+----------+
             ^ permit heartbeat (seqlock)
             |
  +----------+----------+
  |    safety_sup       |  independent 1 kHz timer, own state copy
  | overforce/stale/... |  sends TRIP pulse + publishes permit=false
  +---------------------+

  telemetry (10 Hz) reads the seqlocks; echodockctl talks devctl.
```

### Processes

| Process | Priority | Rate | Responsibility |
|---|---:|---:|---|
| `probe_drv` | 60 | 1 kHz | Resource manager, plant/actuator, final motion gate, retract latch |
| `safety_sup` | 55 | 1 kHz | Independent permit and fault detection |
| `force_ctrl` | 50 | 1 kHz | PI contact force and lateral velocity command |
| `scan_planner` | 20 | 5 Hz | Synthesize B-mode, template + ML vessel match, hill-climb target |
| `telemetry` | 10 | 10 Hz | CSV/pretty evidence stream |
| `echodockctl` | 15 | on demand | Operator CLI, fault injection, scenario runner |

The default QNX image also contains `ham_guard` (optional HAM demo).

### QNX evidence map

| QNX 8.0 mechanism | Where |
|---|---|
| Resource manager and `devctl` at `/dev/echodock/probe` | `src/qnx/probe_drv.c` |
| 1 kHz POSIX timers, FIFO workers | `src/qnx/force_ctrl.c`, `src/qnx/safety_sup.c` |
| Lock-free seqlocks on the 1 kHz path | `include/eg_ipc.h` |
| Process-shared priority-inheritance mutex | `src/qnx/scan_planner.c` |
| HAM guard and SLM configuration | `src/qnx/ham_guard.c`, `qnx/slm-echodock.xml` |
| APS probe and FIFO fallback | `qnx/startup.sh` |
| QNX image build and snippets | `scripts/build-qnx-image.sh`, `qnx/image/` |
| Captured target evidence | `evidence/qnx/` |

The target snapshot in `evidence/qnx/` includes `uname`, `pidin`, the APS
probe, status before and after, every scenario, the telemetry CSV and the
process logs. Host-simulator numbers and target numbers are labelled
separately; emulator timing is not hardware timing.

### The safety argument in one page

1. **The controller cannot enable motion.** Only `safety_sup` publishes
   `permit=true`. The driver requires a fresh permit *and* a fresh controller
   command before it moves.
2. **The supervisor cannot be fooled by a frozen value.** It watches the
   driver's monotonic sample timestamp, not just `force_n`. A frozen timestamp
   is a stale sensor after 5 ms.
3. **A dead or stopped supervisor is detected by the driver.** The driver
   watches the permit heartbeat itself. No fresh heartbeat for 10 ms latches
   the safe state and retracts, without cooperation from any other process.
4. **The safe state is latched.** Once tripped, only an explicit operator
   `reset` clears the driver latch; a restarted supervisor comes up disarmed.
5. **The planner is not in the control path.** It can only propose a lateral
   target. It cannot command force, and the controller clamps its target.
6. **Faults are injected, not assumed.** The host suite and target scenarios
   kill the controller, stop the supervisor, freeze the sensor and inject a
   force bias, then check the measured response time.

See [docs/safety-case.md](docs/safety-case.md) for the full argument and
[docs/architecture.md](docs/architecture.md) for the IPC contract.

## Host simulator (no QNX required)

The portable core and the same closed-loop logic run on macOS or Linux:

```sh
make host
./build/host/eg_host --seconds 6 --scenario all
```

Typical output on an Apple-silicon laptop:

```text
normal       force mean  6.02 N  rms err  0.67 N  max  7.20 N
ctrl-crash   ...  detect    6.0 ms  release   80.0 ms
safety-crash ...  detect   10.0 ms  release   81.0 ms  fault watchdog
stale-sensor ...  detect    6.0 ms  release   81.0 ms
overforce    ...  detect   82.0 ms  release  102.0 ms
scan         ...  x  10.96 mm q 1.00 locked
```

`detect` is the time from fault injection to the safety decision; `release` is
the time until the probe is clear of the tissue. These are host-simulator
numbers, not QNX target measurements.

Single-scenario CSV evidence:

```sh
./build/host/eg_host --seconds 8 --scenario normal --csv evidence/normal.csv
```

Run the test suite:

```sh
make test
# host tests: 2556 passed, 0 failed
# test_ipc: PASS (seqlock stress, concurrent planner)
```

## QNX 8.0 target

### Prerequisites

- QNX SDP **8.0** with the free non-commercial
  [QNX Everywhere](https://www.qnx.com/products/everywhere/) license.
- A Linux host (native, VM or container) for the QNX host tools. macOS users
  can use [qMora](https://github.com/crjstobal/qmora) or an Ubuntu VM.
- QEMU 8+ (`qemu-system-aarch64` or `qemu-system-x86_64`).
- The SDP environment sourced:

```sh
source ~/qnx800/qnxsdp-env.sh
```

### Build

```sh
make qnx                 # six target binaries -> build/qnx/
make qnx-ham             # optional HAM guardian
scripts/build-qnx-image.sh
```

The image script:

- cross-compiles for `aarch64le` (default) or `x86_64`;
- stages the binaries and scripts in a path without spaces;
- injects `qnx/image/snippets/*.guard` through `mkqnximage --extra-dirs`
  (snippets named `*.custom` are overwritten by mkqnximage's placeholders);
- installs everything under `/system/echodock`, logs under `/data/echodock`;
- adds the OpenSSH 10 `sshd-auth` helper that the SDP 8.0 image template
  omits;
- writes the boot image to `$VM/output/ifs.bin` and the disk to
  `$VM/output/disk-qemu.vmdk`.

### Boot

```sh
scripts/run-qnx-qemu.sh aarch64le ~/qnx/echodock-vm
```

QEMU user-mode networking forwards SSH to `127.0.0.1:2222`. On Apple silicon
the script uses TCG with GICv2; QNX's `virt` startup does not boot reliably
under HVF. On x86_64 with KVM it uses hardware acceleration.

```sh
ssh -i ~/qnx/echodock-vm/echodock_qnx_key -p 2222 \
    -o StrictHostKeyChecking=no root@127.0.0.1
```

The target startup script starts the five processes at fixed FIFO priorities,
waits for `/dev/echodock/probe`, and arms the cell. If the optional `aps`
utility is present it also creates four APS partitions (40/20/25/15); the free
QNX Everywhere image does not ship it, so the normal path is fixed-priority
scheduling.

### Operate

```sh
/system/echodock/bin/echodockctl status
/system/echodock/bin/echodockctl reset
/system/echodock/bin/echodockctl arm
/system/echodock/bin/echodockctl fault stale
/system/echodock/bin/echodockctl fault overforce
/system/echodock/bin/echodockctl fault ctrl-hang
/system/echodock/bin/echodockctl fault safety-hang
/system/echodock/bin/echodockctl fault clear
/system/echodock/bin/echodockctl scenario all
```

`scenario all` runs normal, stale-sensor, over-force, controller-hang and
supervisor-hang scenarios, resetting and re-arming between them. The hang
scenarios use `SIGSTOP` on the real process, so the heartbeat stops while the
process and its memory still exist.

### Evidence capture

With the VM running:

```sh
scripts/qnx-evidence.sh
```

This writes `uname`, `pidin`, the APS probe, status before/after, every
scenario, the telemetry CSV and the logs to `evidence/qnx/`.

## Repository map

```text
include/            portable C11 contracts and IPC header
src/core/           control, safety, plant, planner, image, ML, stats
src/host/           host closed-loop simulator
src/qnx/            QNX resource manager and five target processes
tests/              2556 host assertions + seqlock stress test
qnx/                startup, stop, HAM, SLM and image snippets
scripts/            image build, QEMU launch, evidence capture
tools/              ML dataset dumper and offline trainer
docs/               architecture, safety case, model card, build guide, demo
evidence/           captured host and target evidence
```

## Design notes

### Why seqlocks instead of a mutex on the fast path?

The 1 kHz path must never let a slow consumer block a producer. Each snapshot
has exactly one writer. A seqlock gives a consistent copy without locks; a
consumer that is preempted mid-read simply retries. The stress test runs
millions of concurrent writes/reads and checks that no torn state is accepted.

The slow planner handoff is the opposite case: 5 Hz, a struct copy, and a
consumer that can tolerate blocking. It uses a process-shared mutex with
priority inheritance so a low-priority planner holding the lock cannot invert
priority against the 1 kHz controller. The controller uses `trylock` and keeps
its previous target for one tick rather than blocking.

### Why a synthetic phantom?

There is no ultrasound front end in QEMU. The phantom is a deterministic,
explainable tissue model (skin, fascia, muscle, a fluid-filled vessel, deep
tissue) with breathing motion. The renderer produces a B-mode frame; the
planner sees only pixels from that frame. This keeps the image pipeline real
enough to test the search loop while making every run reproducible. A physical
build replaces `eg_plant_step()` and `eg_image_render()` with the actuator and
the real ultrasound source; the safety and IPC layers do not change.

### Why is the learned model confined to the planner?

A black-box model in a 1 kHz force path is hard to certify and hard to explain
after a fault. EchoDock keeps the control path deterministic and confines the
learned model to the slow, best-effort planner, where a wrong inference can
only lose the vessel and trigger another sweep. The model cannot command force,
move the probe, or suppress a safety trip. It is a second opinion on top of a
deterministic template matcher, not a replacement for it. See
[docs/model-card.md](docs/model-card.md) for the data, accuracy and limits.

## Prior art

The Robotics & Medical category is crowded with safety supervisors,
ventilators and surgical robots. A scan of the public QNX hackathon field found
no other robotic ultrasound probe holder. See
[docs/prior-art.md](docs/prior-art.md) for the repos reviewed and the gap
EchoDock fills.

## License

EchoDock source is released under the [MIT License](LICENSE). QNX SDP, the QNX
Everywhere license, QEMU and third-party components are not included and remain
under their own terms. QNX is a trademark of BlackBerry Limited. This project
is not affiliated with or endorsed by BlackBerry/QNX.
