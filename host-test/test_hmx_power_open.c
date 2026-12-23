/* SPDX-License-Identifier: MIT
 * Host-side failure-injection and concurrency tests for yhx_open.c HMX v2 power management
 * and the hmx_queue !q->hmx_locked error-propagation contract. No Hexagon SDK required. */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "HAP_power.h"
#include "yhx_open.h"

/* Minimal mock record of HAP_power_set / HAP_power_destroy_client calls. */
#define MAX_EV 64
struct pwr_ev {
    void    *ctx;
    uint32_t type;
    uint8_t  b08, b09, b0a, b0b;
    uint16_t u16_0c;
    uint8_t  b12;
    uint8_t  b54;
    uint8_t  b14, b15, b16, b28, b29, b2a;
    int      rc;
    int      is_destroy;
};

static struct pwr_ev g_ev[MAX_EV];
static int g_nev = 0;
static int g_fail_type = -1;
static int g_fail_count = 0;
static int g_fail_hmx_corner = 0;
static int g_lock_rc = 0;
static int g_func_calls = 0;

static void reset_mock(void) {
    memset(g_ev, 0, sizeof(g_ev));
    g_nev = 0;
    g_fail_type = -1;
    g_fail_count = 0;
    g_fail_hmx_corner = 0;
    g_lock_rc = 0;
    g_func_calls = 0;
}

static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

static atomic_int g_mt_calls = 0;
static int g_mt_mode = 0;

int HAP_power_set(void *ctx, void *request) {
    if (g_mt_mode) {
        atomic_fetch_add(&g_mt_calls, 1);
        return 0;
    }
    const uint8_t *b = (const uint8_t *)request;
    uint32_t t = (uint32_t)b[0];
    int rc = 0;
    if (t == (uint32_t)g_fail_type && g_fail_count > 0) {
        g_fail_count--;
        rc = -42;
    } else if (t == YHX_PWR_TYPE_HMX_V2 && g_fail_hmx_corner && b[0x09] == 1u && b[0x0b] == 0u) {
        g_fail_hmx_corner = 0;
        rc = -9;
    }
    if (g_nev < MAX_EV) {
        g_ev[g_nev].ctx = ctx;
        g_ev[g_nev].type = t;
        g_ev[g_nev].b08 = b[0x08];
        g_ev[g_nev].b09 = b[0x09];
        g_ev[g_nev].b0a = b[0x0a];
        g_ev[g_nev].b0b = b[0x0b];
        g_ev[g_nev].u16_0c = rd_u16(&b[0x0c]);
        g_ev[g_nev].b12 = b[0x12];
        g_ev[g_nev].b54 = t == YHX_PWR_TYPE_DCVS_V3 ? b[0x54] : 0u; /* a v2 request is shorter than that */
        if (t == YHX_PWR_TYPE_DCVS_V3) {
            g_ev[g_nev].b14 = b[0x14]; g_ev[g_nev].b15 = b[0x15]; g_ev[g_nev].b16 = b[0x16];
            g_ev[g_nev].b28 = b[0x28]; g_ev[g_nev].b29 = b[0x29]; g_ev[g_nev].b2a = b[0x2a];
        }
        g_ev[g_nev].rc = rc;
        g_ev[g_nev].is_destroy = 0;
        g_nev++;
    }
    return rc;
}

int HAP_power_destroy_client(void *ctx) {
    if (g_mt_mode) return 0;
    if (g_nev < MAX_EV) {
        g_ev[g_nev].ctx = ctx;
        g_ev[g_nev].is_destroy = 1;
        g_nev++;
    }
    return 0;
}

static int count_ev(uint32_t type, int is_destroy) {
    int c = 0;
    for (int i = 0; i < g_nev; i++) {
        if (is_destroy && g_ev[i].is_destroy) c++;
        else if (!is_destroy && !g_ev[i].is_destroy && g_ev[i].type == type) c++;
    }
    return c;
}

static void *mt_worker(void *arg) {
    uintptr_t id = (uintptr_t)arg + 1u;
    for (int i = 0; i < 200; i++) {
        void *ctx = (void *)(0x10000u + (id << 8));
        uint32_t ok = 0;
        assert(yhx_power_start(ctx, 6u, 1u, &ok) == 0);
        yhx_power_stop(ctx);
    }
    return NULL;
}

/* Mirrors patched hmx-queue.c lock + error-propagation contract. */
struct mock_hmx_q {
    bool hmx_locked;
    atomic_uint hmx_err;
};
static void mock_hmx_work(void) { g_func_calls++; }
static void mock_hmx_dispatch(struct mock_hmx_q *q) {
    if (!q->hmx_locked) {
        if (g_lock_rc == 0) q->hmx_locked = true;
        else atomic_store_explicit(&q->hmx_err, 1u, memory_order_release);
    }
    if (!q->hmx_locked) {
        atomic_store_explicit(&q->hmx_err, 1u, memory_order_release);
        return;
    }
    mock_hmx_work();
}

#ifdef YHX_PWR_EXP
static int pinned(const struct pwr_ev *e) { /* the request the HMX probe had accepted: DCVS off, latency 10, 7/7/7, sleep off */
    return e->type == YHX_PWR_TYPE_DCVS_V3 && e->b09 == 0u && e->u16_0c == 10u && e->b54 == 1u &&
           e->b14 == 7u && e->b15 == 7u && e->b16 == 7u && e->b28 == 7u && e->b29 == 7u && e->b2a == 7u;
}
static int exp_main(void) {
    uint32_t ok = 0;
    int c = 1;
    /* HVX-only: accepted -> no v2 request; stop releases v3 and v2 and drops the client */
    reset_mock();
    assert(yhx_power_start(&c, 6u, 0u, &ok) == 0 && g_nev == 1 && pinned(&g_ev[0]));
    yhx_power_stop(&c);
    assert(g_nev == 4 && g_ev[1].type == YHX_PWR_TYPE_DCVS_V3 && g_ev[1].b09 == 1u && g_ev[1].b54 == 0u && g_ev[1].b16 == YHX_PWR_CORNER_SVS2);
    assert(g_ev[2].type == YHX_POWER_SET_DCVS_V2 && g_ev[3].is_destroy);
    /* refused -> today's v2 turbo */
    reset_mock();
    g_fail_type = YHX_PWR_TYPE_DCVS_V3; g_fail_count = 1;
    assert(yhx_power_start(&c, 6u, 0u, &ok) == 0 && g_nev == 2 && g_ev[0].rc != 0 && g_ev[1].type == YHX_POWER_SET_DCVS_V2 && g_ev[1].rc == 0);
    yhx_power_stop(&c);
    /* slower power modes ask for nothing more than before */
    reset_mock();
    assert(yhx_power_start(&c, 4u, 0u, &ok) == 0);
    for (int i = 0; i < g_nev; i++) assert(!pinned(&g_ev[i]));
    yhx_power_stop(&c);
    /* HMX: the two profile requests are refused as on the phone, then the pinned one is accepted; HVX and HMX follow; one destroy */
    reset_mock();
    g_fail_type = YHX_PWR_TYPE_DCVS_V3; g_fail_count = 2;
    assert(yhx_power_start(&c, 6u, 1u, &ok) == 0 && ok == 1u);
    assert(g_nev == 6 && g_ev[1].rc != 0 && g_ev[2].rc != 0 && pinned(&g_ev[3]) && g_ev[3].rc == 0);
    assert(g_ev[4].type == YHX_PWR_TYPE_HVX && g_ev[5].type == YHX_PWR_TYPE_HMX_V2);
    yhx_power_stop(&c);
    assert(count_ev(0, 1) == 1 && g_ev[g_nev - 1].is_destroy);
    int rel = 0;
    for (int i = 6; i < g_nev; i++) rel += g_ev[i].type == YHX_PWR_TYPE_DCVS_V3 && g_ev[i].b09 == 1u && g_ev[i].b54 == 0u && !g_ev[i].is_destroy;
    assert(rel == 1);
    printf("EXPERIMENTAL POWER REQUEST TESTS PASSED\n");
    return 0;
}
#endif

int main(void) {
    uint32_t ok = 99;
    int dummy = 1;
#ifdef YHX_PWR_EXP
    (void) dummy; (void) ok;
    return exp_main();
#endif

    /* 1. NULL ctx rejected */
    reset_mock();
    assert(yhx_power_start(NULL, 6u, 1u, &ok) != 0);
    assert(ok == 0u);
    assert(g_nev == 0);
    yhx_power_stop(NULL);
    printf("PASS 1: NULL ctx rejected\n");

    /* 2. HVX-only (n_hmx=0) preserves DCVS v2 unchanged */
    reset_mock();
    assert(yhx_power_start(&dummy, 6u, 0u, &ok) == 0);
    assert(ok == 0u);
    assert(count_ev(YHX_POWER_SET_DCVS_V2, 0) == 1);
    assert(count_ev(YHX_PWR_TYPE_HMX_V2, 0) == 0);
    yhx_power_stop(&dummy);
    assert(count_ev(YHX_POWER_SET_DCVS_V2, 0) == 2);
    assert(count_ev(0, 1) == 0);
    printf("PASS 2: HVX-only DCVS v2 path preserved\n");

    /* 3. SUSTAINED_HIGH_PERFORMANCE (6): TL2 vote + exact reverse teardown */
    reset_mock();
    assert(yhx_power_start(&dummy, 6u, 1u, &ok) == 0);
    assert(ok == 1u);
    assert(g_nev == 4);
    assert(g_ev[0].type == YHX_PWR_TYPE_APPTYPE && g_ev[0].b08 == YHX_PWR_CLIENT_COMPUTE);
    assert(g_ev[1].type == YHX_PWR_TYPE_DCVS_V3 && g_ev[1].b09 == 1u && g_ev[1].b54 == 1u);
    assert(g_ev[2].type == YHX_PWR_TYPE_HVX && g_ev[2].b08 == 1u);
    assert(g_ev[3].type == YHX_PWR_TYPE_HMX_V2 && g_ev[3].b09 == 1u && g_ev[3].b0b == 0u && g_ev[3].u16_0c == YHX_PWR_HMX_CORNER_TL2);
    yhx_power_stop(&dummy);
    assert(g_nev == 8);
    assert(g_ev[4].type == YHX_PWR_TYPE_HMX_V2 && g_ev[4].b09 == 0u);
    assert(g_ev[5].type == YHX_PWR_TYPE_HVX && g_ev[5].b08 == 0u);
    assert(g_ev[6].type == YHX_PWR_TYPE_DCVS_V3 && g_ev[6].b09 == 1u && g_ev[6].b54 == 0u);
    assert(g_ev[7].is_destroy == 1 && g_ev[7].ctx == &dummy);
    printf("PASS 3: mode 6 TL2 + reverse teardown\n");

    /* 4. Mode 7 BURST uses MAX; mode 4 BALANCED uses pick_default + dcvs_en=1 + sleep_dis=0 */
    reset_mock();
    assert(yhx_power_start(&dummy, 7u, 1u, &ok) == 0 && ok == 1u);
    assert(g_ev[3].type == YHX_PWR_TYPE_HMX_V2 && g_ev[3].u16_0c == YHX_PWR_HMX_CORNER_MAX);
    yhx_power_stop(&dummy);
    reset_mock();
    assert(yhx_power_start(&dummy, 4u, 1u, &ok) == 0 && ok == 1u);
    assert(g_ev[1].type == YHX_PWR_TYPE_DCVS_V3 && g_ev[1].b09 == 1u && g_ev[1].b54 == 0u);
    assert(g_ev[3].type == YHX_PWR_TYPE_HMX_V2 && g_ev[3].b0b == 1u);
    yhx_power_stop(&dummy);
    printf("PASS 4: mode 7 MAX and mode 4 BALANCED policies\n");

    /* 5. HMX_v2 corner refused -> pick_default retry succeeds */
    reset_mock();
    g_fail_hmx_corner = 1;
    assert(yhx_power_start(&dummy, 6u, 1u, &ok) == 0 && ok == 1u);
    assert(g_ev[3].type == YHX_PWR_TYPE_HMX_V2 && g_ev[3].rc != 0);
    assert(g_ev[4].type == YHX_PWR_TYPE_HMX_V2 && g_ev[4].b0b == 1u && g_ev[4].rc == 0);
    yhx_power_stop(&dummy);
    printf("PASS 5: HMX_v2 corner refusal falls back to pick_default\n");

    /* 6. HMX_v2 fails completely -> *hmx_active_out=0, no HMX power-off, HVX+DCVS+destroy released */
    reset_mock();
    g_fail_type = YHX_PWR_TYPE_HMX_V2;
    g_fail_count = 10;
    assert(yhx_power_start(&dummy, 6u, 1u, &ok) == 0 && ok == 0u);
    int start_ev = g_nev;
    yhx_power_stop(&dummy);
    for (int i = start_ev; i < g_nev; i++) assert(!(g_ev[i].type == YHX_PWR_TYPE_HMX_V2 && !g_ev[i].is_destroy));
    assert(g_ev[start_ev].type == YHX_PWR_TYPE_HVX && g_ev[start_ev].b08 == 0u);
    assert(g_ev[start_ev + 1].type == YHX_PWR_TYPE_DCVS_V3);
    assert(g_ev[start_ev + 2].is_destroy == 1);
    printf("PASS 6: HMX_v2 total failure releases partial resources\n");

    /* 7. HVX fails -> HMX_v2 skipped completely, DCVS+destroy released */
    reset_mock();
    g_fail_type = YHX_PWR_TYPE_HVX;
    g_fail_count = 10;
    assert(yhx_power_start(&dummy, 6u, 1u, &ok) == 0 && ok == 0u);
    assert(count_ev(YHX_PWR_TYPE_HMX_V2, 0) == 0);
    int s7 = g_nev;
    yhx_power_stop(&dummy);
    assert(g_ev[s7].type == YHX_PWR_TYPE_DCVS_V3);
    assert(g_ev[s7 + 1].is_destroy == 1);
    printf("PASS 7: HVX failure skips HMX_v2 and releases partial resources\n");

    /* 8. Table capacity (8 slots): 9th falls back safely; freeing 1 allows reuse */
    reset_mock();
    int ctxs[9] = {0};
    for (int i = 0; i < 8; i++) {
        assert(yhx_power_start(&ctxs[i], 6u, 1u, &ok) == 0 && ok == 1u);
    }
    assert(yhx_power_start(&ctxs[8], 6u, 1u, &ok) == 0 && ok == 0u);
    yhx_power_stop(&ctxs[0]);
    assert(yhx_power_start(&ctxs[8], 6u, 1u, &ok) == 0 && ok == 1u);
    for (int i = 1; i < 9; i++) yhx_power_stop(&ctxs[i]);
    printf("PASS 8: session table capacity and slot reuse\n");

    /* 9. Thread-safety stress: 8 concurrent threads x 200 cycles */
    g_mt_mode = 1;
    pthread_t th[8];
    for (uintptr_t i = 0; i < 8; i++) assert(pthread_create(&th[i], NULL, mt_worker, (void *)i) == 0);
    for (int i = 0; i < 8; i++) pthread_join(th[i], NULL);
    g_mt_mode = 0;
    printf("PASS 9: concurrent power start/stop stress (%d calls)\n", atomic_load(&g_mt_calls));

    /* 10. hmx_queue lock-failure contract: never executes work and raises error */
    reset_mock();
    struct mock_hmx_q q = { .hmx_locked = false };
    atomic_init(&q.hmx_err, 0u);
    g_lock_rc = 4;
    mock_hmx_dispatch(&q);
    assert(g_func_calls == 0);
    assert(atomic_exchange(&q.hmx_err, 0u) == 1u);
    assert(atomic_exchange(&q.hmx_err, 0u) == 0u);
    g_lock_rc = 0;
    mock_hmx_dispatch(&q);
    assert(g_func_calls == 1);
    assert(atomic_load(&q.hmx_err) == 0u);
    printf("PASS 10: hmx_queue lock failure blocks dispatch and propagates error\n");

    printf("ALL HMX POWER & FAILURE-INJECTION TESTS PASSED\n");
    return 0;
}
