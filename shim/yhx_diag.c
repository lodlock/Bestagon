/* SPDX-License-Identifier: MIT
 * DIAGNOSTIC ONLY, see yhx_diag.h. Runs on the batch thread. Nothing is unmapped, no thread is stopped: a faulted batch
 * goes through the drain that every batch goes through, plus the main thread's own DMA queue. */
#include <string.h>
#include <HAP_farf.h>
#include "htp-ctx.h"
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_diag.h"
#include "yhx_open.h"

#ifdef YHX_FAULT_INJECT
#define CAN_FAULT YHX_DIAG_CAN_FAULT
#define DN 4u
#define DLEN 16384u
static uint8_t g_src[DN][DLEN] __attribute__((aligned(128)));
static uint8_t g_dst[2 * DN][DLEN] __attribute__((aligned(128)));
static uint32_t g_salt;
static uint8_t pat(uint32_t c, uint32_t i) { return (uint8_t) (i * 131u + (i >> 8) * 17u + c * 29u + g_salt); }

static void start_dma(struct yhx_diag_batch *b, struct htp_context *ctx) {
    g_salt++;
    for (uint32_t c = 0; c < DN; c++) for (uint32_t i = 0; i < DLEN; i++) g_src[c][i] = pat(c, i);
    memset(g_dst, 0x5a, sizeof g_dst);
    yhx_clean_inv_range((uintptr_t) g_src, sizeof g_src); /* the DMA bypasses the cache */
    yhx_clean_inv_range((uintptr_t) g_dst, sizeof g_dst);
    yhx_cache_sync();
    dma_queue_t q = ctx->dma[0]; /* the batch thread's own queue; the proxy's producer is this thread too */
    for (uint32_t c = 0; c < DN; c++) {
        if (!dma_queue_push(q, dma_make_data((uintptr_t) g_dst[c], (uintptr_t) g_src[c]), DLEN, DLEN, DLEN, 1)) b->bad++;
        if (!dma_proxy_push(ctx->dma_proxy, dma_make_data((uintptr_t) g_dst[DN + c], (uintptr_t) g_src[c]), 512, 512, 512, DLEN / 512)) b->bad++;
    }
    b->outstanding = dma_queue_depth(q) + (dma_proxy_empty(ctx->dma_proxy) ? 0 : DN);
}
#else
#define CAN_FAULT 0u
#endif

void yhx_diag_begin(struct yhx_diag_batch *b, struct htp_opbatch_req *req, const struct htp_context *ctx) {
    memset(b, 0, sizeof *b);
    b->trace  = ctx->profiler == HTP_PROF_TRACE;
    b->before = g_yhx_sync_stats;
    if (b->trace || (req->n_traces & 0xffff0000u) != YHX_DIAG_MAGIC) return;
#ifdef YHX_FAULT_INJECT
    b->kind = (req->n_traces >> 12) & 0xfu;
    b->op   = req->n_traces & 0xfffu;
    if (b->op >= req->n_ops) b->op = req->n_ops / 2;
#endif
    req->n_traces = 0;
}

int yhx_diag_op(struct yhx_diag_batch *b, struct htp_context *ctx, uint32_t i, uint32_t opcode) {
    (void) ctx;
    if (b->kind == YHX_FAULT_NONE || i != b->op) return 0;
    b->faulted = 1;
    b->opcode  = opcode;
#ifdef YHX_FAULT_INJECT
    if (b->kind == YHX_FAULT_STOP_DMA) start_dma(b, ctx);
#endif
    FARF(ALWAYS, "yhx-diag: fault %u at op %u (opcode %u)", (unsigned) b->kind, (unsigned) i, (unsigned) opcode);
    return b->kind == YHX_FAULT_OP_ERROR ? 1 : 2;
}

int yhx_diag_drained(struct yhx_diag_batch *b, struct htp_context *ctx, const struct htp_tensor *tens, uint32_t n_tens,
                     const struct htp_op_desc *ops, uint32_t n_ops) {
#ifdef YHX_FAULT_INJECT
    if (b->faulted) dma_queue_flush(ctx->dma[0]); /* process_opbatch() has flushed the proxy and stopped the workers */
    if (b->faulted && b->kind == YHX_FAULT_STOP_DMA)
        for (uint32_t c = 0; c < 2 * DN; c++) for (uint32_t i = 0; i < DLEN; i++) b->bad += g_dst[c][i] != pat(c % DN, i);
#endif
    for (uint32_t t = 0; t < ctx->n_threads; t++) b->left += dma_queue_depth(ctx->dma[t]);
    b->left += !dma_proxy_empty(ctx->dma_proxy);
    b->left += ctx->hmx_queue && !hmx_queue_empty(ctx->hmx_queue);
    if (!b->faulted || b->kind != YHX_FAULT_ABANDON) return 0;
    yhx_flush_batch(tens, n_tens, ops, n_ops);
    return 1;
}

static uint32_t sat16(uint64_t v) { return v > 0xffffu ? 0xffffu : (uint32_t) v; }
void yhx_diag_report(const struct yhx_diag_batch *b, struct htp_opbatch_rsp *rsp) {
    const struct yhx_sync_stats *n = &g_yhx_sync_stats, *o = &b->before;
    uint32_t *w = rsp->n_traces;
    _Static_assert(sizeof rsp->n_traces >= YHX_DIAG_WORDS * 4, "response words");
    if (b->trace) return;
    w[0] = YHX_DIAG_MAGIC | YHX_DIAG_COUNTERS | CAN_FAULT | (b->faulted ? YHX_DIAG_FAULTED | b->kind << 12 : 0);
    w[1] = sat16(n->calls[0] - o->calls[0]) << 16 | sat16(n->calls[1] - o->calls[1]);
    w[2] = (uint32_t) (n->steps[0] - o->steps[0]);
    w[3] = (uint32_t) (n->steps[1] - o->steps[1]);
    w[4] = (uint32_t) (n->skipped[0] - o->skipped[0]);
    w[5] = (uint32_t) (n->skipped[1] - o->skipped[1]);
    w[6] = (uint32_t) (n->fallbacks - o->fallbacks);
    w[7] = b->op << 16 | (b->opcode & 0xffffu);
    w[8] = sat16(b->outstanding) << 16 | sat16(b->left);
    w[9] = b->bad;
    if (!b->faulted) w[7] = 0;
}
