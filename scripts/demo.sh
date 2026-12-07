#!/usr/bin/env bash
# Start the dashboard bridge.
#
#   ./scripts/demo.sh 10.0.2.15              # target over TCP
#   ./scripts/demo.sh --log serial.log       # read-only, from a serial capture
#
# Then open http://127.0.0.1:8090
set -euo pipefail

cd "$(dirname "$0")/.."

PY=python3
command -v python3 >/dev/null 2>&1 || PY=py

if [ "${1:-}" = "--log" ]; then
    exec "${PY}" dashboard/bridge.py --log "${2:?serial log path required}" --http 8090
fi

exec "${PY}" dashboard/bridge.py --host "${1:-10.0.2.15}" --port 7800 --http 8090
