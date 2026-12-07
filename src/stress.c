/*
 * RTScope - background load generator.
 *
 * The point of the demo is determinism *under load*. These workers run in
 * default-priority threads and burn CPU in short bursts, so the scheduler has
 * real competition to arbitrate. On a general-purpose system the 1 kHz loop
 * degrades; on QNX the SCHED_FIFO thread keeps its deadlines.
 */
#include "rtscope.h"

#include <pthread.h>
#include <stdint.h>
#include <time.h>

static pthread_mutex_t st_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_t       st_tid[RTSCOPE_MAX_STRESS];
static volatile int    st_stop[RTSCOPE_MAX_STRESS];
static volatile unsigned st_running;

static void *stress_worker(void *arg)
{
    int idx = (int)(intptr_t)arg;
    struct timespec ts;
    volatile double acc = 0.0;
    unsigned i;

    ts.tv_sec  = 0;
    ts.tv_nsec = 1000000L;   /* 1 ms */

    while (!st_stop[idx]) {
        for (i = 0; i < 4000; i++)
            acc += (double)i * 1.000001;
        nanosleep(&ts, NULL);
    }

    (void)acc;
    return NULL;
}

void stress_set(unsigned threads)
{
    pthread_mutex_lock(&st_mtx);

    if (threads > RTSCOPE_MAX_STRESS)
        threads = RTSCOPE_MAX_STRESS;

    while (st_running < threads) {
        unsigned i = st_running;

        st_stop[i] = 0;
        if (pthread_create(&st_tid[i], NULL, stress_worker,
                           (void *)(intptr_t)i) != 0)
            break;
        st_running++;
    }

    while (st_running > threads) {
        unsigned i = st_running - 1;

        st_stop[i] = 1;
        pthread_join(st_tid[i], NULL);
        st_running--;
    }

    pthread_mutex_unlock(&st_mtx);
}

unsigned stress_count(void)
{
    return st_running;
}
