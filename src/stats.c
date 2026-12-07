/*
 * RTScope - wake-up lateness statistics.
 *
 * Every control epoch records how late the real-time thread woke up
 * relative to its absolute deadline. Values are accumulated in a
 * lock-protected histogram, so the resource manager and the telemetry
 * thread can read a consistent snapshot at any time.
 */
#include "rtscope.h"

#include <inttypes.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t stats_mtx = PTHREAD_MUTEX_INITIALIZER;
static rtscope_stats_t g_stats;
static struct timespec g_start;

void stats_init(void)
{
    pthread_mutex_lock(&stats_mtx);
    memset(&g_stats, 0, sizeof g_stats);
    g_stats.late_min_ns = UINT64_MAX;
    clock_gettime(CLOCK_MONOTONIC, &g_start);
    pthread_mutex_unlock(&stats_mtx);
}

void stats_reset(void)
{
    stats_init();
}

void stats_record_lateness(int64_t late_ns, int missed)
{
    unsigned bucket;

    if (late_ns < 0)
        late_ns = 0;

    pthread_mutex_lock(&stats_mtx);

    g_stats.samples++;
    if (missed)
        g_stats.misses++;

    if ((uint64_t)late_ns < g_stats.late_min_ns)
        g_stats.late_min_ns = (uint64_t)late_ns;
    if ((uint64_t)late_ns > g_stats.late_max_ns)
        g_stats.late_max_ns = (uint64_t)late_ns;
    g_stats.late_sum_ns += (uint64_t)late_ns;

    bucket = (unsigned)((((uint64_t)late_ns) / 1000u) / RTSCOPE_HIST_BUCKET_US);
    if (bucket >= RTSCOPE_HIST_BUCKETS)
        bucket = RTSCOPE_HIST_BUCKETS - 1;
    g_stats.hist[bucket]++;

    pthread_mutex_unlock(&stats_mtx);
}

void stats_record_step(double sp, double pv, double u)
{
    pthread_mutex_lock(&stats_mtx);

    g_stats.series_sp[g_stats.series_head] = (float)sp;
    g_stats.series_pv[g_stats.series_head] = (float)pv;
    g_stats.series_u[g_stats.series_head]  = (float)u;

    g_stats.series_head = (g_stats.series_head + 1) % RTSCOPE_SERIES_LEN;
    if (g_stats.series_count < RTSCOPE_SERIES_LEN)
        g_stats.series_count++;

    pthread_mutex_unlock(&stats_mtx);
}

void stats_snapshot(rtscope_stats_t *out)
{
    pthread_mutex_lock(&stats_mtx);
    memcpy(out, &g_stats, sizeof *out);
    pthread_mutex_unlock(&stats_mtx);

    if (out->late_min_ns == UINT64_MAX)
        out->late_min_ns = 0;
}

uint64_t stats_percentile(const rtscope_stats_t *s, double p)
{
    uint64_t total = 0;
    uint64_t target;
    uint64_t acc = 0;
    unsigned i;

    for (i = 0; i < RTSCOPE_HIST_BUCKETS; i++)
        total += s->hist[i];
    if (total == 0)
        return 0;

    target = (uint64_t)((double)total * p);
    if (target == 0)
        target = 1;

    for (i = 0; i < RTSCOPE_HIST_BUCKETS; i++) {
        acc += s->hist[i];
        if (acc >= target)
            return (uint64_t)i * RTSCOPE_HIST_BUCKET_US;
    }
    return (uint64_t)(RTSCOPE_HIST_BUCKETS - 1) * RTSCOPE_HIST_BUCKET_US;
}

uint64_t stats_uptime_s(void)
{
    struct timespec now;
    uint64_t secs;

    clock_gettime(CLOCK_MONOTONIC, &now);
    secs = (uint64_t)(now.tv_sec - g_start.tv_sec);
    if (now.tv_nsec < g_start.tv_nsec && secs > 0)
        secs--;
    return secs;
}

size_t stats_format(char *buf, size_t len)
{
    rtscope_stats_t s;
    unsigned i;
    size_t off;
    uint64_t period_us;
    unsigned rate = control_get_rate();

    stats_snapshot(&s);
    period_us = rate ? (1000000ULL / rate) : 0;

    off = (size_t)snprintf(buf, len,
        "rtscope %s\n"
        "uptime_s=%" PRIu64 "\n"
        "rate_hz=%u\n"
        "period_us=%" PRIu64 "\n"
        "policy=%s\n"
        "priority=%d\n"
        "running=%d\n"
        "samples=%" PRIu64 "\n"
        "deadline_misses=%" PRIu64 "\n"
        "late_min_us=%" PRIu64 "\n"
        "late_avg_us=%.2f\n"
        "late_p50_us=%" PRIu64 "\n"
        "late_p99_us=%" PRIu64 "\n"
        "late_max_us=%" PRIu64 "\n"
        "setpoint=%.4f\n"
        "pv=%.4f\n"
        "control_out=%.4f\n"
        "disturbance=%.4f\n"
        "load_threads=%u\n",
        RTSCOPE_VERSION,
        stats_uptime_s(),
        rate,
        period_us,
        control_get_policy(),
        control_get_priority(),
        control_is_running(),
        s.samples,
        s.misses,
        (uint64_t)(s.late_min_ns / 1000ULL),
        s.samples ? (double)s.late_sum_ns / (double)s.samples / 1000.0 : 0.0,
        stats_percentile(&s, 0.50),
        stats_percentile(&s, 0.99),
        (uint64_t)(s.late_max_ns / 1000ULL),
        control_get_setpoint(),
        control_get_pv(),
        control_get_u(),
        control_get_disturbance(),
        stress_count());

    if (off >= len)
        return len - 1;

    /* Compact histogram, 10 us per bucket, last bucket is overflow. */
    off += (size_t)snprintf(buf + off, len - off, "hist_us=");
    for (i = 0; i < RTSCOPE_HIST_BUCKETS && off < len; i++)
        off += (size_t)snprintf(buf + off, len - off, "%s%u",
                                i ? "," : "", s.hist[i]);
    if (off < len)
        off += (size_t)snprintf(buf + off, len - off, "\n");

    return off < len ? off : len - 1;
}
