/*
 * RTScope - telemetry link.
 *
 * A tiny server that streams newline-delimited JSON snapshots to the host
 * dashboard and accepts commands on the same connection. Plain TCP keeps the
 * target side dependency-free: no HTTP server, no WebSocket library, nothing
 * to port.
 *
 * The push cadence comes from SO_RCVTIMEO rather than poll(): the loop blocks
 * in recv() with a 200 ms timeout and emits a snapshot when it expires. That
 * keeps the target code free of platform-specific event loops.
 */
#include "rtscope.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#define PUSH_INTERVAL_US 200000   /* 5 snapshots per second */
#define JSON_CAPACITY    16384

static pthread_t       telem_tid;
static volatile int    telem_stop;
static int             telem_started;
static unsigned        telem_port = RTSCOPE_DEFAULT_PORT;

/* Append helper that never walks off the end of the buffer. */
static size_t app(char *buf, size_t cap, size_t off, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (off >= cap)
        return cap;

    va_start(ap, fmt);
    n = vsnprintf(buf + off, cap - off, fmt, ap);
    va_end(ap);

    if (n < 0)
        return cap;

    off += (size_t)n;
    return off < cap ? off : cap;
}

static size_t build_json(char *b, size_t cap)
{
    rtscope_stats_t s;
    unsigned i, start;
    size_t off = 0;

    stats_snapshot(&s);

    off = app(b, cap, off,
        "{\"v\":\"%s\",\"up\":%llu,\"rate\":%u,\"prio\":%d,\"policy\":\"%s\","
        "\"run\":%d,\"sp\":%.4f,\"pv\":%.4f,\"u\":%.4f,\"dist\":%.4f,"
        "\"samples\":%llu,\"miss\":%llu,\"min\":%llu,\"avg\":%.2f,"
        "\"p50\":%llu,\"p99\":%llu,\"max\":%llu,\"load\":%u,",
        RTSCOPE_VERSION,
        (unsigned long long)stats_uptime_s(),
        control_get_rate(),
        control_get_priority(),
        control_get_policy(),
        control_is_running(),
        control_get_setpoint(),
        control_get_pv(),
        control_get_u(),
        control_get_disturbance(),
        (unsigned long long)s.samples,
        (unsigned long long)s.misses,
        (unsigned long long)(s.late_min_ns / 1000ULL),
        s.samples ? (double)s.late_sum_ns / (double)s.samples / 1000.0 : 0.0,
        (unsigned long long)stats_percentile(&s, 0.50),
        (unsigned long long)stats_percentile(&s, 0.99),
        (unsigned long long)(s.late_max_ns / 1000ULL),
        stress_count());

    off = app(b, cap, off, "\"hist\":[");
    for (i = 0; i < RTSCOPE_HIST_BUCKETS; i++)
        off = app(b, cap, off, "%s%u", i ? "," : "", s.hist[i]);
    off = app(b, cap, off, "],\"series\":{");

    start = (s.series_count < RTSCOPE_SERIES_LEN) ? 0 : s.series_head;

    for (i = 0; i < 3; i++) {
        static const char *keys[3] = { "sp", "pv", "u" };
        unsigned k;

        off = app(b, cap, off, "%s\"%s\":[", i ? "," : "", keys[i]);
        for (k = 0; k < s.series_count; k++) {
            unsigned idx = (start + k) % RTSCOPE_SERIES_LEN;
            double v = (i == 0) ? (double)s.series_sp[idx]
                     : (i == 1) ? (double)s.series_pv[idx]
                                : (double)s.series_u[idx];

            off = app(b, cap, off, "%s%.4f", k ? "," : "", v);
        }
        off = app(b, cap, off, "]");
    }

    off = app(b, cap, off, "}}");

    if (off >= cap)
        return cap - 1;
    b[off] = '\0';
    return off;
}

static void handle_client(int client)
{
    char line[512];
    size_t linelen = 0;
    struct timeval tv;
    char *json;

    json = malloc(JSON_CAPACITY);
    if (json == NULL)
        return;

    tv.tv_sec  = 0;
    tv.tv_usec = PUSH_INTERVAL_US;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    line[0] = '\0';

    while (!telem_stop) {
        ssize_t r = recv(client, line + linelen, sizeof line - 1 - linelen, 0);

        if (r > 0) {
            char *nl;

            linelen += (size_t)r;
            line[linelen] = '\0';

            while ((nl = strchr(line, '\n')) != NULL) {
                *nl = '\0';
                commands_apply(line);
                memmove(line, nl + 1, strlen(nl + 1) + 1);
                linelen = strlen(line);
            }

            if (linelen >= sizeof line - 1)
                linelen = 0;   /* drop an overlong partial line */
            continue;
        }

        if (r == 0)
            break;             /* peer closed */

        if (errno == EINTR)
            continue;

        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            size_t len = build_json(json, JSON_CAPACITY);

            if (len > 0 && send(client, json, len, 0) < 0)
                break;
            if (send(client, "\n", 1, 0) < 0)
                break;
            continue;
        }

        break;
    }

    free(json);
}

/*
 * port == 0: stream NDJSON on stdout instead of a TCP socket. On a QEMU target
 * that means the serial console, which always works even when the guest has no
 * network stack at all.
 */
static void telemetry_stream_stdout(void)
{
    char *json = malloc(JSON_CAPACITY);

    if (json == NULL)
        return;

    printf("rtscope: telemetry streaming as NDJSON on stdout\n");

    while (!telem_stop) {
        size_t len = build_json(json, JSON_CAPACITY);

        fwrite(json, 1, len, stdout);
        fputc('\n', stdout);
        fflush(stdout);
        usleep(PUSH_INTERVAL_US);
    }

    free(json);
}

static void *telemetry_loop(void *arg)
{
    struct sockaddr_in addr;
    int srv;
    int one = 1;

    (void)arg;

    if (telem_port == 0) {
        telemetry_stream_stdout();
        return NULL;
    }

    srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) {
        /*
         * No TCP stack on this target (kernel-only image, no io-sock). Don't
         * lose telemetry over it: fall back to NDJSON on stdout.
         */
        fprintf(stderr, "rtscope: telemetry: no TCP stack (%s), "
                        "falling back to stdout\n", strerror(errno));
        telemetry_stream_stdout();
        return NULL;
    }

    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);

    memset(&addr, 0, sizeof addr);
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons((unsigned short)telem_port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) < 0) {
        perror("rtscope: bind");
        close(srv);
        return NULL;
    }

    if (listen(srv, 4) < 0) {
        perror("rtscope: listen");
        close(srv);
        return NULL;
    }

    printf("rtscope: telemetry on tcp/%u\n", telem_port);

    while (!telem_stop) {
        int client = accept(srv, NULL, NULL);

        if (client < 0) {
            if (errno == EINTR)
                continue;
            break;
        }

        handle_client(client);
        close(client);
    }

    close(srv);
    return NULL;
}

int telemetry_start(unsigned port)
{
    if (telem_started)
        return 0;

    if (port == 0)
        telem_port = 0;                 /* stdout streaming mode */
    else if (port < 65536)
        telem_port = port;

    if (pthread_create(&telem_tid, NULL, telemetry_loop, NULL) != 0)
        return -1;

    telem_started = 1;
    return 0;
}
