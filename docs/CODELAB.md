# Building your first QNX resource manager that serves real-time telemetry

A ~45 minute codelab. You start with an empty directory and finish with a
device in the QNX pathname space that reports the wake-up lateness of a
real-time thread, readable with `cat` and controllable with `echo` (a ksh builtin).

Everything runs on **QNX SDP 8.0**, on QEMU or a Raspberry Pi 5. No prior QNX
experience is assumed; POSIX C is.

---

## 0. What you are building, and why

On a general-purpose OS you measure a loop by timing it: start, work, stop, and
look at the duration. That number is a lie when you care about deadlines,
because it ignores the time between *"the deadline arrived"* and *"my thread
was allowed to run"*. That gap is the wake-up lateness, and it is the thing a
real-time OS exists to bound.

You are going to build a small program that:

1. attaches a path to the QNX pathname space (`/dev/jitter`);
2. runs a high-priority thread on absolute deadlines and records its lateness;
3. serves those numbers through `read()`, so `cat /dev/jitter` prints them.

By the end you will understand `dispatch_create()`, `resmgr_attach()`,
`iofunc_func_init()`, the read/write handler contract, and why
`clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)` is not the same thing as
`sleep()`.

## 1. Prerequisites

- QNX SDP 8.0 installed, environment sourced:
  `. $HOME/qnx800/qnxsdp-env.sh` (Linux/WSL2) or `qnxsdp-env.bat` (Windows cmd).
- A running target: QEMU QSTI (`mkqnximage --run`) or a Raspberry Pi 5.
- Checkpoint: `qcc -V` prints a version list, and `qcc -Vgcc_ntox86_64` builds
  a hello world you can run on the target.

This codelab uses `cat` and `echo` from the target's shell, so it assumes a
full userland (QSTI, or a Pi 5 image). A minimal `mkifs` image built from the
SDP tree alone has neither: there, read the node from your own program with
`open()` / `read()`, as `rtscope-ctl` does in this repository.

```sh
mkdir -p ~/jitter && cd ~/jitter
```

## 2. The smallest resource manager

Create `jitter.c`:

```c
#include <sys/iofunc.h>
#include <sys/resmgr.h>
#include <sys/dispatch.h>

#include <stdio.h>
#include <string.h>
#include <errno.h>

static iofunc_attr_t attr;

int main(void)
{
    dispatch_t            *dpp;
    resmgr_attr_t          resmgr_attr;
    dispatch_context_t    *ctp;
    resmgr_connect_funcs_t connect_funcs;
    resmgr_io_funcs_t      io_funcs;

    dpp = dispatch_create();
    if (dpp == NULL) {
        perror("dispatch_create");
        return 1;
    }

    memset(&resmgr_attr, 0, sizeof resmgr_attr);
    resmgr_attr.nparts_max   = 1;
    resmgr_attr.msg_max_size = 2048;

    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs,
                     _RESMGR_IO_NFUNCS, &io_funcs);
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, 0);

    if (resmgr_attach(dpp, &resmgr_attr, "/dev/jitter", _FTYPE_ANY, 0,
                      &connect_funcs, &io_funcs, &attr) == -1) {
        perror("resmgr_attach");
        return 1;
    }

    ctp = dispatch_context_alloc(dpp);

    for (;;) {
        ctp = dispatch_block(ctp);
        if (ctp != NULL)
            dispatch_handler(ctp);
    }
}
```

Build and run it **on the target** (copy the binary over with `scp`, then run it
there):

```sh
qcc -Vgcc_ntox86_64 -g -O2 -Wall jitter.c -o jitter
scp jitter qnxuser@10.0.2.15:/tmp/
ssh qnxuser@10.0.2.15 /tmp/jitter
```

**Checkpoint.** `cat /dev/jitter` blocks or prints nothing — there is no read
handler yet, so the default one returns zero bytes.

Take a second to notice what just happened: `/dev/jitter` is not a kernel
driver. It is your process, serving messages. (QNX 8.0 has no standalone `ls`;
the resource manager node is visible through `pidin` or your own tooling.)

## 3. Serve a snapshot through `read()`

Add a read handler above `main()`:

```c
static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    char   buf[512];
    int    len;
    size_t off = (size_t)ocb->offset;
    size_t n;
    int    status;

    if ((status = iofunc_read_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;

    len = snprintf(buf, sizeof buf, "hello from /dev/jitter\n");
    if (off >= (size_t)len) {
        _IO_SET_READ_NBYTES(ctp, 0);      /* EOF */
        return _RESMGR_NPARTS(0);
    }

    n = (size_t)len - off;
    if (n > msg->i.nbytes)
        n = msg->i.nbytes;

    resmgr_msgwrite(ctp, buf + off, n, 0);
    ocb->offset += (off_t)n;
    _IO_SET_READ_NBYTES(ctp, n);

    return _RESMGR_NPARTS(0);
}
```

Three details that matter:

- `iofunc_read_verify()` performs the standard checks (permissions, `O_RDONLY`,
  and so on). Do not skip it.
- `msg->i.nbytes` is how much the *client* asked for; you must never write more
  than that.
- The `ocb` (open control block) carries the file offset, so a second `read()`
  continues where the first stopped — that is what makes `cat` terminate
  instead of looping forever.

Wire it up in `main()`, after `iofunc_func_init()`:

```c
    io_funcs.read       = io_read;
    io_funcs.ocb_calloc = iofunc_ocb_calloc;
    io_funcs.ocb_free   = iofunc_ocb_free;
```

**Checkpoint.** `cat /dev/jitter` prints `hello from /dev/jitter` and exits.

## 4. Accept commands through `write()`

```c
static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    char   buf[256];
    size_t n = msg->i.nbytes;
    int    status;

    if ((status = iofunc_write_verify(ctp, msg, ocb, NULL)) != EOK)
        return status;

    if (n > sizeof buf - 1)
        n = sizeof buf - 1;

    if (resmgr_msgread(ctp, buf, n, sizeof(msg->i)) == -1)
        return errno;

    buf[n] = '\0';
    printf("device wrote: %s\n", buf);
    _IO_SET_WRITE_NBYTES(ctp, msg->i.nbytes);

    return _RESMGR_NPARTS(0);
}
```

and `io_funcs.write = io_write;`.

Note `resmgr_msgread(ctp, buf, n, sizeof(msg->i))`: the data lives in the
client's message, after the fixed header, and that call pulls it into your
address space. This is the receive half of the message pass.

**Checkpoint.** `echo hello > /dev/jitter` prints `device wrote: hello` in the
server's console.

## 5. Add the real-time thread

Now the part that the whole exercise is about. Add a thread that wakes on an
absolute deadline and measures its own lateness:

```c
#include <pthread.h>
#include <sched.h>
#include <time.h>

static volatile long g_last_late_ns;
static volatile unsigned long g_samples, g_misses;

static void *rt_loop(void *unused)
{
    struct timespec next, now;
    const long period_ns = 1000000;    /* 1 ms */

    (void)unused;
    clock_gettime(CLOCK_MONOTONIC, &next);

    for (;;) {
        long late;

        next.tv_nsec += period_ns;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }

        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);

        clock_gettime(CLOCK_MONOTONIC, &now);
        late = (long)(now.tv_sec - next.tv_sec) * 1000000000L
             + (long)(now.tv_nsec - next.tv_nsec);
        if (late < 0)
            late = 0;

        g_last_late_ns = late;
        g_samples++;
        if (late > period_ns)
            g_misses++;
    }
}
```

Start it from `main()` **before** the dispatch loop, with an explicit policy:

```c
    pthread_t tid;
    pthread_attr_t pattr;
    struct sched_param sp;

    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 63;

    pthread_attr_init(&pattr);
    pthread_attr_setinheritsched(&pattr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&pattr, SCHED_FIFO);
    pthread_attr_setschedparam(&pattr, &sp);
    pthread_create(&tid, &pattr, rt_loop, NULL);
```

Use `TIMER_ABSTIME`. With a relative sleep, every iteration adds its own
wake-up delay to the next deadline and the loop drifts; with an absolute
deadline each wake-up is compared against a fixed schedule, so the error does
not accumulate. That is exactly the difference the measurement is able to see.

## 6. Publish the numbers

Replace the `snprintf` in the read handler with the real thing:

```c
    len = snprintf(buf, sizeof buf,
                   "samples=%lu\n"
                   "deadline_misses=%lu\n"
                   "last_late_us=%.2f\n",
                   g_samples, g_misses, g_last_late_ns / 1000.0);
```

**Checkpoint — the whole codelab in one line:**

```sh
cat /dev/jitter
```

```
samples=41230
deadline_misses=0
last_late_us=7.00
```

Now make it interesting: create contention and watch what happens.

```sh
# three CPU-hungry processes at default priority
for i in 1 2 3; do while true; do :; done & done
sleep 5
cat /dev/jitter
```

The high-priority thread keeps its deadlines because the scheduler is
priority-driven. If you lower the thread's priority to 1 and repeat, the
numbers move — that is the property RTScope exists to display.

## 7. Where to go next

- Keep a 64-bucket histogram instead of one sample (`src/stats.c` in this
  repository), and add p99 to the snapshot.
- Serve the snapshot over TCP as NDJSON and plot it in a browser:
  `src/telemetry.c` and `dashboard/`.
- Add `devctl()` for binary snapshots if you need more than text.
- Try the same loop at 10 kHz and see where your target gives up — that number
  is worth putting in a video.

## Troubleshooting

| Symptom | Cause |
|---|---|
| `resmgr_attach: Resource temporarily unavailable` | the path is already attached; `slay` the old instance |
| `resmgr_attach: Permission denied` | the path is under a directory you cannot write, or the prefix is already owned by another manager |
| `cat` never returns | you are not advancing `ocb->offset`, so the client keeps reading from 0 |
| `cat` prints nothing | the read handler returns 0 bytes on the first call — check `msg->i.nbytes` |
| lateness looks enormous on QEMU | TCG emulation; use KVM or real hardware for numbers you intend to quote |

## Reference

- Writing a Resource Manager — QNX SDP 8.0 documentation
- `resmgr_attach()`, `iofunc_func_init()`, `thread_pool_create()` — QNX SDP 8.0
  C Library Reference
- `clock_nanosleep()` — POSIX; on QNX the `CLOCK_MONOTONIC` + `TIMER_ABSTIME`
  combination is the intended way to run a periodic real-time loop
