/* SPDX-License-Identifier: MIT
 * coh2, DSP side: do ggml-hexagon's DMA transfers (chains linked with dmlink, and its dma_proxy thread) and the library's
 * ranged cache maintenance stay coherent while HVX threads use the caches and another thread runs HMX? Synthetic buffers,
 * bounded loops. HMX instructions run only after the power vote, the VTCM and the HMX lock have all succeeded. If a
 * transfer does not finish, nothing is freed or unmapped any more (COH2_STUCK): the host must end the process.
 * With COH2_MODEL the same file runs on a desktop on a model of the hardware (coh2_model.h), which checks this code and the
 * host's checks, not the hardware. */
#include <stddef.h>
#include <stdint.h>
#include "coh2_proto.h"
#ifdef COH2_MODEL
#include "coh2_model.h"
#else
#include "coh2_hw.h"
#endif
#define EXPORT __attribute__((visibility("default")))

typedef struct { void *pv; uint32_t nLen; } dsp_buf;
typedef union { dsp_buf buf; uint64_t h64; } dsp_arg;

enum { CHUNK = 128u << 10, PIECES = 16, ROW = 256, PITCH = 2048, HMX_AREA = 64u << 10, STACK = 16384 };
static uint8_t *g_va;
static uint32_t g_len, g_ctx, g_hmx_ok, g_started, g_stuck;
static int32_t g_power_rc, g_power_key;
static uint8_t *g_vtcm;
static uint8_t g_stacks[COH2_NHVX + 1][STACK] __attribute__((aligned(128)));
static qurt_thread_t g_tid[COH2_NHVX + 1];
static atomic_uint g_end, g_hvx_rounds[COH2_NHVX], g_hmx_rounds;
static uint32_t g_hvx_locked[COH2_NHVX], g_hvx_bad[COH2_NHVX], g_hmx_bad;
static int32_t g_lock_rc, g_unlock_rc;

/* ---- the load ---- */
#define HWORDS 16384u
static uint32_t g_work[COH2_NHVX][HWORDS] __attribute__((aligned(128)));
static void hvx_entry(void *arg) {
    const uint32_t t = (uint32_t) (uintptr_t) arg;
    if (qurt_hvx_lock(QURT_HVX_MODE_128B) != 0) return;
    g_hvx_locked[t] = 1;
    uint32_t *b = g_work[t], key = 0;
    for (uint32_t i = 0; i < HWORDS; i++) b[i] = yhx_coh_word(i, t);
    for (uint32_t n = 1; !atomic_load(&g_end); n++) {
        const uint32_t next = n * 2654435761u;
        const vec_t x = VSPLAT(key ^ next); /* every pass changes every line, and the next one checks it */
        for (uint32_t i = 0; i < HWORDS; i += VW) VST(b + i, VXOR(VLD(b + i), x));
        key = next;
        if (n % 8 == 0) for (uint32_t i = n % 61; i < HWORDS; i += 61) g_hvx_bad[t] += b[i] != (yhx_coh_word(i, t) ^ key);
        atomic_fetch_add(&g_hvx_rounds[t], 1);
    }
    for (uint32_t i = 0; i < HWORDS; i++) g_hvx_bad[t] += b[i] != (yhx_coh_word(i, t) ^ key);
    qurt_hvx_unlock();
}
static void hmx_entry(void *arg) {
    (void) arg;
    g_lock_rc = HAP_compute_res_hmx_lock(g_ctx);
    if (g_lock_rc != 0) return; /* no HMX instruction without the lock */
    uint8_t *v = g_vtcm;
    volatile uint16_t *act = (volatile uint16_t *) v, *wt = (volatile uint16_t *) (v + 2048), *out = (volatile uint16_t *) (v + 8192);
    volatile uint32_t *sc = (volatile uint32_t *) (v + 4096);
    for (int i = 0; i < 64; i++) sc[i] = i < 32 ? 0x3c00u : 0;
    for (uint32_t n = 0; !atomic_load(&g_end); n++) {
        const int c = n & 1; /* 32 x 1.0 x 1.0 = 32.0; 32 x 0.5 x 3.0 = 48.0 */
        for (int i = 0; i < 1024; i++) { act[i] = c ? 0x3800 : 0x3c00; wt[i] = c ? 0x4200 : 0x3c00; out[i] = 0; }
        hw_hmx_tile(v, v + 2048, v + 4096, v + 8192, 64);
        for (int i = 0; i < 1024; i++) g_hmx_bad += out[i] != (c ? 0x5200 : 0x5000);
        atomic_fetch_add(&g_hmx_rounds, 1);
    }
    g_unlock_rc = HAP_compute_res_hmx_unlock(g_ctx);
}
static uint32_t hvx_rounds(void) { uint32_t n = 0; for (int i = 0; i < COH2_NHVX; i++) n += atomic_load(&g_hvx_rounds[i]); return n; }

static int stop(coh2_result *r) {
    atomic_store(&g_end, 1);
    for (int i = 0; i <= COH2_NHVX; i++) { int st = 0; if (g_tid[i]) qurt_thread_join(g_tid[i], &st); g_tid[i] = 0; }
    if (g_started >= 3) { r->left = hw_depth(0) + hw_depth(1); hw_dma_stop(); }
    r->release_rc = g_started >= 2 ? HAP_compute_res_release(g_ctx) : COH2_NOT_CALLED; /* no DMA and no HMX use VTCM now */
    if (g_started >= 1) yhx_power_stop(&g_power_key);
    g_started = 0;
    g_ctx = 0;
    for (int i = 0; i < COH2_NHVX; i++) { r->hvx_locked += g_hvx_locked[i]; r->hvx_bad += g_hvx_bad[i]; }
    r->hvx_rounds = hvx_rounds(); r->hmx_rounds = atomic_load(&g_hmx_rounds); r->hmx_bad = g_hmx_bad;
    r->power_rc = g_power_rc; r->hmx_active = g_hmx_ok; r->hmx_lock_rc = g_lock_rc; r->hmx_unlock_rc = g_unlock_rc;
    return 0;
}
static int start(const coh2_args *a, coh2_result *r) {
    compute_res_attr_t at;
    void *p = NULL;
    unsigned int size = 0;
    const int hmx = (a->flags & COH2_HMX) != 0;
    if (g_started) return -10;
    g_hmx_bad = 0; g_lock_rc = g_unlock_rc = COH2_NOT_CALLED;
    atomic_store(&g_end, 0); atomic_store(&g_hmx_rounds, 0);
    for (int i = 0; i < COH2_NHVX; i++) { g_hvx_locked[i] = g_hvx_bad[i] = 0; atomic_store(&g_hvx_rounds[i], 0); }
    g_power_rc = yhx_power_start(&g_power_key, HTP_POWER_MODE_HIGH_PERFORMANCE, hmx, &g_hmx_ok);
    g_started = 1;
    HAP_compute_res_attr_init(&at);
    HAP_compute_res_attr_set_serialize(&at, 0);
    HAP_compute_res_attr_set_vtcm_param_v2(&at, 1u << 20, 1u << 20, 1u << 20);
    if (hmx) HAP_compute_res_attr_set_hmx_param(&at, 1);
    g_ctx = HAP_compute_res_acquire(&at, 1000000);
    if (!g_ctx) { stop(r); return -11; }
    g_started = 2;
    if (HAP_compute_res_attr_get_vtcm_ptr_v2(&at, &p, &size) != 0 || !p || size < HMX_AREA + CHUNK) { stop(r); return -12; }
    g_vtcm = p;
    if (hw_dma_start() != 0) { stop(r); return -13; }
    g_started = 3;
    if (hmx && g_hmx_ok && g_power_rc == 0 && hw_thread(&g_tid[COH2_NHVX], g_stacks[COH2_NHVX], STACK, hmx_entry, NULL) != 0) { g_tid[COH2_NHVX] = 0; stop(r); return -14; }
    for (int i = 0; (a->flags & COH2_HVX) && i < COH2_NHVX; i++)
        if (hw_thread(&g_tid[i], g_stacks[i], STACK, hvx_entry, (void *) (uintptr_t) i) != 0) { g_tid[i] = 0; stop(r); return -15; }
    /* wait until the load runs, but not for ever; the host sees from the counts whether it did */
    for (uint32_t t0 = now_us(); now_us() - t0 < 200000u;) {
        int up = !(a->flags & COH2_HMX) || atomic_load(&g_hmx_rounds) > 0;
        for (int i = 0; (a->flags & COH2_HVX) && i < COH2_NHVX; i++) up &= atomic_load(&g_hvx_rounds[i]) > 0;
        if (up) break;
        hw_pause();
    }
    r->vtcm_size = size; r->hmx_active = g_hmx_ok; r->power_rc = g_power_rc; r->hmx_lock_rc = g_lock_rc;
    return 0;
}

static int dma(const coh2_args *a, coh2_result *r) {
    const int proxy = (a->flags & COH2_PROXY) != 0, strided = (a->flags & COH2_STRIDED) != 0, wr = a->op == COH2_DMA_WRITE;
    if (g_started < 3) return -20;
    if (a->len % CHUNK) return -21;
    volatile uint32_t *vt = (volatile uint32_t *) (g_vtcm + HMX_AREA);
    const uint32_t v0 = hvx_rounds(), h0 = atomic_load(&g_hmx_rounds);
    r->words = a->len / 4;
    r->first_bad = ~0u;
    for (uint32_t off = 0; off < a->len; off += CHUNK) {
        for (uint32_t i = 0; i < CHUNK / 4; i++) vt[i] = wr ? yhx_coh_word(off / 4 + i, a->seed) : 0xdeadbeefu;
        /* all pieces are queued before any is waited for, so each descriptor is linked behind one that may still run */
        for (uint32_t k = 0; k < PIECES; k++) {
            const uint32_t o = strided ? (k % 8) * ROW + (k / 8) * (CHUNK / 2) : k * (CHUNK / PIECES);
            uint8_t *m = g_va + off + o, *v = g_vtcm + HMX_AREA + o;
            if (!hw_push(proxy, wr ? m : v, wr ? v : m, strided ? PITCH : CHUNK / PIECES, strided ? ROW : CHUNK / PIECES, strided ? CHUNK / 2 / PITCH : 1)) r->rc = -22;
        }
        const uint32_t depth = hw_depth(proxy), t0 = now_us();
        if (depth > r->chain) r->chain = depth;
        if (!hw_done(proxy)) {
            r->in_flight++;
            while (!hw_done(proxy)) if (now_us() - t0 > 2000000u) { g_stuck = 1; return COH2_STUCK; }
        }
        hw_drain(proxy);
        for (uint32_t i = 0; !wr && i < CHUNK / 4; i++)
            if (vt[i] != yhx_coh_word(off / 4 + i, a->seed) && !r->mismatches++) r->first_bad = off / 4 + i;
    }
    r->hvx_moved = hvx_rounds() - v0;
    r->hmx_moved = atomic_load(&g_hmx_rounds) - h0;
    return r->rc;
}
/* ---- the copy suite: what a same-type CONCAT of the regular kernel does to memory ---- */
static int wait_dma(coh2_result *r) {
    const uint32_t depth = hw_depth(0), t0 = now_us();
    if (depth > r->chain) r->chain = depth;
    if (!hw_done(0)) {
        r->in_flight++;
        while (!hw_done(0)) if (now_us() - t0 > 2000000u) { g_stuck = 1; return COH2_STUCK; }
    }
    hw_drain(0);
    return 0;
}
static uint8_t g_rd_stack[STACK] __attribute__((aligned(128)));
static atomic_uint g_rd_end, g_rd_lines;
static volatile uint32_t g_rd_sink;
static void reader_entry(void *arg) {
    (void) arg;
    uint32_t x = 0;
    while (!atomic_load(&g_rd_end)) for (uint32_t o = 0; o < g_len && !atomic_load(&g_rd_end); o += 64) {
        x ^= ld32((const volatile uint32_t *) (g_va + o));
        atomic_fetch_add(&g_rd_lines, 1);
    }
    g_rd_sink = x;
}
static struct htp_tensor tens(uint32_t off, uint32_t row, uint32_t rows, uint32_t heads, uint32_t pitch) {
    struct htp_tensor t;
    memset(&t, 0, sizeof t);
    t.data = (uintptr_t) (g_va + off);
    t.type = HTP_TYPE_F16;
    t.ne[0] = row / 2; t.ne[1] = rows; t.ne[2] = heads; t.ne[3] = 1;
    t.nb[0] = 2; t.nb[1] = row; t.nb[2] = row * pitch; t.nb[3] = row * pitch * heads;
    return t;
}
static int copy_suite(const coh2_args *a, coh2_result *r) {
    const coh2_geo *g = &a->geo;
    if (g_started < 3) return -20;
    if (g->dim > 1 || !g->heads || !g->ra || !g->rb || g->ra > g->S || (g->dim ? g->ba != g->bb : g->ra != g->rb) || (g->ba | g->bb) & 3 || !g->ba || !g->bb) return -30;
    const coh2_lay l = coh2_layout(g);
    if (l.end > g_len || l.d_row > COH2_ROW_MAX) return -31;
    static uint32_t row[COH2_ROW_MAX / 4];
    volatile uint32_t *vt = (volatile uint32_t *) (g_vtcm + HMX_AREA);
    const uint32_t v0 = hvx_rounds(), h0 = atomic_load(&g_hmx_rounds);
    int rc = 0;
    r->first_bad = ~0u;
    if (a->op == COH2_COPY) {
        const struct htp_tensor A = tens(0, g->ba, g->ra, g->heads, g->S), N = tens(l.n, g->bb, g->rb, g->heads, g->rb);
        const struct htp_tensor D = tens(l.d, l.d_row, l.d_rows, g->heads, l.d_rows);
        struct htp_tensor v[2] = { D, D }; /* as in concat_regular() */
        for (int d = 0; d < 4; d++) { v[0].ne[d] = A.ne[d]; v[1].ne[d] = N.ne[d]; }
        v[1].data += A.ne[g->dim] * D.nb[g->dim];
        const struct htp_tensor *src[2] = { &A, &N };
        qurt_thread_t t = 0;
        if (a->flags & COH2_READERS) {
            atomic_store(&g_rd_end, 0); atomic_store(&g_rd_lines, 0);
            hw_model_lock(1);
            if (hw_thread(&t, g_rd_stack, STACK, reader_entry, NULL) != 0) { hw_model_lock(0); return -32; }
            for (uint32_t t0 = now_us(); atomic_load(&g_rd_lines) < 1000 && now_us() - t0 < 200000u;) hw_pause();
        }
        const uint32_t n0 = atomic_load(&g_rd_lines), t1 = now_us();
        do { /* with readers: again until they have read during a copy, at most 1 s */
            for (int k = 0; k < 2 && !rc; k++) {
                const uint32_t rows = src[k]->ne[1] * src[k]->ne[2] - (k && (a->flags & COH2_DROP) ? 1 : 0);
                dma_cpy_sametype_sameshape_range(hw_queue(), &v[k], src[k], 2, 0, rows);
                rc = wait_dma(r);
            }
            r->readers_moved = atomic_load(&g_rd_lines) - n0;
            if ((a->flags & COH2_READERS) && !r->readers_moved) hw_pause();
        } while (!rc && (a->flags & COH2_READERS) && !r->readers_moved && now_us() - t1 < 1000000u);
        if (a->flags & COH2_READERS) { int st = 0; atomic_store(&g_rd_end, 1); qurt_thread_join(t, &st); hw_model_lock(0); }
    } else if (a->op == COH2_DMA_ROWS) {
        const uint32_t w = g->ba / 4, max = CHUNK / g->ba;
        for (uint32_t h = 0; h < g->heads && !rc; h++) for (uint32_t i = 0, n; i < g->ra && !rc; i += n) {
            n = g->ra - i < max ? g->ra - i : max;
            const uint32_t at = (h * g->S + i) * w;
            for (uint32_t k = 0; k < n * w; k++) vt[k] = yhx_coh_word(at + k, a->seed);
            if (!hw_push2(g_va + at * 4, g_vtcm + HMX_AREA, g->ba, g->ba, g->ba, n)) return -22;
            rc = wait_dma(r);
        }
    } else { /* compare D: words j0 to j1 */
        const int dma_ = a->op == COH2_COPY_CHECK, vec = (a->flags & COH2_VECTOR) != 0;
        uint32_t j0 = 0, j1 = l.d_words;
        const uint32_t dw = l.d_row / 4;
        const uint32_t *D = (const uint32_t *) (g_va + l.d);
        if (!dma_ && a->win_len) { j0 = (a->win_off - l.d) / 4; j1 = j0 + a->win_len / 4; if (a->win_off < l.d || j1 > l.d_words || (a->win_off | a->win_len) & 127) return -33; }
        if (!dma_ && vec && qurt_hvx_lock(QURT_HVX_MODE_128B) != 0) return -6;
        if (!dma_ && (a->flags & COH2_MAINTAIN)) { yhx_clean_inv_range((uintptr_t) (g_va + l.d + j0 * 4), (j1 - j0) * 4); yhx_cache_sync(); }
        r->words = j1 - j0;
        uint32_t rw = j0 / dw, col = j0 % dw, tmp[VW] __attribute__((aligned(128)));
        coh2_d_row(g, &l, rw, a->seed, a->seed2, row);
        for (uint32_t j = j0; j < j1; j++) {
            uint32_t x;
            if (dma_) {
                if (j % (CHUNK / 4) == 0) {
                    const uint32_t n = (l.d_words - j) * 4 < CHUNK ? (l.d_words - j) * 4 : CHUNK;
                    for (uint32_t k = 0; k < n / 4; k++) vt[k] = 0xdeadbeefu;
                    if (!hw_push2(g_vtcm + HMX_AREA, g_va + l.d + j * 4, n, n, n, 1)) return -22;
                    if ((rc = wait_dma(r)) != 0) return rc;
                }
                x = vt[j % (CHUNK / 4)];
            } else if (vec) { /* D starts on a page: whole vectors as long as they last */
                if (j % VW == 0 && j + VW <= j1) *(vec_t *) tmp = VLD(D + j);
                x = j - j % VW + VW <= j1 ? tmp[j % VW] : ld32(D + j);
            } else x = ld32(D + j);
            if (col == dw) { col = 0; coh2_d_row(g, &l, ++rw, a->seed, a->seed2, row); }
            if (x != row[col++] && !r->mismatches++) r->first_bad = j;
        }
        if (!dma_ && vec) qurt_hvx_unlock();
    }
    r->hvx_moved = hvx_rounds() - v0;
    r->hmx_moved = atomic_load(&g_hmx_rounds) - h0;
    return rc;
}
static void maintain(uint8_t *p, uint32_t n, coh2_result *r) {
    const uint32_t t0 = now_us();
    yhx_clean_inv_range((uintptr_t) p, n);
    yhx_cache_sync();
    r->maintain_us = now_us() - t0;
}
static int run(const coh2_args *a, coh2_result *r) {
    r->version = COH2_VERSION;
    if (g_stuck) return COH2_STUCK;
    if (a->op == COH2_START) return start(a, r);
    if (a->op == COH2_STOP) return stop(r);
    if (a->op == COH2_MAP) {
        if (g_va) return -1;
        void *va = HAP_mmap(NULL, (int) a->len, HAP_PROT_READ | HAP_PROT_WRITE, 0, a->fd, 0);
        if (!va || va == (void *) -1) return -2;
        g_va = va; g_len = a->len;
        return 0;
    }
    if (!g_va || a->len != g_len) return -3;
    if (a->op == COH2_UNMAP) { /* every DMA call has drained its queue before it returned */
        const int rc = HAP_munmap(g_va, (int) g_len);
        g_va = NULL; g_len = 0;
        return rc;
    }
    if (a->op == COH2_DMA_READ || a->op == COH2_DMA_WRITE) return dma(a, r);
    if (a->op >= COH2_COPY && a->op <= COH2_DMA_ROWS) return copy_suite(a, r);
    const uint32_t wo = a->win_len ? a->win_off : 0, wl = a->win_len ? a->win_len : g_len;
    if ((wo | wl) & 127 || wo + wl > g_len || wo + wl < wo) return -4;
    if (a->op == COH2_CLEAN) { maintain(g_va + wo, wl, r); return 0; }
    if (a->op != COH2_LOAD && a->op != COH2_STORE) return -5;
    const int vec = (a->flags & COH2_VECTOR) != 0;
    if (vec && qurt_hvx_lock(QURT_HVX_MODE_128B) != 0) return -6;
    uint32_t *w = (uint32_t *) g_va;
    const uint32_t i0 = wo / 4, i1 = (wo + wl) / 4;
    r->words = i1 - i0;
    r->first_bad = ~0u;
    if (a->op == COH2_LOAD && (a->flags & COH2_MAINTAIN)) maintain(g_va + wo, wl, r);
    for (uint32_t i = i0; i < i1; i += VW) {
        uint32_t t[VW] __attribute__((aligned(128)));
        for (uint32_t k = 0; k < VW; k++) t[k] = yhx_coh_word(i + k, a->seed);
        if (a->op == COH2_STORE) {
            if (vec) VST(w + i, *(vec_t *) t);
            else for (uint32_t k = 0; k < VW; k++) st32(w + i + k, t[k]);
        } else {
            uint32_t bad = 0;
            if (vec) bad = vec_diff(VLD(w + i), *(vec_t *) t);
            else for (uint32_t k = 0; k < VW; k++) bad += ld32(w + i + k) != t[k];
            if (bad && !r->mismatches) r->first_bad = i;
            r->mismatches += bad;
        }
    }
    if (a->op == COH2_STORE && (a->flags & COH2_MAINTAIN)) maintain(g_va + wo, wl, r);
    if (vec) qurt_hvx_unlock();
    return 0;
}

EXPORT int coh2_skel_handle_invoke(uint64_t h, uint32_t sc, dsp_arg *pra) {
    (void) h;
    switch (YHX_SCALARS_METHOD(sc)) {
    case 0:
        if (YHX_SCALARS_INBUFS(sc) != 2 || YHX_SCALARS_OUTHANDLES(sc) != 1) return 0x20;
        pra[2].h64 = 0x43483201u;
        return 0;
    case 1: return 0;
    case COH2_M_RUN: {
        coh2_args a;
        coh2_result r;
        if (YHX_SCALARS_INBUFS(sc) != 1 || YHX_SCALARS_OUTBUFS(sc) != 1 || pra[0].buf.nLen < sizeof a || pra[1].buf.nLen < sizeof r) return 0x21;
        memcpy(&a, pra[0].buf.pv, sizeof a);
        memset(&r, 0, sizeof r);
        r.rc = run(&a, &r);
        memcpy(pra[1].buf.pv, &r, sizeof r);
        if (r.rc) FARF(ERROR, "coh2: op %u rc %d", (unsigned) a.op, (int) r.rc);
        return 0;
    }
    default: return 0x1f;
    }
}
#ifdef COH2_MODEL /* the model's remote_handle64_invoke() ends here; both argument layouts are 16 bytes on a 64-bit desktop */
_Static_assert(sizeof(dsp_arg) == 16, "argument layout");
static int model_invoke(uint64_t h, uint32_t sc, void *p) { return coh2_skel_handle_invoke(h, sc, p); }
__attribute__((constructor)) static void model_init(void) { g_invoke = model_invoke; }
#endif
