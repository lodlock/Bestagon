/* SPDX-License-Identifier: MIT
 * Host mock tests for bounded, ordered, idempotent Hexagon session teardown:
 *   1. normal shutdown ordering (all 8 stages)
 *   2. repeated (idempotent) shutdown
 *   3. partial initialization (power started, queue init failed)
 *   4. stop failure path (dspqueue_close error still runs remaining cleanup and returns error)
 *   5. bounded drain timeout (returns timeout without deadlocking -> emergency kill fallback)
 *   6. concurrent shutdown (two threads call shutdown -> teardown executes exactly once)
 */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum {
    EV_STOP_ACCEPT = 1,
    EV_DRAIN_OK,
    EV_MAIN_JOIN,
    EV_DSP_QUEUE_CLOSE,
    EV_HVX_QUEUE_FREE,
    EV_HMX_QUEUE_FREE,
    EV_HMX_UNLOCK,
    EV_VTCM_FREE,
    EV_PWR_HMX_OFF,
    EV_PWR_HVX_OFF,
    EV_PWR_DCVS_REL,
    EV_PWR_DESTROY,
    EV_HOST_QUEUE_CLOSE,
    EV_FASTRPC_CLOSE,
    EV_EMERGENCY_FALLBACK,
};

struct mock_state {
    pthread_mutex_t mu;
    int initialized;
    int accepting;
    int shutting_down;
    int busy;
    int main_thread_up;
    int dsp_queue_up;
    int hvx_queue_up;
    int hmx_queue_up;
    int hmx_locked;
    int vtcm_up;
    int pwr_hmx_up;
    int pwr_hvx_up;
    int pwr_dcvs_up;
    int pwr_client_up;
    int host_queue_up;
    int fastrpc_up;

    int inject_dsp_queue_close_err;
    int inject_drain_hang;

    int log[64];
    int log_n;
    int stop_calls;
    int pwr_off_calls;
    int close_calls;
    int emergency_calls;
};

static void record(struct mock_state *s, int ev) {
    assert(s->log_n < 64);
    s->log[s->log_n++] = ev;
}

static int mock_htp_iface_stop(struct mock_state *s) {
    int first_err = 0;
    s->stop_calls++;
    if (s->main_thread_up) {
        record(s, EV_MAIN_JOIN);
        s->main_thread_up = 0;
    }
    if (s->dsp_queue_up) {
        record(s, EV_DSP_QUEUE_CLOSE);
        s->dsp_queue_up = 0;
        if (s->inject_dsp_queue_close_err) {
            first_err = s->inject_dsp_queue_close_err;
        }
    }
    if (s->hvx_queue_up) {
        record(s, EV_HVX_QUEUE_FREE);
        s->hvx_queue_up = 0;
    }
    if (s->hmx_queue_up) {
        if (s->hmx_locked) {
            record(s, EV_HMX_UNLOCK);
            s->hmx_locked = 0;
        }
        record(s, EV_HMX_QUEUE_FREE);
        s->hmx_queue_up = 0;
    }
    if (s->vtcm_up) {
        record(s, EV_VTCM_FREE);
        s->vtcm_up = 0;
    }
    if (s->pwr_hmx_up) {
        record(s, EV_PWR_HMX_OFF);
        s->pwr_hmx_up = 0;
        s->pwr_off_calls++;
    }
    if (s->pwr_hvx_up) {
        record(s, EV_PWR_HVX_OFF);
        s->pwr_hvx_up = 0;
    }
    if (s->pwr_dcvs_up) {
        record(s, EV_PWR_DCVS_REL);
        s->pwr_dcvs_up = 0;
    }
    if (s->pwr_client_up) {
        record(s, EV_PWR_DESTROY);
        s->pwr_client_up = 0;
    }
    return first_err;
}

static int mock_bounded_drain(struct mock_state *s, int timeout_ms) {
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    while (s->busy) {
        if (!s->inject_drain_hang) {
            s->busy = 0;
            break;
        }
        clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (now.tv_sec - start.tv_sec) * 1000L + (now.tv_nsec - start.tv_nsec) / 1000000L;
        if (ms >= timeout_ms) {
            return -2; /* timeout */
        }
        struct timespec ts = { 0, 2000000L };
        nanosleep(&ts, NULL);
    }
    record(s, EV_DRAIN_OK);
    return 0;
}

static int mock_shutdown(struct mock_state *s, int timeout_ms) {
    pthread_mutex_lock(&s->mu);
    if (s->shutting_down || !s->initialized) {
        pthread_mutex_unlock(&s->mu);
        return 0; /* idempotent */
    }
    s->shutting_down = 1;
    s->accepting = 0;
    record(s, EV_STOP_ACCEPT);

    int rc = mock_bounded_drain(s, timeout_ms);
    if (rc != 0) {
        record(s, EV_EMERGENCY_FALLBACK);
        s->emergency_calls++;
        pthread_mutex_unlock(&s->mu);
        return rc;
    }

    int stop_err = mock_htp_iface_stop(s);
    if (s->host_queue_up) {
        record(s, EV_HOST_QUEUE_CLOSE);
        s->host_queue_up = 0;
    }
    if (s->fastrpc_up) {
        record(s, EV_FASTRPC_CLOSE);
        s->fastrpc_up = 0;
        s->close_calls++;
    }
    s->initialized = 0;
    if (stop_err != 0) {
        record(s, EV_EMERGENCY_FALLBACK);
        s->emergency_calls++;
    }
    pthread_mutex_unlock(&s->mu);
    return stop_err;
}

static void init_full(struct mock_state *s) {
    memset(s, 0, sizeof(*s));
    pthread_mutex_init(&s->mu, NULL);
    s->initialized = 1;
    s->accepting = 1;
    s->busy = 1;
    s->main_thread_up = 1;
    s->dsp_queue_up = 1;
    s->hvx_queue_up = 1;
    s->hmx_queue_up = 1;
    s->hmx_locked = 1;
    s->vtcm_up = 1;
    s->pwr_hmx_up = 1;
    s->pwr_hvx_up = 1;
    s->pwr_dcvs_up = 1;
    s->pwr_client_up = 1;
    s->host_queue_up = 1;
    s->fastrpc_up = 1;
}

static void *thread_shutdown(void *arg) {
    struct mock_state *s = (struct mock_state *)arg;
    int rc = mock_shutdown(s, 50);
    assert(rc == 0);
    return NULL;
}

int main(void) {
    struct mock_state s;

    /* 1. Normal full ordered teardown */
    init_full(&s);
    assert(mock_shutdown(&s, 50) == 0);
    const int expected[] = {
        EV_STOP_ACCEPT, EV_DRAIN_OK, EV_MAIN_JOIN, EV_DSP_QUEUE_CLOSE,
        EV_HVX_QUEUE_FREE, EV_HMX_UNLOCK, EV_HMX_QUEUE_FREE, EV_VTCM_FREE,
        EV_PWR_HMX_OFF, EV_PWR_HVX_OFF, EV_PWR_DCVS_REL, EV_PWR_DESTROY,
        EV_HOST_QUEUE_CLOSE, EV_FASTRPC_CLOSE
    };
    assert(s.log_n == (int)(sizeof(expected) / sizeof(expected[0])));
    for (int i = 0; i < s.log_n; i++) {
        assert(s.log[i] == expected[i]);
    }
    assert(s.emergency_calls == 0);
    printf("PASS: normal_shutdown_order (%d events)\n", s.log_n);

    /* 2. Repeated (idempotent) shutdown */
    int prev_n = s.log_n;
    assert(mock_shutdown(&s, 50) == 0);
    assert(mock_shutdown(&s, 50) == 0);
    assert(s.log_n == prev_n);
    assert(s.stop_calls == 1 && s.pwr_off_calls == 1 && s.close_calls == 1);
    printf("PASS: repeated_shutdown_idempotent\n");

    /* 3. Partial initialization (power started, queue init failed) */
    memset(&s, 0, sizeof(s));
    pthread_mutex_init(&s.mu, NULL);
    s.initialized = 1;
    s.accepting = 1;
    s.vtcm_up = 1;
    s.pwr_hmx_up = 1;
    s.pwr_hvx_up = 1;
    s.pwr_dcvs_up = 1;
    s.pwr_client_up = 1;
    s.fastrpc_up = 1;
    assert(mock_shutdown(&s, 50) == 0);
    assert(s.vtcm_up == 0 && s.pwr_hmx_up == 0 && s.pwr_client_up == 0 && s.fastrpc_up == 0);
    assert(s.hmx_queue_up == 0 && s.emergency_calls == 0);
    printf("PASS: partial_init_cleanup\n");

    /* 4. Stop failure path still cleans remaining resources and signals fallback */
    init_full(&s);
    s.inject_dsp_queue_close_err = -5;
    assert(mock_shutdown(&s, 50) == -5);
    assert(s.hvx_queue_up == 0 && s.hmx_queue_up == 0 && s.hmx_locked == 0);
    assert(s.vtcm_up == 0 && s.pwr_hmx_up == 0 && s.pwr_client_up == 0 && s.fastrpc_up == 0);
    assert(s.emergency_calls == 1);
    printf("PASS: stop_error_cleans_remaining_and_flags_fallback\n");

    /* 5. Bounded timeout triggers emergency fallback without hanging */
    init_full(&s);
    s.inject_drain_hang = 1;
    assert(mock_shutdown(&s, 20) == -2);
    assert(s.emergency_calls == 1);
    assert(s.stop_calls == 0);
    printf("PASS: drain_timeout_triggers_fallback\n");

    /* 6. Concurrent shutdown executes teardown exactly once */
    init_full(&s);
    pthread_t t1, t2;
    assert(pthread_create(&t1, NULL, thread_shutdown, &s) == 0);
    assert(pthread_create(&t2, NULL, thread_shutdown, &s) == 0);
    pthread_join(t1, NULL);
    pthread_join(t2, NULL);
    assert(s.stop_calls == 1 && s.pwr_off_calls == 1 && s.close_calls == 1);
    printf("PASS: concurrent_shutdown_once\n");

    printf("ALL 6/6 GRACEFUL SHUTDOWN MOCK TESTS PASSED\n");
    return 0;
}
