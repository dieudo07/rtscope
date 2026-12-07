/*
 * RTScope - real-time determinism instrumentation for QNX 8.0
 *
 * Shared types and module interfaces.
 */
#ifndef RTSCOPE_H_
#define RTSCOPE_H_

#include <stddef.h>
#include <stdint.h>

#define RTSCOPE_VERSION       "1.0.0"
#define RTSCOPE_DEVICE        "/dev/rtscope"
#define RTSCOPE_DEFAULT_PORT  7800
#define RTSCOPE_DEFAULT_RATE  1000    /* Hz */
#define RTSCOPE_DEFAULT_PRIO  63      /* highest SCHED_FIFO priority on QNX */
#define RTSCOPE_MAX_STRESS    64

/*
 * Wake-up lateness histogram. Bucket i covers
 * [i*10 us, (i+1)*10 us); the last bucket is the overflow bucket.
 */
#define RTSCOPE_HIST_BUCKET_US 10
#define RTSCOPE_HIST_BUCKETS   64

/* Rolling window of control epochs kept for the dashboard. */
#define RTSCOPE_SERIES_LEN 120

typedef struct {
    uint64_t samples;
    uint64_t misses;          /* deadline misses, see record_lateness() */
    uint64_t late_min_ns;
    uint64_t late_max_ns;
    uint64_t late_sum_ns;
    uint32_t hist[RTSCOPE_HIST_BUCKETS];

    uint32_t series_head;     /* index of the next slot to write */
    uint32_t series_count;    /* valid samples in the ring, <= SERIES_LEN */
    float    series_sp[RTSCOPE_SERIES_LEN];
    float    series_pv[RTSCOPE_SERIES_LEN];
    float    series_u[RTSCOPE_SERIES_LEN];
} rtscope_stats_t;

/* ---- stats.c ---------------------------------------------------------- */
void     stats_init(void);
void     stats_reset(void);
void     stats_record_lateness(int64_t late_ns, int missed);
void     stats_record_step(double sp, double pv, double u);
void     stats_snapshot(rtscope_stats_t *out);
uint64_t stats_percentile(const rtscope_stats_t *s, double p);
uint64_t stats_uptime_s(void);
size_t   stats_format(char *buf, size_t len);

/* ---- control.c -------------------------------------------------------- */
int      control_start(unsigned priority);
void     control_set_rate(unsigned hz);
unsigned control_get_rate(void);
void     control_set_setpoint(double v);
double   control_get_setpoint(void);
void     control_set_disturbance(double v);
double   control_get_disturbance(void);
void     control_set_running(int on);
int      control_is_running(void);
int      control_get_priority(void);
const char *control_get_policy(void);
double   control_get_pv(void);
double   control_get_u(void);
void     control_reset(void);

/* ---- stress.c -------------------------------------------------------- */
/* Background CPU load at low priority, used to prove determinism under load. */
void     stress_set(unsigned threads);
unsigned stress_count(void);

/* ---- commands.c ------------------------------------------------------ */
/* Accepts one or more newline separated commands; returns 0, or -1 if any
 * command was rejected. Used by both /dev/rtscope write() and the TCP link. */
int      commands_apply(const char *text);

/* ---- telemetry.c ----------------------------------------------------- */
int      telemetry_start(unsigned port);
void     telemetry_stop(void);

/* ---- resmgr.c ------------------------------------------------------- */
int      rtscope_resmgr_setup(void);
void     rtscope_resmgr_run(void);

#endif /* RTSCOPE_H_ */
