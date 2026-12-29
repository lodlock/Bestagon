/* SPDX-License-Identifier: MIT
 * Fake libcdsprpc.so for run_lifecycle_test.sh. It computes nothing. An answer is ready only when the host fetches it, and just before
 * that every output of the batch is filled with 42.0f: the latest moment at which a DSP may write. An early read misses the mark.
 * It counts what is allocated, mapped and open, and notes a batch that uses memory that is not mapped. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "AEEStdErr.h"
#include "dspqueue.h"
#include "remote.h"
#include "rpcmem.h"
#include "htp-ops.h"
#define EXPORT __attribute__((visibility("default")))
#define FD0 1000
#define N 8192

EXPORT int npu_allocated, npu_mapped, npu_sessions, npu_bad, npu_fail_mmap, npu_fail_stop, npu_stop_ms, npu_alloc_calls;
EXPORT long long npu_mem_total, npu_mem_avail, npu_steal; // if set, the file "meminfo" says so, less what is allocated here
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
static struct { void *p; int maps; size_t n; } mem[N];
static struct queue { struct dspqueue_buffer b[64]; struct htp_opbatch_rsp r[64]; unsigned w, rd; } *last;
#define LOCKED(x) do { pthread_mutex_lock(&mtx); x; pthread_mutex_unlock(&mtx); } while (0)

EXPORT long long npu_low = 1ll << 62; // the least that was ever free
EXPORT void npu_meminfo(void) { // the memory of the phone, as the backend reads it
    if (!npu_mem_total) return;
    long long a = npu_mem_avail;
    for (int i = 0; i < N; i++) if (mem[i].p) a -= (long long) mem[i].n;
    if (a < npu_low) npu_low = a;
    FILE *f = fopen("meminfo.new", "w"); if (!f) abort();
    fprintf(f, "MemTotal: %14lld kB\nMemFree:  1 kB\nMemAvailable: %10lld kB\n", npu_mem_total / 1024, (a > 0 ? a : 0) / 1024);
    fclose(f); if (rename("meminfo.new", "meminfo")) abort();
}
EXPORT void npu_give(long long n) { LOCKED(npu_mem_avail += n; npu_meminfo()); } // Android closes an app, or another app takes memory (n < 0)
EXPORT void *rpcmem_alloc2(int heap, uint32_t fl, size_t n) {
    (void) heap; (void) fl;
    void *p = NULL;
    LOCKED(npu_alloc_calls++);
    if (posix_memalign(&p, 4096, n)) return NULL;
    int i = 0;
    LOCKED(while (i < N && mem[i].p) i++; if (i == N) abort(); mem[i].p = p; mem[i].maps = 0; mem[i].n = n; npu_allocated++; npu_mem_avail -= npu_steal; npu_steal = 0; npu_meminfo());
    return p;
}
EXPORT void *rpcmem_alloc(int heap, uint32_t fl, int n) { return rpcmem_alloc2(heap, fl, (size_t) n); }
EXPORT int rpcmem_to_fd(void *p) { int r = -1; LOCKED(for (int i = 0; i < N; i++) if (mem[i].p == p) { r = FD0 + i; break; }); return r; }
EXPORT void rpcmem_free(void *p) { const int i = rpcmem_to_fd(p) - FD0; if (i < 0) { npu_bad++; return; } LOCKED(if (mem[i].maps) npu_bad++; mem[i].p = NULL; npu_allocated--; npu_meminfo()); free(p); }
// npu_window, if set: what can be mapped at a time. npu_hang_at: the mapping with this number takes npu_hang_ms.
EXPORT long long npu_window, npu_mapped_bytes; EXPORT int npu_hang_at, npu_hang_ms, npu_map_calls;
EXPORT int fastrpc_mmap(int d, int fd, void *a, int o, size_t n, enum fastrpc_map_flags f) {
    (void) d; (void) a; (void) o; (void) f;
    int full = 0, hang = 0;
    if (!npu_window && getenv("FAKE_WINDOW_MIB")) npu_window = atoll(getenv("FAKE_WINDOW_MIB")) << 20;
    if (npu_fail_mmap) return AEE_EFAILED;
    LOCKED(hang = ++npu_map_calls == npu_hang_at); if (hang) usleep(npu_hang_ms * 1000);
    LOCKED(full = npu_window && npu_mapped_bytes + (long long) n > npu_window; if (!full) { if (mem[fd - FD0].maps++) npu_bad++; npu_mapped++; npu_mapped_bytes += (long long) n; });
    return full ? AEE_ENOMEMORY : 0;
}
EXPORT int fastrpc_munmap(int d, int fd, void *a, size_t n) { (void) d; (void) a; LOCKED(npu_mapped_bytes -= (long long) n; if (--mem[fd - FD0].maps) npu_bad++; npu_mapped--); return 0; }

EXPORT AEEResult dspqueue_create(int d, uint32_t fl, uint32_t rq, uint32_t rs, dspqueue_callback_t p, dspqueue_callback_t e, void *c, dspqueue_t *q) {
    (void) d; (void) fl; (void) rq; (void) rs; (void) p; (void) e; (void) c;
    last = calloc(1, sizeof *last); *q = (dspqueue_t) last; return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_close(dspqueue_t q) { free(q); return AEE_SUCCESS; }
EXPORT AEEResult dspqueue_export(dspqueue_t q, uint64_t *id) { (void) q; *id = 1; return AEE_SUCCESS; }
EXPORT AEEResult dspqueue_write(dspqueue_t dq, uint32_t fl, uint32_t nb, struct dspqueue_buffer *b, uint32_t mlen, const uint8_t *msg, uint32_t to) {
    (void) fl; (void) nb; (void) to;
    struct queue *q = (struct queue *) dq; struct htp_opbatch_req req;
    if (mlen != sizeof req) abort();
    memcpy(&req, msg, sizeof req);
    const struct htp_buf_desc *d = b->ptr;
    LOCKED(for (uint32_t i = 0; i < req.n_bufs; i++) if (mem[d[i].fd - FD0].maps != 1) npu_bad++);
    struct htp_opbatch_rsp *r = &q->r[q->w % 64];
    memset(r, 0, sizeof *r);
    r->seq = req.seq; r->status = HTP_STATUS_OK; r->n_bufs = req.n_bufs; r->n_tensors = req.n_tensors; r->n_ops = req.n_ops;
    q->b[q->w++ % 64] = *b;
    return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_read(dspqueue_t dq, uint32_t *fl, uint32_t maxb, uint32_t *nb, struct dspqueue_buffer *b, uint32_t maxm, uint32_t *mlen, uint8_t *msg, uint32_t to) {
    (void) maxb; (void) to;
    struct queue *q = (struct queue *) dq;
    if (q->rd == q->w) return AEE_EEXPIRED;
    if (maxm < sizeof(struct htp_opbatch_rsp)) return AEE_EBADPARM;
    *b = q->b[q->rd % 64];
    const struct htp_opbatch_rsp *r = &q->r[q->rd++ % 64];
    const struct htp_buf_desc *d = b->ptr; const struct htp_tensor *t = (const void *) (d + r->n_bufs); const struct htp_op_desc *o = (const void *) (t + r->n_tensors);
    for (uint32_t i = 0; i < r->n_ops; i++) for (int k = 0; k < HTP_OP_MAX_OUTPUTS; k++) if (o[i].dst[k] != 0xffff) {
        const struct htp_tensor *x = &t[o[i].dst[k]];
        float *p = (float *) ((char *) mem[d[x->bi].fd - FD0].p + x->data);
        for (uint32_t j = 0; j < x->size / 4; j++) p[j] = 42.0f;
    }
    *fl = 0; *nb = 1; *mlen = sizeof *r; memcpy(msg, r, sizeof *r);
    return AEE_SUCCESS;
}
EXPORT AEEResult dspqueue_read_noblock(dspqueue_t q, uint32_t *fl, uint32_t maxb, uint32_t *nb, struct dspqueue_buffer *b, uint32_t maxm, uint32_t *mlen, uint8_t *msg) {
    const AEEResult e = dspqueue_read(q, fl, maxb, nb, b, maxm, mlen, msg, 0);
    return e == AEE_EEXPIRED ? AEE_EWOULDBLOCK : e;
}

EXPORT int remote_handle64_open(const char *n, remote_handle64 *h) { (void) n; *h = 0x1234; LOCKED(npu_sessions++); return 0; }
EXPORT int remote_handle64_close(remote_handle64 h) { (void) h; LOCKED(npu_sessions--); return 0; }
EXPORT int remote_handle64_invoke(remote_handle64 h, uint32_t sc, remote_arg *a) {
    (void) h;
    const uint32_t m = REMOTE_SCALARS_METHOD(sc);
    if (m == 3) { usleep(npu_stop_ms * 1000); if (npu_fail_stop) return AEE_EFAILED; }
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
