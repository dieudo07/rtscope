#!/usr/bin/env bash
# Cross-compile RTScope for a QNX target.
#
#   ./scripts/build.sh              # x86_64  (QEMU QSTI)
#   ARCH=aarch64le ./scripts/build.sh   # Raspberry Pi 5
set -euo pipefail

cd "$(dirname "$0")/.."
ARCH="${ARCH:-x86_64}"

if [ -f "${HOME}/qnx800/qnxsdp-env.sh" ]; then
    # shellcheck disable=SC1091
    . "${HOME}/qnx800/qnxsdp-env.sh"
fi

if ! command -v qcc >/dev/null 2>&1; then
    echo "error: qcc not found." >&2
    echo "  Source your QNX SDP environment first:" >&2
    echo "    . \$HOME/qnx800/qnxsdp-env.sh" >&2
    exit 1
fi

echo "== building for ${ARCH} =="
make clean >/dev/null 2>&1 || true
make ARCH="${ARCH}" all

echo
ls -l rtscope rtscope-ctl
echo
echo "next: ./scripts/deploy.sh qnxuser@<target-ip>"
