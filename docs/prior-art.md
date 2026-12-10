# Prior art and competitive scan

Date of scan: **10 December 2026**.

Scope: public repositories and demos associated with the QNX Global Hackathon
2026 and adjacent QNX 8.0 / QNX Everywhere projects, with emphasis on the
Robotics & Medical category. This is a engineering scan, not a legal
freedom-to-operate opinion.

## What was reviewed

| Project | Area | What it demonstrates | Relation to EchoDock |
|---|---|---|---|
| **Steadfast** | Robotics / safety | A QNX safety supervisor with watchdogs and fault handling | Shares the independent-supervisor idea; no probe, force control or ultrasound |
| **PulseGuard** | Medical | A ventilator / patient-monitor style safety supervisor | Different device and control problem |
| **Guardian** | Robotics | A watchdog and recovery pattern for QNX processes | Complementary; EchoDock adds a physical contact-force loop |
| **MedCircuit** | Medical | A QNX medical-device demo with telemetry | No robotic actuation or imaging |
| **RehabGuard** | Medical / robotics | A rehabilitation robot safety layer | Different kinematics and clinical task |
| **QNX ECG** | Medical | ECG acquisition/visualization on QNX | No motion control |
| **mediScan RT** | Medical imaging | A real-time imaging pipeline | Image processing, not a robotic probe holder |
| **Scan Relay** | Medical imaging | Image transport / relay | No actuation |
| **HelioQNX** | Robotics | A QNX robotics control demo | General robotics, not ultrasound |
| **liboqs on QNX 8.0** | Security | Post-quantum crypto port | Infrastructure, not medical robotics |
| **tpm-tis** | Security / QNX | TPM measured boot on QNX | Infrastructure |
| **phila-bedside-monitor-qnx** | Medical | Bedside monitor UI and telemetry | Monitoring only |
| **loadwise-rover** | Robotics | A QNX rover | Mobile robot, not a clinical device |
| **Tether** | Robotics / tooling | QNX robotics harness and telemetry | Tooling/infrastructure |

The exact repository list changes as teams publish. The important finding is
structural, not name-specific.

## What is crowded

The Robotics & Medical field in this hackathon cycle is rich in:

- **safety supervisors and watchdogs** for QNX processes;
- **ventilators, patient monitors and ECG** pipelines;
- **surgical or rehabilitation robots** with custom kinematics;
- **medical imaging pipelines** that move or process frames;
- **security and platform** projects (TPM, post-quantum crypto, image tooling);
- **general QNX robotics** demos (rovers, arms, telemetry harnesses).

## What is missing

A scan of the public field found **no other robotic ultrasound probe holder**
that combines:

1. closed-loop contact-force control against tissue;
2. image-based vessel search with a slow planner;
3. an independent safety supervisor with a driver-side permit watchdog;
4. a QNX-native resource manager and fault-injection evidence.

Projects cover one or two of these pieces. EchoDock's contribution is the
combination and, specifically, the **safety architecture for a probe that
pushes on a patient**: the force loop, the image loop and the safety loop are
separate processes with different rates and different failure modes.

## Novelty claims (conservative)

EchoDock claims novelty in the context of this hackathon and the public
projects reviewed:

- a **robotic ultrasound probe holder** with 1 kHz force control and a 5 Hz
  vessel-search planner on QNX 8.0;
- a **driver-side permit watchdog** that retracts when the independent safety
  supervisor is frozen, not merely when it exits;
- **seqlock-based snapshots** on the 1 kHz path plus a **process-shared
  priority-inheritance mutex** for the slow planner handoff;
- a **reproducible fault-injection suite** that stops real processes and
  measures the retract latency.

It does **not** claim:

- the first safety supervisor on QNX (the field has several);
- the first medical imaging pipeline on QNX;
- the first robotic arm or probe holder in general;
- clinical novelty or validated diagnostic benefit.

## Past winners

No public list of previous QNX Global Hackathon winners was located during the
scan. This appears to be the first edition of this particular hackathon, so
there is no prior winner set to compare against. If a list is published before
submission, this document should be updated.

## Sources and method

- GitHub code and repository search for QNX 8.0, QNX Everywhere, `mkqnximage`,
  `aps`, `ham`, resource managers, medical robotics and ultrasound.
- Public Devpost/project pages linked from those repositories.
- QNX 8.0 documentation for the APIs used by EchoDock.
- Local review of the projects above at the level of README, architecture and
  demo material; not a line-by-line audit of every repository.

## Why this matters for judging

The Robotics & Medical category rewards a real problem, a working system and a
credible safety story. EchoDock is not a generic watchdog or a UI over a
simulation: it closes a force loop around a simulated tissue contact, finds a
vessel from pixels, and proves that killing either the controller or the
supervisor produces a retract. The prior-art scan is included so judges can see
the gap was checked, not assumed.
