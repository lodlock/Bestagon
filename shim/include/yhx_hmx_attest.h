/* SPDX-License-Identifier: MIT
 * Opt-in, zero-overhead-when-disabled HMX execution attestation counters for YuE2-Android's
 * SDK-free Hexagon build (tools/hexagon-open).
 *
 * When YHX_HMX_ATTEST is NOT defined, all recording macros compile to empty no-ops.
 * When YHX_HMX_ATTEST=1 is defined (dedicated attestation builds only; keep OFF for benchmarks),
 * aggregate atomic counters track power votes, resource locks, actual HMX kernel executions
 * (recorded strictly after hmx_lock succeeds), tile counts, matrix dimensions, HVX vs HMX op
 * counts, fallbacks, errors, and post-join teardown. */
#ifndef YHX_HMX_ATTEST_H
#define YHX_HMX_ATTEST_H

#include <stdint.h>

#define YHX_HMX_ATTEST_MAGIC   0x59485841u /* "YHXA" */
#define YHX_HMX_ATTEST_VERSION 1u

struct yhx_hmx_attest_snap {
    uint32_t magic;
    uint32_t version;
    /* Power lifecycle */
    uint64_t pwr_hmx_on_ok;
    uint64_t pwr_hmx_on_fail;
    uint64_t pwr_hmx_corner_retry;
    uint64_t pwr_hmx_fallback;
    uint64_t pwr_hvx_fail;
    uint64_t pwr_hmx_off_ok;
    uint64_t pwr_hmx_off_fail;
    uint64_t pwr_destroy_ok;
    uint64_t pwr_destroy_fail;
    /* Resource locks */
    uint64_t hmx_lock_ok;
    uint64_t hmx_lock_fail;
    uint64_t hmx_unlock_cnt;
    uint64_t hmx_err_events;
    /* Queue dispatches (strictly after lock succeeded vs skipped) */
    uint64_t hmx_dispatch_ok;
    uint64_t hmx_dispatch_skipped;
    /* Actual HMX kernel executions + tile counts */
    uint64_t conv2d_calls;
    uint64_t conv2d_tiles;
    uint64_t conv2d_win_calls;
    uint64_t conv2d_win_tiles;
    uint64_t mm_f16_calls;
    uint64_t mm_f16_tiles;
    uint32_t mm_f16_last_rt;
    uint32_t mm_f16_last_ct;
    uint32_t mm_f16_last_kt;
    uint32_t _pad0;
    uint64_t mm_w8a8_calls;
    uint64_t mm_w8a8_tiles;
    uint32_t mm_w8a8_last_rt;
    uint32_t mm_w8a8_last_ct;
    uint32_t mm_w8a8_last_kt;
    uint32_t _pad1;
    uint64_t fa_f16_calls;
    uint64_t fa_w8a8_calls;
    /* Opbatch totals (for HMX vs HVX context) */
    uint64_t opbatch_count;
    uint64_t op_total_nodes;
    uint64_t op_conv2d_nodes;
    uint64_t op_matmul_nodes;
    uint64_t op_fa_nodes;
    /* Set to 1 once hmx_queue_free joins worker thread and yhx_power_stop finishes */
    uint64_t queue_joined;
    uint64_t power_stopped;
};

#ifndef __cplusplus
_Static_assert(sizeof(struct yhx_hmx_attest_snap) <= 320u, "yhx_hmx_attest_snap exceeds 320 B wire buffer");
#else
static_assert(sizeof(struct yhx_hmx_attest_snap) <= 320u, "yhx_hmx_attest_snap exceeds 320 B wire buffer");
#endif

#if defined(YHX_HMX_ATTEST) && defined(__hexagon__)
#include <stdatomic.h>

extern _Atomic uint64_t g_yhx_pwr_hmx_on_ok;
extern _Atomic uint64_t g_yhx_pwr_hmx_on_fail;
extern _Atomic uint64_t g_yhx_pwr_hmx_corner_retry;
extern _Atomic uint64_t g_yhx_pwr_hmx_fallback;
extern _Atomic uint64_t g_yhx_pwr_hvx_fail;
extern _Atomic uint64_t g_yhx_pwr_hmx_off_ok;
extern _Atomic uint64_t g_yhx_pwr_hmx_off_fail;
extern _Atomic uint64_t g_yhx_pwr_destroy_ok;
extern _Atomic uint64_t g_yhx_pwr_destroy_fail;
extern _Atomic uint64_t g_yhx_hmx_lock_ok;
extern _Atomic uint64_t g_yhx_hmx_lock_fail;
extern _Atomic uint64_t g_yhx_hmx_unlock_cnt;
extern _Atomic uint64_t g_yhx_hmx_err_events;
extern _Atomic uint64_t g_yhx_hmx_dispatch_ok;
extern _Atomic uint64_t g_yhx_hmx_dispatch_skipped;
extern _Atomic uint64_t g_yhx_conv2d_calls;
extern _Atomic uint64_t g_yhx_conv2d_tiles;
extern _Atomic uint64_t g_yhx_conv2d_win_calls;
extern _Atomic uint64_t g_yhx_conv2d_win_tiles;
extern _Atomic uint64_t g_yhx_mm_f16_calls;
extern _Atomic uint64_t g_yhx_mm_f16_tiles;
extern _Atomic uint32_t g_yhx_mm_f16_last_rt;
extern _Atomic uint32_t g_yhx_mm_f16_last_ct;
extern _Atomic uint32_t g_yhx_mm_f16_last_kt;
extern _Atomic uint64_t g_yhx_mm_w8a8_calls;
extern _Atomic uint64_t g_yhx_mm_w8a8_tiles;
extern _Atomic uint32_t g_yhx_mm_w8a8_last_rt;
extern _Atomic uint32_t g_yhx_mm_w8a8_last_ct;
extern _Atomic uint32_t g_yhx_mm_w8a8_last_kt;
extern _Atomic uint64_t g_yhx_fa_f16_calls;
extern _Atomic uint64_t g_yhx_fa_w8a8_calls;
extern _Atomic uint64_t g_yhx_opbatch_count;
extern _Atomic uint64_t g_yhx_op_total_nodes;
extern _Atomic uint64_t g_yhx_op_conv2d_nodes;
extern _Atomic uint64_t g_yhx_op_matmul_nodes;
extern _Atomic uint64_t g_yhx_op_fa_nodes;
extern _Atomic uint64_t g_yhx_queue_joined;
extern _Atomic uint64_t g_yhx_power_stopped;

void yhx_hmx_attest_reset(void);
void yhx_hmx_attest_snapshot(struct yhx_hmx_attest_snap *out);

#define YHX_ATT_INC(name) atomic_fetch_add_explicit(&g_yhx_##name, 1ull, memory_order_relaxed)
#define YHX_ATT_ADD(name, v) atomic_fetch_add_explicit(&g_yhx_##name, (uint64_t)(v), memory_order_relaxed)
#define YHX_ATT_SET32(name, v) atomic_store_explicit(&g_yhx_##name, (uint32_t)(v), memory_order_relaxed)

#else

#define YHX_ATT_INC(name) ((void)0)
#define YHX_ATT_ADD(name, v) ((void)0)
#define YHX_ATT_SET32(name, v) ((void)0)

#endif /* YHX_HMX_ATTEST && __hexagon__ */
#endif /* YHX_HMX_ATTEST_H */
