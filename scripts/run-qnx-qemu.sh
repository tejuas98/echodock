#!/usr/bin/env bash
# Boot the EchoDock QNX 8.0 image in QEMU with SSH forwarded to localhost:2222.
#
#   scripts/run-qnx-qemu.sh [aarch64le|x86_64] [VM_DIR]
#
# On Apple silicon use aarch64le: QNX's virt startup code needs GICv2 under
# TCG, so the command below deliberately does not use HVF.
set -euo pipefail

ARCH="${1:-aarch64le}"
VM="${2:-$HOME/qnx/echodock-vm}"

IFS_BIN="$VM/output/ifs.bin"
# Prefer the raw disk.  QEMU appends a line to the VMDK descriptor on every
# boot; after a few dozen boots the descriptor no longer points at the data.
if [ -f "$VM/output/disk-qemu" ]; then
    DISK="$VM/output/disk-qemu"
    DISK_FORMAT="raw"
elif [ -f "$VM/output/disk-qemu.vmdk" ]; then
    DISK="$VM/output/disk-qemu.vmdk"
    DISK_FORMAT="vmdk"
else
    echo "missing $VM/output/disk-qemu[.vmdk]; run scripts/build-qnx-image.sh" >&2
    exit 1
fi
[ -f "$IFS_BIN" ] || { echo "missing $IFS_BIN; run scripts/build-qnx-image.sh" >&2; exit 1; }

case "$ARCH" in
aarch64le)
    command -v qemu-system-aarch64 >/dev/null || {
        echo "install QEMU: brew install qemu (or apt install qemu-system-arm)" >&2; exit 1; }
    exec qemu-system-aarch64 \
        -machine virt,gic-version=2 -cpu cortex-a57 -smp 1 -m 1G \
        -icount shift=auto,align=off,sleep=off \
        -kernel "$IFS_BIN" \
        -drive file="$DISK",format="$DISK_FORMAT",if=none,id=drv0 \
        -device virtio-blk-device,drive=drv0 \
        -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22 \
        -device virtio-net-device,netdev=net0 \
        -object rng-random,filename=/dev/urandom,id=rng0 \
        -device virtio-rng-device,rng=rng0 \
        -display none -serial stdio -monitor none
    ;;
x86_64)
    command -v qemu-system-x86_64 >/dev/null || {
        echo "install QEMU: brew install qemu (or apt install qemu-system-x86)" >&2; exit 1; }
    ACCEL=()
    if [ -r /dev/kvm ]; then
        ACCEL=(-enable-kvm -cpu host)
    else
        ACCEL=(-cpu max)
    fi
    exec qemu-system-x86_64 \
        -machine q35 "${ACCEL[@]}" -smp 2 -m 1G \
        -kernel "$IFS_BIN" \
        -drive file="$DISK",format="$DISK_FORMAT",if=virtio \
        -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22 \
        -device virtio-net-pci,netdev=net0 \
        -object rng-random,filename=/dev/urandom,id=rng0 \
        -device virtio-rng-pci,rng=rng0 \
        -display none -serial stdio -monitor none
    ;;
*)
    echo "unknown arch $ARCH (use aarch64le or x86_64)" >&2
    exit 2
    ;;
esac
