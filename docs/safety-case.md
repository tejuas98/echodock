# EchoDock safety case

> Research prototype. Not a medical device, not clinically validated, and not
> for diagnostic use.

This document states the safety argument for EchoDock and the evidence that
supports it. It is written in the spirit of a preliminary hazard analysis, not
as a regulatory submission.

## 1. Scope

The hazard of interest is **unintended probe motion against a patient**:
excessive contact force, motion after loss of control, or failure to retract
when a fault occurs. The demonstration covers the software and scheduling
architecture on QNX 8.0. It does not cover clinical use, sterilization,
electrical safety, or the ultrasound front end.

## 2. Hazard analysis (preliminary)

| ID | Hazard | Cause | Consequence | Control |
|---|---|---|---|---|
| H1 | Contact force exceeds 10 N | Controller fault, bad command, sensor bias | Tissue injury, pain | Independent over-force monitor, command clamp, retract latch |
| H2 | Motion continues after controller death | Dead or stopped control process | Uncontrolled push | Driver command watchdog, supervisor controller-lost monitor |
| H3 | Motion continues after supervisor death | Dead or stopped safety process | Loss of independent protection | Driver permit watchdog, retract latch |
| H4 | Frozen sensor value looks valid | Stuck sensor or frozen driver | Control loop chases a ghost | Monotonic timestamp check, 5 ms stale threshold |
| H5 | Force changes too quickly | Impact, step command, unstable loop | Impact injury | Force-rate monitor with 5 ms debounce |
| H6 | Probe loses contact unexpectedly | Patient motion, poor coupling | Probe presses air or re-impacts | Lost-contact monitor after first touch, approach timeout |
| H7 | Probe leaves the workspace | Planner or controller fault | Collision with bed/operator | Workspace monitor, command clamp |
| H8 | Planner drives the probe | Runaway slow loop | Unexpected lateral motion | Planner can only set a clamped target; no actuator path |
| H9 | Corrupted or malformed IPC | Bug or hostile client | Torn data, blocked control loop | Seqlocks, bounded copies, devctl size checks, PI mutex |
| H10 | Restart silently re-enables motion | HAM/SLM restart | Motion without operator intent | Restarted processes come up disarmed; driver latch requires reset |

## 3. Safety principles

1. **Independent protection.** The supervisor does not share a thread, mutex,
   call stack or timer with the controller. It has its own copy of the last
   good sample and its own path to the driver.
2. **Defence in depth.** The controller gates its own command on the permit;
   the driver independently gates motion on a fresh permit and a fresh command;
   the supervisor independently monitors the state. Any one of the three can
   stop motion.
3. **Fail safe, latch safe.** A fault latches the retract state. Only an
   explicit operator reset clears it. A restarted process starts disarmed.
4. **No blocking on the fast path.** Seqlocks and `trylock` mean no slow
   consumer can stall the 1 kHz producer.
5. **Test the failure, not the flag.** Fault scenarios kill or stop real
   processes. The evidence is the measured retract, not a simulated boolean.

## 4. Control-loop behaviour

- Force target: 6.0 N; command clamp: 0..9.8 N.
- Over-force threshold: 10.0 N, sustained 2 ms.
- Force-rate threshold: 250 N/s, sustained 5 ms.
- Workspace: x in [-40, 40] mm, z in [-10, 20] mm; commands are clamped and
  the supervisor trips outside the workspace plus a 2 mm tolerance.
- Lost contact: 100 ms after the first contact; approach timeout 2 s.
- Retract: drive away from tissue at up to 60 mm/s until contact is lost.

## 5. Detection and reaction evidence

### Host simulator (macOS, Apple silicon, `make test` / `eg_host`)

| Scenario | Injected at | Safety decision | Probe clear | Evidence |
|---|---:|---:|---:|---|
| Controller killed | 3.0 s | 6.0 ms | 80.0 ms | `ctrl-crash` |
| Supervisor frozen | 3.0 s | 10.0 ms | 81.0 ms | `safety-crash`, fault `watchdog` |
| Stale sensor | 3.0 s | 6.0 ms | 81.0 ms | `stale-sensor` |
| +6 N force bias | 3.0 s | 82.0 ms | 102.0 ms | `overforce` |
| Vessel search | 0 s | — | — | locks at x=10.96 mm, image q=1.00 |

"Safety decision" is the time from injection to the supervisor's retract
decision or the driver's watchdog trip. "Probe clear" is the time until the
simulated probe is no longer in contact. These are host-simulator numbers.

### QNX 8.0 target

The target evidence is captured with `scripts/qnx-evidence.sh` and stored in
`evidence/qnx/`. It includes `uname`, `pidin`, the APS availability probe,
status before/after, the five scenarios, the telemetry CSV and the process
logs. Target numbers are reported separately and are never mixed with host
numbers. The QNX Everywhere image has no `aps` utility, so `aps.txt` records
the fallback to FIFO priorities; this is the intended free-license path.

## 6. Why the watchdog thresholds are safe

The thresholds are chosen to be short relative to the mechanical response, not
to be as small as possible:

- 5-10 ms is several control periods, so normal scheduling jitter does not
  trip the watchdog.
- It is much shorter than the time a 60 mm/s retract needs to clear tissue
  (tens of milliseconds), so detection dominates the response.
- The over-force debounce (2 ms) rejects a single noisy sample but catches a
  real over-force well before a 100 ms clinical concern.
- The lost-contact window (100 ms) is long enough to ignore a cardiac or
  respiratory transient, but short enough to stop a probe that has slipped off
  the body.

These are prototype values. A clinical device would derive them from a
mechanical hazard analysis, sensor characterization and animal/cadaver testing.

## 7. Assumptions and limits

The argument depends on:

- a POSIX timer and scheduler that deliver 1 kHz pulses with bounded jitter on
  the target (QNX 8.0, fixed FIFO priorities; APS is optional);
- a driver process that continues to run its timer, or a hardware watchdog
  that retracts if the driver itself stops;
- a force sensor whose frozen output is detectable by a timestamp or a
  plausibility check (the prototype freezes both value and timestamp);
- an actuator that can retract or brake safely on loss of command (the
  prototype models this; a real build needs a fail-safe brake or spring);
- an operator who arms the cell deliberately and can reach the emergency stop.

It does not cover:

- false negatives caused by a sensor that reports plausible but wrong values
  (e.g. a slowly drifting bias below the over-force threshold);
- mechanical failure of the probe holder;
- software faults in the kernel, BSP or toolchain;
- cybersecurity of the target image;
- clinical effectiveness of vessel search.

These are explicit targets for the next stage, not claims of the current one.

## 8. Reproducing the evidence

```sh
make test
./build/host/eg_host --seconds 6 --scenario all
```

On the QNX target:

```sh
/system/echodock/bin/echodockctl scenario all
```

or from the host, with the VM running:

```sh
scripts/qnx-evidence.sh
```

The test suite contains 2556 assertions covering the controller, plant,
supervisor, planner, image pipeline, statistics and watchdog logic, plus a
multi-million-operation seqlock stress test. A failure in any safety threshold
fails the suite.
