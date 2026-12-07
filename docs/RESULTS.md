# Measurement log

Real numbers from a real run. Do not replace them with better-looking ones —
quote what the target reported, and state the conditions, because the
conditions explain most of the values.

## Environment

| Item | Value |
|---|---|
| Target OS | QNX OS 8.0 (QNX SDP 8.0.6), x86_64 |
| Kernel | `procnto-smp-instr`, 2 vCPU |
| Boot image | `scripts/qemu-image.build`, built with `mkifs`, 3.6 MB, no disk |
| Emulator | QEMU 11.1.4 (`-cpu max -smp 2 -display none`) |
| Acceleration | **TCG (pure emulation) — no KVM** |
| Host | Windows 11 Pro 28000, Intel Core i5-1135G7 (4C/8T), 15.7 GB RAM |
| Toolchain | `qcc` (GCC 12.2.0), `-Vgcc_ntox86_64` |
| Agent flags | `rtscope -n` (device only, no telemetry stream) |
| Priority obtained | 63, `SCHED_FIFO` — confirmed in the snapshot and in `pidin` |

No KVM on this host: `VirtualMachinePlatform` is present but its payload was
removed from this Windows build and cannot be restored, so WSL2 and hardware
virtualisation are unavailable. Every number below is therefore
emulation-bound, not QNX-bound.

## Record

Each row was captured with `rtscope-ctl status`, after the stated settling time.
`samples` is cumulative since the previous `reset`, so the epoch rate is derived
from the delta between rows.

| Configuration | p50 (µs) | p99 (µs) | max (µs) | deadline misses | samples | ≈ epochs/s |
|---|---|---|---|---|---|---|
| A. 1 kHz, idle target | 630 | 630 | 3 048 | 3 376 | 3 582 | ~350 |
| B. 1 kHz, 8 load threads | 630 | 630 | 3 573 | 8 016 | 10 179 | ~440 |
| C. 1 kHz, controller stopped, load reset | 630 | 630 | 3 573 | 11 419 | 13 737 | ~356 |
| D. 5 kHz configured, 8 load threads | 630 | 630 | 16 094 | 17 624 | 19 942 | ~517 |

Minimum lateness across all four configurations: **2–4 µs**. Average lateness:
1.65–1.86 ms.

## How to capture

The run above was produced without touching the target by scripting the boot
image's init file, so the sequence is identical every time:

```
rtscope -n &
waitfor /dev/rtscope 5
rtscope-ctl reset                 # A
waitfor /tmp/never 10             # waitfor doubles as a sleep while there is no /bin/sleep
rtscope-ctl status
rtscope-ctl load 8                # B
waitfor /tmp/never 15
rtscope-ctl status
rtscope-ctl load 0
rtscope-ctl stop                  # C
waitfor /tmp/never 10
rtscope-ctl status
rtscope-ctl rate 5000
rtscope-ctl start
rtscope-ctl load 8                # D
waitfor /tmp/never 12
rtscope-ctl status
```

On a target with a full userland, the interactive equivalent is:

```sh
/tmp/rtscope -r 1000 -P 63 &
/tmp/rtscope-ctl reset; sleep 10; /tmp/rtscope-ctl status
/tmp/rtscope-ctl load 8; sleep 15; /tmp/rtscope-ctl status
```

## Reading the result, honestly

**The 630 µs floor is the emulator, not RTScope.** p50 and p99 are identical in
every configuration because the emulated LAPIC timer grants wake-ups in one
quantum: the loop asks for 1 ms, the emulator delivers at roughly 1 ms + 630 µs.
The minimum (2–4 µs) is the loop's own overhead when it is scheduled promptly,
and that is the part RTScope actually controls.

**The requested rate is not the achieved rate.** At 1000 Hz the target completed
~350–440 epochs/s, and at 5000 Hz it completed ~517. TCG cannot retire the work
fast enough; `deadline_misses` is therefore near-total by construction, because a
miss is counted whenever lateness plus execution exceeds one period.

**What still holds, and is the actual claim of the project:** the loop is
`SCHED_FIFO` 63 and `pidin` shows it sleeping in `NANOSLEEP` between absolute
deadlines while low-priority load threads are starved — the scheduling mechanism
works exactly as specified. What the numbers cannot show here is *how well* it
works, because the emulator dominates.

**Numbers worth quoting** need KVM (`qemu-system-x86_64 -enable-kvm -cpu host`)
or real hardware (Raspberry Pi 5, `make ARCH=aarch64le`). If you record a run in
either of those, add a row above with the acceleration mode changed; leave these
rows in place as the TCG baseline.

## Method notes

- `late_*` is measured from the absolute deadline to the instant the thread
  resumed, not from the start of the work.
- `deadline_misses` counts epochs where lateness plus execution exceeded the
  period, and the schedule is re-anchored afterwards so a single overrun is not
  reported as a burst of fake iterations.
- `hist_us` is 64 buckets of 10 µs, last bucket is the overflow.
