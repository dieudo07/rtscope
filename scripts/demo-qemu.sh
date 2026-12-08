#!/usr/bin/env bash
# RTScope demo driver: build the binaries, pack a bootable QNX image, run it.
#
#   ./scripts/demo-qemu.sh                    console attached (Ctrl-A X to quit)
#   ./scripts/demo-qemu.sh --serial out.log   headless, 25 s of serial into out.log
#   ./scripts/demo-qemu.sh --dashboard        live dashboard on 127.0.0.1:8090
#
# The image has no network stack, so --dashboard does what docs/RESULTS.md
# describes: the agent streams NDJSON on the serial console, QEMU writes that
# console to boot/telemetry.log, and dashboard/bridge.py follows the file. The
# dashboard is read-only in this mode (no command channel back to the target).
#
# Requires: QNX SDP 8.0 on the host (qcc, mkifs) and qemu-system-x86_64.
set -euo pipefail
cd "$(dirname "$0")/.."

MODE="console"
LOG=""
case "${1:-}" in
    "")          ;;
    --serial)    MODE="serial"; LOG="${2:-serial.log}" ;;
    --dashboard) MODE="dashboard" ;;
    *) echo "usage: $0 [--serial <log>] [--dashboard]" >&2; exit 2 ;;
esac

SDP="${QNX_SDP:-$HOME/qnx800}"
if ! command -v qcc >/dev/null 2>&1 && [ -f "$SDP/qnxsdp-env.sh" ]; then
    # shellcheck disable=SC1091
    . "$SDP/qnxsdp-env.sh"
fi

for tool in qcc mkifs; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "error: $tool not found - source $SDP/qnxsdp-env.sh first" >&2
        exit 1
    }
done

arch="${ARCH:-x86_64}"
qemu="${QEMU_BIN:-qemu-system-x86_64}"
command -v "$qemu" >/dev/null 2>&1 || {
    echo "error: $qemu not found on PATH" >&2
    exit 1
}

# QNX's make, when available: MSYS2's make does not propagate the QNX
# environment to child processes on Windows.
make_cmd="make"
if [ -n "${QNX_HOST:-}" ] && [ -x "${QNX_HOST}/usr/bin/make" ]; then
    make_cmd="${QNX_HOST}/usr/bin/make"
fi

echo "== [1/3] build ($arch) =="
"$make_cmd" -s clean >/dev/null 2>&1 || true
"$make_cmd" ARCH="$arch" all

echo
echo "== [2/3] boot image =="
mkdir -p boot
cp rtscope     boot/rtscope.exe
cp rtscope-ctl boot/rtscope-ctl.exe

# mkifs passes host paths to its filter program without quoting them, so a
# directory whose name contains a space breaks the ELF filter and leaves a
# silently invalid image. Use the Windows 8.3 short path when there is one.
outdir="$PWD/boot"
if command -v cygpath >/dev/null 2>&1; then
    export MSYS2_ARG_CONV_EXCL='*'
    outwin=$(cygpath -w "$outdir")
    short=$(powershell.exe -NoProfile -Command \
        "(New-Object -ComObject Scripting.FileSystemObject).GetFolder('$outwin').ShortPath" \
        2>/dev/null | tr -d '\r' || true)
    [ -n "${short:-}" ] && outwin="$short"
    export MKIFS_PATH="$outwin;$(cygpath -w "${QNX_TARGET:-.}")"
    image_base="$outwin\\"
else
    export MKIFS_PATH="$outdir:${QNX_TARGET:-/}"
    image_base="$outdir/"
fi

# One image per mode: a running QEMU keeps its image file open, and Windows
# refuses to overwrite it, so re-running the same mode needs the old run gone.
imgname="rtsscope.ifs"
[ "$MODE" = "dashboard" ] && imgname="rtsscope-dash.ifs"
image="$image_base$imgname"

# QEMU keeps the kernel file open for the whole run and Windows then refuses to
# overwrite it, so boot a per-run copy: a demo left running never blocks the
# next build.
rm -f boot/run-*.ifs 2>/dev/null || true
image_run="${image_base}run-$$.ifs"

# The console demo runs the agent with telemetry off (-n); the dashboard demo
# needs the NDJSON stream, which goes to stdout (-j) and therefore to the
# serial console. Same build file, one line swapped.
recipe=scripts/qemu-image.build
if [ "$MODE" = "dashboard" ]; then
    recipe=boot/qemu-image.dash.build
    # Telemetry goes to ser2, so the console on ser1 stays usable: that is what
    # lets you type `rtscope-ctl load 8` and watch the charts move.
    sed 's|rtscope -n &|sh -c "rtscope -j > /dev/ser2 2>\&1 \&"|' \
        scripts/qemu-image.build > "$recipe"
fi

if ! mkifs "$recipe" "$image_run"; then
    echo "error: mkifs could not build the boot image" >&2
    exit 1
fi
# Keep the canonical name up to date when nothing holds it. A demo left running
# from an older build only blocks this copy, never the build itself.
cp -f "$image_run" "$image" 2>/dev/null || true
ls -l boot/run-*.ifs 2>/dev/null || true

if [ "$MODE" = "dashboard" ]; then
    log="boot/telemetry.log"
    port="${HTTP_PORT:-8090}"
    # another demo may still be following this file: appending is fine
    rm -f "$log" 2>/dev/null || true

    PY=(python3)
    python3 -c 'pass' >/dev/null 2>&1 || PY=(py -3)
    "${PY[@]}" dashboard/bridge.py --log "$log" --http "$port" &
    bridge=$!
    trap 'kill "$bridge" 2>/dev/null || true' EXIT

    for _ in $(seq 1 40); do
        # </dev/null: this runs while QEMU owns stdin, keep its hands off it
        curl -sf -o /dev/null "http://127.0.0.1:$port/api/state" </dev/null && break
        sleep 0.25
    done

    echo
    echo "== [3/3] boot + telemetry -> $log"
    echo "   dashboard: http://127.0.0.1:$port   (Ctrl-C to stop)"
    echo "   console:   ser1 above, telemetry: ser2 -> $log"
    if [ -n "${DEMO_SECONDS:-}" ]; then
        timeout "$DEMO_SECONDS" "$qemu" -display none -monitor none -cpu max \
            -smp "${SMP:-2}" -m 512 -kernel "$image_run" \
            -serial stdio -serial "file:$log" || true
        exit 0
    fi
    "$qemu" -display none -monitor none -cpu max -smp "${SMP:-2}" -m 512 \
        -kernel "$image_run" -serial stdio -serial "file:$log"
    exit 0
fi

if [ "$MODE" = "serial" ]; then
    echo
    echo "== [3/3] booting headless for ${DEMO_SECONDS:-25}s, serial -> $LOG =="
    timeout "${DEMO_SECONDS:-25}" "$qemu" -nographic -cpu max \
        -smp "${SMP:-2}" -m 512 -kernel "$image_run" > "$LOG" 2>&1 || true
    tr -d '\r' < "$LOG" | sed 's/\x1b\[[0-9;?]*[a-zA-Z]//g'
    exit 0
fi

echo
echo "== [3/3] booting (Ctrl-A X to quit) =="
exec "$qemu" -nographic -cpu max -smp "${SMP:-2}" -m 512 -kernel "$image_run"
