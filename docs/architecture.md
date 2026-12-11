# EchoDock architecture

## 1. Goals

EchoDock is a research prototype of a robotic ultrasound probe holder. It must:

1. hold a probe against tissue at a stable contact force (target 6 N);
2. search laterally for a vessel and hold it in the image;
3. never command motion unless an independent supervisor currently permits it;
4. retract within milliseconds if any part of the control or safety chain fails;
5. make every claim testable through fault injection and evidence logs.

The implementation is deliberately split into a portable C11 core and a thin
QNX 8.0 integration layer. The same core runs in the host simulator and on the
target, so a host test exercises the code that QNX executes.

![EchoDock architecture](architecture.svg)

## 2. Process and priority layout

| Process | SCHED_FIFO priority | Period | Role |
|---|---:|---:|---|
| `probe_drv` | 60 | 1 ms | Owns the actuator, the resource manager and the final motion gate |
| `safety_sup` | 55 | 1 ms | Independent permit and fault monitor |
| `force_ctrl` | 50 | 1 ms | PI force + lateral velocity controller |
| `scan_planner` | 20 | 200 ms | Synthetic B-mode, vessel match, search target |
| `telemetry` | 10 | 100 ms | CSV/pretty evidence |
| `echodockctl` | 15 (on demand) | — | Operator and fault-injection CLI |

The driver is highest so that sampling and the retract path keep running even
when the controller or planner is late. The supervisor is next: it must observe
the driver's samples and make a decision every millisecond. The planner and
telemetry are deliberately below the control processes.

On the target, `qnx/startup.sh` starts the five processes with fixed FIFO
priorities. If the optional `aps` utility is present, it also creates four APS
partitions:

| Partition | Budget | Members |
|---|---:|---|
| `echodock_drv` | 40% | `probe_drv` |
| `echodock_safety` | 20% | `safety_sup` |
| `echodock_ctrl` | 25% | `force_ctrl` |
| `echodock_bg` | 15% | `scan_planner`, `telemetry` |

APS sets the CPU budget; FIFO priorities still order threads inside a
partition. The free QNX Everywhere QEMU image does not include the `aps`
utility, so the recorded target path is fixed-priority scheduling: the script
probes for `aps`, logs `APS unavailable, using FIFO priorities`, and starts the
same binaries with the priorities above. On a licensed image with APS, the same
script creates the partitions and attaches each process with `on -X aps=...`.

## 3. Shared-memory contract

`include/eg_ipc.h` defines the single shared object `/dev/shmem/echodock_shm`
(`EG_SHM_NAME`). It is created by `probe_drv` and attached read/write by the
other processes.

### 3.1 Snapshot channels (seqlocks)

Four snapshots have exactly one writer:

| Snapshot | Writer | Readers |
|---|---|---|
| `state` (probe sample) | `probe_drv` | controller, supervisor, planner, telemetry, CLI |
| `cmd` (force/lateral command) | `force_ctrl` | driver, telemetry |
| `safety` (permit/fault decision) | `safety_sup` | driver, controller, telemetry, CLI |
| `fi` (fault injection) | `echodockctl` via devctl | driver |

Each has an atomic sequence counter. A writer increments to an odd value,
copies the struct, then increments to an even value. A reader samples the
counter, copies, and re-reads; if the value changed or was odd, it retries. The
reader accepts only an unchanged, even counter. There is no lock and therefore
no way for a slow reader to block the 1 kHz writer. A consumer that exhausts
its retry budget drops that sample and keeps its previous value; this is safe
because the safety supervisor treats a non-advancing sample timestamp as stale.

`tests/test_ipc.c` runs concurrent writers and readers and verifies that every
accepted snapshot is internally consistent.

### 3.2 Liveness counters

- `ctrl_hb`: incremented by `force_ctrl` every tick, published with `cmd`.
- `permit_hb`: incremented by `safety_sup` every tick, published with `safety`.

A heartbeat is a counter, not a timestamp: a stopped process leaves a readable
value that never changes, which is exactly what the watchdogs need to detect.

### 3.3 Slow planner handoff (PI mutex)

The plan (`x_target_mm`, quality, lock state) and the simulation phantom are
protected by a process-shared `pthread_mutex_t` created with
`PTHREAD_PROCESS_SHARED`. On QNX it also requests `PTHREAD_PRIO_INHERIT`, so a
low-priority planner holding the lock cannot indefinitely block the 1 kHz
controller. The lock is held only for a struct copy. The controller uses
`pthread_mutex_trylock()` and keeps the previous target if the lock is busy;
it never blocks on the slow path.

### 3.4 Operator request counters

`arm_seq`, `reset_seq`, `disarm_seq` and `shutdown_seq` are monotonic counters,
not flags. A request is therefore an event that cannot be lost if two processes
observe it at different times. Each consumer remembers the last value it acted
on.

## 4. Resource manager

`probe_drv` attaches a resource manager at `/dev/echodock/probe` with a
`dispatch_create_channel()` channel carrying `_NTO_CHF_UNBLOCK` and
`_NTO_CHF_DISCONNECT`.

| devctl | Direction | Payload | Effect |
|---|---|---|---|
| `EG_DEVCTL_GET_STATE` | `_DIOF` | `eg_state_t` | Latest probe sample |
| `EG_DEVCTL_GET_SAFETY` | `_DIOF` | `eg_safety_out_t` | Latest safety decision |
| `EG_DEVCTL_GET_PLAN` | `_DIOF` | `eg_plan_t` | Latest planner output |
| `EG_DEVCTL_GET_DIAG` | `_DIOF` | `eg_diag_snapshot_t` | Counters, jitter, retracts |
| `EG_DEVCTL_SET_CMD` | `_DIOT` | `eg_cmd_t` | Test-only direct command |
| `EG_DEVCTL_ARM` | `_DION` | — | Increment `arm_seq` |
| `EG_DEVCTL_DISARM` | `_DION` | — | Increment `disarm_seq` |
| `EG_DEVCTL_RESET` | `_DION` | — | Clear latches, increment `reset_seq` |
| `EG_DEVCTL_FAULT` | `_DIOT` | `eg_fi_t` | Publish fault injection |
| `EG_DEVCTL_CLEAR_FAULT` | `_DION` | — | Clear fault injection |
| `EG_DEVCTL_SHUTDOWN` | `_DION` | — | Request orderly stop |

`io_read` returns a snapshot of `eg_state_t` for `cat /dev/echodock/probe` and
uses `resmgr_msgwrite()` because the snapshot lives on the handler's stack.
`_RESMGR_PTR` would leave the client with a pointer to a dead frame.

Every `_DIOF` handler checks `msg->i.nbytes` (the client's output capacity)
before writing. `_DIOT` handlers check the exact input size.

## 5. Timing budget

| Event | Threshold | Enforced by |
|---|---:|---|
| Sensor timestamp frozen | 5 ms | `safety_sup` |
| Controller heartbeat frozen | 6 ms | `safety_sup` |
| Permit heartbeat frozen | 10 ms | `probe_drv` |
| Over-force (>10 N) | 2 ms | `safety_sup` |
| Excessive force rate | 5 ms debounce | `safety_sup` |
| Lost contact after first touch | 100 ms | `safety_sup` |
| Approach timeout (no contact) | 2 s | `safety_sup` |
| Workspace excursion | immediate | `safety_sup` |

The controller's command is also invalidated if its heartbeat stops changing
for 10 ms; this protects against a controller that publishes once and then
hangs.

## 6. Actuator and plant

`src/core/eg_plant.c` models a velocity-controlled probe against a
spring-damper tissue surface with a slow breathing motion. The driver calls
`eg_plant_step()` every millisecond. A physical build replaces only that call
(and `eg_plant_retract()`) with the real actuator and force sensor; the
resource manager, watchdogs and safety logic stay.

`eg_plant_retract()` drives the probe away from tissue until contact is lost;
`eg_plant_clear_retract()` re-enables motion only after an explicit reset.

## 7. Image pipeline and planner

`src/core/eg_image.c` renders a 256x192 synthetic B-mode frame from the
phantom geometry and the current probe pose. The planner:

1. renders a frame from the state snapshot (pixels only);
2. computes a template score for a dark lumen with bright walls at 26 mm;
3. estimates the lateral offset of the best match;
4. sweeps, steps toward the vessel, locks when centred, and unlocks if quality
   collapses.

The planner runs at 5 Hz. It writes an absolute lateral target under the PI
mutex. The controller clamps the target to the workspace and turns it into a
bounded lateral velocity. The planner has no path to the actuator.

### 7.1 Learned vessel confidence (slow path only)

The template matcher is the primary detector. A second, learned opinion is
computed only after the matcher finds a candidate:

- **Features (8):** inner-lumen intensity, ring intensity, ring/lumen contrast,
  circular symmetry of the ring, horizontal gradient, vertical gradient,
  background speckle standard deviation, and absolute wall/lumen difference.
- **Model:** logistic regression with eight weights and one bias, trained
  offline on 19,000 patches from the same `eg_image_render()` used at runtime.
  The weights are compiled into the binary (`src/core/eg_ml_model.h`); there is
  no Python or network dependency on the target.
- **Runtime:** `eg_image_vessel_ml()` returns the template score *and* the
  learned probability. `eg_planner_step_ml()` uses the probability only as a
  veto: below 0.20, an apparent detection is treated as no vessel. A high
  learned score cannot create a lock by itself, and the force/safety path never
  reads the model.
- **Why this shape:** it adds a real trained model to the perception loop
  without putting a black box between the force sensor and the actuator. A
  wrong inference can lose the vessel and cause a sweep; it cannot command
  force, move the probe, or suppress a safety trip.

`tools/ml_dataset.c` dumps features from the C renderer, and
`tools/train_vessel_model.py` trains the model and refuses to write weights
below 90% validation accuracy. `docs/model-card.md` records the data,
performance and limits.

## 8. Fault injection

`echodockctl` supports:

| Fault | Mechanism |
|---|---|
| `stale` / `sensor` | Driver freezes the exported sample timestamp and value |
| `overforce` | Driver adds a +6 N bias to the exported force |
| `ctrl-hang` | `SIGSTOP` the real `force_ctrl` process |
| `safety-hang` | `SIGSTOP` the real `safety_sup` process |
| `clear` | Clears the injection and resumes stopped processes |

Because the hang scenarios stop the actual process, they exercise the
watchdogs, not a simulation flag.

## 9. Failure modes considered

- Controller process exits or is killed -> driver's command watchdog retracts;
  safety also reports controller-lost.
- Controller stops but keeps its memory -> driver's command watchdog retracts.
- Supervisor exits or is killed -> driver's permit watchdog retracts.
- Supervisor stops but keeps its memory -> permit heartbeat freezes; driver
  retracts.
- Driver stops -> no new samples; supervisor trips stale-sensor. The actuator
  fails safe in hardware (brake/retract) in a physical build.
- Shared memory disappears or is recreated -> attaches fail; processes exit;
  the driver's watchdog retracts.
- Planner blocks or goes mad -> it can only move the lateral target; force is
  controlled elsewhere and the target is clamped.
- Client sends a malformed devctl -> size checks return `EINVAL`; the control
  loop is unaffected.

## 10. What is not modelled

- Real ultrasound acquisition, beamforming or probe calibration.
- Tissue deformation beyond a spring-damper contact model.
- Actuator backlash, friction, encoder quantization and hardware watchdogs.
- Networked or multi-node operation.
- Clinical efficacy. This is a safety-architecture demonstration, not a
  validated medical device.
