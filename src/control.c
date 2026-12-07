/*
 * RTScope - real-time control loop.
 *
 * The loop runs in a dedicated SCHED_FIFO thread at high priority and is
 * driven by absolute CLOCK_MONOTONIC deadlines, so wake-up lateness is
 * measured against the deadline itself rather than against "after I woke up".
 *
 * The plant is a first-order model of a motorized axis:
 *
 *     pv' = (u - pv) / tau
 *
 * with a PI controller on top. It is deliberately simple: the interesting
 * number is not the control quality, it is the determinism of the schedule.
 */
#include "rtscope.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define PLANT_TAU   0.4
#define KP          2.5
#define KI          8.0
#define U_MAX       10.0
#define PV_MAX      100.0

static pthread_mutex_t cfg_mtx = PTHREAD_MUTEX_INITIALIZER;
static unsigned cfg_rate      = RTSCOPE_DEFAULT_RATE;
static double   cfg_sp        = 0.0;
static double   cfg_dist      = 0.0;
static int      cfg_running   = 1;

static volatile int stop_flag;
static pthread_t    ctl_tid;
static int          ctl_started;

/* Written by the control thread, read by the resource manager. */
static volatile double g_pv;
static double          g_integ;
static volatile double g_u;
static volatile int    g_prio;
static char            g_policy[24] = "unknown";

static int64_t ts_diff_ns(const struct timespec *a, const struct timespec *b)
{
    return (int64_t)(a->tv_sec - b->tv_sec) * 1000000000LL
         + (int64_t)(a->tv_nsec - b->tv_nsec);
}

static void join_policy(int policy)
{
    const char *name = "other";

    if (policy == SCHED_FIFO)
        name = "SCHED_FIFO";
    else if (policy == SCHED_RR)
        name = "SCHED_RR";
    else if (policy == SCHED_OTHER)
        name = "SCHED_OTHER";

    snprintf(g_policy, sizeof g_policy, "%s", name);
}

static void *control_loop(void *arg)
{
    struct timespec next, t0, t1;
    struct sched_param sp;
    unsigned rate, last_rate = 0;
    uint64_t period_ns = 0;
    uint64_t epoch = 0;
    unsigned series_div = 1;
    int policy = 0;

    (void)arg;

    if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0) {
        g_prio = sp.sched_priority;
        join_policy(policy);
    }

    clock_gettime(CLOCK_MONOTONIC, &next);

    while (!stop_flag) {
        double sp_target, disturbance, err, dt, u;
        int running;
        int64_t late, exec_ns;
        int missed;

        pthread_mutex_lock(&cfg_mtx);
        rate        = cfg_rate;
        sp_target   = cfg_sp;
        disturbance = cfg_dist;
        running     = cfg_running;
        pthread_mutex_unlock(&cfg_mtx);

        if (rate == 0)
            rate = 1;

        if (rate != last_rate) {
            period_ns  = 1000000000ULL / rate;
            series_div = rate / 100;
            if (series_div == 0)
                series_div = 1;
            clock_gettime(CLOCK_MONOTONIC, &next);
            last_rate = rate;
        }

        next.tv_nsec += (long)period_ns;
        while (next.tv_nsec >= 1000000000L) {
            next.tv_nsec -= 1000000000L;
            next.tv_sec++;
        }

        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        clock_gettime(CLOCK_MONOTONIC, &t0);

        late = ts_diff_ns(&t0, &next);

        dt = 1.0 / (double)rate;

        if (running) {
            err = sp_target - g_pv;
            g_integ += err * dt;
            if (g_integ > U_MAX)
                g_integ = U_MAX;
            if (g_integ < -U_MAX)
                g_integ = -U_MAX;

            u = KP * err + KI * g_integ;
            if (u > U_MAX)
                u = U_MAX;
            if (u < -U_MAX)
                u = -U_MAX;
            g_u = u;

            g_pv += ((u - g_pv) / PLANT_TAU) * dt + disturbance * dt;
            if (g_pv > PV_MAX)
                g_pv = PV_MAX;
            if (g_pv < -PV_MAX)
                g_pv = -PV_MAX;
        } else {
            g_u = 0.0;
        }

        clock_gettime(CLOCK_MONOTONIC, &t1);
        exec_ns = ts_diff_ns(&t1, &t0);

        /*
         * A deadline miss is an epoch whose wake-up lateness plus its own
         * execution time exceeds the period: the next deadline is already
         * compromised.
         */
        missed = (late + exec_ns) > (int64_t)period_ns;
        stats_record_lateness(late, missed);

        if (++epoch % series_div == 0)
            stats_record_step(sp_target, g_pv, g_u);

        /*
         * If we overran a whole period, re-anchor the schedule instead of
         * firing a burst of catch-up iterations and reporting fake lateness.
         */
        if (late > (int64_t)period_ns) {
            clock_gettime(CLOCK_MONOTONIC, &next);
            if (next.tv_nsec >= 1000000000L) {
                next.tv_nsec -= 1000000000L;
                next.tv_sec++;
            }
        }
    }

    return NULL;
}

int control_start(unsigned priority)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    if (ctl_started)
        return 0;

    if (priority > 63)
        priority = 63;
    if (priority < 1)
        priority = 1;

    memset(&sp, 0, sizeof sp);
    sp.sched_priority = (int)priority;

    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    pthread_attr_setstacksize(&attr, 256 * 1024);

    rc = pthread_create(&ctl_tid, &attr, control_loop, NULL);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        /* Fall back to default scheduling rather than refusing to start. */
        fprintf(stderr, "rtscope: SCHED_FIFO thread refused (%s), "
                        "falling back to default priority\n", strerror(rc));
        rc = pthread_create(&ctl_tid, NULL, control_loop, NULL);
        if (rc != 0)
            return -1;
    }

    ctl_started = 1;
    return 0;
}

void control_set_rate(unsigned hz)
{
    if (hz < 50)
        hz = 50;
    if (hz > 50000)
        hz = 50000;

    pthread_mutex_lock(&cfg_mtx);
    cfg_rate = hz;
    pthread_mutex_unlock(&cfg_mtx);
}

unsigned control_get_rate(void)
{
    unsigned v;

    pthread_mutex_lock(&cfg_mtx);
    v = cfg_rate;
    pthread_mutex_unlock(&cfg_mtx);
    return v;
}

void control_set_setpoint(double v)
{
    if (v > 10.0)
        v = 10.0;
    if (v < -10.0)
        v = -10.0;

    pthread_mutex_lock(&cfg_mtx);
    cfg_sp = v;
    pthread_mutex_unlock(&cfg_mtx);
}

double control_get_setpoint(void)
{
    double v;

    pthread_mutex_lock(&cfg_mtx);
    v = cfg_sp;
    pthread_mutex_unlock(&cfg_mtx);
    return v;
}

void control_set_disturbance(double v)
{
    if (v > 10.0)
        v = 10.0;
    if (v < -10.0)
        v = -10.0;

    pthread_mutex_lock(&cfg_mtx);
    cfg_dist = v;
    pthread_mutex_unlock(&cfg_mtx);
}

double control_get_disturbance(void)
{
    double v;

    pthread_mutex_lock(&cfg_mtx);
    v = cfg_dist;
    pthread_mutex_unlock(&cfg_mtx);
    return v;
}

void control_set_running(int on)
{
    pthread_mutex_lock(&cfg_mtx);
    cfg_running = on ? 1 : 0;
    pthread_mutex_unlock(&cfg_mtx);
}

int control_is_running(void)
{
    int v;

    pthread_mutex_lock(&cfg_mtx);
    v = cfg_running;
    pthread_mutex_unlock(&cfg_mtx);
    return v;
}

int control_get_priority(void)
{
    return g_prio;
}

const char *control_get_policy(void)
{
    return g_policy;
}

double control_get_pv(void)
{
    return g_pv;
}

double control_get_u(void)
{
    return g_u;
}

void control_reset(void)
{
    pthread_mutex_lock(&cfg_mtx);
    g_integ = 0.0;
    g_pv    = 0.0;
    g_u     = 0.0;
    cfg_dist = 0.0;
    pthread_mutex_unlock(&cfg_mtx);
}
