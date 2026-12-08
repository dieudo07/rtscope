# RTScope — real-time determinism you can see

**A resource-manager-based instrumentation lab for QNX 8.0.** RTScope runs a
1 kHz control loop in a `SCHED_FIFO` thread on QNX, measures every wake-up
deviation from its absolute deadline, and exposes the whole thing as a device
in the pathname space: `rtscope-ctl status` is one `open()` and one `read()` on
`/dev/rtscope`.

QNX's selling point is that your code runs *exactly when* it is supposed to.
That property is invisible. RTScope makes it a number on a screen — and does it
under load, which is the only condition where it matters.

---

## What it does

| Component | Where it runs | What it is |
|---|---|---|
| `rtscope` | QNX 8.0 target | Resource manager for `/dev/rtscope` + real-time control thread + telemetry |
| `rtscope-ctl` | QNX 8.0 target | POSIX CLI: `open()` / `read()` / `write()` on the device |
| `dashboard/` | Host (browser) | Live jitter histogram, control response, and a control panel |

Three things happen in `rtscope` at once:

1. **A real-time loop.** A `SCHED_FIFO` thread at priority 63 wakes on absolute
   `CLOCK_MONOTONIC` deadlines, runs a PI controller on a first-order plant, and
   records *how late it woke up* — not how long it took after waking, which is
   the number that hides the problem.
2. **A resource manager.** `/dev/rtscope` is served by `resmgr_attach()`. A
   `read()` returns the current statistics; a `write()` accepts commands. Any
   POSIX program on the target can drive the real-time loop with a shell
   redirect.
3. **A telemetry link.** The same snapshot is streamed as NDJSON, over TCP or
   on the serial console, so the host dashboard can plot it live.

## Architecture

```
          ┌─────────────────────────── QNX 8.0 target ───────────────────────────┐
          │                                                                      │
  rtscope-ctl ──┼──> /dev/rtscope  (resource manager, resmgr_attach)             │
  (or any POSIX   │  read()/write()  =  MsgSend to this process                   │
   client) ──────┘                                                              │
          │         ▼                                                            │
          │   ┌─────────────┐   snapshot   ┌──────────────┐                       │
          │   │  stats      │◄─────────────│ control loop │  SCHED_FIFO prio 63   │
          │   │  histogram  │              │ 1 kHz, PI    │  absolute deadlines   │
          │   └──────┬──────┘              └──────┬───────┘                       │
          │          │                            │ simulated plant               │
          │          ▼                            ▼                               │
          │   ┌─────────────┐              ┌──────────────┐                       │
          │   │ telemetry   │              │ load threads │  low priority         │
          │   │ NDJSON      │              │ (0..64)      │  contention           │
          │   └──────┬──────┘              └──────────────┘                       │
          └──────────┼───────────────────────────────────────────────────────────┘
                     │ TCP 7800  or  serial console
                     ▼
          ┌────────────────────┐        HTTP        ┌──────────────┐
          │ bridge.py (host)   │◄──────────────────►│  browser     │
          └────────────────────┘                    └──────────────┘
```

## Why QNX, specifically

The project is not "a C program that happens to be compiled for QNX". The
mechanisms *are* the point:

| QNX mechanism | Where | Why it matters here |
|---|---|---|
| Resource manager (`resmgr_attach`, `iofunc_*`) | `src/resmgr.c` | The telemetry is a real node in the pathname space, so any POSIX program (rtscope-ctl, or a 3-line C client) reads and writes it without a private protocol |
| Message passing | implicit in `read()`/`write()` | Every sample request is a `MsgSend` to a userspace server — the microkernel IPC path, used for its intended purpose |
| `SCHED_FIFO` + absolute-deadline scheduling | `src/control.c` | Determinism is a scheduling property; priority 63 with `clock_nanosleep(TIMER_ABSTIME)` is what keeps the loop on time under load |
| Deadline accounting | `src/stats.c` | Latency measured against the deadline, not against wake-up: exposes the misses a stopwatch hides |

`src/main.c` also degrades gracefully: if the process is not allowed to raise
its priority, it says so and keeps running at default priority instead of
dying — the dashboard then shows the difference, which is itself the demo.

## Build

Requirements: **QNX SDP 8.0** (free non-commercial license via
[QNX Everywhere](https://qnx.com/getqnx)), host = Windows 10/11 or Ubuntu
22.04/24.04, target = QEMU (x86_64 QSTI) or Raspberry Pi 5 (aarch64le).

```sh
. $HOME/qnx800/qnxsdp-env.sh        # Linux / WSL2
#   or: run qnxsdp-env.bat          # Windows cmd

make ARCH=x86_64                    # QEMU QSTI
make ARCH=aarch64le                 # Raspberry Pi 5
```

Toolchain: `qcc` (GCC 12) from QNX SDP 8.0. `qcc` supplies the sysroot and
headers, so no `CFLAGS` paths are needed. QNX pthreads live in libc — there is
no `-lpthread` on QNX and the Makefile does not use one.

## Run

```sh
# 1. target: start the agent
/tmp/rtscope -r 1000 -P 63 &                  # TCP telemetry on 7800
/tmp/rtscope -r 1000 -P 63 -j &               # NDJSON on the serial console
/tmp/rtscope -r 1000 -P 63 -n &               # no telemetry (device only)

# 2. target: talk to it with plain POSIX calls
/tmp/rtscope-ctl status
/tmp/rtscope-ctl watch
/tmp/rtscope-ctl rate 2000
/tmp/rtscope-ctl load 8
/tmp/rtscope-ctl setpoint 2.5

# 3. host: dashboard
./scripts/demo.sh 10.0.2.15                   # then open http://127.0.0.1:8090
```

Note: QNX 8.0 SDP's cross-compilation tree does not ship `cat`, `ls`, `echo`
or `uname` as standalone binaries, so the minimal demo image uses `rtscope-ctl`
instead. The resource manager node is still a real POSIX object: any program
that calls `open()`/`read()`/`write()` can use it, and `rtscope-ctl` does
exactly that. `rtscope-ctl` is also the preferred interface because it formats
the snapshot and supports `watch`.

Booting the target: `./scripts/run-qemu.sh` (interactive console) or
`./scripts/run-qemu.sh --serial` (headless, serial log + port forwards).
Deploying: `./scripts/deploy.sh qnxuser@10.0.2.15` (QSTI default credentials are
`qnxuser` / `qnxuser`).

### Booting a minimal QNX image (no QSTI)

`scripts/qemu-image.build` is an `mkifs` recipe for a self-contained boot
image: `startup-x86` → `procnto-smp-instr`, a `devc-ser8250` serial console, and
both binaries. 3.6 MB, boots in about two seconds, no disk, no QSTI. This is how
the measurements in [docs/RESULTS.md](docs/RESULTS.md) were taken.

One command builds the binaries, packs the image and boots it. These run on the
**host** (a Git Bash / shell window), never inside the QNX console — the guest
only has `rtscope-ctl` and the shell built-ins:

```sh
./scripts/demo-qemu.sh                    # console attached, Ctrl-A X to quit
./scripts/demo-qemu.sh --serial out.log   # headless, 25 s of serial into out.log
./scripts/demo-qemu.sh --dashboard        # live dashboard on 127.0.0.1:8090
HTTP_PORT=8091 ./scripts/demo-qemu.sh --dashboard   # when 8090 is already taken
```

The image starts `/dev/rtscope` and exercises it on boot: `rtscope-ctl status`,
then `rtscope-ctl rate 2000`, then `status` again, so the console shows the loop
running before you type anything.

Manual equivalent, if you want to see the steps:

```sh
# host, QNX SDP 8.0 environment loaded, rtscope and rtscope-ctl already built
mkdir -p boot && cp rtscope boot/rtscope.exe && cp rtscope-ctl boot/rtscope-ctl.exe
MKIFS_PATH=$PWD/boot:$QNX_TARGET mkifs scripts/qemu-image.build boot/rtsscope.ifs

qemu-system-x86_64 -cpu max -smp 2 -display none -kernel boot/rtsscope.ifs -serial stdio
```

On Windows, `mkifs` passes host paths to its ELF filter without quoting them, so
a directory name containing a space silently produces a broken image (no
multiboot header, QEMU then ignores the kernel). `scripts/demo-qemu.sh` avoids
that by building through the Windows 8.3 short path.

The console demo runs the agent with `-n` (telemetry off) so the console stays
readable. `--dashboard` swaps that for `-j`, but sends the stream to the second
serial port: ser2 is written to `boot/telemetry.log`, which `dashboard/bridge.py`
follows, while ser1 stays an interactive shell. So you can type
`rtscope-ctl load 4` on the target and watch the charts move at
<http://127.0.0.1:8090>. The browser still cannot send anything back — the guest
has no network stack — commands only travel console → target → ser2 →
dashboard.

See [docs/SETUP.md](docs/SETUP.md) for the full environment path, including
WSL2 on Windows.

## Commands

| Command | Effect |
|---|---|
| `rate <hz>` | control loop rate, 50–50000 Hz |
| `setpoint <v>` | target position, −10..10 |
| `disturbance <v>` | constant velocity disturbance on the plant |
| `load <n>` | n background CPU threads at default priority (0–64) |
| `start` / `stop` | enable / disable the controller (loop keeps measuring) |
| `reset` | clear histogram, integrator and disturbance |
| `status` | print the snapshot |

Snapshot fields: `samples`, `deadline_misses`, `late_min_us`, `late_avg_us`,
`late_p50_us`, `late_p99_us`, `late_max_us`, `hist_us` (64 buckets of 10 µs,
last one is overflow), plus loop configuration and plant state.

## Reproducing the measurement

The interesting run is *with load*, because that is the condition where a
general-purpose scheduler and a real-time one diverge:

```sh
/tmp/rtscope-ctl reset
sleep 5
/tmp/rtscope-ctl status        # baseline: p99 with an idle target
/tmp/rtscope-ctl load 8
sleep 20
/tmp/rtscope-ctl status        # same loop, 8 CPU-hungry threads competing
```

Two caveats worth stating out loud, because judges can tell the difference:

- **On QEMU with TCG**, wake-up lateness is dominated by emulation and the
  absolute numbers are pessimistic. Relative behaviour (high priority keeps its
  deadlines while low-priority work is starved) still holds. Use KVM or a
  Raspberry Pi 5 for numbers worth quoting.
- **The plant is a model**, not real hardware. RTScope measures the *schedule*,
  not a motor. Swapping in a real axis means replacing the four lines of plant
  update in `src/control.c` with the driver of your choice.

Record your own numbers in [`docs/RESULTS.md`](docs/RESULTS.md) rather than
quoting someone else's.

## Repository layout

```
src/rtscope.h          shared types and interfaces
src/main.c             entry point and options
src/resmgr.c           /dev/rtscope resource manager
src/control.c          SCHED_FIFO control loop, PI controller, plant model
src/stats.c            histogram, percentiles, text snapshot
src/telemetry.c        NDJSON over TCP or stdout
src/commands.c         command interpreter (shared by both input paths)
src/stress.c           background load generator
src/rtscope-ctl.c      POSIX CLI client
dashboard/index.html   live dashboard (no dependencies)
dashboard/bridge.py    TCP/serial -> HTTP bridge (stdlib only)
scripts/               build, deploy, boot and demo helpers
docs/CODELAB.md        step-by-step tutorial: build this yourself
docs/SETUP.md          QNX 8.0 + QEMU environment
docs/RESULTS.md        measurement log template
```

## Codelab

[docs/CODELAB.md](docs/CODELAB.md) is a self-contained, ~45 minute tutorial:
from an empty directory to a resource manager that serves a real-time
thread's statistics and can be read with `cat`. It is the same architecture as
this repository, built in smaller steps, so it can be followed without reading
the full source first.

## License

MIT — see [LICENSE](LICENSE).
