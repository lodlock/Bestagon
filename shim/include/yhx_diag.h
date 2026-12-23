/* SPDX-License-Identifier: MIT
 * DIAGNOSTIC ONLY (build-dsp.sh DIAG=1 or FAULT_INJECT=1, and hosts built with ggml-hexagon-diag-host.patch: diag/). Never
 * part of an ordinary library or app. Carries per-batch cache counters to the host, and in FAULT_INJECT builds stops one
 * batch part way through at a chosen op, then lets it drain in order and answer with an error.
 *
 * No structure changes size: the words travel in n_traces of the request and the response, which is only used when
 * GGML_HEXAGON_PROFILE=3 (then nothing here is active). An ordinary DSP library answers zeros, and the host arms a fault
 * only after it has seen a response that says the library can inject one. */
#ifndef YHX_DIAG_H
#define YHX_DIAG_H
#include <stdint.h>

#define YHX_DIAG_MAGIC   0xD1A60000u
#define YHX_DIAG_WORDS   10 /* = HTP_OP_MAX_NTHREADS */
#define YHX_DIAG_COUNTERS 1u /* w[0] bits */
#define YHX_DIAG_CAN_FAULT 2u
#define YHX_DIAG_FAULTED 0x100u

/* What happens at the chosen op. All of them answer HTP_STATUS_INTERNAL_ERR after the queues have drained. */
enum yhx_fault_kind {
    YHX_FAULT_NONE = 0,
    YHX_FAULT_OP_ERROR = 1, /* the op fails without running, the rest of the batch runs (what a failing kernel does) */
    YHX_FAULT_STOP = 2,     /* this op and all later ones are left out */
    YHX_FAULT_STOP_DMA = 3, /* as STOP, with DMA of our own still queued at that moment, direct and through dma_proxy */
    YHX_FAULT_ABANDON = 4   /* as STOP, and yhx_sync_end() is never called; the baseline walk replaces it, so that no dirty
                               line survives and only the bookkeeping is abandoned */
};
#define YHX_FAULT_OP_MIDDLE 0xfffu
/* n_traces of the request */
#define YHX_DIAG_ARM(kind, op) (YHX_DIAG_MAGIC | ((uint32_t) (kind) << 12) | ((uint32_t) (op) & 0xfffu))

/* n_traces of the response:
 *  0 YHX_DIAG_MAGIC | bits | kind << 12     1 walked ranges, start << 16 | end (each saturated)
 *  2,3 steps (64-byte dccleaninva) start, end   4,5 lines left out by the KV rule, start, end
 *  6 1 = the start fell back to the baseline (a fallback at the end shows as 0 ranges in word 1)
 *  7 faulted op index << 16 | opcode
 *  8 DMA descriptors outstanding when the fault struck << 16 | anything left after the drain (all queues; must be 0)
 *  9 wrong bytes in the DMA of STOP_DMA (must be 0) */

#ifdef YHX_DIAG /* DSP side, called from process_opbatch() */
#include "yhx_sync.h"
struct htp_context;
struct htp_tensor;
struct htp_op_desc;
struct htp_opbatch_req;
struct htp_opbatch_rsp;
struct yhx_diag_batch {
    uint32_t kind, op, faulted, opcode, outstanding, bad, left, trace;
    struct yhx_sync_stats before;
};
void yhx_diag_begin(struct yhx_diag_batch *b, struct htp_opbatch_req *req, const struct htp_context *ctx);
/* 0 = run the op, 1 = it fails, 2 = leave it and all later ones out */
int  yhx_diag_op(struct yhx_diag_batch *b, struct htp_context *ctx, uint32_t i, uint32_t opcode);
/* after the drain of process_opbatch(); 1 = skip yhx_sync_end() */
int  yhx_diag_drained(struct yhx_diag_batch *b, struct htp_context *ctx, const struct htp_tensor *tens, uint32_t n_tens,
                      const struct htp_op_desc *ops, uint32_t n_ops);
void yhx_diag_report(const struct yhx_diag_batch *b, struct htp_opbatch_rsp *rsp);
#endif

#ifdef YHX_DIAG_HOST /* host side, in ggml-hexagon.cpp */
#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t yhx_diag_arm; /* sent with the next batch, then cleared */
/* called for every response; true = this error was asked for: do not record it as a failure of the session */
typedef int (*yhx_diag_fn)(const uint32_t *w, uint32_t status, uint32_t n_ops, uint64_t seq);
extern yhx_diag_fn yhx_diag_cb;
#ifdef __cplusplus
}
#endif
#endif
#endif
