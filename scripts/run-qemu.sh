#!/usr/bin/env bash
# Boot the QNX 8.0 Quick Start Target Image (QSTI) for QEMU.
#
#   ./scripts/run-qemu.sh              interactive console (mkqnximage --run)
#   ./scripts/run-qemu.sh --serial     headless, serial log + port forwards
#
# The --serial mode is what the dashboard uses: telemetry is written to
# serial.log (RTScope -j) and port 7800 is forwarded for the TCP link.
#
# Both modes assume the QSTI package is installed:
#   QNX Software Center -> QNX SDP 8.0 -> Reference Images ->
#   "QNX SDP 8.0 Quick Start Target Image for QEMU"
# then, once:
#   cd ~/qnx800/images/qemu && ./unpack_qemu_image.sh
set -euo pipefail

QNX_SDP="${QNX_SDP:-${HOME}/qnx800}"
IMG_DIR="${QNX_QEMU_IMAGE_DIR:-${QNX_SDP}/images/qemu/qemu}"
LOG="${RT_SCOPE_SERIAL_LOG:-$(cd "$(dirname "$0")/.." && pwd)/serial.log}"

if [ ! -d "${IMG_DIR}" ]; then
    echo "error: QSTI not found at ${IMG_DIR}" >&2
    echo "  Install the QEMU QSTI package, then run unpack_qemu_image.sh" >&2
    exit 1
fi

# shellcheck disable=SC1091
. "${QNX_SDP}/qnxsdp-env.sh"

cd "${IMG_DIR}"

if [ "${1:-}" != "--serial" ]; then
    echo "Booting QNX QSTI (Ctrl-A X to quit) ..."
    exec mkqnximage --run
fi

echo "Booting headless; serial log -> ${LOG}"

ACCEL=(-accel tcg -cpu max)
if [ -w /dev/kvm ]; then
    ACCEL=(-enable-kvm -cpu host)
    echo "KVM available: using hardware acceleration"
else
    echo "No /dev/kvm: using TCG (timing numbers will be pessimistic, and that is worth saying in the video)"
fi

exec qemu-system-x86_64 \
    "${ACCEL[@]}" \
    -smp 4 -m 2048 \
    -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
    -kernel output/ifs.bin \
    -display none -monitor none \
    -serial "file:${LOG}" \
    -nic "user,model=virtio-net-pci,hostfwd=tcp::2222-:22,hostfwd=tcp::7800-:7800" \
    -pidfile output/qemu.pid
