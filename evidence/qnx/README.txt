EchoDock QNX evidence (checked-in snapshot)
Dec 11 2026
target: root@localhost:2222

QNX 8.0 aarch64le in QEMU. The scenario runner deliberately SIGSTOPs
force_ctrl and safety_sup for 2 s. Cumulative ctrl/safety jitter and overrun
counters include that pause; the driver reports 0 overruns throughout.

QNX echodock 8.0.0 2026/10/30-09:09:47EDT QEMU_virt aarch64le
