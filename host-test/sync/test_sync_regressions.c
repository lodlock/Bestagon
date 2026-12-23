/* SPDX-License-Identifier: MIT
 * Round 39 deterministic regression tests for shim/yhx_sync.c, shim/include/yhx_sync_plan.h and shim/yhx_open.c.
 * Unlike test_sync_review.c (which logged Round 38 findings), every check here ASSERTS the hardened contract.
 * Built once per mode: -DYHX_SYNC_MODE=1 (merge), -DYHX_SYNC_MODE=2 (kv).
 *
 * NOTE: Desktop model only. Does NOT verify physical Hexagon DMA/cache coherency or timing. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"

static int g_fail, g_checks;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

#define LINE   64u
#define VA0    0x10000000u
#define NLINES 32768u /* 2 MiB */
#define MEM    (NLINES * LINE)
static uint8_t ddr[MEM], cache[MEM], ref[MEM];
static uint8_t valid[NLINES], dirty[NLINES];
static uint64_t g_steps, g_calls, g_syncs;
static uint64_t g_low_calls, g_low_steps;
static uint8_t g_walked[NLINES];
static int g_track_walked;

uint64_t HAP_perf_get_qtimer_count(void) { return 0; }

void yhx_clean_inv_range(uintptr_t addr, uint32_t size) {
    if (!addr || !size) return;
    g_calls++;
    uintptr_t a = addr & ~(uintptr_t) 63;
    const uintptr_t end = addr + size;
    if (a < 16u * LINE) g_low_calls++;
    for (; a < end; a += LINE) {
        g_steps++;
        if (a < 16u * LINE) g_low_steps++;
        if (a < VA0 || a >= VA0 + (uintptr_t) MEM) continue;
        const uint32_t l = (uint32_t) (a - VA0) / LINE;
        if (g_track_walked) g_walked[l] = 1;
        if (valid[l] && dirty[l]) memcpy(ddr + l * LINE, cache + l * LINE, LINE);
        valid[l] = dirty[l] = 0;
    }
}
void yhx_cache_sync(void) { g_syncs++; }

static void reset_counters(void) {
    g_calls = g_steps = g_syncs = g_low_calls = g_low_steps = 0;
    memset(g_walked, 0, sizeof g_walked);
}
static void mem_reset(void) {
    memset(valid, 0, sizeof valid);
    memset(dirty, 0, sizeof dirty);
    for (uint32_t i = 0; i < MEM; i++) ddr[i] = ref[i] = (uint8_t) ((i * 37u + 13u) & 0xffu);
    reset_counters();
}
static void dirty_line(uint32_t line_idx, uint8_t val) {
    memset(cache + line_idx * LINE, val, LINE);
    valid[line_idx] = 1;
    dirty[line_idx] = 1;
    memset(ref + line_idx * LINE, val, LINE);
}
#if YHX_SYNC_MODE == YHX_SYNC_KV
static void stale_clean_line(uint32_t line_idx, uint8_t val) {
    memset(cache + line_idx * LINE, val, LINE);
    valid[line_idx] = 1;
    dirty[line_idx] = 0;
}
#endif
static int ddr_eq(uint32_t off, uint32_t len) {
    return memcmp(ddr + off, ref + off, len) == 0;
}
#if YHX_SYNC_MODE == YHX_SYNC_KV
static int cached_eq(uint32_t off, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) {
        const uint32_t l = (off + i) / LINE;
        if ((valid[l] ? cache[off + i] : ddr[off + i]) != ref[off + i]) return 0;
    }
    return 1;
}
#endif

static struct htp_tensor T[YHX_SYNC_MAX_TENS + 4];
static struct htp_op_desc O[256];
static uint32_t nt, no;
static void clear(void) { nt = no = 0; }
static uint32_t flat_va(uint64_t va, uint32_t bytes, uint32_t flags) {
    struct htp_tensor *t = &T[nt];
    memset(t, 0, sizeof *t);
    t->data = va; t->size = bytes; t->flags = flags; t->type = HTP_TYPE_F16; t->ti = (uint16_t) nt;
    t->ne[0] = bytes / 2; t->ne[1] = 1; t->ne[2] = 1; t->ne[3] = 1;
    t->nb[0] = 2; t->nb[1] = bytes; t->nb[2] = bytes; t->nb[3] = bytes;
    return nt++;
}
static uint32_t flat(uint32_t off, uint32_t bytes, uint32_t flags) { return flat_va(VA0 + off, bytes, flags); }
static uint32_t kv4d(uint32_t off, uint32_t D, uint32_t S, uint32_t Nkv, uint32_t n_sets, uint32_t nb3) {
    struct htp_tensor *t = &T[nt];
    memset(t, 0, sizeof *t);
    const uint32_t nb1 = D * 2;
    const uint32_t nb2 = nb1 * S;
    t->data = VA0 + off; t->type = HTP_TYPE_F16; t->ti = (uint16_t) nt;
    t->ne[0] = D; t->ne[1] = S; t->ne[2] = Nkv; t->ne[3] = n_sets;
    t->nb[0] = 2; t->nb[1] = nb1; t->nb[2] = nb2; t->nb[3] = nb3;
    t->size = (D - 1) * 2 + 2 + (S - 1) * nb1 + (Nkv - 1) * nb2 + (n_sets - 1) * nb3;
    return nt++;
}
static struct htp_op_desc *op(uint32_t opcode) {
    struct htp_op_desc *o = &O[no++];
    memset(o, 0, sizeof *o);
    memset(o->src, 0xff, sizeof o->src);
    memset(o->dst, 0xff, sizeof o->dst);
    o->opcode = opcode;
    return o;
}
static void set_rows(uint32_t dst, uint32_t src, uint32_t ids) {
    struct htp_op_desc *o = op(HTP_OP_SET_ROWS);
    o->src[0] = (uint16_t) src; o->src[1] = (uint16_t) ids; o->src[2] = (uint16_t) dst; o->dst[0] = (uint16_t) dst;
}
static void attn(uint32_t q, uint32_t k, uint32_t v, uint32_t mask, uint32_t dst) {
    struct htp_op_desc *o = op(HTP_OP_FLASH_ATTN_EXT);
    o->src[0] = (uint16_t) q; o->src[1] = (uint16_t) k; o->src[2] = (uint16_t) v; o->src[3] = (uint16_t) mask; o->dst[0] = (uint16_t) dst;
}
static void op_add(uint32_t a, uint32_t b, uint32_t d) {
    struct htp_op_desc *o = op(HTP_OP_ADD);
    o->src[0] = (uint16_t) a; o->src[1] = (uint16_t) b; o->dst[0] = (uint16_t) d;
}

/* R1: Line-0 range must fall back to baseline and walk all 4 lines (never silently skip [0, hi)). */
static void test_r1_line0_fallback(void) {
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    flat_va(16, 64, 0);
    flat_va(128, 128, 0);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    const uint64_t b0 = g_low_steps;
    yhx_sync_end(T, nt, O, no);
    CHECK(b0 == 4, "line-0 tensor must fall back and walk all 4 lines (got %llu)", (unsigned long long) b0);
    CHECK(g_low_steps == 8, "both begin and end walked lines 0..3 (got %llu)", (unsigned long long) g_low_steps);
    /* Boundary: addr == 64 is allowed and planned normally. */
    clear();
    flat_va(64, 64, 0);
    struct yhx_sync_plan P;
    CHECK(yhx_sync_plan_build(&P, YHX_SYNC_MODE, NULL, T, nt, O, no) && P.sync.n == 1 && P.sync.r[0].lo == 1, "addr==64 plans");
    yhx_sync_session(-1);
}

/* R2: Remap begin/end protocol, overlapping remaps, mapping failure, batch completing during remap. */
static void test_r2_remap_protocol(void) {
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t k = flat(0, 128 * 1024, 0);
    const uint32_t x = flat(256 * 1024, 4096, 0);
    const uint32_t ids = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k, x, ids);
    const uint64_t full = (128u * 1024u + 4096u + 64u) / LINE;

    /* Batch 1 populates g_known */
    yhx_sync_begin(T, nt, O, no);
    yhx_sync_end(T, nt, O, no);

#if YHX_SYNC_MODE == YHX_SYNC_KV
    /* Confirm steady-state KV skips k */
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    const uint64_t kv_steady = g_steps;
    yhx_sync_end(T, nt, O, no);
    CHECK(kv_steady < full / 10, "kv skips k in steady state");
#endif

    /* Entry-only race scenario: RPC calls remap_begin(), preempted while batch runs, then remap_end() */
    yhx_sync_remap_begin();
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "batch during remap must run baseline at begin (%llu vs %llu)", (unsigned long long) g_steps, (unsigned long long) full);
    reset_counters();
    yhx_sync_end(T, nt, O, no);
    CHECK(g_steps == full, "batch during remap must run baseline at end (%llu vs %llu)", (unsigned long long) g_steps, (unsigned long long) full);
    yhx_sync_remap_end();

    /* Next batch after remap completes must STILL do a full sync (g_known invalidated) */
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "first batch after remap_end must sync in full (%llu vs %llu)", (unsigned long long) g_steps, (unsigned long long) full);
    yhx_sync_end(T, nt, O, no);

    /* Overlapping remaps: R1 begin, R2 begin, R1 end -> STILL disabled until R2 end! */
    yhx_sync_remap_begin(); /* R1 */
    yhx_sync_remap_begin(); /* R2 */
    yhx_sync_remap_end();   /* R1 ends (even on failure) */
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "overlapping remap R2 still active must force baseline (%llu vs %llu)", (unsigned long long) g_steps, (unsigned long long) full);
    yhx_sync_end(T, nt, O, no);
    yhx_sync_remap_end();   /* R2 ends */
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "first batch after overlapping remaps must sync in full");
    yhx_sync_end(T, nt, O, no);

    /* Batch started before remap_begin, finishes after remap_begin+remap_end -> MUST NOT publish g_known! */
    yhx_sync_remap_begin();
    yhx_sync_remap_end();
    reset_counters();
    yhx_sync_begin(T, nt, O, no); /* full sync, epoch E */
    yhx_sync_remap_begin();
    yhx_sync_remap_end();         /* epoch E+2 */
    reset_counters();
    yhx_sync_end(T, nt, O, no);   /* must detect epoch change and fall back */
    CHECK(g_steps == full, "end after mid-batch remap must fall back");
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "obsolete batch must not publish g_known");
    yhx_sync_end(T, nt, O, no);

    /* Duplicate tensor with remap active must run baseline duplicate walk */
    clear();
    flat(0, 128 * 1024, 0);
    flat(0, 128 * 1024, 0);
    yhx_sync_remap_begin();
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == 2u * (128u * 1024u / LINE), "remap active forces baseline duplicate walk");
    yhx_sync_end(T, nt, O, no);
    yhx_sync_remap_end();
    yhx_sync_session(-1);
}

/* R3: Cross-batch read-only HTP_TENSOR_WEIGHT alias must invalidate g_known and clean/inv stale lines. */
static void test_r3_cross_batch_weight_alias(void) {
#if YHX_SYNC_MODE == YHX_SYNC_KV
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();

    clear();
    const uint32_t k = flat(0, 128 * 1024, 0);
    const uint32_t x = flat(256 * 1024, 4096, 0);
    const uint32_t ids = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k, x, ids);
    yhx_sync_begin(T, nt, O, no);
    yhx_sync_end(T, nt, O, no);

    /* Batch 2: read-only weight overlaps g_known [0, 128 KiB). */
    clear();
    const uint32_t w = flat(0, 128 * 1024, HTP_TENSOR_WEIGHT);
    const uint32_t x2 = flat(256 * 1024, 4096, 0);
    op_add(w, x2, x2);
    yhx_sync_begin(T, nt, O, no);
    stale_clean_line(0, 0x11); /* cached read of w */
    yhx_sync_end(T, nt, O, no);
    CHECK(!valid[0], "stale clean line of weight overlapping g_known must be invalidated at end");

    /* Batch 3: back to SET_ROWS DMA-only. Must NOT skip k because g_known was cleared! */
    clear();
    const uint32_t k3 = flat(0, 128 * 1024, 0);
    const uint32_t x3 = flat(256 * 1024, 4096, 0);
    const uint32_t ids3 = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k3, x3, ids3);
    g_track_walked = 1;
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    memset(ddr, 0x22, LINE);
    memset(ref, 0x22, LINE);
    yhx_sync_end(T, nt, O, no);
    g_track_walked = 0;
    CHECK(g_walked[0] && cached_eq(0, LINE), "batch 3 after weight alias must walk k and stay coherent");
    yhx_sync_session(-1);
#endif
}

/* R4: MDEV_GROUP and HTP_TENSOR_FENCE must both fall back AND clear g_known. */
static void test_r4_mdev_and_fence_clear_known(void) {
#if YHX_SYNC_MODE == YHX_SYNC_KV
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t k = flat(0, 128 * 1024, 0);
    const uint32_t x = flat(256 * 1024, 4096, 0);
    const uint32_t ids = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k, x, ids);
    yhx_sync_begin(T, nt, O, no);
    const uint64_t full = g_steps;
    yhx_sync_end(T, nt, O, no);

    /* MDEV_GROUP */
    op(HTP_OP_MDEV_GROUP);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "MDEV_GROUP batch runs full merge");
    yhx_sync_end(T, nt, O, no);
    no--;
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "first batch after MDEV_GROUP must re-sync k (g_known cleared)");
    yhx_sync_end(T, nt, O, no);

    /* HTP_TENSOR_FENCE */
    const uint32_t f = flat(512 * 1024, 128, HTP_TENSOR_FENCE);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full + 2, "FENCE batch runs full merge");
    yhx_sync_end(T, nt, O, no);
    (void) f; nt--;
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "first batch after FENCE must re-sync k (g_known cleared)");
    yhx_sync_end(T, nt, O, no);
    yhx_sync_session(-1);
#endif
}

/* R5: SET_ROWS with src[2] != dst[0] must fall back conservatively in KV mode. */
static void test_r5_set_rows_alias_mismatch(void) {
#if YHX_SYNC_MODE == YHX_SYNC_KV
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t dst = flat(0, 128 * 1024, 0);
    const uint32_t s2  = flat(128 * 1024, 128 * 1024, 0);
    const uint32_t src = flat(256 * 1024, 4096, 0);
    const uint32_t ids = flat(256 * 1024 + 8192, 64, 0);
    struct htp_op_desc *o = op(HTP_OP_SET_ROWS);
    o->src[0] = (uint16_t) src; o->src[1] = (uint16_t) ids; o->src[2] = (uint16_t) s2; o->dst[0] = (uint16_t) dst;

    struct yhx_sync_plan P;
    struct yhx_sync_set K; K.n = 0;
    yhx_sync_add(&K, VA0 / 64, (VA0 + 256 * 1024) / 64);
    CHECK(!yhx_sync_plan_build(&P, YHX_SYNC_KV, &K, T, nt, O, no), "SET_ROWS src[2]!=dst[0] must trigger baseline fallback in kv");
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == (256u * 1024u + 4096u + 64u) / LINE, "SET_ROWS mismatch ran baseline");
    yhx_sync_end(T, nt, O, no);
    yhx_sync_session(-1);
#endif
}

/* R6: Conflicted candidate in batch 1 must NOT be published into g_known. */
static void test_r6_conflicted_candidate_not_published(void) {
#if YHX_SYNC_MODE == YHX_SYNC_KV
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t k = flat(0, 128 * 1024, 0);
    const uint32_t x = flat(256 * 1024, 4096, 0);
    const uint32_t ids = flat(256 * 1024 + 8192, 64, 0);
    const uint32_t alias = flat(64, 64, 0); /* shares 128B line with k */
    set_rows(k, x, ids);
    op_add(alias, x, x);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    const uint64_t b1 = g_steps;
    yhx_sync_end(T, nt, O, no);
    CHECK(b1 == (128u * 1024u + 4096u + 64u) / LINE, "conflicted k walked in full in batch 1");

    /* Batch 2: alias gone, k is now clean DMA-only. Must STILL walk k once because batch 1 did NOT publish it! */
    clear();
    const uint32_t k2 = flat(0, 128 * 1024, 0);
    const uint32_t x2 = flat(256 * 1024, 4096, 0);
    const uint32_t ids2 = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k2, x2, ids2);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    const uint64_t b2 = g_steps;
    yhx_sync_end(T, nt, O, no);
    CHECK(b2 == b1, "conflicted candidate from batch 1 must not be skipped in batch 2 (%llu vs %llu)",
          (unsigned long long) b2, (unsigned long long) b1);

    /* Batch 3: now clean and known -> skipped! */
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    const uint64_t b3 = g_steps;
    yhx_sync_end(T, nt, O, no);
    CHECK(b3 < b1 / 10, "batch 3 skips k after clean batch 2");
    yhx_sync_session(-1);
#endif
}

/* R7: stat_base() must count written HTP_TENSOR_WEIGHT outputs identically to yhx_flush_batch(). */
static void test_r7_stat_base_weights(void) {
#ifdef YHX_SYNC_STATS
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t w0 = flat(0, 256, HTP_TENSOR_WEIGHT);
    const uint32_t w1 = flat(512, 256, HTP_TENSOR_WEIGHT);
    const uint32_t w2 = flat(1024, 256, HTP_TENSOR_WEIGHT);
    const uint32_t w3 = flat(1536, 256, HTP_TENSOR_WEIGHT);
    const uint32_t a  = flat(2048, 256, 0);
    struct htp_op_desc *o = op(HTP_OP_ADD);
    o->src[0] = (uint16_t) w0; o->src[1] = (uint16_t) a;
    o->dst[0] = (uint16_t) a; o->dst[1] = (uint16_t) w1; o->dst[2] = (uint16_t) w2; o->dst[3] = (uint16_t) w3;
    struct htp_op_desc *o2 = op(HTP_OP_ADD);
    o2->src[0] = (uint16_t) a; o2->dst[0] = (uint16_t) w1;

    reset_counters();
    yhx_flush_batch(T, nt, O, no);
    const uint64_t real_base_steps = g_steps;
    const uint64_t real_base_calls = g_calls;

    memset(&g_yhx_sync_stats, 0, sizeof g_yhx_sync_stats);
    yhx_sync_begin(T, nt, O, no);
    yhx_sync_end(T, nt, O, no);
    CHECK(g_yhx_sync_stats.base_steps[0] == real_base_steps && g_yhx_sync_stats.base_calls[0] == real_base_calls,
          "stat_base[0] (%llu/%llu) must equal yhx_flush_batch (%llu/%llu)",
          (unsigned long long) g_yhx_sync_stats.base_calls[0], (unsigned long long) g_yhx_sync_stats.base_steps[0],
          (unsigned long long) real_base_calls, (unsigned long long) real_base_steps);
    CHECK(g_yhx_sync_stats.base_steps[1] == real_base_steps && g_yhx_sync_stats.base_calls[1] == real_base_calls,
          "stat_base[1] must equal yhx_flush_batch");
    yhx_sync_session(-1);
#endif
}

/* R8: Session 2->1 transition, cancel between batches, partial failure, buffer reuse, 2-set CFG, dirty neighbor. */
static void test_r8_lifecycle_and_cfg(void) {
    mem_reset();
    yhx_sync_session(1);
    yhx_sync_remapped();
    clear();
    const uint32_t D = 64, S = 128, Nkv = 4;
    const uint32_t nb3 = D * 2 * S * Nkv;
    const uint32_t k = kv4d(0, D, S, Nkv, 2, nb3);
    const uint32_t v = kv4d(2 * nb3, D, S, Nkv, 2, nb3);
    const uint32_t kp = kv4d(0, D, 64, Nkv, 2, nb3);
    const uint32_t vp = kv4d(2 * nb3, D, 64, Nkv, 2, nb3);
    const uint32_t q = flat(4 * nb3, 4096, 0);
    const uint32_t mask = flat(4 * nb3 + 8192, 4096, 0);
    const uint32_t ids = flat(4 * nb3 + 16384, 64, 0);
    const uint32_t out = flat(4 * nb3 + 24576, 4096, 0);
    set_rows(k, q, ids); set_rows(v, q, ids); attn(q, kp, vp, mask, out);

    /* Batch 1 full sync, batch 2 steady */
    reset_counters(); yhx_sync_begin(T, nt, O, no); const uint64_t full = g_steps; yhx_sync_end(T, nt, O, no);
    reset_counters(); yhx_sync_begin(T, nt, O, no); const uint64_t b2 = g_steps; yhx_sync_end(T, nt, O, no);
#if YHX_SYNC_MODE == YHX_SYNC_KV
    CHECK(b2 * 5 < full, "2-set CFG steady state skips both sets");
#else
    CHECK(b2 == full, "merge walks both sets");
#endif

    /* Second session joins and exits (2 -> 1 transition): surviving session must re-sync in full */
    yhx_sync_session(1);
    reset_counters(); yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps > full, "2 sessions run baseline duplicate walk");
    yhx_sync_end(T, nt, O, no);
    yhx_sync_session(-1);
    reset_counters(); yhx_sync_begin(T, nt, O, no);
    CHECK(g_steps == full, "after 2->1 session exit, surviving session must re-sync in full");
    yhx_sync_end(T, nt, O, no);

    /* Cancel between begin and end + dirty line + partial failure */
    yhx_sync_remapped();
    yhx_sync_begin(T, nt, O, no);
    dirty_line((4 * nb3) / LINE, 0xA5);
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(ddr_eq(4 * nb3, 64), "dirty line from cancelled batch cleaned on next begin");
    CHECK(g_steps == full, "cancelled batch without end did not populate g_known");
    dirty_line((4 * nb3) / LINE, 0x5A);
    memset(ddr, 0xCC, 64); memset(ref, 0xCC, 64);
    yhx_sync_end(T, nt, O, no);
    CHECK(ddr_eq(4 * nb3, 64) && ddr_eq(0, 64), "partial failure cleanup preserves DMA write and flushes dirty");

    /* Buffer reuse: KV -> ordinary cached scratch -> KV */
    clear();
    const uint32_t tmp = flat(0, 128 * 1024, 0);
    const uint32_t x2 = flat(4 * nb3, 4096, 0);
    op_add(x2, x2, tmp);
    yhx_sync_begin(T, nt, O, no);
    dirty_line(10, 0xDE);
    yhx_sync_end(T, nt, O, no);
    CHECK(ddr_eq(10 * LINE, LINE) && !valid[10], "reused scratch cleaned and invalidated");

    /* Odd/even 64B dirty neighbor on 128B line */
    clear();
    const uint32_t k_odd = flat(64, 128 * 1024, 0);
    const uint32_t even = flat(0, 64, 0);
    const uint32_t x3 = flat(4 * nb3, 4096, 0);
    const uint32_t id3 = flat(4 * nb3 + 16384, 64, 0);
    set_rows(k_odd, x3, id3); op_add(even, x3, x3);
    dirty_line(0, 0x99);
    g_track_walked = 1;
    reset_counters();
    yhx_sync_begin(T, nt, O, no);
    CHECK(ddr_eq(0, 64), "even 64B half cleaned");
#if YHX_SYNC_MODE == YHX_SYNC_KV
    CHECK(g_walked[1], "odd-half candidate sharing 128B line with cached tensor must be walked");
#endif
    yhx_sync_end(T, nt, O, no);
    g_track_walked = 0;

    yhx_sync_session(-1);
}

/* R9 (round 40): a batch that never reaches yhx_sync_end(), started while K is ALREADY known. R8 clears the known
 * ranges first, so it cannot see them survive. K is used through the cache in the abandoned batch, then by DMA. */
static void test_r9_abandoned_batch_with_known_kv(void) {
    mem_reset();
    yhx_sync_session(1);
    clear();
    uint32_t k = flat(0, 128 * 1024, 0), x = flat(256 * 1024, 4096, 0), ids = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k, x, ids);
    for (int i = 0; i < 2; i++) { yhx_sync_begin(T, nt, O, no); yhx_sync_end(T, nt, O, no); }

    clear();
    k = flat(0, 128 * 1024, 0); x = flat(256 * 1024, 4096, 0);
    op_add(x, x, k);
    yhx_sync_begin(T, nt, O, no);
    dirty_line(10, 0xDE); /* no yhx_sync_end() */

    clear();
    k = flat(0, 128 * 1024, 0); x = flat(256 * 1024, 4096, 0); ids = flat(256 * 1024 + 8192, 64, 0);
    set_rows(k, x, ids);
    yhx_sync_begin(T, nt, O, no);
    CHECK(!valid[10] && ddr_eq(10 * LINE, LINE), "a dirty KV line of an abandoned batch must not survive the next begin");
    yhx_sync_end(T, nt, O, no);
    yhx_sync_session(-1);
}

int main(void) {
    printf("regressions mode %d (%s)\n", YHX_SYNC_MODE, YHX_SYNC_MODE == 1 ? "merge" : "kv");
    test_r1_line0_fallback();
    test_r2_remap_protocol();
    test_r3_cross_batch_weight_alias();
    test_r4_mdev_and_fence_clear_known();
    test_r5_set_rows_alias_mismatch();
    test_r6_conflicted_candidate_not_published();
    test_r7_stat_base_weights();
    test_r8_lifecycle_and_cfg();
    test_r9_abandoned_batch_with_known_kv();
    printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail != 0;
}
