# Devpost submission pack

Submission pack for the QNX Global Hackathon entry: the category choice, the
Devpost description, the video script and the pre-submit checklist. It is kept
in the repository because reproducibility is part of the entry — nothing here
is needed to build or run RTScope.

## Category

**Developer Tooling & Host Tools.** RTScope is, honestly, a tool: it analyses
and supports software targeting QNX 8.0, on the target and on the host. That is
the category definition almost word for word.

Two bonus prizes are open to the same submission:

- **Best Codelab / Tutorial** — [docs/CODELAB.md](docs/CODELAB.md), a
  self-contained tutorial that builds the same architecture from scratch.
- **Best use of QNX-specific Technologies** — resource manager, pathname space,
  message passing, `SCHED_FIFO` with absolute deadlines. The submission makes
  the strongest case here, because the QNX mechanisms are the product rather
  than an implementation detail.

A project can win one overall prize, one bonus prize and Community Choice, so
entering all three costs nothing.

*If you later attach a real motor or a real sensor*, switch to **Robotics &
Medical**: the same code, with the plant model replaced by a driver, is a
deadline monitor for a motion control axis. Do not claim robotics with a
simulated plant under a robotics category.

## Title and tagline

**Title:** RTScope — real-time determinism you can see

**Tagline:** A resource manager that turns QNX's scheduling guarantees into a
number on a screen, under load, readable from any POSIX client.

## Description (paste into Devpost)

### What it does

RTScope instruments real-time determinism on QNX 8.0. A `SCHED_FIFO` thread at
priority 63 runs a 1 kHz PI control loop on absolute `CLOCK_MONOTONIC`
deadlines and records how late it wakes up — every single epoch. Those numbers
are served by a resource manager at `/dev/rtscope`, so any POSIX program can
read them (`rtscope-ctl status` — one `open()`, one `read()`) or change the
loop's behaviour (`rtscope-ctl rate 2000` — one `write()`) with no private
protocol and no client library. A host dashboard plots the lateness histogram
and the control response
live, and can inject background CPU load to show the difference between "fast"
and "deterministic".

### Why it matters

Every real-time team has this conversation: the loop "runs at 1 kHz", the
average duration looks fine, and then a deadline is missed in the field. The
number that predicts the failure — the gap between the deadline and the instant
the thread was actually scheduled — is the one nobody measures, because
general-purpose operating systems cannot bound it and most tooling does not
report it.

RTScope makes that gap a first-class, live, quantified signal, and it does it
with the mechanisms QNX provides for exactly this purpose.

### How we built it

Three layers, all in C on the target:

1. **Resource manager** (`src/resmgr.c`): `dispatch_create()`,
   `iofunc_func_init()`, `resmgr_attach("/dev/rtscope")`, with custom
   `read`/`write` handlers using `resmgr_msgwrite()` / `resmgr_msgread()`.
   Reading the device is a `MsgSend` to a userspace server — the microkernel IPC
   path doing real work.
2. **Real-time control thread** (`src/control.c`): `SCHED_FIFO` priority 63 via
   `pthread_attr_setschedpolicy()`, periodic wake-up with
   `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)`, PI controller on a
   first-order plant, and deadline-miss accounting (lateness plus execution
   time against the period).
3. **Statistics and telemetry** (`src/stats.c`, `src/telemetry.c`): 64-bucket
   lateness histogram with p50/p99, NDJSON over TCP or on the serial console,
   so the same snapshot feeds both the shell and the dashboard.

The host side is deliberately boring: a stdlib-only Python bridge and one HTML
file with canvas charts. No framework, no build step, nothing to install.

### Evidence of QNX use

- `src/resmgr.c` — resource manager: `resmgr_attach()`, `dispatch_create()`,
  `iofunc_read_verify()`, `iofunc_write_verify()`, `resmgr_msgread()`,
  `resmgr_msgwrite()`, `_RESMGR_NPARTS()`, `_IO_SET_READ_NBYTES()`.
- `src/control.c` — `SCHED_FIFO` with `PTHREAD_EXPLICIT_SCHED`,
  `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME)`.
- `Makefile` — `qcc -Vgcc_ntox86_64` / `-Vgcc_ntoaarch64le`, QNX SDP 8.0
  toolchain, no `-lpthread` (QNX pthreads are in libc).
- `scripts/qemu-image.build` — the demo target is a boot image built with
  `mkifs`: `startup-x86` → `procnto-smp-instr`, `devc-ser8250` console, both
  binaries, 3.6 MB, in-memory, no disk. Building the OS image is QNX-specific
  work, not a Linux packaging step.
- `docs/RESULTS.md` — measurements taken on the QNX target itself (QEMU, TCG),
  with the acceleration mode stated, so the numbers can be reproduced or
  improved on KVM/hardware.
- `docs/SETUP.md` — QNX SDP 8.0 + QSTI for QEMU, the exact environment the
  demonstration runs in.
- The interface is plain POSIX: `open()`/`read()`/`write()` on a pathname-space
  node. QNX 8.0 SDP's cross-compilation tree does not ship `cat`, `echo`,
  `ls` or `uname` as standalone binaries, so the minimal demo image uses
  `rtscope-ctl` (which calls the same `open()`/`read()`/`write()`).
- Demonstrated behaviour: `rtscope-ctl status`, `rtscope-ctl rate 200`,
  `rtscope-ctl rate 2000`, `rtscope-ctl load 4`, `rtscope-ctl setpoint 5`,
  `rtscope-ctl disturbance 1`, `rtscope-ctl watch`, and the dashboard updating
  live from the target.

### Challenges

- **Measuring the right thing.** The first version timed the work inside the
  loop and reported microseconds, which was reassuring and wrong. The
  measurement that matters starts at the deadline, not at wake-up.
- **Not hiding failures with catch-up.** When an epoch overruns a whole period,
  the naive loop fires a burst of iterations and reports a spike that never
  happened. RTScope re-anchors the schedule and counts the miss once.
- **Text protocol, not ioctl.** A `devctl()` binary interface would have been
  slightly faster and much less useful: a node that answers `read()` with text
  is worth more than a struct, in a video and in a codelab.

### What's next

- Real hardware: replace the plant model with a driver (PWM/encoder on a Pi 5),
  turning the deadline monitor into a motion controller.
- Adaptive partitioning: report which partition the loop actually runs in, and
  prove isolation against a partition-level CPU hog.
- Trace export (`tracelogger`) so a miss can be replayed event by event.

### Built with

`QNX 8.0`, `QNX SDP 8.0`, `qcc`, `QEMU`, `C`, `POSIX`, `Python 3`, `HTML5
canvas`

## Video script (target: 2 min 50 s, hard limit 3 min)

Record the target console **and** the dashboard in the same frame; picture-in-
picture or a split screen both work. Speak over it, do not narrate keystrokes.

| Time | Shot | Line |
|---|---|---|
| 0:00 | QNX boot, then `rtscope-ctl status` on the target | "QNX ships in 275 million vehicles because it runs code exactly when it says it will. Here is that claim, as a number." |
| 0:10 | `rtscope-ctl status`: rate, `SCHED_FIFO` priority | "This is a resource manager I wrote. `/dev/rtscope` reports the wake-up lateness of a real-time control thread, measured against its absolute deadline." |
| 0:25 | highlight `samples` / `deadline_misses` | "Timing the work inside a loop tells you it is fast. It does not tell you when it ran. That gap is what misses deadlines." |
| 0:35 | `rtscope-ctl rate 200`, then `rtscope-ctl reset` | "The device accepts commands as text. `rtscope-ctl` is a 40-line POSIX client: `open()`, `write()`, `read()`. No library, no protocol — every call is a message to my server." |
| 0:50 | dashboard: histogram, p50/p99 | "The same snapshot, live: lateness histogram, p50 and p99, and the control loop tracking its setpoint." |
| 1:05 | `rtscope-ctl load 4` | "Now four CPU-hungry threads at default priority. This is where a general-purpose scheduler starts missing deadlines." |
| 1:20 | `rtscope-ctl status` — still 0 misses | "The real-time thread still keeps every deadline. Not because it is faster — because it is scheduled." |
| 1:35 | `rtscope-ctl setpoint 5`, `rtscope-ctl disturbance 1` | "The plant follows the new setpoint while the load threads compete: the loop is still doing real work." |
| 1:50 | `rtscope-ctl rate 2000`, `rtscope-ctl status` | "At two kilohertz the emulator runs out of headroom, and the misses you see are QEMU's timer, not the scheduling. Saying which part is the emulator is part of an honest measurement." |
| 2:10 | `rtscope-ctl watch` | "Everything here is reproducible from a shell: `rtscope-ctl` is a 40-line POSIX client, and the device is a real node in the pathname space." |
| 2:20 | repo tree, then codelab | "The repository ships a codelab that builds this resource manager from an empty file in about 45 minutes, step by step." |
| 2:35 | dashboard + target side by side | "Determinism is QNX's product. RTScope makes it measurable, under load, in front of the people who have to trust it." |
| 2:45 | title card | "MIT licensed. Repository in the description." |

## Pre-submit checklist

- [ ] Repository public, **MIT license visible in the About section** (GitHub
      detects it from `LICENSE`; check with an incognito window).
- [ ] Repository contains source, `Makefile`, `README.md`, `docs/`, `scripts/`,
      `dashboard/` — nothing required is missing.
- [ ] `README.md` shows the build *and* run commands, the QNX version
      (`8.0`), the target (`QEMU QSTI x86_64` or `Raspberry Pi 5`) and the
      toolchain (`qcc`, GCC 12).
- [ ] `docs/RESULTS.md` filled with **your** measurements, with the target and
      acceleration mode recorded.
- [ ] Video on YouTube, **public**, under 3 minutes, showing the project
      running on the target.
- [ ] No third-party trademarks or copyrighted music in the video.
- [ ] Devpost form: category = **Developer Tooling & Host Tools**, codelab URL
      field = the link to `docs/CODELAB.md` (or your blog version of it).
- [ ] Description in English, "Evidence of QNX use" section included.
- [ ] Submitted before **15 December 2026, 14:00 EST** — that is 20:00 in
      Paris. Do not plan to submit on the 15th.

## If you only have time for one thing

Submit *something that runs*. A small, honest, working entry in the right
category beats an ambitious one that does not boot, and the codelab bonus is
reachable even if the demo is imperfect.
