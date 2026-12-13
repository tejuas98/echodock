# EchoDock demo video

The submission video is a **1:43 live screen recording** of a QNX 8.0
`aarch64le` target booting and running in QEMU. The target output is not a
mock-up or a replayed transcript: the recording captures the QEMU console and
the SSH session while `scripts/demo-video.sh` drives the real processes.

**Video:** **[Watch on YouTube](https://youtu.be/5rm0HUaq2GY)**  
**Mirror:** [docs/EchoDock-demo.mp4](EchoDock-demo.mp4)  
**Project page:** https://tejuas98.github.io/echodock/  
**Captions:** [docs/EchoDock-demo.srt](EchoDock-demo.srt)

- Length: 1:43 (103 s), under the 3:00 limit
- Format: 1280x720, 30 fps, H.264, mono AAC
- Thumbnail: [docs/thumbnail.png](thumbnail.png)
- Captions: none burned in; the narration is the script in
  [`scripts/make-narration.sh`](../scripts/make-narration.sh)

## What the video shows

| Time | Section | On screen |
|---:|---|---|
| 0:00 | Intro and boot | QNX 8.0 boots in QEMU; `Startup complete`; `QNX echodock 8.0.0 ... aarch64le` |
| 0:14 | Target identity | `uname -a`; `pidin` shows the five processes and their FIFO thread priorities |
| 0:26 | Normal operation | 6 N contact, vessel `LOCKED` near 11 mm, driver jitter ~87 us, driver overruns 0 |
| 0:34 | Controller frozen | `SIGSTOP force_ctrl`; command watchdog retracts; `fault=controller-lost`, `permit=0` |
| 0:46 | Supervisor frozen | `SIGSTOP safety_sup`; permit heartbeat stops; driver latches `fault=watchdog` |
| 0:58 | Stale sensor | Sample timestamp frozen; permit removed; probe retracts |
| 1:07 | Over-force | +6 N injected bias; over-force trip in ~3 ms; probe retracts |
| 1:15 | Recovery and host tests | Explicit reset/re-arm; `make test`: 2,556 assertions and `test_ipc: PASS` |
| 1:31 | Close | Repository URL, QNX 8.0 / aarch64le / QEMU, MIT, research-prototype notice |

The four fault sections each end with an explicit reset and re-arm issued by
the `echodockctl` scenario harness. The system itself never self-clears: the
driver latch stays set until that reset, and a restarted supervisor comes up
disarmed. This is why the narration says **only an explicit reset re-arms it**.

## Stills

![QNX 8.0 boot](screenshot-boot.png)

![Normal 6 N hold and FIFO priorities](screenshot-status.png)

![Controller SIGSTOP and retract](screenshot-fault.png)

## Honest notes for judges

- **The 2 s SIGSTOP is deliberate.** The controller and supervisor are frozen
  for two seconds to prove the driver watchdog acts without their cooperation.
  The cumulative `jitter max` and `overruns` lines therefore include that
  two-second pause. The driver itself logs **0 overruns**; the status line
  shows `overruns driver 0` even after all four scenarios.
- **These are QEMU TCG numbers, not hardware numbers.** The target runs
  `-machine virt,gic-version=2` with `-icount shift=auto,align=off,sleep=off`
  and `-smp 1`. Host-simulator numbers are labelled separately in the README
  and [evidence guide](evidence.md).
- **The plant and ultrasound front end are simulated.** The QNX resource
  manager, POSIX timers, pulses, seqlocks, process-shared PI mutex, FIFO
  scheduling and independent safety process are real. A physical build
  replaces `eg_plant_step()` and `eg_image_render()` behind the same
  interfaces.
- **No QNX binaries or license files are redistributed.** The image is built
  locally from the QNX SDP 8.0 / QNX Everywhere SDK.

## Recording setup

The recording was made on macOS with the Terminal in the foreground:

- QNX SDP 8.0, `aarch64le`, QEMU `virt`, SSH forwarded to `127.0.0.1:2222`.
- Terminal "Pro" profile, opaque background, font 18, 1280x720 capture area.
- `scripts/demo-video.sh` boots a fresh image, waits for SSH, runs the
  scenarios, writes section epochs to `evidence/demo-marks.txt`, and shuts the
  VM down.
- `scripts/make-narration.sh` regenerates the voice tracks with macOS `say`
  (voice `Samantha`, 172 wpm).
- `tools/mux_demo_video.py` trims the lead-in, aligns each track to its section
  mark, and writes the final MP4.
- `tools/make_thumbnail.py` generates the YouTube thumbnail.
- `tools/render_demo_video.py` is a reproducible synthetic fallback; it is not
  the submitted video.

To rebuild the target and re-record:

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx
scripts/build-qnx-image.sh
./scripts/demo-video.sh
```

See [build-and-run.md](build-and-run.md) for the full prerequisites and QEMU
configuration.

## YouTube upload metadata

**Title**

```text
EchoDock — QNX 8.0 Robotic Ultrasound Probe Holder (Live Demo)
```

**Description**

```text
EchoDock is a real-time robotic ultrasound probe holder built for the QNX Global Hackathon 2026 (Robotics & Medical). It holds a probe at 6 N, searches for a vessel, and puts safety in a separate process that the controller cannot outrun.

This is a live QNX 8.0 aarch64le target running in QEMU. The demo boots the image, shows the five processes and their FIFO priorities, holds 6 N with the vessel locked, then freezes the controller, freezes the safety supervisor, stales the sensor and injects an over-force. Each fault latches the safe state and retracts the probe; only an explicit reset re-arms it. The same C11 core passes 2,556 host assertions and a seqlock stress test.

Chapters:
0:00 Intro and QNX 8.0 boot
0:14 Target identity and scheduling
0:26 Normal operation
0:34 Fault injection: controller, supervisor, sensor, over-force
1:15 Recovery and host tests
1:31 Close

Source, build steps and evidence: https://github.com/tejuas98/echodock
Project page: https://tejuas98.github.io/echodock/
QNX 8.0 · aarch64le · QEMU · MIT license

#QNX #Robotics #Medical #Ultrasound #Embedded

Research prototype only. Not a medical device, not clinically validated, and not for diagnostic use.
```

**Settings:** Public, not made for kids, Science & Technology, English.
**Subtitles:** Upload `docs/EchoDock-demo.srt` as English (the captions match the
narration and the on-screen sections).
**Tags:** `QNX, QNX 8.0, robotic ultrasound, medical robotics, real-time, embedded safety, QEMU, hackathon`
