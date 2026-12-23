/* SPDX-License-Identifier: MIT
 * Wire protocol of coh2, the expanded DMA / HVX / HMX coherency probe (coh2_host.c, coh2_skel.c). */
#ifndef COH2_PROTO_H
#define COH2_PROTO_H
#include <stdint.h>
#include "../yhx_proto.h" /* scalars, yhx_coh_word() */

#define COH2_VERSION 2u
#define COH2_M_RUN 2 /* in[0] = coh2_args, out[0] = coh2_result; methods 0 and 1 are open and close */

enum coh2_op {
    COH2_START = 1,     /* power vote, VTCM, dma queues, dma_proxy thread, and the load asked for by flags */
    COH2_STOP = 2,      /* everything back in reverse order; the result has the counts of the load */
    COH2_MAP = 3, COH2_UNMAP = 4,
    COH2_LOAD = 5,      /* cached read of the window, compared */
    COH2_STORE = 6,     /* cached write of the window; leaves dirty lines unless COH2_MAINTAIN */
    COH2_CLEAN = 7,     /* clean + invalidate the window */
    COH2_DMA_READ = 8,  /* whole buffer -> VTCM, compared there. No cache maintenance */
    COH2_DMA_WRITE = 9, /* pattern in VTCM -> whole buffer. No cache maintenance */
    /* The copy suite: D = CONCAT(view of A, N), DDR to DDR by the dma_cpy_sametype_sameshape_range() of ggml's dma-copy.h. No cache maintenance in any of
     * them unless COH2_MAINTAIN says so. seed is the pattern of A's view, seed2 that of N. */
    COH2_COPY = 10,       /* the two copies, each waited for, as concat_regular_side() does */
    COH2_COPY_CHECK = 11, /* D -> VTCM by DMA, compared there */
    COH2_COPY_LOAD = 12,  /* cached read of D (or of the window in it), compared */
    COH2_DMA_ROWS = 13,   /* pattern in VTCM -> the view of A: what SET_ROWS does to the KV cache */
};
#define COH2_HVX 1u      /* START: threads that hold an HVX context and run vector loads and stores on cached memory */
#define COH2_HMX 2u      /* START: a thread that holds the HMX lock and repeats an FP16 tile product with a known answer */
#define COH2_STRIDED 4u  /* DMA: 256-byte rows 2 KiB apart (the shape of a KV access), else contiguous */
#define COH2_PROXY 8u    /* DMA: through ggml's dma_proxy thread, else a chain linked with dmlink on this thread's queue */
#define COH2_MAINTAIN 16u /* LOAD: clean + invalidate first; STORE: after */
#define COH2_VECTOR 32u  /* LOAD, STORE, COPY_LOAD: with HVX instructions */
#define COH2_READERS 64u /* COPY: another thread keeps loading all of A, N and D through the cache meanwhile */
#define COH2_DROP 128u   /* COPY: leaves out the last row, a planted fault that the checks must report */

/* A: heads x S rows of ba bytes, of which the first ra per head are the view (the KV cache). N: heads x rb rows of bb bytes. dim 1: N's rows go
 * behind A's (ba = bb); dim 0: each row of N behind the row of A (ra = rb). All bytes are multiples of 4. */
typedef struct { uint32_t dim, ba, bb, S, ra, rb, heads; } coh2_geo;
#define COH2_GAP 4096u /* unused bytes behind each region: nothing may change them */
typedef struct { uint32_t n, d, end, d_row, d_rows, d_words; } coh2_lay; /* byte offsets of N, D and the end; A is at 0 */
static inline uint32_t coh2_up(uint32_t v) { return (v + 4095u) & ~4095u; }
static inline coh2_lay coh2_layout(const coh2_geo *g) {
    coh2_lay l;
    l.d_row = g->dim ? g->ba : g->ba + g->bb;
    l.d_rows = g->dim ? g->ra + g->rb : g->ra;
    l.n = coh2_up(g->ba * g->S * g->heads) + COH2_GAP;
    l.d = l.n + coh2_up(g->bb * g->rb * g->heads) + COH2_GAP;
    l.end = l.d + coh2_up(l.d_row * l.d_rows * g->heads) + COH2_GAP;
    l.d_words = l.d_row * l.d_rows * g->heads / 4;
    return l;
}
/* What row "row" of D must hold. */
static inline void coh2_d_row(const coh2_geo *g, const coh2_lay *l, uint32_t row, uint32_t sa, uint32_t sn, uint32_t *out) {
    const uint32_t h = row / l->d_rows, r = row % l->d_rows, wa = g->ba / 4, wb = g->bb / 4;
    uint32_t k = 0;
    if (!g->dim || r < g->ra) for (uint32_t w = 0; w < wa; w++) out[k++] = yhx_coh_word((h * g->S + r) * wa + w, sa);
    if (!g->dim || r >= g->ra) for (uint32_t w = 0; w < wb; w++) out[k++] = yhx_coh_word(l->n / 4 + (h * g->rb + (g->dim ? r - g->ra : r)) * wb + w, sn);
}
#define COH2_ROW_MAX 4096u

#define COH2_NHVX 3
#define COH2_STUCK (-70) /* a transfer did not finish in time: nothing is freed or unmapped after that, end the process */
typedef struct { int32_t fd; uint32_t len, op, seed, flags, win_off, win_len, seed2; coh2_geo geo; } coh2_args; /* win_len 0: whole buffer */
typedef struct {
    int32_t rc;
    uint32_t words, mismatches, first_bad;
    uint32_t chain;     /* DMA: most descriptors queued at once */
    uint32_t in_flight; /* DMA: chunks where the last descriptor was not done yet when it had been queued */
    uint32_t hvx_moved, hmx_moved; /* DMA: rounds of the load that finished while the transfers ran */
    uint32_t readers_moved; /* COPY with COH2_READERS: lines read while the copies ran */
    uint32_t maintain_us;
    /* STOP */
    uint32_t hvx_locked, hvx_rounds, hvx_bad;
    int32_t power_rc, hmx_lock_rc, hmx_unlock_rc, release_rc;
    uint32_t hmx_active, hmx_rounds, hmx_bad;
    uint32_t vtcm_size, version, left; /* left: descriptors still queued at STOP, must be 0 */
} coh2_result;
#define COH2_NOT_CALLED 0x7fffffff
#endif
