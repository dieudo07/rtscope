#!/usr/bin/env bash
# Copy the built binaries to a running QNX target.
#
#   ./scripts/deploy.sh qnxuser@10.0.2.15
#   ./scripts/deploy.sh qnxuser@localhost:2222      # headless QEMU, hostfwd
#
# The QSTI default credentials are qnxuser / qnxuser.
set -euo pipefail

TARGET="${1:?usage: $0 user@host (or user@host:port)}"
cd "$(dirname "$0")/.."

for bin in rtscope rtscope-ctl; do
    [ -f "$bin" ] || { echo "error: $bin not built, run ./scripts/build.sh" >&2; exit 1; }
done

case "${TARGET}" in
    *:*)
        host="${TARGET%%:*}"
        port="${TARGET##*:}"
        scp -O -P "${port}" rtscope rtscope-ctl "${host}:/tmp/"
        ssh -p "${port}" "${host}" 'chmod +x /tmp/rtscope /tmp/rtscope-ctl'
        ;;
    *)
        scp -O rtscope rtscope-ctl "${TARGET}:/tmp/"
        ssh "${TARGET}" 'chmod +x /tmp/rtscope /tmp/rtscope-ctl'
        ;;
esac

echo "deployed. On the target:"
echo "  /tmp/rtscope -r 1000 -P 63"
echo "  /tmp/rtscope-ctl status"
