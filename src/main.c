/*
 * RTScope - entry point.
 *
 *   rtscope [-r rate_hz] [-p tcp_port] [-P priority] [-j] [-n]
 *
 *   -r  control loop rate, 50..50000 Hz        (default 1000)
 *   -p  telemetry TCP port                     (default 7800)
 *   -P  SCHED_FIFO priority, 1..63             (default 63)
 *   -j  stream NDJSON telemetry on stdout instead of TCP
 *   -n  disable telemetry entirely
 *
 * The process becomes the /dev/rtscope resource manager and keeps the
 * real-time control thread running for the lifetime of the device.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "rtscope.h"

static void usage(const char *prog)
{
    fprintf(stderr,
        "usage: %s [-r rate_hz] [-p tcp_port] [-P priority] [-j] [-n]\n"
        "  -r  control loop rate in Hz, 50..50000 (default %d)\n"
        "  -p  telemetry TCP port (default %d)\n"
        "  -P  SCHED_FIFO priority 1..63 (default %d)\n"
        "  -j  stream NDJSON telemetry on stdout (serial console)\n"
        "  -n  disable telemetry entirely\n",
        prog, RTSCOPE_DEFAULT_RATE, RTSCOPE_DEFAULT_PORT, RTSCOPE_DEFAULT_PRIO);
}

int main(int argc, char **argv)
{
    unsigned rate = RTSCOPE_DEFAULT_RATE;
    unsigned port = RTSCOPE_DEFAULT_PORT;
    unsigned prio = RTSCOPE_DEFAULT_PRIO;
    int      no_net = 0;
    int      opt;

    while ((opt = getopt(argc, argv, "r:p:P:jnh")) != -1) {
        switch (opt) {
        case 'r': rate = (unsigned)atoi(optarg); break;
        case 'p': port = (unsigned)atoi(optarg); break;
        case 'P': prio = (unsigned)atoi(optarg); break;
        case 'j': port = 0; break;
        case 'n': no_net = 1; break;
        case 'h':
        default:
            usage(argv[0]);
            return (opt == 'h') ? 0 : 1;
        }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);

    if (rate < 50 || rate > 50000)
        rate = RTSCOPE_DEFAULT_RATE;
    if (prio < 1 || prio > 63)
        prio = RTSCOPE_DEFAULT_PRIO;

    stats_init();
    control_set_rate(rate);

    printf("RTScope %s - real-time determinism lab for QNX 8.0\n", RTSCOPE_VERSION);
    printf("  rate      : %u Hz\n", rate);
    printf("  priority  : %u (SCHED_FIFO)\n", prio);
    printf("  telemetry : %s\n", no_net ? "disabled"
           : (port == 0 ? "NDJSON on stdout" : "tcp enabled"));

    if (rtscope_resmgr_setup() < 0)
        return 1;

    printf("  device    : %s attached\n", RTSCOPE_DEVICE);
    printf("  try       : cat %s\n", RTSCOPE_DEVICE);

    if (control_start(prio) < 0) {
        fprintf(stderr, "rtscope: cannot start the real-time thread: %s\n",
                strerror(errno));
        return 1;
    }

    if (!no_net && telemetry_start(port) < 0)
        fprintf(stderr, "rtscope: telemetry disabled (cannot start thread)\n");

    rtscope_resmgr_run();

    return 0;
}
