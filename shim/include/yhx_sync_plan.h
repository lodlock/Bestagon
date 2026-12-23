/* SPDX-License-Identifier: MIT
 * EXPERIMENTAL (build-dsp.sh SYNC_EXP=merge|kv|kv-nar; merge is the v81 non-TD_TRACE default, the others are opt-in):
 * which cache lines yhx_flush_batch() has to clean and invalidate around one opbatch. Pure range arithmetic with no
 * Hexagon instructions, so host-test/run_sync_test.sh runs this same code on a desktop.
 *
 * Baseline (yhx_open.c): every byte of every non-weight tensor, plus weight tensors an op writes, before and after
 * the batch. The same memory is walked once per tensor descriptor that covers it.
 *
 * YHX_SYNC_MERGE  the same set of lines, each one once. Needs no assumption about who touched the memory.
 * YHX_SYNC_KV     MERGE, minus tensors that the batch reaches only through the listed DMA-only operands
 *                 (yhx_sync_dma_only). Needs one assumption: user-DMA descriptors with src_bypass/dst_bypass set
 *                 neither fill nor hit the DSP's caches. The kernels already depend on it inside a batch: SET_ROWS
 *                 writes the KV cache by DMA and FLASH_ATTN_EXT reads it back by DMA with no maintenance between.
 *                 The flush at the end of a batch covers what THIS batch may have cached; memory no batch ever
 *                 reached through the cache has nothing to write back or to invalidate.
 * YHX_SYNC_NAR    with KV: also the operands of a same-type CONCAT with the regular kernel (yhx_sync_dma_concat), so that the NAR's copies of
 *                 the KV cache are left out too. Needs the same assumption for DDR to DDR copies: probe/coh2 suite=copy, passed on one
 *                 SM8850/v81 phone. phone/NAR_SYNC_DESIGN.md.
 *
 * Anything unexpected makes yhx_sync_plan_build() return 0, and the caller runs the baseline and clears known state. */
#ifndef YHX_SYNC_PLAN_H
#define YHX_SYNC_PLAN_H
#include <stdint.h>
#include <string.h>
#include "htp-ops.h"

#define YHX_SYNC_FULL  0
#define YHX_SYNC_MERGE 1
#define YHX_SYNC_KV    2

#define YHX_SYNC_LINE     64u          /* step of yhx_clean_inv_range() */
#define YHX_SYNC_GUARD    2u           /* overlap is judged on 128-byte L2 lines: 2 steps */
#define YHX_SYNC_MAX_SET  512u         /* disjoint ranges */
#define YHX_SYNC_MAX_TENS 8256u        /* host limit: 2048 ops * 4 + 14 */
#define YHX_SYNC_MIN_SKIP (64u * 1024) /* smaller tensors are not worth a special case */

/* Half-open ranges in units of YHX_SYNC_LINE, sorted, disjoint and not touching. */
struct yhx_sync_rng { uint32_t lo, hi; };
struct yhx_sync_set { uint32_t n; struct yhx_sync_rng r[YHX_SYNC_MAX_SET]; };

struct yhx_sync_plan {
    struct yhx_sync_set sync;        /* walk these lines */
    struct yhx_sync_set cand;        /* lines of the DMA-only candidate tensors */
    struct yhx_sync_set publish;     /* non-conflicted DMA-only ranges safe to add to known at end */
    uint64_t            skipped;     /* lines of cand that sync leaves out */
    int                 clear_known; /* 1: drop g_known before/after this batch */
    uint8_t             role[YHX_SYNC_MAX_TENS];
};

/* First range whose end is above lo. */
static inline uint32_t yhx_sync_find(const struct yhx_sync_set *s, uint32_t lo) {
    uint32_t a = 0, b = s->n;
    while (a < b) {
        const uint32_t m = (a + b) / 2;
        if (s->r[m].hi > lo) b = m; else a = m + 1;
    }
    return a;
}
static inline int yhx_sync_overlaps(const struct yhx_sync_set *s, uint32_t lo, uint32_t hi) {
    const uint32_t i = yhx_sync_find(s, lo);
    return i < s->n && s->r[i].lo < hi;
}
static inline int yhx_sync_contains(const struct yhx_sync_set *s, uint32_t lo, uint32_t hi) {
    const uint32_t i = yhx_sync_find(s, lo);
    return i < s->n && s->r[i].lo <= lo && s->r[i].hi >= hi;
}
/* Union with [lo, hi); 0 when the set is full (it is then unchanged). */
static inline int yhx_sync_add(struct yhx_sync_set *s, uint32_t lo, uint32_t hi) {
    if (lo >= hi) return 1;
    uint32_t i = yhx_sync_find(s, lo);
    if (i > 0 && s->r[i - 1].hi == lo) i--; /* touches the range before it */
    uint32_t j = i;
    while (j < s->n && s->r[j].lo <= hi) {
        if (s->r[j].lo < lo) lo = s->r[j].lo;
        if (s->r[j].hi > hi) hi = s->r[j].hi;
        j++;
    }
    if (i == j) {
        if (s->n >= YHX_SYNC_MAX_SET) return 0;
        memmove(&s->r[i + 1], &s->r[i], (s->n - i) * sizeof(s->r[0]));
        s->n++;
    } else if (j > i + 1) {
        memmove(&s->r[i + 1], &s->r[j], (s->n - j) * sizeof(s->r[0]));
        s->n -= j - i - 1;
    }
    s->r[i].lo = lo;
    s->r[i].hi = hi;
    return 1;
}
static inline uint64_t yhx_sync_lines(const struct yhx_sync_set *s) {
    uint64_t n = 0;
    for (uint32_t i = 0; i < s->n; i++) n += s->r[i].hi - s->r[i].lo;
    return n;
}

/* 1: *lo..*hi are the lines yhx_clean_inv_range() would walk. 0: nothing to walk (null or empty).
 * -1: line-0 non-null address (avoid r.lo*64 == 0 hitting !addr in yhx_cache.h), outside 32-bit space,
 * or past its end; caller runs the byte walk baseline. */
static inline int yhx_sync_tensor_lines(const struct htp_tensor *t, uint32_t *lo, uint32_t *hi) {
    if (!t->data || !t->size) return 0;
    if (t->data < YHX_SYNC_LINE) return -1;
    if (t->data >> 32) return -1;
    const uint64_t end = t->data + t->size;
    if (end > ((uint64_t) 1 << 32) - YHX_SYNC_LINE) return -1;
    *lo = (uint32_t) (t->data / YHX_SYNC_LINE);
    *hi = (uint32_t) ((end + YHX_SYNC_LINE - 1) / YHX_SYNC_LINE);
    return 1;
}

/* Operands the kernels reach only through bypass DMA (or not at all). Checked against the kernel source by
 * host-test/sync/audit_dma_only.py; re-check on every ggml update.
 *   SET_ROWS        dst: written by set_rows_push_out; src[2] is ggml's alias of dst and is never read
 *                   (yhx_sync_plan_build also verifies src[2] == dst[0] in KV mode)
 *   FLASH_ATTN_EXT  src[1] = K, src[2] = V: read into VTCM by dma_queue_push */
static inline int yhx_sync_dma_only(uint32_t opcode, int is_dst, uint32_t idx) {
    if (opcode == HTP_OP_SET_ROWS)       return is_dst ? idx == 0 : idx == 2;
    if (opcode == HTP_OP_FLASH_ATTN_EXT) return !is_dst && (idx == 1 || idx == 2);
    return 0;
}

#ifdef YHX_SYNC_NAR
/* Same-type CONCAT with the regular kernel: concat_regular_side() is one DDR to DDR bypass DMA copy per source. The kernel type is the first byte of
 * the parameters that the DSP dispatches on. Any other kernel, and mixed types, stay cached operands. Checked by host-test/sync/audit_concat_dma.py. */
static inline int yhx_sync_dma_concat(const struct htp_op_desc *o, const struct htp_tensor *tens, uint32_t n_tens) {
    if (o->opcode != HTP_OP_CONCAT || (o->kernel_params[0] & 0xff) != 1 /* HTP_CONCAT_KERNEL_REGULAR */) return 0;
    if (o->src[0] >= n_tens || o->src[1] >= n_tens || o->dst[0] >= n_tens) return 0;
    return tens[o->src[0]].type == tens[o->dst[0]].type && tens[o->src[1]].type == tens[o->dst[0]].type;
}
#define YHX_SYNC_DMA(o, is_dst, j) (yhx_sync_dma_only((o)->opcode, is_dst, j) || ((j) < ((is_dst) ? 1u : 2u) && yhx_sync_dma_concat(o, tens, n_tens)))
#else
#define YHX_SYNC_DMA(o, is_dst, j) yhx_sync_dma_only((o)->opcode, is_dst, j)
#endif

#define YHX_ROLE_DMA          1u
#define YHX_ROLE_OTHER        2u
#define YHX_ROLE_OUT          4u
#define YHX_ROLE_CAND         8u
#define YHX_ROLE_SKIP        16u
#define YHX_ROLE_CONFLICT    32u
#define YHX_ROLE_FORCE_SYNC  64u

/* known: ranges that have had a complete baseline/merge sync since they were mapped (only those may be left out).
 * Returns 1 with p->sync filled, or 0: run the baseline (and clear known). */
static inline int yhx_sync_plan_build(struct yhx_sync_plan *p, int mode, const struct yhx_sync_set *known,
                                      const struct htp_tensor *tens, uint32_t n_tens,
                                      const struct htp_op_desc *ops, uint32_t n_ops) {
    p->sync.n = p->cand.n = p->publish.n = 0;
    p->skipped = 0;
    p->clear_known = 0;
    if (n_tens > YHX_SYNC_MAX_TENS) return 0;
    memset(p->role, 0, n_tens);
    int kv = mode == YHX_SYNC_KV && known;
    for (uint32_t i = 0; i < n_ops; i++) {
        if (ops[i].opcode == HTP_OP_MDEV_GROUP) {
            kv = 0; /* other DSP sessions touch these buffers too */
            p->clear_known = 1;
        }
        if (ops[i].opcode == HTP_OP_SET_ROWS && mode == YHX_SYNC_KV &&
            ops[i].src[2] != 0xffff && ops[i].src[2] != ops[i].dst[0]) {
            p->clear_known = 1;
            return 0; /* required SET_ROWS src[2] == dst[0] alias not established */
        }
        for (uint32_t j = 0; j < HTP_OP_MAX_INPUTS; j++) {
            const uint16_t s = ops[i].src[j];
            if (s == 0xffff) continue;
            if (s >= n_tens) return 0;
            p->role[s] |= YHX_SYNC_DMA(&ops[i], 0, j) ? YHX_ROLE_DMA : YHX_ROLE_OTHER;
        }
        for (uint32_t j = 0; j < HTP_OP_MAX_OUTPUTS; j++) {
            const uint16_t d = ops[i].dst[j];
            if (d == 0xffff) continue;
            if (d >= n_tens) return 0;
            p->role[d] |= YHX_ROLE_OUT | (YHX_SYNC_DMA(&ops[i], 1, j) ? YHX_ROLE_DMA : YHX_ROLE_OTHER);
        }
    }
    uint32_t lo, hi;
    if (kv) {
        for (uint32_t t = 0; t < n_tens; t++) {
            if (tens[t].flags & HTP_TENSOR_FENCE) {
                kv = 0;
                p->clear_known = 1;
            }
            const int k = yhx_sync_tensor_lines(&tens[t], &lo, &hi);
            if (k < 0) return 0;
            if (k == 0) continue;
            /* A read-only weight overlapping known memory may load clean cache lines without normal maintenance.
             * Force-sync its range on both edges and drop known state for safety across batches. */
            if ((tens[t].flags & HTP_TENSOR_WEIGHT) && !(p->role[t] & YHX_ROLE_OUT) && known->n) {
                const uint32_t gl = lo & ~(YHX_SYNC_GUARD - 1);
                const uint32_t gh = (hi + YHX_SYNC_GUARD - 1) & ~(YHX_SYNC_GUARD - 1);
                if (yhx_sync_overlaps(known, gl, gh)) {
                    p->role[t] |= YHX_ROLE_FORCE_SYNC;
                    p->clear_known = 1;
                    kv = 0;
                }
            }
            if (!kv) continue;
            if ((p->role[t] & (YHX_ROLE_DMA | YHX_ROLE_OTHER)) != YHX_ROLE_DMA) continue;
            if ((tens[t].flags & (HTP_TENSOR_WEIGHT | HTP_TENSOR_TILED)) || tens[t].size < YHX_SYNC_MIN_SKIP) continue;
            if (!yhx_sync_add(&p->cand, lo, hi)) continue; /* set full: this tensor is synced */
            p->role[t] |= YHX_ROLE_CAND;
            if (yhx_sync_contains(known, lo, hi)) p->role[t] |= YHX_ROLE_SKIP;
        }
    }
    if (kv && p->cand.n) {
        /* A candidate that shares even one 128-byte L2 line with a non-candidate tensor is synced whole and not published. */
        for (uint32_t t = 0; t < n_tens; t++) {
            if ((p->role[t] & YHX_ROLE_CAND) || yhx_sync_tensor_lines(&tens[t], &lo, &hi) != 1) continue;
            lo &= ~(YHX_SYNC_GUARD - 1);
            hi = (hi + YHX_SYNC_GUARD - 1) & ~(YHX_SYNC_GUARD - 1);
            if (!yhx_sync_overlaps(&p->cand, lo, hi)) continue;
            for (uint32_t c = 0; c < n_tens; c++) {
                uint32_t cl, ch;
                if ((p->role[c] & YHX_ROLE_CAND) && yhx_sync_tensor_lines(&tens[c], &cl, &ch) == 1 && cl < hi && lo < ch) {
                    p->role[c] &= (uint8_t) ~YHX_ROLE_SKIP;
                    p->role[c] |= YHX_ROLE_CONFLICT;
                }
            }
        }
    }
    for (uint32_t t = 0; t < n_tens; t++) {
        const int want = !(tens[t].flags & HTP_TENSOR_WEIGHT) || (p->role[t] & (YHX_ROLE_OUT | YHX_ROLE_FORCE_SYNC));
        if (!want) continue;
        const int k = yhx_sync_tensor_lines(&tens[t], &lo, &hi);
        if (k < 0) return 0;
        if (k == 0 || (kv && (p->role[t] & YHX_ROLE_SKIP))) continue;
        if (!yhx_sync_add(&p->sync, lo, hi)) return 0;
    }
    if (kv) {
        for (uint32_t t = 0; t < n_tens; t++) {
            if ((p->role[t] & (YHX_ROLE_CAND | YHX_ROLE_CONFLICT)) != YHX_ROLE_CAND) continue;
            if (yhx_sync_tensor_lines(&tens[t], &lo, &hi) == 1) {
                if (!yhx_sync_add(&p->publish, lo, hi)) break;
            }
        }
        uint64_t both = 0; /* candidate lines that are walked anyway */
        for (uint32_t i = 0, j = 0; i < p->cand.n && j < p->sync.n;) {
            const struct yhx_sync_rng *a = &p->cand.r[i], *b = &p->sync.r[j];
            const uint32_t l = a->lo > b->lo ? a->lo : b->lo, h = a->hi < b->hi ? a->hi : b->hi;
            if (l < h) both += h - l;
            if (a->hi < b->hi) i++; else j++;
        }
        p->skipped = yhx_sync_lines(&p->cand) - both;
    } else {
        p->cand.n = 0;
        p->publish.n = 0;
    }
    return 1;
}
#endif
