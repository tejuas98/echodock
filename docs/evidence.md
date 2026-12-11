# Evidence guide

EchoDock keeps host-simulator evidence and QNX-target evidence separate. Never
compare the two as if they came from the same clock.

## Host simulator

Regenerate the checked-in CSVs:

```sh
make host
./build/host/eg_host --seconds 4 --scenario normal --csv evidence/host-normal.csv --quiet
./build/host/eg_host --seconds 6 --scenario scan   --csv evidence/host-scan.csv   --quiet
```

Columns:

| Column | Meaning |
|---|---|
| `t_s` | Simulated time since start |
| `force_n` | Measured contact force |
| `target_n` | Force target (6 N) |
| `z_mm` | Probe depth |
| `x_mm` | Probe lateral position |
| `x_target_mm` | Planner target |
| `quality` | Image-derived vessel template score |
| `ml_q` | Learned vessel-confidence probability (0 when no candidate) |
| `safety` | 0 OK, 1 retract, 2 disarmed |
| `fault` | Fault name |
| `ctrl_hb` | Controller heartbeat |
| `sensor_valid` | 1 if the sample is valid |

`evidence/host-normal.csv` shows the approach, contact, and 6 N hold.
`evidence/host-scan.csv` shows the lateral sweep and lock at about 11 mm. Both
include `quality` (template score) and `ml_q` (learned confidence) so the
second opinion can be audited frame by frame.

## Learned vessel model

The model is trained offline and compiled into the binary; it is not part of
the force or safety path. Reproduce the dataset and training run with:

```sh
make ml-dataset
python3 tools/train_vessel_model.py
```

The trainer refuses to write weights below 90% validation accuracy. The
current model (`vessel-logreg-v1`) reaches 96.9% accuracy, 0.88 precision and
0.95 recall on 3,878 held-out synthetic patches. Full details, weights and
limits are in [model-card.md](model-card.md).

The scenario summary is printed by `eg_host`:

```sh
./build/host/eg_host --seconds 6 --scenario all
```

This is the source of the latency numbers quoted in the README and safety
case. They are host-simulator numbers, not QNX target measurements.

## QNX target

With the QEMU target running and SSH forwarded:

```sh
scripts/qnx-evidence.sh
```

Output goes to `evidence/qnx/`. A captured snapshot from the QNX 8.0
`aarch64le` target is checked in at [../evidence/qnx/](../evidence/qnx/); run
the script again to regenerate it on your own image.

| File | Contents |
|---|---|
| `README.txt` | Capture date, target and counter caveat |
| `uname.txt` | QNX version and target |
| `pidin.txt` | Process table |
| `pidin-threads.txt` | Threads, priorities, states |
| `aps.txt` | Adaptive Partitioning table |
| `status-initial.txt` | Force, safety, plan, diagnostics before scenarios |
| `scenario-normal.txt` | Normal run |
| `scenario-all.txt` | All five injected-fault scenarios |
| `status-final.txt` | State after the scenarios |
| `telemetry.csv` | 10 Hz CSV from the target |
| `startup.log`, `*.err` | Process logs |
| `sloginfo.txt` | System logger |

The target numbers should be quoted only from these files, with the QEMU
configuration and host load noted. Emulator timing is not hardware timing.

The `ctrl-hang` and `safety-hang` scenarios freeze the real process with
`SIGSTOP` for two seconds. Cumulative `ctrl` / `safety` jitter and overrun
counters include that deliberate pause; `overruns driver` stays at 0. This is
also called out in `evidence/qnx/README.txt` and the demo narration.

## What "detect" and "release" mean

- **detect**: time from fault injection to the safety decision (supervisor
  retract or driver watchdog trip).
- **release**: time from fault injection until the simulated probe is no
  longer in contact with tissue.

The driver retracts at up to 60 mm/s. Detection dominates the response; the
mechanical release then takes tens of milliseconds depending on contact depth.

## Test suite

```sh
make test
```

- `test_core`: 2556 assertions across control, plant, safety, planner, image,
  ML model, statistics and watchdogs.
- `test_ipc`: concurrent seqlock writer/reader stress and process-shared
  planner locking. It prints write/read/retry counts and must end in `PASS`.

The test suite is deterministic: the plant and image renderer use a seeded
xorshift RNG.
