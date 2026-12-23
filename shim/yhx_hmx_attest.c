/* SPDX-License-Identifier: MIT
 * Definitions and post-teardown snapshot for opt-in HMX execution attestation (YHX_HMX_ATTEST=1). */
#if defined(YHX_HMX_ATTEST) && defined(__hexagon__)
#include <string.h>
#include "yhx_hmx_attest.h"

_Atomic uint64_t g_yhx_pwr_hmx_on_ok = 0;
_Atomic uint64_t g_yhx_pwr_hmx_on_fail = 0;
_Atomic uint64_t g_yhx_pwr_hmx_corner_retry = 0;
_Atomic uint64_t g_yhx_pwr_hmx_fallback = 0;
_Atomic uint64_t g_yhx_pwr_hvx_fail = 0;
_Atomic uint64_t g_yhx_pwr_hmx_off_ok = 0;
_Atomic uint64_t g_yhx_pwr_hmx_off_fail = 0;
_Atomic uint64_t g_yhx_pwr_destroy_ok = 0;
_Atomic uint64_t g_yhx_pwr_destroy_fail = 0;
_Atomic uint64_t g_yhx_hmx_lock_ok = 0;
_Atomic uint64_t g_yhx_hmx_lock_fail = 0;
_Atomic uint64_t g_yhx_hmx_unlock_cnt = 0;
_Atomic uint64_t g_yhx_hmx_err_events = 0;
_Atomic uint64_t g_yhx_hmx_dispatch_ok = 0;
_Atomic uint64_t g_yhx_hmx_dispatch_skipped = 0;
_Atomic uint64_t g_yhx_conv2d_calls = 0;
_Atomic uint64_t g_yhx_conv2d_tiles = 0;
_Atomic uint64_t g_yhx_conv2d_win_calls = 0;
_Atomic uint64_t g_yhx_conv2d_win_tiles = 0;
_Atomic uint64_t g_yhx_mm_f16_calls = 0;
_Atomic uint64_t g_yhx_mm_f16_tiles = 0;
_Atomic uint32_t g_yhx_mm_f16_last_rt = 0;
_Atomic uint32_t g_yhx_mm_f16_last_ct = 0;
_Atomic uint32_t g_yhx_mm_f16_last_kt = 0;
_Atomic uint64_t g_yhx_mm_w8a8_calls = 0;
_Atomic uint64_t g_yhx_mm_w8a8_tiles = 0;
_Atomic uint32_t g_yhx_mm_w8a8_last_rt = 0;
_Atomic uint32_t g_yhx_mm_w8a8_last_ct = 0;
_Atomic uint32_t g_yhx_mm_w8a8_last_kt = 0;
_Atomic uint64_t g_yhx_fa_f16_calls = 0;
_Atomic uint64_t g_yhx_fa_w8a8_calls = 0;
_Atomic uint64_t g_yhx_opbatch_count = 0;
_Atomic uint64_t g_yhx_op_total_nodes = 0;
_Atomic uint64_t g_yhx_op_conv2d_nodes = 0;
_Atomic uint64_t g_yhx_op_matmul_nodes = 0;
_Atomic uint64_t g_yhx_op_fa_nodes = 0;
_Atomic uint64_t g_yhx_queue_joined = 0;
_Atomic uint64_t g_yhx_power_stopped = 0;

void yhx_hmx_attest_reset(void) {
    atomic_store_explicit(&g_yhx_pwr_hmx_on_ok, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hmx_on_fail, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hmx_corner_retry, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hmx_fallback, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hvx_fail, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hmx_off_ok, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_hmx_off_fail, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_destroy_ok, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_pwr_destroy_fail, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_lock_ok, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_lock_fail, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_unlock_cnt, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_err_events, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_dispatch_ok, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_hmx_dispatch_skipped, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_conv2d_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_conv2d_tiles, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_conv2d_win_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_conv2d_win_tiles, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_f16_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_f16_tiles, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_f16_last_rt, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_f16_last_ct, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_f16_last_kt, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_w8a8_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_w8a8_tiles, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_w8a8_last_rt, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_w8a8_last_ct, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_mm_w8a8_last_kt, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_fa_f16_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_fa_w8a8_calls, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_opbatch_count, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_op_total_nodes, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_op_conv2d_nodes, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_op_matmul_nodes, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_op_fa_nodes, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_queue_joined, 0, memory_order_seq_cst);
    atomic_store_explicit(&g_yhx_power_stopped, 0, memory_order_seq_cst);
}

void yhx_hmx_attest_snapshot(struct yhx_hmx_attest_snap *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->magic = YHX_HMX_ATTEST_MAGIC;
    out->version = YHX_HMX_ATTEST_VERSION;
    out->pwr_hmx_on_ok = atomic_load_explicit(&g_yhx_pwr_hmx_on_ok, memory_order_seq_cst);
    out->pwr_hmx_on_fail = atomic_load_explicit(&g_yhx_pwr_hmx_on_fail, memory_order_seq_cst);
    out->pwr_hmx_corner_retry = atomic_load_explicit(&g_yhx_pwr_hmx_corner_retry, memory_order_seq_cst);
    out->pwr_hmx_fallback = atomic_load_explicit(&g_yhx_pwr_hmx_fallback, memory_order_seq_cst);
    out->pwr_hvx_fail = atomic_load_explicit(&g_yhx_pwr_hvx_fail, memory_order_seq_cst);
    out->pwr_hmx_off_ok = atomic_load_explicit(&g_yhx_pwr_hmx_off_ok, memory_order_seq_cst);
    out->pwr_hmx_off_fail = atomic_load_explicit(&g_yhx_pwr_hmx_off_fail, memory_order_seq_cst);
    out->pwr_destroy_ok = atomic_load_explicit(&g_yhx_pwr_destroy_ok, memory_order_seq_cst);
    out->pwr_destroy_fail = atomic_load_explicit(&g_yhx_pwr_destroy_fail, memory_order_seq_cst);
    out->hmx_lock_ok = atomic_load_explicit(&g_yhx_hmx_lock_ok, memory_order_seq_cst);
    out->hmx_lock_fail = atomic_load_explicit(&g_yhx_hmx_lock_fail, memory_order_seq_cst);
    out->hmx_unlock_cnt = atomic_load_explicit(&g_yhx_hmx_unlock_cnt, memory_order_seq_cst);
    out->hmx_err_events = atomic_load_explicit(&g_yhx_hmx_err_events, memory_order_seq_cst);
    out->hmx_dispatch_ok = atomic_load_explicit(&g_yhx_hmx_dispatch_ok, memory_order_seq_cst);
    out->hmx_dispatch_skipped = atomic_load_explicit(&g_yhx_hmx_dispatch_skipped, memory_order_seq_cst);
    out->conv2d_calls = atomic_load_explicit(&g_yhx_conv2d_calls, memory_order_seq_cst);
    out->conv2d_tiles = atomic_load_explicit(&g_yhx_conv2d_tiles, memory_order_seq_cst);
    out->conv2d_win_calls = atomic_load_explicit(&g_yhx_conv2d_win_calls, memory_order_seq_cst);
    out->conv2d_win_tiles = atomic_load_explicit(&g_yhx_conv2d_win_tiles, memory_order_seq_cst);
    out->mm_f16_calls = atomic_load_explicit(&g_yhx_mm_f16_calls, memory_order_seq_cst);
    out->mm_f16_tiles = atomic_load_explicit(&g_yhx_mm_f16_tiles, memory_order_seq_cst);
    out->mm_f16_last_rt = atomic_load_explicit(&g_yhx_mm_f16_last_rt, memory_order_seq_cst);
    out->mm_f16_last_ct = atomic_load_explicit(&g_yhx_mm_f16_last_ct, memory_order_seq_cst);
    out->mm_f16_last_kt = atomic_load_explicit(&g_yhx_mm_f16_last_kt, memory_order_seq_cst);
    out->mm_w8a8_calls = atomic_load_explicit(&g_yhx_mm_w8a8_calls, memory_order_seq_cst);
    out->mm_w8a8_tiles = atomic_load_explicit(&g_yhx_mm_w8a8_tiles, memory_order_seq_cst);
    out->mm_w8a8_last_rt = atomic_load_explicit(&g_yhx_mm_w8a8_last_rt, memory_order_seq_cst);
    out->mm_w8a8_last_ct = atomic_load_explicit(&g_yhx_mm_w8a8_last_ct, memory_order_seq_cst);
    out->mm_w8a8_last_kt = atomic_load_explicit(&g_yhx_mm_w8a8_last_kt, memory_order_seq_cst);
    out->fa_f16_calls = atomic_load_explicit(&g_yhx_fa_f16_calls, memory_order_seq_cst);
    out->fa_w8a8_calls = atomic_load_explicit(&g_yhx_fa_w8a8_calls, memory_order_seq_cst);
    out->opbatch_count = atomic_load_explicit(&g_yhx_opbatch_count, memory_order_seq_cst);
    out->op_total_nodes = atomic_load_explicit(&g_yhx_op_total_nodes, memory_order_seq_cst);
    out->op_conv2d_nodes = atomic_load_explicit(&g_yhx_op_conv2d_nodes, memory_order_seq_cst);
    out->op_matmul_nodes = atomic_load_explicit(&g_yhx_op_matmul_nodes, memory_order_seq_cst);
    out->op_fa_nodes = atomic_load_explicit(&g_yhx_op_fa_nodes, memory_order_seq_cst);
    out->queue_joined = atomic_load_explicit(&g_yhx_queue_joined, memory_order_seq_cst);
    out->power_stopped = atomic_load_explicit(&g_yhx_power_stopped, memory_order_seq_cst);
}
#endif
