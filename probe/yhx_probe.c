/*
 * SPDX-License-Identifier: MIT
 *
 * YuE2 open Hexagon probe, arm64 side. Opens the yhx skel in an unsigned cDSP user PD through the
 * phone's libcdsprpc.so (dlopen) and runs the INFO, THREADS, DMA, HMX and COHERE tests.
 *
 * FastRPC types and constants re-declared from quic/fastrpc (BSD-3-Clause) inc/remote.h and inc/rpcmem.h;
 * structure follows lightforge-hvx apps/lfhvx_bench.c (MIT, Copyright (c) 2026 FacuM).
 *
 * usage: yhx_probe <dir holding libyhx_skel.so> [power: 0 none | 1 turbo | 2 turbo, then release]
 *        yhx_probe <dir> dmacoh [rounds]   bypass-DMA coherence only (no HMX, no power request)
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yhx_proto.h"

typedef struct {
    void *pv;
    size_t nLen;
} remote_buf;

typedef union {
    remote_buf buf;
    uint32_t h;
    uint64_t h64;
    struct {
        int32_t fd;
        uint32_t offset;
    } dma;
} remote_arg;

struct remote_rpc_control_unsigned_module {
    int domain;
    int enable;
};

#define DSPRPC_CONTROL_UNSIGNED_MODULE 2
#define CDSP_DOMAIN_ID 3
#define RPCMEM_HEAP_ID_SYSTEM 25
#define RPCMEM_DEFAULT_FLAGS 1

typedef int (*pfn_session_control)(uint32_t req, void *data, uint32_t len);
typedef int (*pfn_open)(const char *uri, uint64_t *h);
typedef int (*pfn_invoke)(uint64_t h, uint32_t sc, remote_arg *pra);
typedef int (*pfn_close)(uint64_t h);
typedef void *(*pfn_rpcmem_alloc)(int heapid, uint32_t flags, int size);
typedef void (*pfn_rpcmem_free)(void *p);
typedef int (*pfn_rpcmem_to_fd)(void *p);
typedef int (*pfn_fastrpc_mmap)(int domain, int fd, void *addr, int offset, size_t length, int flags);
typedef int (*pfn_fastrpc_munmap)(int domain, int fd, void *addr, size_t length);
#define FASTRPC_MAP_FD 2 /* enum fastrpc_map_flags, quic/fastrpc inc/remote.h */

static pfn_invoke p_invoke;

static int call(uint64_t h, int method, void *in0, size_t n0, void *in1, size_t n1, void *out, size_t no) {
    remote_arg pra[3];
    int ni = 0;
    if (in0) { pra[ni].buf.pv = in0; pra[ni].buf.nLen = n0; ni++; }
    if (in1) { pra[ni].buf.pv = in1; pra[ni].buf.nLen = n1; ni++; }
    pra[ni].buf.pv = out;
    pra[ni].buf.nLen = no;
    return p_invoke(h, YHX_SCALARS_MAKE(method, ni, 1), pra);
}

static float f16_to_f32(uint16_t h) {
    uint32_t s = (h >> 15) & 1, e = (h >> 10) & 0x1f, m = h & 0x3ff, f;
    if (e == 0) f = (s << 31) | (m ? 0 : 0); /* subnormals treated as zero here */
    else if (e == 31) f = (s << 31) | 0x7f800000 | (m << 13);
    else f = (s << 31) | ((e - 15 + 127) << 23) | (m << 13);
    float out;
    memcpy(&out, &f, 4);
    return out;
}

static void print_cr(const yhx_hmx_result *r) {
    static const char *names[YHX_CR_N] = {"query_VTCM", "attr_init", "serialize", "cache_mode", "vtcm_param_v2",
                                          "release_cb", "hmx_param", "get_ptr_v2", "acquire_cached", "update_prio",
                                          "release_cached"};
    printf("  CR");
    for (int i = 0; i < YHX_CR_N; i++) printf(" %s=%d", names[i], r->cr_rc[i]);
    printf(" vtcm_total=%u prio=%d release_cb_calls=%u\n", r->vtcm_query_total, r->thread_prio, r->release_cb_calls);
}

/* DMACOH: do DMA descriptors with both bypass bits set (the v81 2D descriptor ggml's kernels use) leave the DSP caches
 * alone, also when the buffer already has lines in them? SYNC_EXP=kv depends on it. Every word is compared.
 * Resident lines are planted in a 256 KiB window at the end of the buffer (a whole-buffer sweep larger than the cache
 * would evict them itself); the DMA always covers the whole buffer.
 *   required, any wrong word fails:
 *     fresh: dma_after_dma, load_after_dma, host_after_dma_write, load_after_dma_write (no line was left behind)
 *     clean stale lines resident: dma_read_over_stale (a DMA read does not hit them), host_after_dma_write_over_clean,
 *       load_after_dma_write_then_clean (clean+invalidate brings the DSP back to the DMA's data)
 *     dirty lines resident: dirty_kept_after_dma_read (a DMA read does not drop or corrupt dirty lines: they still
 *       reach memory when cleaned)
 *     ownership chain host -> DSP cached write (cleaned) -> DMA read -> DMA write -> host -> DSP cached read (cleaned),
 *       repeated every round on the same buffer: chain
 *     control: the cached read without maintenance must see stale words, or the check could not see a leftover line
 *   recorded, no pass/fail (expected behaviour of a non-coherent cache; why the library must clean before a batch):
 *     stale_load_after_dma_write (resident clean lines hide a DMA write until invalidated),
 *     dma_read_not_memory / dma_read_saw_dirty (does a DMA read get memory or the newer dirty line?),
 *     host_after_dma_write_over_dirty, dirty_clobbered_dma_write (a dirty line written back after a DMA write) */
static int dma_coherence(void *lib, uint64_t h, int rounds) {
    pfn_rpcmem_alloc p_alloc = (pfn_rpcmem_alloc)dlsym(lib, "rpcmem_alloc");
    pfn_rpcmem_free p_free = (pfn_rpcmem_free)dlsym(lib, "rpcmem_free");
    pfn_rpcmem_to_fd p_to_fd = (pfn_rpcmem_to_fd)dlsym(lib, "rpcmem_to_fd");
    pfn_fastrpc_mmap p_map = (pfn_fastrpc_mmap)dlsym(lib, "fastrpc_mmap");
    pfn_fastrpc_munmap p_unmap = (pfn_fastrpc_munmap)dlsym(lib, "fastrpc_munmap");
    if (!p_alloc || !p_free || !p_to_fd || !p_map || !p_unmap) { printf("RESULT dmacoh_skipped\n"); return 1; }
    int all_ok = 1;
    for (int cfg = 0; cfg < 8; cfg++) {
        const uint32_t len = (cfg & 4) ? 4u << 20 : 256u << 10, nw = len / 4;
        const uint32_t WL = len < (256u << 10) ? len : 256u << 10, WO = len - WL, w0 = WO / 4;
        const uint32_t fl = ((cfg & 1) ? YHX_COH_BUSY : 0) | ((cfg & 2) ? YHX_COH_STRIDED : 0);
        uint32_t *hw = p_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, (int)len);
        const int fd = hw ? p_to_fd(hw) : -1;
        if (fd < 0 || p_map(CDSP_DOMAIN_ID, fd, hw, 0, len, FASTRPC_MAP_FD) != 0) { printf("RESULT dmacoh_map_failed\n"); return 1; }
        enum { F1, F2, F3H, F3D, S1, S2H, S3, D1, CH, NREQ };
        enum { I_STALE, I_NOTMEM, I_SAWDIRTY, I_HOSTDIRTY, I_CLOBBER, NINF };
        static const char *rn[NREQ] = {"dma_after_dma", "load_after_dma", "host_after_dma_write", "load_after_dma_write",
                                       "dma_read_over_stale", "host_after_dma_write_over_clean",
                                       "load_after_dma_write_then_clean", "dirty_kept_after_dma_read", "chain"};
        static const char *in[NINF] = {"stale_load_after_dma_write", "dma_read_not_memory", "dma_read_saw_dirty", "host_after_dma_write_over_dirty",
                                       "dirty_clobbered_dma_write"};
        uint64_t bad[NREQ] = {0}, inf[NINF] = {0}, stale = 0;
        uint32_t seed = 0x51u, err = 0, ctl_rounds = 0, busy_min = 99, sx, sy;
        yhx_coh_result r;
        yhx_coh_args ca;
#define OPW(op_, fl_, wo_, wl_) (memset(&r, 0, sizeof(r)), ca = (yhx_coh_args){.fd = fd, .len = len, .op = (op_), .seed = seed, \
                      .flags = (fl_), .win_off = (wo_), .win_len = (wl_)},                                                  \
                      err += (call(h, YHX_M_COHERE, &ca, sizeof(ca), NULL, 0, &r, sizeof(r)) != 0 || r.rc != 0), r.mismatches)
#define OP(op_, fl_) OPW(op_, fl_, 0, 0)
#define WIN(op_, fl_) OPW(op_, fl_, WO, WL)
#define DMA(op_) (OP(op_, fl), busy_min = r.busy < busy_min ? r.busy : busy_min, r.mismatches)
#define NEXT() (seed = seed * 1664525u + 1013904223u)
#define HOST_WRITE() do { NEXT(); for (uint32_t i = 0; i < nw; i++) hw[i] = yhx_coh_word(i, seed); } while (0)
#define HOST_CHECK(b, i0, s_) do { for (uint32_t i = (i0); i < nw; i++) (b) += (hw[i] != yhx_coh_word(i, (s_))); } while (0)
        HOST_WRITE();
        OP(YHX_COH_MAP, 0);
        if (r.va == 0 || r.va == 0xffffffffu) { printf("RESULT dmacoh_map_failed\n"); return 1; }
        for (int k = 0; k < rounds; k++) {
            /* fresh buffer: nothing of it cached */
            OP(YHX_COH_CLEAN, 0);
            HOST_WRITE(); bad[F1] += DMA(YHX_COH_DMA_READ);
            HOST_WRITE(); bad[F1] += DMA(YHX_COH_DMA_READ);
            HOST_WRITE(); bad[F2] += WIN(YHX_COH_READ, 0);
            OP(YHX_COH_CLEAN, 0);
            NEXT(); DMA(YHX_COH_DMA_WRITE);
            HOST_CHECK(bad[F3H], 0, seed);
            bad[F3D] += WIN(YHX_COH_READ, 0);
            /* clean stale lines resident in the window */
            OP(YHX_COH_CLEAN, 0);
            HOST_WRITE(); WIN(YHX_COH_READ, 0);                  /* window lines now cached */
            HOST_WRITE();
            { const uint32_t s = WIN(YHX_COH_READ, 0); stale += s; ctl_rounds += s != 0; }   /* control */
            bad[S1] += DMA(YHX_COH_DMA_READ);
            NEXT(); DMA(YHX_COH_DMA_WRITE);                      /* window lines still cached, now stale */
            HOST_CHECK(bad[S2H], 0, seed);
            inf[I_STALE] += WIN(YHX_COH_READ, 0);
            WIN(YHX_COH_CLEAN, 0);
            bad[S3] += WIN(YHX_COH_READ, 0);
            /* dirty lines resident at a DMA read's source */
            OP(YHX_COH_CLEAN, 0);
            HOST_WRITE(); sx = seed;
            NEXT(); sy = seed; WIN(YHX_COH_WRITE, 0);           /* window dirty with sy, memory holds sx */
            seed = sx; inf[I_NOTMEM] += DMA(YHX_COH_DMA_READ);  /* words the DMA read did not get from memory */
            seed = sy; DMA(YHX_COH_DMA_READ); inf[I_SAWDIRTY] += nw - r.mismatches; /* words equal to the dirty value */
            WIN(YHX_COH_CLEAN, 0);                               /* write the dirty lines back */
            HOST_CHECK(bad[D1], w0, sy);
            { uint64_t m = 0; for (uint32_t i = 0; i < w0; i++) m += hw[i] != yhx_coh_word(i, sx); bad[D1] += m; }
            /* dirty lines resident at a DMA write's destination */
            OP(YHX_COH_CLEAN, 0);
            NEXT(); WIN(YHX_COH_WRITE, 0);                       /* window dirty */
            NEXT(); DMA(YHX_COH_DMA_WRITE);
            HOST_CHECK(inf[I_HOSTDIRTY], 0, seed);
            WIN(YHX_COH_CLEAN, 0);
            HOST_CHECK(inf[I_CLOBBER], 0, seed);
            /* ownership chain, same buffer every round */
            OP(YHX_COH_CLEAN, 0);
            HOST_WRITE(); bad[CH] += OP(YHX_COH_READ, YHX_COH_MAINTAIN);
            NEXT(); OP(YHX_COH_WRITE, YHX_COH_MAINTAIN);
            bad[CH] += DMA(YHX_COH_DMA_READ);
            NEXT(); DMA(YHX_COH_DMA_WRITE);
            HOST_CHECK(bad[CH], 0, seed);
            HOST_WRITE(); bad[CH] += OP(YHX_COH_READ, YHX_COH_MAINTAIN);
        }
        OP(YHX_COH_CLEAN, 0);
        OP(YHX_COH_UNMAP, 0);
        int ok = err == 0 && ctl_rounds == (uint32_t)rounds && busy_min == ((cfg & 1) ? 4u : 0u);
        printf("DMACOH len=%u %s %s rounds=%d errors=%u busy_min=%u control: stale words %" PRIu64 " in %u/%d rounds\n", len,
               (cfg & 2) ? "strided" : "contig", (cfg & 1) ? "busy" : "idle", rounds, err, busy_min, stale, ctl_rounds, rounds);
        printf("  required (wrong words):");
        for (int i = 0; i < NREQ; i++) { printf(" %s=%" PRIu64, rn[i], bad[i]); ok &= bad[i] == 0; }
        printf("\n  recorded (words):");
        for (int i = 0; i < NINF; i++) printf(" %s=%" PRIu64, in[i], inf[i]);
        printf("\nRESULT dmacoh_%s cfg=%d\n", ok ? "ok" : "failed", cfg);
        fflush(stdout);
        all_ok &= ok;
        p_unmap(CDSP_DOMAIN_ID, fd, hw, len);
        p_free(hw);
    }
    printf("RESULT dmacoh_all_%s\n", all_ok ? "ok" : "failed");
    return !all_ok;
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    int power = argc > 2 ? atoi(argv[2]) : 0;
    setenv("ADSP_LIBRARY_PATH", dir, 1);
    setenv("DSP_LIBRARY_PATH", dir, 1);

    void *lib = dlopen("libcdsprpc.so", RTLD_NOW);
    if (!lib) { printf("RESULT no_fastrpc: %s\n", dlerror()); return 2; }
    pfn_session_control p_ctl = (pfn_session_control)dlsym(lib, "remote_session_control");
    pfn_open p_open = (pfn_open)dlsym(lib, "remote_handle64_open");
    pfn_close p_close = (pfn_close)dlsym(lib, "remote_handle64_close");
    pfn_rpcmem_alloc p_alloc = (pfn_rpcmem_alloc)dlsym(lib, "rpcmem_alloc");
    pfn_rpcmem_free p_free = (pfn_rpcmem_free)dlsym(lib, "rpcmem_free");
    p_invoke = (pfn_invoke)dlsym(lib, "remote_handle64_invoke");
    if (!p_ctl || !p_open || !p_close || !p_invoke) { printf("RESULT missing_fastrpc_symbols\n"); return 2; }

    struct remote_rpc_control_unsigned_module ctl = {CDSP_DOMAIN_ID, 1};
    printf("unsigned_module rc=0x%x\n", p_ctl(DSPRPC_CONTROL_UNSIGNED_MODULE, &ctl, sizeof(ctl)));
    uint64_t h = 0;
    int rc = p_open("file:///libyhx_skel.so?yhx_skel_handle_invoke&_modver=1.0&_dom=cdsp", &h);
    printf("open rc=0x%x h=0x%" PRIx64 "\n", rc, h);
    if (rc) { printf("RESULT open_failed\n"); return 3; }

    yhx_info info;
    memset(&info, 0, sizeof(info));
    rc = call(h, YHX_M_INFO, NULL, 0, NULL, 0, &info, sizeof(info));
    printf("INFO rc=0x%x skel=%u syms=0x%x hvx_units=0x%x vtcm_total=%u vtcm_avail=%u sysenv0=0x%x\n", rc,
           info.skel_version, info.syms, info.hvx_units, info.vtcm_total, info.vtcm_avail, info.sysenv_word0);

    if (argc > 2 && !strcmp(argv[2], "dmacoh")) {
        const int frc = rc ? 1 : dma_coherence(lib, h, argc > 3 ? atoi(argv[3]) : 100);
        p_close(h);
        return frc;
    }

    const uint32_t missing = YHX_SYM_GGML_NEEDS & ~info.syms;
    printf("RESULT info_%s missing=0x%08x\n", (rc == 0 && missing == 0) ? "ok" : "missing_symbols", missing);

    for (uint32_t n = 1; n <= 6; n += 5) {
        yhx_thr_args ta = {.nthreads = n, .iters = 1000000};
        yhx_thr_result tr;
        memset(&tr, 0, sizeof(tr));
        rc = call(h, YHX_M_THREADS, &ta, sizeof(ta), NULL, 0, &tr, sizeof(tr));
        printf("THREADS n=%u rc=0x%x created=%d joined=%d hvx_locked=%d pcycles=%" PRIu64 "\n", n, rc, tr.created,
               tr.joined, tr.hvx_locked, tr.pcycles);
    }

    uint32_t len = 65536;
    uint8_t *src = p_alloc ? p_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, (int)len) : NULL;
    if (!src) src = aligned_alloc(4096, len);
    for (uint32_t i = 0; i < len; i++) src[i] = (uint8_t)(i * 131u + 7u);
    yhx_dma_args da = {.len = len};
    yhx_dma_result dr;
    memset(&dr, 0, sizeof(dr));
    rc = call(h, YHX_M_DMA, &da, sizeof(da), src, len, &dr, sizeof(dr));
    printf("DMA rc=0x%x ctx=%u done=%u mismatches=%u polls=%u pcycles=%" PRIu64 "\n", rc, dr.ctx, dr.done,
           dr.mismatches, dr.polls, dr.pcycles);

    /* fp16, K = 32: 1.0 x 1.0 -> 32.0 (0x5000); 0.5 x 3.0 -> 48.0 (0x5200). */
    const uint16_t cases[2][3] = {{0x3c00, 0x3c00, 0x5000}, {0x3800, 0x4200, 0x5200}};
    for (int c = 0; c < 2; c++) {
        yhx_hmx_args ha = {.power = (uint32_t)power, .a_bits = cases[c][0], .w_bits = cases[c][1], .reps = 1000,
                           .kind = YHX_HMX_F16};
        yhx_hmx_result hr;
        memset(&hr, 0, sizeof(hr));
        rc = call(h, YHX_M_HMX, &ha, sizeof(ha), NULL, 0, &hr, sizeof(hr));
        printf("HMX-F16 case=%d rc=0x%x power_rc=0x%x/0x%x ctx=%u vtcm=0x%x/%u lock_rc=0x%x ran=%u out=0x%04x (%.3f, "
               "expect %.3f) match=%u/1024 pcycles=%" PRIu64 " release=0x%x\n",
               c, rc, hr.power_rc, hr.power2_rc, hr.ctx, hr.vtcm_ptr, hr.vtcm_size, hr.hmx_lock_rc, hr.ran, hr.out_first,
               f16_to_f32((uint16_t)hr.out_first), f16_to_f32(cases[c][2]), hr.n_match, hr.pcycles, hr.release_rc);
        print_cr(&hr);
        if (hr.ran)
            printf("RESULT hmx_f16_%s case=%d\n", (hr.out_first == cases[c][2] && hr.n_match == 1024) ? "ok" : "wrong", c);
        else
            printf("RESULT hmx_f16_not_run case=%d\n", c);
    }

    /* int8 W8A8, K = 32: expected 32 * a * w in all 2048 outputs (u8 activations, s8 weights). */
    const int w8cases[4][2] = {{3, -5}, {100, 7}, {17, -29}, {1, 1}};
    for (int c = 0; c < 4; c++) {
        const int av = w8cases[c][0], wv = w8cases[c][1], expect = 32 * av * wv;
        yhx_hmx_args ha = {.power = (uint32_t)power, .a_bits = (uint32_t)av, .w_bits = (uint32_t)(uint8_t)(int8_t)wv,
                           .reps = 1000, .kind = YHX_HMX_W8A8};
        yhx_hmx_result hr;
        memset(&hr, 0, sizeof(hr));
        rc = call(h, YHX_M_HMX, &ha, sizeof(ha), NULL, 0, &hr, sizeof(hr));
        printf("HMX-W8A8 case=%d a=%d w=%d rc=0x%x lock_rc=0x%x ran=%u out=%d (expect %d) match=%u/2048 pcycles=%" PRIu64
               "\n",
               c, av, wv, rc, hr.hmx_lock_rc, hr.ran, (int)(int32_t)hr.out_first, expect, hr.n_match, hr.pcycles);
        print_cr(&hr);
        if (hr.ran)
            printf("RESULT hmx_w8a8_%s case=%d\n",
                   ((int)(int32_t)hr.out_first == expect && hr.n_match == 2048) ? "ok" : "wrong", c);
        else
            printf("RESULT hmx_w8a8_not_run case=%d\n", c);
    }

    /* COHERE: a host buffer mapped the way ggml maps its tensors, kept mapped across calls. */
    pfn_rpcmem_to_fd p_to_fd = (pfn_rpcmem_to_fd)dlsym(lib, "rpcmem_to_fd");
    pfn_fastrpc_mmap p_fmmap = (pfn_fastrpc_mmap)dlsym(lib, "fastrpc_mmap");
    pfn_fastrpc_munmap p_fmunmap = (pfn_fastrpc_munmap)dlsym(lib, "fastrpc_munmap");
    const uint32_t sizes[2] = {256u << 10, 4u << 20};
    for (int si = 0; si < 2; si++) {
        const uint32_t mlen = sizes[si];
        uint8_t *mb = p_alloc ? p_alloc(RPCMEM_HEAP_ID_SYSTEM, RPCMEM_DEFAULT_FLAGS, (int)mlen) : NULL;
        int fd = (mb && p_to_fd) ? p_to_fd(mb) : -1;
        if (!mb || fd < 0 || !p_fmmap) {
            printf("RESULT coherence_skipped len=%u (rpcmem/fastrpc_mmap missing)\n", mlen);
            if (mb && p_free) p_free(mb);
            continue;
        }
        uint32_t *hw = (uint32_t *)mb;
        const uint32_t nw = mlen / 4;
        for (uint32_t i = 0; i < nw; i++) hw[i] = yhx_coh_word(i, 0x1111u);
        int mrc = p_fmmap(CDSP_DOMAIN_ID, fd, mb, 0, mlen, FASTRPC_MAP_FD);
        yhx_coh_result r[8];
        memset(r, 0, sizeof(r));
#define COH(k, op_, seed_, fl_)                                                                                    \
    do {                                                                                                          \
        yhx_coh_args ca = {.fd = fd, .len = mlen, .op = (op_), .seed = (seed_), .flags = (fl_)};                  \
        rc |= call(h, YHX_M_COHERE, &ca, sizeof(ca), NULL, 0, &r[k], sizeof(r[k]));                               \
    } while (0)
        rc = 0;
        COH(0, YHX_COH_MAP, 0, 0);
        const int mapped = r[0].va != 0 && r[0].va != 0xffffffffu;
        uint32_t w3 = 0, w4 = 0, w5 = 0;
        if (mapped) {
            COH(1, YHX_COH_READ, 0x1111u, YHX_COH_MAINTAIN);                 /* first touch */
            for (uint32_t i = 0; i < nw; i++) hw[i] = yhx_coh_word(i, 0x2222u); /* host rewrites the buffer */
            COH(2, YHX_COH_READ, 0x2222u, 0);                                /* stale lines without maintenance? */
            COH(3, YHX_COH_READ, 0x2222u, YHX_COH_MAINTAIN);                 /* must be exact */
            COH(4, YHX_COH_WRITE, 0x3333u, YHX_COH_MAINTAIN);
            for (uint32_t i = 0; i < nw; i++) w3 += (hw[i] != yhx_coh_word(i, 0x3333u)); /* must be exact */
            COH(5, YHX_COH_WRITE, 0x4444u, 0);
            for (uint32_t i = 0; i < nw; i++) w4 += (hw[i] != yhx_coh_word(i, 0x4444u)); /* informative */
            COH(6, YHX_COH_UNMAP, 0, 0);
            for (uint32_t i = 0; i < nw; i++) w5 += (hw[i] != yhx_coh_word(i, 0x4444u)); /* after unmap */
        }
#undef COH
        printf("COHERE len=%u fastrpc_mmap=0x%x rc=0x%x va=0x%x first_read=%u stale_read_without=%u read_with=%u "
               "host_after_clean=%u host_without_clean=%u host_after_unmap=%u munmap=%d futex_wake=0x%x\n",
               mlen, mrc, rc, r[0].va, r[1].mismatches, r[2].mismatches, r[3].mismatches, w3, w4, w5, r[6].rc,
               r[6].futex_wake_rc);
        printf("COHERE-TIME len=%u inv_before_read: %" PRIu64 " pcycles %.1f us; clean_after_write: %" PRIu64
               " pcycles %.1f us\n",
               mlen, r[3].flush_pcycles, r[3].flush_ticks / 19.2, r[4].flush_pcycles, r[4].flush_ticks / 19.2);
        const int ok = rc == 0 && mapped && r[1].words == nw && r[1].mismatches == 0 && r[3].mismatches == 0 &&
                       r[4].words == nw && w3 == 0 && r[6].rc == 0;
        printf("RESULT coherence_%s len=%u\n", ok ? "ok" : "failed", mlen);
        if (p_fmunmap && mrc == 0) p_fmunmap(CDSP_DOMAIN_ID, fd, mb, mlen);
        p_free(mb);
    }

    if (p_free && src) p_free(src);
    p_close(h);
    return 0;
}
