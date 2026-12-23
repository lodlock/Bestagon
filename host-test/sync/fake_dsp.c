/* SPDX-License-Identifier: MIT
 * Fake libcdsprpc.so that answers the host's opbatches without computing anything and counts the cache maintenance
 * the open DSP library would do for them. The host side is real (ggml-hexagon.cpp and yue2.cpp's graph code), and so
 * are yhx_flush_batch() and the experimental yhx_sync_begin/end, built with a counting yhx_cache.h.
 * Buffers get made-up 32-bit DSP addresses. Output tensors keep whatever the host left in them.
 * With -DOPBATCH_INC (the text of process_opbatch() from the diagnostic main.c) and shim/yhx_diag.c, batches go through that
 * function instead, so that fault injection and its answers can be tested; the BATCH lines are then left out. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "AEEStdErr.h"
#include "dspqueue.h"
#include "remote.h"
#include "rpcmem.h"
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"
#define EXPORT __attribute__((visibility("default")))

static struct buf { void *p; size_t size; uint32_t va; } g_buf[4096];
/* First free place in the 32-bit address space, with a gap after every mapping. */
static uint32_t va_place(size_t size) {
    uint64_t va = 0x01000000u;
    for (int again = 1; again;) {
        again = 0;
        for (int i = 100; i < 4096; i++) {
            const uint64_t end = (g_buf[i].va + g_buf[i].size + 0x1fffff) & ~(uint64_t) 0xfffff;
            if (g_buf[i].p && va < end && g_buf[i].va < va + size + 0x100000) { va = end; again = 1; }
        }
    }
    if (va + size > 0xf0000000u) { fprintf(stderr, "fake dsp: out of 32-bit addresses\n"); abort(); }
    return (uint32_t) va;
}
static uint64_t g_steps, g_calls;
static uint32_t g_batches;
static struct htp_opbatch_rsp g_rsp[64];
static struct dspqueue_buffer g_dbuf[64];
static uint32_t g_w, g_r;

void yhx_clean_inv_range(uintptr_t a, uint32_t n) { if (a && n) { g_calls++; g_steps += ((a + n + 63) >> 6) - (a >> 6); } }
void yhx_cache_sync(void) {}
uint64_t HAP_perf_get_qtimer_count(void) { return 0; }
int HAP_power_set(void *c, void *r) { (void) c; (void) r; return 0; }
int HAP_power_destroy_client(void *c) { (void) c; return 0; }

EXPORT void *rpcmem_alloc2(int heap, uint32_t flags, size_t size) {
    (void) heap; (void) flags;
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return NULL;
    for (int i = 100; i < 4096; i++) if (!g_buf[i].p) {
        const uint32_t va = va_place(size);
        g_buf[i] = (struct buf) { p, size, va };
        return p;
    }
    abort();
}
EXPORT void *rpcmem_alloc(int heap, uint32_t flags, int size) { return rpcmem_alloc2(heap, flags, (size_t) size); }
EXPORT int rpcmem_to_fd(void *p) { for (int i = 100; i < 4096; i++) if (g_buf[i].p == p) return i; return -1; }
EXPORT void rpcmem_free(void *p) { const int i = rpcmem_to_fd(p); if (i > 0) { munmap(p, g_buf[i].size); g_buf[i].p = NULL; } }
EXPORT int fastrpc_mmap(int d, int fd, void *a, int o, size_t n, enum fastrpc_map_flags f) { (void) d; (void) fd; (void) a; (void) o; (void) n; (void) f; yhx_sync_remapped(); return 0; }
EXPORT int fastrpc_munmap(int d, int fd, void *a, size_t n) { (void) d; (void) fd; (void) a; (void) n; yhx_sync_remapped(); return 0; }

EXPORT AEEResult dspqueue_create(int d, uint32_t fl, uint32_t rq, uint32_t rs, dspqueue_callback_t p, dspqueue_callback_t e, void *c, dspqueue_t *q) {
    (void) d; (void) fl; (void) rq; (void) rs; (void) p; (void) e; (void) c;
    *q = (dspqueue_t) (uintptr_t) 0x55aa; return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_close(dspqueue_t q) { (void) q; return AEE_SUCCESS; }
EXPORT AEEResult dspqueue_export(dspqueue_t q, uint64_t *id) { (void) q; *id = 1; return AEE_SUCCESS; }

#ifdef OPBATCH_INC
#include "htp-ctx.h"
#include "yhx_diag.h"
static struct htp_context g_ctx;
static uint32_t g_ran, g_next;
struct profile_data { uint64_t usecs, cycles_start, cycles_stop; uint32_t pmu_counters[8]; };
static AEEResult answer(dspqueue_t q, uint32_t fl, uint32_t nb, struct dspqueue_buffer *b, uint32_t mlen, const uint8_t *msg, uint32_t to) {
    (void) q; (void) fl; (void) nb; (void) to;
    memcpy(&g_rsp[g_w % 64], msg, mlen);
    g_dbuf[g_w % 64] = *b;
    g_w++;
    return 0;
}
static void prep_tensors(struct htp_context *c, struct htp_buf_desc *bufs, struct htp_tensor *t, uint32_t n) {
    (void) c;
    for (uint32_t i = 0; i < n; i++) t[i].data += g_buf[bufs[t[i].bi].fd].va;
}
static int proc_op_req(struct htp_ops_context *o, struct htp_buf_desc *b, uint32_t nb, struct htp_tensor *t, uint32_t i, struct htp_op_desc *op) {
    (void) o; (void) b; (void) nb; (void) t; (void) op;
    if (i < g_next) abort();
    g_next = i + 1; g_ran++;
    return HTP_STATUS_OK;
}
static void htp_ops_context_set_status(struct htp_ops_context *o, int st) { if (st > HTP_STATUS_OK) o->status = st; }
#undef FARF
#define FARF(l, ...) ((void) 0)
#define profile_start(m, p) memset(p, 0, sizeof *(p))
#define profile_stop(m, p) ((void) 0)
#define htp_trace_event_start(...) ((void) 0)
#define htp_trace_event_stop(...) ((void) 0)
#define hex_l2fetch_block(a, n) ((void) 0)
#define prep_op_bufs(...) ((void) 0)
#define htp_ops_context_reset(o, c) ((o)->ctx = (c))
#define mdev_group_init(...) ((void) 0)
#define htp_mdev_group_barrier(o) ((void) 0)
#define work_queue_wakeup(q) ((void) 0)
#define work_queue_suspend(q) ((void) 0)
#define HEX_NUM_PMU_COUNTERS 8
#define dspqueue_write answer
#include OPBATCH_INC
#undef dspqueue_write
static void real_opbatch(const struct htp_opbatch_req *req, const struct dspqueue_buffer *b) {
    static struct fake_dma dma[HTP_OP_MAX_NTHREADS], proxy;
    g_ctx.n_threads = 4;
    for (int i = 0; i < HTP_OP_MAX_NTHREADS; i++) g_ctx.dma[i] = &dma[i];
    g_ctx.dma_proxy = &proxy;
    g_ran = g_next = 0;
    const uint64_t s0 = g_steps;
    process_opbatch(&g_ctx, req, b);
    const uint32_t *w = g_rsp[(g_w - 1) % 64].n_traces;
    printf("DIAG ops %u ran %u status %u walked %llu flags %x ranges %u/%u steps %u/%u skipped %u/%u fallback %u op %u dma %u left %u bad %u\n",
           req->n_ops, g_ran, g_rsp[(g_w - 1) % 64].status, (unsigned long long) (g_steps - s0), w[0] & 0xffff, w[1] >> 16, w[1] & 0xffff, w[2], w[3], w[4], w[5],
           w[6], w[7] >> 16, w[8] >> 16, w[8] & 0xffff, w[9]);
    fflush(stdout);
}
#endif

#ifdef OPBATCH_INC
/* A made-up but exact profile, for the test of diag/op_compare.py: an op takes 40 us (MUL_MAT 200) at 1000 MHz. FAKE_MHZ changes the
 * clock, FAKE_MM_PCT the cycles of MUL_MAT, FAKE_FLUSH_US the time of each of the two cache walks. */
static uint32_t envu(const char *n, uint32_t d) { const char *e = getenv(n); return e ? (uint32_t) atoi(e) : d; }
static void fake_profile(const struct htp_opbatch_req *req, const struct dspqueue_buffer *b, struct htp_opbatch_rsp *r) {
    if (!getenv("GGML_HEXAGON_PROFILE")) return;
    const uint32_t mhz = envu("FAKE_MHZ", 1000), pct = envu("FAKE_MM_PCT", 100), fl = envu("FAKE_FLUSH_US", 10);
    const struct htp_op_desc *ops = (const void *) ((const struct htp_tensor *) ((const struct htp_buf_desc *) b->ptr + req->n_bufs) + req->n_tensors);
    struct htp_prof_desc *p = (void *) (ops + req->n_ops);
    uint64_t us = fl;
    for (uint32_t i = 0; i < req->n_ops; i++) {
        const uint32_t cyc = ops[i].opcode == HTP_OP_MUL_MAT ? 2000 * pct : 40000;
        p[i].opcode = ops[i].opcode; p[i].usecs = cyc / mhz; p[i].cycles_start = (uint32_t) us * mhz; p[i].cycles_stop = p[i].cycles_start + cyc;
        us += p[i].usecs;
    }
    us += fl;
    r->usecs = (uint32_t) us; r->cycles_start = 0; r->cycles_stop = us * mhz;
    if (req->n_traces >= 4) {
        struct htp_trace_desc *t = (void *) (p + req->n_ops);
        for (int i = 0; i < 4; i++) t[i] = (struct htp_trace_desc) { (uint32_t) (i == 0 ? 0 : i == 1 ? fl : i == 2 ? us - fl : us) * mhz, HTP_TRACE_EVT_L2FLUSH, i & 1 ? 0x8000 : 0 };
        memset(r->n_traces, 0, sizeof r->n_traces);
        r->n_traces[0] = 4;
    }
}
#endif

EXPORT AEEResult dspqueue_write(dspqueue_t q, uint32_t fl, uint32_t nb, struct dspqueue_buffer *b, uint32_t mlen, const uint8_t *msg, uint32_t to) {
    (void) q; (void) fl; (void) nb; (void) to;
    struct htp_opbatch_req req;
    if (mlen != sizeof req) abort();
    memcpy(&req, msg, sizeof req);
#ifdef OPBATCH_INC
    real_opbatch(&req, b);
    fake_profile(&req, b, &g_rsp[(g_w - 1) % 64]);
    return AEE_SUCCESS;
#endif
    const struct htp_buf_desc *bufs = b->ptr;
    struct htp_tensor *tens = (struct htp_tensor *) (bufs + req.n_bufs);
    const struct htp_op_desc *ops = (const struct htp_op_desc *) (tens + req.n_tensors);
    struct htp_tensor *t = malloc(sizeof *t * (req.n_tensors + 1));
    uint64_t kv = 0; uint32_t large = 0;
    for (uint32_t i = 0; i < req.n_tensors; i++) { /* prep_tensors() */
        t[i] = tens[i];
        t[i].data += g_buf[bufs[t[i].bi].fd].va;
        if (!(t[i].flags & HTP_TENSOR_WEIGHT) && t[i].size >= (1u << 20)) large++;
    }
    for (uint32_t i = 0; i < req.n_ops; i++) if (ops[i].opcode == HTP_OP_SET_ROWS) kv += t[ops[i].dst[0]].size;
    uint64_t s0 = g_steps, c0 = g_calls;
    yhx_flush_batch(t, req.n_tensors, ops, req.n_ops);
    const uint64_t bs = g_steps - s0, bc = g_calls - c0;
    s0 = g_steps; c0 = g_calls;
    yhx_sync_begin(t, req.n_tensors, ops, req.n_ops);
    const uint64_t es0 = g_steps - s0, ec0 = g_calls - c0;
    s0 = g_steps; c0 = g_calls;
    yhx_sync_end(t, req.n_tensors, ops, req.n_ops);
    const uint64_t es1 = g_steps - s0, ec1 = g_calls - c0;
    printf("BATCH %u ops %u tensors %u nonweight>=1MiB %u set_rows_dst_MiB %.1f | baseline per walk: calls %llu steps %llu (%.1f MiB) | mode %d: start calls %llu steps %llu (%.3f MiB), end calls %llu steps %llu (%.3f MiB) fallbacks %llu\n",
           g_batches++, req.n_ops, req.n_tensors, large, kv / 1048576.0, (unsigned long long) bc, (unsigned long long) bs, bs / 16384.0, YHX_SYNC_MODE,
           (unsigned long long) ec0, (unsigned long long) es0, es0 / 16384.0, (unsigned long long) ec1, (unsigned long long) es1, es1 / 16384.0,
           (unsigned long long) g_yhx_sync_stats.fallbacks);
    uint32_t ck[2][8] = { { 0 } }, same = 0, nc = 0;
    for (uint32_t i = 0; i < req.n_ops; i++) {
        const int c = ops[i].opcode == HTP_OP_CONCAT;
        if (!c && ops[i].opcode != HTP_OP_CPY) continue;
        ck[c][ops[i].kernel_params[0] & 7]++;
        nc += c;
        same += c && t[ops[i].src[0]].type == t[ops[i].dst[0]].type && t[ops[i].src[1]].type == t[ops[i].dst[0]].type;
    }
    if (nc) {
        printf("BATCH-KERNELS concat %u, regular %u, one type %u; cpy by kernel type", nc, ck[1][1], same);
        for (int k = 0; k < 8; k++) if (ck[0][k]) printf(" %d:%u", k, ck[0][k]);
        puts("");
    }
    if (getenv("FAKE_DSP_DUMP")) {
        for (uint32_t i = 0; i < req.n_tensors; i++) if (!(t[i].flags & HTP_TENSOR_WEIGHT))
            printf("  T %u %08llx %u flags %u type %u [%u %u %u %u]\n", i, (unsigned long long) t[i].data, t[i].size, t[i].flags, t[i].type, t[i].ne[0], t[i].ne[1], t[i].ne[2], t[i].ne[3]);
        for (uint32_t i = 0; i < req.n_ops; i++) { printf("  O %u op %u src", i, ops[i].opcode); for (int j = 0; j < 10; j++) printf(" %d", (int16_t) ops[i].src[j]); printf(" dst %d\n", (int16_t) ops[i].dst[0]); }
    }
    fflush(stdout);
    free(t);
    struct htp_opbatch_rsp *r = &g_rsp[g_w % 64];
    memset(r, 0, sizeof *r);
    r->seq = req.seq; r->status = HTP_STATUS_OK; r->n_bufs = req.n_bufs; r->n_tensors = req.n_tensors; r->n_ops = req.n_ops;
    g_dbuf[g_w % 64] = *b;
    g_w++;
    return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_read(dspqueue_t q, uint32_t *fl, uint32_t maxb, uint32_t *nb, struct dspqueue_buffer *b, uint32_t maxm, uint32_t *mlen, uint8_t *msg, uint32_t to) {
    (void) q; (void) maxb; (void) to;
    if (g_r == g_w) return AEE_EEXPIRED;
    if (maxm < sizeof(struct htp_opbatch_rsp)) return AEE_EBADPARM;
    *fl = 0; *nb = 1; *b = g_dbuf[g_r % 64]; *mlen = sizeof(struct htp_opbatch_rsp);
    memcpy(msg, &g_rsp[g_r % 64], *mlen);
    g_r++;
    return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_read_noblock(dspqueue_t q, uint32_t *fl, uint32_t maxb, uint32_t *nb, struct dspqueue_buffer *b, uint32_t maxm, uint32_t *mlen, uint8_t *msg) {
    const AEEResult e = dspqueue_read(q, fl, maxb, nb, b, maxm, mlen, msg, 0);
    return e == AEE_EEXPIRED ? AEE_EWOULDBLOCK : e;
}

EXPORT int remote_handle64_open(const char *n, remote_handle64 *h) { (void) n; *h = 0x1234; return 0; }
EXPORT int remote_handle64_close(remote_handle64 h) { (void) h; return 0; }
EXPORT int remote_handle64_invoke(remote_handle64 h, uint32_t sc, remote_arg *a) {
    (void) h;
    const uint32_t m = REMOTE_SCALARS_METHOD(sc);
    if (m == 2) yhx_sync_session(1);
    if (m == 3) yhx_sync_session(-1);
    if (m == 4 || m == 5) yhx_sync_remapped();
    if (m == 8 && a && a[0].buf.nLen >= 24) {
        const uint32_t v[4] = { 10, 8, 1, 0 }; const uint64_t vtcm = 8u << 20;
        memset(a[0].buf.pv, 0, 24); memcpy(a[0].buf.pv, v, 16); memcpy((uint8_t *) a[0].buf.pv + 16, &vtcm, 8);
    }
    return 0;
}
EXPORT int remote_handle_control(uint32_t req, void *d, uint32_t n) {
    if (req == DSPRPC_GET_DSP_INFO && d && n == sizeof(struct remote_dsp_capability)) {
        struct remote_dsp_capability *c = d;
        if (c->attribute_ID == ARCH_VER) { c->capability = 0x81; return 0; }
    }
    return AEE_EUNSUPPORTEDAPI;
}
EXPORT int remote_handle64_control(remote_handle64 h, uint32_t r, void *d, uint32_t n) { (void) h; (void) r; (void) d; (void) n; return 0; }
EXPORT int remote_session_control(uint32_t r, void *d, uint32_t n) { (void) r; (void) d; (void) n; return 0; }
EXPORT int remote_system_request(system_req_payload *r) { (void) r; return AEE_EUNSUPPORTEDAPI; }
