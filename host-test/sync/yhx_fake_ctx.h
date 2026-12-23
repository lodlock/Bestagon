/* SPDX-License-Identifier: MIT
 * Stand-in for ggml-hexagon's htp-ctx.h (run_sync_test.sh and diag/build_driver.sh copy it to inc/htp-ctx.h) so that the real
 * process_opbatch() from the patched main.c and the real shim/yhx_diag.c run inside fake_dsp.c. Ops are not computed.
 * DMA is modelled as late as it can be: a copy happens only when its descriptor is popped or flushed. */
#ifndef YHX_FAKE_CTX_H
#define YHX_FAKE_CTX_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "dspqueue.h"
#include "htp-ops.h"

typedef struct { uint64_t dst, src; } dma_data;
static inline dma_data dma_make_data(uint64_t d, uint64_t s) { return (dma_data) { d, s }; }
typedef struct fake_dma { struct { dma_data d; size_t ds, ss, row, rows; } e[16]; uint32_t w, r; } *dma_queue_t, *dma_proxy_t;
static inline bool dma_queue_push(dma_queue_t q, dma_data d, size_t ds, size_t ss, size_t row, size_t rows) {
    if (q->w - q->r == 16) return false;
    q->e[q->w % 16].d = d; q->e[q->w % 16].ds = ds; q->e[q->w % 16].ss = ss; q->e[q->w % 16].row = row; q->e[q->w++ % 16].rows = rows;
    return true;
}
static inline uint32_t dma_queue_depth(dma_queue_t q) { return q->w - q->r; }
static inline void dma_queue_flush(dma_queue_t q) {
    for (; q->r != q->w; q->r++)
        for (size_t i = 0; i < q->e[q->r % 16].rows; i++)
            memcpy((char *) (uintptr_t) q->e[q->r % 16].d.dst + i * q->e[q->r % 16].ds, (char *) (uintptr_t) q->e[q->r % 16].d.src + i * q->e[q->r % 16].ss, q->e[q->r % 16].row);
}
#define dma_proxy_push  dma_queue_push
#define dma_proxy_flush dma_queue_flush
#define dma_proxy_empty(p) (dma_queue_depth(p) == 0)

typedef void *hmx_queue_t;
#define hmx_queue_empty(q) 1
#define hmx_queue_wakeup(q) ((void) 0)
#define hmx_queue_suspend(q) ((void) 0)
#define hmx_queue_flush(q) ((void) 0)
#define hmx_queue_take_error(q) 0
struct htp_ops_context { struct htp_context *ctx; int status; };
struct fake_trace { void *events; uint32_t max_events, count; };
struct htp_context {
    dspqueue_t dsp_queue;
    struct { int fd; uintptr_t base; } shm;
    uint32_t n_threads, profiler, footprint;
    struct fake_trace trace[HTP_OP_MAX_NTHREADS];
    struct htp_ops_context octx;
    void *hvx_queue;
    hmx_queue_t hmx_queue;
    dma_queue_t dma[HTP_OP_MAX_NTHREADS];
    dma_proxy_t dma_proxy;
};
#endif
