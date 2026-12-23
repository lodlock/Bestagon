/* SPDX-License-Identifier: MIT
 * EXPERIMENTAL (build-dsp.sh SYNC_EXP=merge|kv). Runs the plan of yhx_sync_plan.h, or the baseline
 * yhx_flush_batch() whenever the plan does not apply:
 *   - more than one session in this process (static state, and another session's cached accesses are unknown);
 *   - batches run from a dspqueue callback (YHX_SYNC_CALLBACK), for themselves and for a session next to them;
 *   - a mapping operation (htp_mmap/htp_munmap) is in progress or occurred during the batch;
 *   - yhx_sync_plan_build() refused the batch.
 *
 * Lock-free epoch/in-progress protocol avoids holding locks across blocking FastRPC/QuRT calls while preventing
 * stale g_known state, concurrent remap races, obsolete-epoch publishing, and 2->1 session stale-epoch windows. */
#include <stdatomic.h>
#include <stdint.h>
#include <HAP_farf.h>
#include <HAP_perf.h>
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"

#ifndef YHX_SYNC_MODE
#error "YHX_SYNC_MODE: 1 = merge, 2 = kv (build-dsp.sh SYNC_EXP)"
#endif

static atomic_int  g_sessions;
static atomic_uint g_remaps;
static atomic_uint g_epoch = 1;

/* Accessed only by the batch thread when g_sessions == 1 and g_remaps == 0 (epoch guards transitions). */
static struct yhx_sync_plan g_plan;
static struct yhx_sync_set  g_known;
static unsigned             g_known_epoch, g_batch_epoch;
static int                  g_planned;
struct yhx_sync_stats       g_yhx_sync_stats;

#ifdef YHX_SYNC_STATS
#define STAT(x) do { x; } while (0)
static void stat_base(int edge, const struct htp_tensor *tens, uint32_t n_tens,
                      const struct htp_op_desc *ops, uint32_t n_ops) {
    for (uint32_t i = 0; i < n_tens; i++) {
        uint32_t lo, hi;
        if ((tens[i].flags & HTP_TENSOR_WEIGHT) || yhx_sync_tensor_lines(&tens[i], &lo, &hi) != 1) continue;
        g_yhx_sync_stats.base_calls[edge]++;
        g_yhx_sync_stats.base_steps[edge] += hi - lo;
    }
    for (uint32_t i = 0; i < n_ops; i++) {
        for (uint32_t j = 0; j < HTP_OP_MAX_OUTPUTS; j++) {
            const uint16_t d = ops[i].dst[j];
            uint32_t lo, hi;
            if (d != 0xffff && d < n_tens && (tens[d].flags & HTP_TENSOR_WEIGHT) &&
                yhx_sync_tensor_lines(&tens[d], &lo, &hi) == 1) {
                g_yhx_sync_stats.base_calls[edge]++;
                g_yhx_sync_stats.base_steps[edge] += hi - lo;
            }
        }
    }
}
static void stat_print(const char *why) {
    const struct yhx_sync_stats *s = &g_yhx_sync_stats;
    FARF(ALWAYS, "yhx-sync %s: mode %d batches %llu fallbacks %llu base-calls %llu/%llu base-steps %llu/%llu", why, YHX_SYNC_MODE,
         s->batches, s->fallbacks, s->base_calls[0], s->base_calls[1], s->base_steps[0], s->base_steps[1]);
    FARF(ALWAYS, "yhx-sync %s: calls %llu/%llu steps %llu/%llu skipped %llu/%llu us %llu/%llu", why, s->calls[0], s->calls[1],
         s->steps[0], s->steps[1], s->skipped[0], s->skipped[1], HAP_perf_qtimer_count_to_us(s->ticks[0]),
         HAP_perf_qtimer_count_to_us(s->ticks[1]));
}
#else
#define STAT(x) do {} while (0)
#endif

void yhx_sync_session(int delta) {
#ifdef YHX_SYNC_STATS
    if (delta == -1) stat_print("stop"); /* not after every callback */
#endif
    /* Bump epoch BEFORE changing session count so a surviving session never observes g_sessions == 1
     * with an obsolete epoch during a 2->1 transition. */
    atomic_fetch_add_explicit(&g_epoch, 1, memory_order_acq_rel);
    atomic_fetch_add_explicit(&g_sessions, delta, memory_order_acq_rel);
}

void yhx_sync_remap_begin(void) {
    /* Mark remap active before bumping epoch: prevents new planning while mapping changes are in flight. */
    atomic_fetch_add_explicit(&g_remaps, 1, memory_order_acq_rel);
    atomic_fetch_add_explicit(&g_epoch, 1, memory_order_acq_rel);
}

void yhx_sync_remap_end(void) {
    /* Bump epoch before clearing active count so no batch can observe g_remaps == 0 with a stale epoch. */
    atomic_fetch_add_explicit(&g_epoch, 1, memory_order_acq_rel);
    atomic_fetch_sub_explicit(&g_remaps, 1, memory_order_acq_rel);
}

void yhx_sync_remapped(void) {
    atomic_fetch_add_explicit(&g_epoch, 1, memory_order_acq_rel);
}

static void run_plan(int edge) {
    for (uint32_t i = 0; i < g_plan.sync.n; i++) {
        const struct yhx_sync_rng r = g_plan.sync.r[i];
        yhx_clean_inv_range((uintptr_t) r.lo * YHX_SYNC_LINE, (r.hi - r.lo) * YHX_SYNC_LINE);
    }
    yhx_cache_sync();
    (void) edge;
    STAT(g_yhx_sync_stats.calls[edge] += g_plan.sync.n; g_yhx_sync_stats.steps[edge] += yhx_sync_lines(&g_plan.sync);
         g_yhx_sync_stats.skipped[edge] += g_plan.skipped);
}

void yhx_sync_begin(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops) {
    STAT(g_yhx_sync_stats.batches++; stat_base(0, tens, n_tens, ops, n_ops); g_yhx_sync_stats.ticks[0] -= HAP_perf_get_qtimer_count());
    const unsigned e1 = atomic_load_explicit(&g_epoch, memory_order_acquire);
    const int single = atomic_load_explicit(&g_sessions, memory_order_acquire) == 1;
    const int remapping = atomic_load_explicit(&g_remaps, memory_order_acquire) != 0;
    const unsigned e2 = atomic_load_explicit(&g_epoch, memory_order_acquire);
    int planned = 0;
    if (single && !remapping && e1 == e2) {
        /* Still set: the previous planned batch never reached yhx_sync_end(), so its cached lines may be left over. */
        const int abandoned = YHX_SYNC_MODE == YHX_SYNC_KV && g_planned;
        g_planned = 0;
        g_batch_epoch = e1;
        if (g_known_epoch != g_batch_epoch || abandoned) {
            g_known.n     = 0;
            g_known_epoch = g_batch_epoch;
        }
        planned = yhx_sync_plan_build(&g_plan, YHX_SYNC_MODE, &g_known, tens, n_tens, ops, n_ops);
        if (planned && g_plan.clear_known) {
            g_known.n = 0;
        }
        if (!planned) {
            g_known.n = 0;
        }
        g_planned = planned;
    } else if (single) {
        g_planned = 0;
        g_known.n = 0;
        g_known_epoch = 0;
    }
    if (planned) {
        run_plan(0);
    } else {
        yhx_flush_batch(tens, n_tens, ops, n_ops);
        STAT(g_yhx_sync_stats.fallbacks++);
    }
    STAT(g_yhx_sync_stats.ticks[0] += HAP_perf_get_qtimer_count());
}

void yhx_sync_end(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops) {
    STAT(stat_base(1, tens, n_tens, ops, n_ops); g_yhx_sync_stats.ticks[1] -= HAP_perf_get_qtimer_count());
    const int single = atomic_load_explicit(&g_sessions, memory_order_acquire) == 1;
    const int remapping = atomic_load_explicit(&g_remaps, memory_order_acquire) != 0;
    const unsigned cur_epoch = atomic_load_explicit(&g_epoch, memory_order_acquire);
    if (single && !remapping && g_planned && cur_epoch == g_batch_epoch) {
        run_plan(1);
        if (g_plan.clear_known) {
            g_known.n = 0;
        } else {
            /* Publish only non-conflicted DMA-only ranges whose lines were synced in full (or already known). */
            for (uint32_t i = 0; i < g_plan.publish.n; i++) {
                if (!yhx_sync_add(&g_known, g_plan.publish.r[i].lo, g_plan.publish.r[i].hi)) break;
            }
        }
        g_planned = 0;
    } else {
        yhx_flush_batch(tens, n_tens, ops, n_ops);
        if (single) {
            g_known.n = 0;
            g_known_epoch = 0;
            g_planned = 0;
        }
    }
    STAT(g_yhx_sync_stats.ticks[1] += HAP_perf_get_qtimer_count());
#ifdef YHX_SYNC_STATS
    if (g_yhx_sync_stats.batches % 256 == 0) stat_print("run");
#endif
}
