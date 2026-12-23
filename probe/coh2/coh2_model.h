/* SPDX-License-Identifier: MIT
 * Desktop model for coh2_skel.c: 64-byte write-back cache lines that never leave the cache on their own, DMA that goes past
 * the cache and runs only when it is waited for, HVX and HMX as plain C. Exported as a libcdsprpc.so for coh2_host.c.
 * COH2_DEFECT plants one fault, which the host must report (test_desktop.sh):
 *   1 DMA reads take stale cached data     2 DMA reads drop dirty lines       3 cleaning does not invalidate
 *   4 one descriptor of a chain is lost    5 the proxy says done too early    6 the HMX lock is refused
 *   7 an HVX thread's data changes         8 HMX results are wrong            9 one transfer never ends
 *  10 cleaning steps over every other line  11 the HMX power vote is refused  12 HVX threads do not get a context
 *  13 a cache with nothing in it (every access goes to memory): the controls must notice that nothing could go stale
 *  14 a DMA write that meets a cached line changes only the cached copy    15 a DMA write of part of a line writes the whole line, the rest from the cache
 *  16 DMA writes refresh cached lines (a coherent DMA): the controls must notice that nothing could go stale */
#ifndef COH2_MODEL_H
#define COH2_MODEL_H
#define _GNU_SOURCE
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "htp-ops.h"

static int defect(void) { const char *s = getenv("COH2_DEFECT"); return s ? atoi(s) : 0; }
#define FARF(l, ...) ((void) 0)

/* memory shared with the host, and the cache over it */
#define LINES (16u << 20 >> 6)
static struct { uint8_t *p; size_t n; } g_fd[64];
static uint8_t *g_mbase;
static uint32_t g_msize;
static struct { uint8_t valid, dirty, d[64]; } *g_line;
static uint32_t *cached(const volatile void *p, int store) {
    const size_t o = (const uint8_t *) p - g_mbase, l = o >> 6;
    if (defect() == 13) return (uint32_t *) (g_mbase + o);
    if (!g_line[l].valid) { memcpy(g_line[l].d, g_mbase + (l << 6), 64); g_line[l].valid = 1; g_line[l].dirty = 0; }
    g_line[l].dirty |= store;
    return (uint32_t *) (g_line[l].d + (o & 63));
}
/* only while a second thread uses the model's cache (COH2_READERS) */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static atomic_int g_mt;
static void hw_model_lock(int on) { atomic_store(&g_mt, on); }
#define LOCKED(x) do { const int mt_ = atomic_load(&g_mt); if (mt_) pthread_mutex_lock(&g_mx); x; if (mt_) pthread_mutex_unlock(&g_mx); } while (0)
static uint32_t ld32(const volatile uint32_t *p) { uint32_t v; LOCKED(v = *cached(p, 0)); return v; }
static void st32(volatile uint32_t *p, uint32_t v) { *cached(p, 1) = v; }
static void yhx_clean_inv_range(uintptr_t a, uint32_t n) {
    const size_t s = (a - (uintptr_t) g_mbase) >> 6, e = (a - (uintptr_t) g_mbase + n + 63) >> 6;
    for (size_t l = s; l < e; l += defect() == 10 ? 2 : 1) {
        if (g_line[l].valid && g_line[l].dirty) memcpy(g_mbase + (l << 6), g_line[l].d, 64);
        g_line[l].dirty = 0;
        if (defect() != 3) g_line[l].valid = 0;
    }
}
static void yhx_cache_sync(void) {}
#define HAP_PROT_READ 1
#define HAP_PROT_WRITE 2
static void *HAP_mmap(void *a, int len, int prot, int fl, int fd, long off) {
    (void) a; (void) prot; (void) fl; (void) off;
    if (fd <= 0 || fd >= 64 || !g_fd[fd].p) return (void *) -1;
    g_mbase = g_fd[fd].p; g_msize = (uint32_t) len; g_line = calloc(LINES, sizeof *g_line);
    return g_mbase;
}
static int HAP_munmap(void *a, int len) { (void) a; (void) len; free(g_line); g_line = NULL; return 0; }

static uint32_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t) (t.tv_sec * 1000000ull + t.tv_nsec / 1000); }
struct xfer { uint8_t *d; const uint8_t *s; uint32_t dstride, sstride, row, rows; };
static struct { struct xfer e[64]; uint32_t w, r, n, polls; } g_dq[2];
static int hw_dma_start(void) { memset(g_dq, 0, sizeof g_dq); return 0; }
static void hw_dma_stop(void) {}
static int push(int q, struct xfer x) {
    if (g_dq[q].w - g_dq[q].r >= 63) return 0;
    g_dq[q].e[g_dq[q].w++ % 64] = x;
    g_dq[q].polls = 0;
    return 1;
}
static int hw_push(int q, uint8_t *d, const uint8_t *s, uint32_t stride, uint32_t row, uint32_t rows) { return push(q, (struct xfer) { d, s, stride, stride, row, rows }); }
static int hw_push2(uint8_t *d, const uint8_t *s, uint32_t dstride, uint32_t sstride, uint32_t row, uint32_t rows) { return push(0, (struct xfer) { d, s, dstride, sstride, row, rows }); }
static uint32_t hw_depth(int q) { return g_dq[q].w - g_dq[q].r; }
static int in_buffer(const uint8_t *p) { return p >= g_mbase && p < g_mbase + g_msize; }
static void copy(const struct xfer *x) {
    for (uint32_t r = 0; r < x->rows; r++) for (uint32_t b = 0, n; b < x->row; b += n) {
        uint8_t *d = x->d + (size_t) r * x->dstride + b;
        const uint8_t *s = x->s + (size_t) r * x->sstride + b;
        /* up to the next line border on either side */
        const uint32_t ds = 64 - ((uintptr_t) d & 63), ss = 64 - ((uintptr_t) s & 63);
        n = x->row - b;
        if (n > ds) n = ds;
        if (n > ss) n = ss;
        if (in_buffer(s)) {
            const size_t l = (size_t) (s - g_mbase) >> 6;
            if (defect() == 1 && g_line[l].valid && !g_line[l].dirty) s = g_line[l].d + ((uintptr_t) s & 63);
            if (defect() == 2) g_line[l].valid = g_line[l].dirty = 0;
        }
        if (in_buffer(d)) {
            const size_t l = (size_t) (d - g_mbase) >> 6, o = (uintptr_t) d & 63;
            if (defect() == 14 && g_line[l].valid) { memcpy(g_line[l].d + o, s, n); continue; }
            if (defect() == 15 && n < 64 && g_line[l].valid) memcpy(g_mbase + (l << 6), g_line[l].d, 64);
            if (defect() == 16 && g_line[l].valid) memcpy(g_line[l].d + o, s, n);
        }
        memmove(d, s, n);
    }
}
/* A transfer here takes microseconds, and a busy desktop may give the load threads no processor for much longer. So a transfer
 * lasts until each kind of load that runs has done a round; a load that does not move for a second is left to the host to report. */
static atomic_uint g_end, g_hvx_rounds[COH2_NHVX], g_hmx_rounds;
static void hvx_entry(void *arg);
static void hmx_entry(void *arg);
static uint32_t hvx_rounds(void);
static atomic_int g_alive[2]; /* load threads: HVX, HMX */
static void let_load_run(void) {
    const uint32_t t0 = now_us(), v0 = hvx_rounds(), h0 = atomic_load(&g_hmx_rounds);
    while (!atomic_load(&g_end) && now_us() - t0 < 1000000u &&
           ((atomic_load(&g_alive[0]) > 0 && hvx_rounds() == v0) || (atomic_load(&g_alive[1]) > 0 && atomic_load(&g_hmx_rounds) == h0))) usleep(20);
}
static int hw_done(int q) {
    if (g_dq[q].polls == 0) let_load_run();
    if (g_dq[q].polls++ < 3) return 0;
    if (defect() == 9 && g_dq[q].n > 200) return 0;
    if (q && defect() == 5) return 1;
    for (; g_dq[q].r != g_dq[q].w; g_dq[q].r++) if (defect() != 4 || g_dq[q].n++ % 97 != 50) LOCKED(copy(&g_dq[q].e[g_dq[q].r % 64]));
    if (defect() == 9) g_dq[q].n += 16;
    return 1;
}
static void hw_drain(int q) { g_dq[q].r = g_dq[q].w; }
/* ggml's dma-copy.h itself, on this queue: test_desktop.sh copies it next to a dma-queue.h that only includes coh2_model_queue.h */
#include "coh2_model_queue.h"
#include "dma-copy.h"
static dma_queue *hw_queue(void) { return NULL; }

typedef struct { uint32_t w[32]; } vec_t;
#define VW 32u
static vec_t vld(const void *p) { vec_t v; const uint32_t *u = p; for (int i = 0; i < 32; i++) v.w[i] = in_buffer(p) ? ld32(u + i) : u[i]; return v; }
static void vst(void *p, vec_t v) { uint32_t *u = p; for (int i = 0; i < 32; i++) if (in_buffer(p)) st32(u + i, v.w[i]); else u[i] = v.w[i]; }
static uint32_t vec_diff(vec_t a, vec_t b) { uint32_t n = 0; for (int i = 0; i < 32; i++) n += a.w[i] != b.w[i]; return n; }
static vec_t VXOR(vec_t a, vec_t b) { for (int i = 0; i < 32; i++) a.w[i] ^= b.w[i]; return a; }
static vec_t VSPLAT(uint32_t x) {
    static atomic_uint n;
    vec_t v;
    for (int i = 0; i < 32; i++) v.w[i] = x;
    if (defect() == 7 && atomic_fetch_add(&n, 1) == 100) v.w[3] ^= 1; /* once */
    return v;
}
#define VLD(p) vld(p)
#define VST(p, v) vst(p, v)
static int g_locked;
static void hw_hmx_tile(uint8_t *act, uint8_t *wt, uint8_t *sc, uint8_t *out, uint32_t reps) {
    (void) wt; (void) sc; (void) reps;
    if (!g_locked) { fprintf(stderr, "model: HMX instruction without the lock\n"); abort(); }
    for (int i = 0; i < 1024; i++) ((uint16_t *) out)[i] = (uint16_t) ((*(uint16_t *) act == 0x3800 ? 0x5200 : 0x5000) + (defect() == 8 && i == 7));
}
static void hw_pause(void) { usleep(10); }

typedef pthread_t qurt_thread_t;
struct thr { void (*fn)(void *); void *arg; };
static int load_kind(void (*fn)(void *)) { return fn == hvx_entry ? 0 : fn == hmx_entry ? 1 : -1; }
static void *thr_main(void *p) {
    struct thr t = *(struct thr *) p;
    free(p); t.fn(t.arg);
    if (load_kind(t.fn) >= 0) atomic_fetch_sub(&g_alive[load_kind(t.fn)], 1);
    return NULL;
}
static int hw_thread(qurt_thread_t *t, void *stack, uint32_t size, void (*fn)(void *), void *arg) {
    (void) stack; (void) size;
    struct thr *p = malloc(sizeof *p); p->fn = fn; p->arg = arg;
    if (load_kind(fn) >= 0) atomic_fetch_add(&g_alive[load_kind(fn)], 1);
    const int rc = pthread_create(t, NULL, thr_main, p);
    if (rc && load_kind(fn) >= 0) atomic_fetch_sub(&g_alive[load_kind(fn)], 1);
    return rc;
}
static int qurt_thread_join(qurt_thread_t t, int *st) { (void) st; return pthread_join(t, NULL); }
#define QURT_HVX_MODE_128B 1
static int qurt_hvx_lock(int m) { (void) m; return defect() == 12 ? -1 : 0; }
static int qurt_hvx_unlock(void) { return 0; }

typedef struct { int x; } compute_res_attr_t;
static uint8_t g_vmem[1u << 20] __attribute__((aligned(2048)));
#define HAP_compute_res_attr_init(a) ((void) (a))
#define HAP_compute_res_attr_set_serialize(a, b) ((void) 0)
#define HAP_compute_res_attr_set_vtcm_param_v2(a, b, c, d) ((void) 0)
#define HAP_compute_res_attr_set_hmx_param(a, b) ((void) 0)
#define HAP_compute_res_acquire(a, t) 7u
static int HAP_compute_res_attr_get_vtcm_ptr_v2(compute_res_attr_t *a, void **p, unsigned *n) { (void) a; *p = g_vmem; *n = sizeof g_vmem; return 0; }
static int HAP_compute_res_hmx_lock(unsigned c) { (void) c; if (defect() == 6) return -1; g_locked = 1; return 0; }
static int HAP_compute_res_hmx_unlock(unsigned c) { (void) c; g_locked = 0; return 0; }
static int HAP_compute_res_release(unsigned c) { (void) c; if (g_locked) abort(); return 0; }
static int yhx_power_start(void *k, uint32_t m, uint32_t hmx, uint32_t *on) { (void) k; (void) m; *on = hmx && defect() != 11; return 0; }
static void yhx_power_stop(void *k) { (void) k; }

/* the libcdsprpc.so side */
#define API __attribute__((visibility("default")))
typedef union { struct { void *pv; size_t n; } buf; uint64_t h64; } host_arg;

static int (*g_invoke)(uint64_t, uint32_t, void *);
API int remote_session_control(uint32_t r, void *d, uint32_t n) { (void) r; (void) d; (void) n; return 0; }
API int remote_handle64_open(const char *n, uint64_t *h) { (void) n; *h = 1; return 0; }
API int remote_handle64_close(uint64_t h) { (void) h; return 0; }
API int remote_handle64_invoke(uint64_t h, uint32_t sc, host_arg *p) { return g_invoke(h, sc, p); }
API void *rpcmem_alloc(int heap, uint32_t fl, int n) {
    (void) heap; (void) fl;
    for (int i = 1; i < 64; i++) if (!g_fd[i].p) { g_fd[i].p = aligned_alloc(4096, (size_t) n); g_fd[i].n = (size_t) n; return g_fd[i].p; }
    return NULL;
}
API int rpcmem_to_fd(void *p) { for (int i = 1; i < 64; i++) if (g_fd[i].p == p) return i; return -1; }
API void rpcmem_free(void *p) { const int i = rpcmem_to_fd(p); if (i > 0) { free(p); g_fd[i].p = NULL; } }
API int fastrpc_mmap(int d, int fd, void *a, int o, size_t n, int f) { (void) d; (void) fd; (void) a; (void) o; (void) n; (void) f; return 0; }
API int fastrpc_munmap(int d, int fd, void *a, size_t n) { (void) d; (void) fd; (void) a; (void) n; return 0; }
#endif
