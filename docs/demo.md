# EchoDock demo storyboard

Target length: **2:40**, hard limit **3:00**. Public on YouTube. The video must
show the project running on QNX 8.0; the host simulator is a supplement, not a
substitute.

## Before recording

1. Build and boot the target:

   ```sh
   source ~/qnx800/qnxsdp-env.sh
   make qnx
   scripts/build-qnx-image.sh
   scripts/run-qnx-qemu.sh aarch64le "$HOME/qnx/echodock-vm"
   ```

2. Wait for `EchoDock startup complete` on the serial console.
3. SSH in from a second terminal:

   ```sh
   ssh -i ~/qnx/echodock-vm/echodock_qnx_key -p 2222 \
       -o StrictHostKeyChecking=no root@127.0.0.1
   ```

4. Set a large, readable terminal font (18-20 pt). Use a dark background and
   the same window layout for every shot.
5. Pre-run `echodockctl scenario all` once so the first live run is not slowed
   by page faults or image writes.
6. Close CPU-heavy apps. QEMU TCG is sensitive to host load; recording software
   can add jitter.

## Shot list

### 0:00-0:12 — Hook

**Visual:** close-up of the terminal or a title card over the boot console.

**VO:** "Ultrasound is operator-dependent. Pressure, tremor and fatigue change
the image, and a long scan is tiring. EchoDock is a robotic probe holder that
holds the probe at six newtons, finds the vessel, and — most importantly —
cannot outrun its own safety supervisor."

**On screen:** `EchoDock — QNX 8.0 — Robotics & Medical`.

### 0:12-0:32 — Architecture

**Visual:** animated or static diagram from `docs/architecture.md`.

**VO:** "Five QNX processes share one contract. The driver samples at one
kilohertz. The force controller is a bounded PI loop. The safety supervisor is
a separate process with its own timer and its own copy of the state. The
planner runs at five hertz and can only propose a lateral target. A trained
model can veto a detection, but it can never move the probe. The driver moves
only while a fresh permit and a fresh command are both present."

**On screen:** label the 1 kHz path and the 5 Hz path.

### 0:32-1:05 — Normal operation

**Visual:** SSH terminal. Run:

```sh
/system/echodock/bin/echodockctl status
/system/echodock/bin/telemetry --pretty --interval-ms 200
```

**VO:** "The target booted under QEMU with APS partitions at forty, twenty,
twenty-five and fifteen percent. The cell is armed. Force is holding at six
newtons; the planner has locked the vessel at about eleven millimetres. This
is the same core code that passed twenty-five hundred host assertions."

**On screen:** highlight `force 6.0 N`, `LOCKED`, and the jitter line.

### 1:05-1:35 — Controller dies

**Visual:** run the scenario:

```sh
/system/echodock/bin/echodockctl scenario ctrl-hang
```

Then show the status and the log tail:

```sh
tail -n 8 /data/echodock/log/probe_drv.err
```

**VO:** "Now I freeze the real controller with SIGSTOP. Its memory is still
readable, but its heartbeat stops. The driver's command watchdog retracts the
probe in six milliseconds. The supervisor independently reports
controller-lost. Nothing re-arms automatically."

**On screen:** `RETRACT`, `controller-lost`, `retracts 1`, `watchdog 1`.

### 1:35-2:05 — Supervisor dies

**Visual:** after the scenario resets and re-arms, freeze the supervisor:

```sh
/system/echodock/bin/echodockctl scenario safety-hang
tail -n 8 /data/echodock/log/safety_sup.err
```

**VO:** "The harder case: freeze the safety supervisor itself. Its permit
heartbeat stops. The driver does not wait for the supervisor to cooperate — it
detects the missing heartbeat in ten milliseconds and latches the safe state.
A restarted supervisor comes up disarmed."

**On screen:** `fault watchdog`, `permit 0`, `RETRACT`.

### 2:05-2:25 — Evidence and QNX features

**Visual:** run:

```sh
aps show
pidin -F '%a %b %N %p'
/system/echodock/bin/echodockctl status
```

**VO:** "APS budgets, FIFO priorities, a resource manager at
`/dev/echodock/probe`, lock-free seqlocks on the fast path, and a
priority-inheritance mutex for the slow planner. HAM and SLM configurations are
included; fault injection and telemetry make every claim reproducible."

**On screen:** partition table and process priorities.

### 2:25-2:40 — Close

**Visual:** the host test summary and the repo URL.

```sh
make test
```

**VO:** "EchoDock: a real-time robotic ultrasound holder where safety is a
separate process, not a promise. Code, build scripts and evidence are in the
public repo. Thanks for watching."

**On screen:** repository URL, MIT license, "Research prototype — not a medical
device."

## Narration draft (readable in ~150 seconds)

> Ultrasound is operator-dependent. Pressure, tremor and fatigue change the
> image, and a long scan is tiring. EchoDock is a robotic probe holder that
> holds the probe at six newtons, searches for a vessel, and cannot outrun its
> own safety supervisor.
>
> Five QNX processes share one contract. The driver samples at one kilohertz.
> The force controller is a bounded PI loop. The safety supervisor is a
> separate process with its own timer and its own copy of the state. The
> planner runs at five hertz and can only propose a lateral target. A trained
> vessel model can veto a detection, but it can never move the probe. The
> driver moves only while a fresh permit and a fresh command are both present.
>
> The target booted under QEMU with APS partitions at forty, twenty,
> twenty-five and fifteen percent. The cell is armed. Force is holding at six
> newtons; the planner has locked the vessel at about eleven millimetres. This
> is the same core code that passed twenty-five hundred host assertions.
>
> Now I freeze the real controller with SIGSTOP. Its memory is still readable,
> but its heartbeat stops. The driver's command watchdog retracts the probe in
> six milliseconds. The supervisor independently reports controller-lost.
> Nothing re-arms automatically.
>
> The harder case: freeze the safety supervisor itself. Its permit heartbeat
> stops. The driver does not wait for the supervisor to cooperate — it detects
> the missing heartbeat in ten milliseconds and latches the safe state. A
> restarted supervisor comes up disarmed.
>
> APS budgets, FIFO priorities, a resource manager at /dev/echodock/probe,
> lock-free seqlocks on the fast path, and a priority-inheritance mutex for the
> slow planner. HAM and SLM configurations are included; fault injection and
> telemetry make every claim reproducible.
>
> EchoDock: a real-time robotic ultrasound holder where safety is a separate
> process, not a promise. Code, build scripts and evidence are in the public
> repo. Thanks for watching.

## Recording checklist

- [ ] Public YouTube upload, title and description include "QNX 8.0".
- [ ] Length is under 3:00 (the storyboard is 2:40).
- [ ] The QNX serial console and SSH prompt are visible.
- [ ] `uname -a` shows QNX 8.0.
- [ ] At least one live fault scenario is shown, not just a slide.
- [ ] The repo URL is on screen and in the description.
- [ ] No music or third-party footage that would trigger a copyright claim.
- [ ] Captions or on-screen text for the key numbers.
- [ ] The phrase "research prototype, not a medical device" appears.

## Fallback if the target misbehaves on camera

Do not fake the target. If QEMU is unstable:

1. lower host load and re-record;
2. increase QEMU RAM to 2G and use `-smp 2`;
3. show the host simulator as a supplement, clearly labelled;
4. show the real QNX target in a separate, shorter clip, even if it is only
   boot + status + one fault.

The submission rules require the project running; a host-only video risks
rejection.
