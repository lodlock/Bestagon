/* SPDX-License-Identifier: MIT
 * ThreadSanitizer concurrency stress test for shim/yhx_sync.c (production config, without YHX_SYNC_STATS).
 * Exercises:
 *   - main batch thread calling yhx_sync_begin() / yhx_sync_end()
 *   - two overlapping remap threads calling yhx_sync_remap_begin() / yhx_sync_remap_end()
 *   - a second session thread calling yhx_sync_session(+1) / yhx_sync_session(-1)
 *   - (round 40) two sessions that both process batches, each leaving and rejoining, so that the shared planner state
 *     changes hands in both directions while the other thread is inside a batch
 *   - (round 41) the same with one of them announcing itself as a dspqueue callback
 * Verifies zero data races on planner/known/epoch/remap state under TSan.
 * NOTE: Desktop concurrency test only; does NOT verify physical Hexagon DMA/cache coherency. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"

#define VA0 0x10000000u
static atomic_int g_stop;
static atomic_ullong g_batches;

uint64_t HAP_perf_get_qtimer_count(void) { return 0; }
void yhx_clean_inv_range(uintptr_t addr, uint32_t size) { (void) addr; (void) size; }
void yhx_cache_sync(void) {}

static void *remap_worker(void *arg) {
    (void) arg;
    for (int i = 0; i < 4000; i++) {
        yhx_sync_remap_begin();
        yhx_sync_remap_end();
    }
    return NULL;
}

static void *session2_worker(void *arg) {
    (void) arg;
    for (int i = 0; i < 500; i++) {
        yhx_sync_session(1);
        yhx_sync_session(-1);
    }
    return NULL;
}

static atomic_int g_busy;
static atomic_uint g_overlaps;
static atomic_int g_callback; /* thread 1 announces its batches as a dspqueue callback does */
/* On a busy computer one thread can be done before the other gets a processor. So at MEETINGS of the ROUNDS each waits, inside
 * a batch, until the other has come as far. Relaxed on purpose: anything stronger would order the threads and hide races from TSan. */
#define ROUNDS 3000
#define MEETINGS 6
static atomic_int g_met[2];
static void meet(int me, int n) {
    atomic_store_explicit(&g_met[me], n, memory_order_relaxed);
    for (const time_t end = time(NULL) + 60; atomic_load_explicit(&g_met[!me], memory_order_relaxed) < n && time(NULL) < end;) usleep(20);
}
static void *batch_worker(void *arg) {
    const int weight = arg && atomic_load(&g_callback) ? YHX_SYNC_CALLBACK : 1;
    const uint32_t va = VA0 + 0x1000000u * (1u + (uint32_t) (uintptr_t) arg);
    struct htp_tensor t[3];
    struct htp_op_desc o;
    memset(t, 0, sizeof t);
    memset(&o, 0, sizeof o);
    memset(o.src, 0xff, sizeof o.src);
    memset(o.dst, 0xff, sizeof o.dst);
    for (int i = 0; i < 3; i++) { t[i].data = va + (uint32_t) i * 0x40000u; t[i].size = i ? 4096u : 128u * 1024u; }
    o.opcode = HTP_OP_SET_ROWS;
    o.src[0] = 1; o.src[1] = 2; o.src[2] = 0; o.dst[0] = 0;
    for (int i = 0; i < ROUNDS; i++) {
        yhx_sync_session(weight);
        for (int j = 0; j < 3; j++) {
            if (atomic_fetch_add_explicit(&g_busy, 1, memory_order_relaxed)) atomic_fetch_add_explicit(&g_overlaps, 1, memory_order_relaxed);
            yhx_sync_begin(t, 3, &o, 1);
            if (j == 0 && i % (ROUNDS / MEETINGS) == 0) meet(arg != NULL, i / (ROUNDS / MEETINGS) + 1);
            yhx_sync_end(t, 3, &o, 1);
            atomic_fetch_sub_explicit(&g_busy, 1, memory_order_relaxed);
        }
        yhx_sync_session(-weight);
    }
    return NULL;
}

int main(void) {
    static struct htp_tensor T[4];
    static struct htp_op_desc O[2];
    memset(T, 0, sizeof T);
    memset(O, 0, sizeof O);
    for (int i = 0; i < 4; i++) {
        T[i].data = VA0 + (uint32_t) i * 256u * 1024u;
        T[i].size = (i < 2) ? 128u * 1024u : 4096u;
        T[i].ti = (uint16_t) i;
        T[i].type = HTP_TYPE_F16;
    }
    memset(O[0].src, 0xff, sizeof O[0].src);
    memset(O[0].dst, 0xff, sizeof O[0].dst);
    O[0].opcode = HTP_OP_SET_ROWS;
    O[0].src[0] = 2; O[0].src[1] = 3; O[0].src[2] = 0; O[0].dst[0] = 0;

    yhx_sync_session(1);
    pthread_t r1, r2, s2;
    pthread_create(&r1, NULL, remap_worker, NULL);
    pthread_create(&r2, NULL, remap_worker, NULL);
    pthread_create(&s2, NULL, session2_worker, NULL);
    for (int i = 0; i < 8000; i++) {
        yhx_sync_begin(T, 4, O, 1);
        yhx_sync_end(T, 4, O, 1);
        atomic_fetch_add(&g_batches, 1);
    }
    atomic_store(&g_stop, 1);
    pthread_join(r1, NULL);
    pthread_join(r2, NULL);
    pthread_join(s2, NULL);
    yhx_sync_session(-1);

    for (int cb = 0; cb < 2; cb++) {
        pthread_t b1, b2;
        atomic_store(&g_callback, cb);
        atomic_store(&g_overlaps, 0);
        for (int i = 0; i < 2; i++) atomic_store(&g_met[i], 0);
        pthread_create(&b1, NULL, batch_worker, (void *) 0);
        pthread_create(&b2, NULL, batch_worker, (void *) 1);
        pthread_join(b1, NULL);
        pthread_join(b2, NULL);
        printf("two batch threads%s: 18000 batches, %u started while the other thread was in one\n", cb ? ", one a callback" : "", atomic_load(&g_overlaps));
        if (atomic_load(&g_overlaps) < MEETINGS) { puts("FAIL no overlap: the threads did not meet"); return 1; }
    }
    printf("TSAN PASS mode %d: %llu batches\n", YHX_SYNC_MODE, (unsigned long long) atomic_load(&g_batches));
    return 0;
}
