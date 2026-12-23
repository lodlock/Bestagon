/* SPDX-License-Identifier: MIT
 * coh2, arm64 side: the expanded coherency probe. Runs coh2_skel.c in an unsigned cDSP process (FastRPC through the phone's
 * libcdsprpc.so, as ../yhx_probe.c) and moves synthetic patterns between the host, the DSP caches and DMA.
 *   coh2_host <dir with libcoh2_skel.so> [rounds=12] [only=<load>] [suite=all|dma|copy] [big=1|0]     load: idle, hvx, hvx+hmx
 * suite copy (the DDR to DDR copies of a same-type CONCAT, phone/NAR_SYNC_DESIGN.md): see copy_config(). big=0 leaves out the NAR's real size.
 * suite dma, 24 configurations: load idle / HVX threads / HVX threads + HMX; transfers linked with dmlink / through dma_proxy;
 * contiguous / strided; 256 KiB / 4 MiB. In each round:
 *   required, one wrong word fails: transfers of a buffer that is not cached; transfers over clean stale lines; dirty lines
 *     at the source (kept, and seen once cleaned) and at the destination (cleaned before the transfer, as the library
 *     does); a chain of owners host -> DSP cache -> DMA -> DMA -> host -> DSP cache, scalar and HVX; the same after the buffer was
 *     unmapped, freed and a new one mapped
 *   negative controls, without which the zeros above would mean nothing: a cached read without maintenance must see stale
 *     words, a compare against another pattern must report every word, a cached write without maintenance must leave the host with old words
 *   recorded only: what uncleaned dirty lines do (the library never leaves any)
 * The load counts only if it ran: HVX contexts held, HMX lock and power vote accepted, both making progress during the
 * transfers, known answers right, everything released. Exit code: 0 all passed, 1 a check failed, 2 could not start,
 * 3 no wrong data, but a load could not be tested, 4 a transfer never ended (stop testing, restart the phone's DSP process). */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "coh2_proto.h"

typedef union { struct { void *pv; size_t nLen; } buf; uint64_t h64; } remote_arg; /* quic/fastrpc inc/remote.h, BSD-3-Clause */
struct unsigned_module { int domain, enable; };
static int (*p_ctl)(uint32_t, void *, uint32_t), (*p_open)(const char *, uint64_t *), (*p_close)(uint64_t);
static int (*p_invoke)(uint64_t, uint32_t, remote_arg *);
static void *(*p_alloc)(int, uint32_t, int);
static void (*p_free)(void *);
static int (*p_to_fd)(void *), (*p_map)(int, int, void *, int, size_t, int), (*p_unmap)(int, int, void *, size_t);
#define CDSP 3

static uint64_t g_h;
static coh2_result g_r;
static uint32_t *g_w, g_len, g_seed = 0x51u, g_err, g_flags;
static int g_fd = -1;
static uint32_t g_chain, g_flight, g_hvx, g_hmx;
static coh2_geo g_geo;
static uint32_t g_seed2;

static int op(uint32_t o, uint32_t flags, uint32_t seed, uint32_t off, uint32_t n) {
    coh2_args a = { .fd = g_fd, .len = g_len, .op = o, .seed = seed, .flags = flags, .win_off = off, .win_len = n, .seed2 = g_seed2, .geo = g_geo };
    remote_arg p[2] = { { .buf = { &a, sizeof a } }, { .buf = { &g_r, sizeof g_r } } };
    memset(&g_r, 0, sizeof g_r);
    const int rc = p_invoke(g_h, YHX_SCALARS_MAKE(COH2_M_RUN, 1, 1), p);
    if (rc || g_r.rc) { g_err++; printf("  op %u: invoke 0x%x rc %d\n", o, rc, g_r.rc); }
    if (g_r.rc == COH2_STUCK || (rc && g_len)) { /* no unmap, no free: the DSP process may still own the memory */
        printf("RESULT coh2_stopped: a transfer did not end or the DSP process is gone\n");
        fflush(stdout);
        _exit(4);
    }
    return (int) g_r.mismatches;
}
static uint32_t dma(uint32_t o, uint32_t seed) {
    const uint32_t bad = (uint32_t) op(o, g_flags, seed, 0, 0);
    if (g_r.chain < g_chain) g_chain = g_r.chain;
    g_flight += g_r.in_flight; g_hvx += g_r.hvx_moved; g_hmx += g_r.hmx_moved;
    return bad;
}
static uint32_t next(void) { return g_seed = g_seed * 1664525u + 1013904223u; }
static uint32_t host_write(void) { const uint32_t s = next(); for (uint32_t i = 0; i < g_len / 4; i++) g_w[i] = yhx_coh_word(i, s); return s; }
static uint32_t host_diff(uint32_t from, uint32_t to, uint32_t s) { uint32_t n = 0; for (uint32_t i = from; i < to; i++) n += g_w[i] != yhx_coh_word(i, s); return n; }
static int map(uint32_t len) {
    g_len = len;
    g_w = p_alloc(25, 1, (int) len);
    g_fd = g_w ? p_to_fd(g_w) : -1;
    if (g_fd < 0 || p_map(CDSP, g_fd, g_w, 0, len, 2) != 0) return -1;
    host_write();
    op(COH2_MAP, 0, 0, 0, 0);
    return g_r.rc;
}
static void unmap(void) {
    op(COH2_CLEAN, 0, 0, 0, 0);
    op(COH2_UNMAP, 0, 0, 0, 0);
    p_unmap(CDSP, g_fd, g_w, g_len);
    p_free(g_w);
    g_w = NULL; g_fd = -1; g_len = 0;
}

enum { FRESH, STALE_SRC, STALE_DST, DIRTY_KEPT, DIRTY_SRC, DIRTY_DST, CHAIN, CHAIN_HVX, REMAP, NREQ };
static const char *const REQ[NREQ] = { "uncached", "stale_lines_at_source", "stale_lines_at_destination", "dirty_lines_kept", "dirty_source_cleaned",
                                       "dirty_destination_cleaned", "owners", "owners_hvx", "after_remap" };
static void owners(uint32_t vec, uint64_t *bad) {
    uint32_t s = host_write();
    *bad += op(COH2_LOAD, vec | COH2_MAINTAIN, s, 0, 0);
    s = next(); op(COH2_STORE, vec | COH2_MAINTAIN, s, 0, 0);
    *bad += dma(COH2_DMA_READ, s);
    s = next(); dma(COH2_DMA_WRITE, s);
    *bad += dma(COH2_DMA_READ, s);
    *bad += host_diff(0, g_len / 4, s);
    *bad += op(COH2_LOAD, vec | COH2_MAINTAIN, s, 0, 0);
}
static int config(uint32_t load, uint32_t flags, uint32_t len, int rounds) {
    uint64_t bad[NREQ] = { 0 }, stale = 0, dirty_seen = 0, clobber = 0;
    uint32_t c_stale = 0, c_wrong = 0, c_host = 0;
    const uint32_t W = 256u << 10, WO = len - W, w0 = WO / 4, nw = len / 4;
    g_err = 0; g_chain = 99; g_flight = g_hvx = g_hmx = 0;
    g_flags = flags;
    op(COH2_CLEAN, 0, 0, 0, 0);
    for (int k = 0; k < rounds; k++) {
        uint32_t s, old;
        /* nothing cached */
        s = host_write(); bad[FRESH] += dma(COH2_DMA_READ, s);
        c_wrong += op(COH2_DMA_READ, g_flags, s ^ 0x80000001u, 0, 0) == (int) nw; /* control: the compare sees wrong data */
        s = next(); dma(COH2_DMA_WRITE, s); bad[FRESH] += host_diff(0, nw, s);
        bad[FRESH] += op(COH2_LOAD, 0, s, 0, 0);
        op(COH2_CLEAN, 0, 0, 0, 0);
        /* clean lines of the window stay in the cache and go stale */
        s = host_write(); op(COH2_LOAD, 0, s, WO, W);
        s = host_write();
        { const uint32_t n = (uint32_t) op(COH2_LOAD, 0, s, WO, W); stale += n; c_stale += n != 0; }
        bad[STALE_SRC] += dma(COH2_DMA_READ, s);
        s = next(); dma(COH2_DMA_WRITE, s); bad[STALE_DST] += host_diff(0, nw, s);
        op(COH2_CLEAN, 0, 0, WO, W); bad[STALE_DST] += op(COH2_LOAD, 0, s, WO, W);
        op(COH2_CLEAN, 0, 0, 0, 0);
        /* dirty lines where a transfer reads */
        old = host_write(); s = next(); op(COH2_STORE, k & 1 ? COH2_VECTOR : 0, s, WO, W);
        c_host += host_diff(w0, nw, s) != 0; /* control: the host cannot see them all yet */
        dirty_seen += dma(COH2_DMA_READ, old);
        op(COH2_CLEAN, 0, 0, WO, W);
        bad[DIRTY_KEPT] += host_diff(0, w0, old) + host_diff(w0, nw, s);
        op(COH2_STORE, 0, s, 0, 0); op(COH2_CLEAN, 0, 0, 0, 0);
        bad[DIRTY_SRC] += dma(COH2_DMA_READ, s);
        /* dirty lines where a transfer writes: cleaned first (required), then not (recorded) */
        op(COH2_STORE, COH2_VECTOR, next(), WO, W); op(COH2_CLEAN, 0, 0, WO, W);
        s = next(); dma(COH2_DMA_WRITE, s);
        bad[DIRTY_DST] += host_diff(0, nw, s); bad[DIRTY_DST] += op(COH2_LOAD, 0, s, WO, W);
        op(COH2_CLEAN, 0, 0, 0, 0); bad[DIRTY_DST] += host_diff(0, nw, s); /* nothing dirty was left to write over it */
        op(COH2_STORE, 0, next(), WO, W); s = next(); dma(COH2_DMA_WRITE, s); op(COH2_CLEAN, 0, 0, WO, W);
        clobber += host_diff(0, nw, s);
        owners(0, &bad[CHAIN]);
        owners(COH2_VECTOR, &bad[CHAIN_HVX]);
        op(COH2_CLEAN, 0, 0, 0, 0); /* the next round starts with nothing cached */
    }
    unmap(); /* under load; every transfer has been waited for */
    if (map(len) != 0) { printf("RESULT coh2_map_failed\n"); exit(2); }
    owners(0, &bad[REMAP]);
    owners(COH2_VECTOR, &bad[REMAP]);
    int ok = g_err == 0;
    printf("COH2 load=%s path=%s shape=%s len=%u rounds=%d errors=%u\n  required (wrong words):", load & COH2_HMX ? "hvx+hmx" : load ? "hvx" : "idle",
           flags & COH2_PROXY ? "proxy" : "dmlink", flags & COH2_STRIDED ? "strided" : "contiguous", len, rounds, g_err);
    for (int i = 0; i < NREQ; i++) { printf(" %s=%llu", REQ[i], (unsigned long long) bad[i]); ok &= bad[i] == 0; }
    const int ctl = c_stale == (uint32_t) rounds && c_wrong == (uint32_t) rounds && c_host == (uint32_t) rounds && g_chain >= 8;
    printf("\n  controls (rounds of %d): stale_seen=%u wrong_pattern_seen=%u unwritten_seen=%u; descriptors queued at once >= %u, still running when queued in %u chunks%s\n",
           rounds, c_stale, c_wrong, c_host, g_chain, g_flight, ctl ? "" : "  CONTROL FAILED");
    ok &= ctl;
    int moved = 1;
    if (load & COH2_HVX) moved &= g_hvx > 0;
    if (load & COH2_HMX) moved &= g_hmx > 0;
    printf("  load during the transfers: %u hvx, %u hmx rounds%s\n  recorded: stale words %llu, words a transfer did not read from memory %llu, words lost to dirty lines %llu\n",
           g_hvx, g_hmx, moved ? "" : "  NO PROGRESS", (unsigned long long) stale, (unsigned long long) dirty_seen, (unsigned long long) clobber);
    printf("RESULT coh2_%s\n", ok && moved ? "ok" : "failed");
    fflush(stdout);
    return ok && moved;
}

/* ---- suite copy: D = CONCAT(view of A, N) by ggml's own DDR to DDR copies, then what the NAR design needs from them.
 * required, one wrong word fails. Everything is checked by a second DMA and by the host, the bytes around each region included:
 *   fresh           nothing cached                         stale_source    clean lines of A and N that are out of date
 *   stale_dest      clean lines of the old D: the copy reaches memory, cleaning writes nothing back, a cached read afterwards is right
 *   repeated        4 rounds of "SET_ROWS" into A, copy, read D by DMA, without any maintenance, stale lines everywhere
 *   readers         another thread loads all of it through the cache while the copies run
 *   dirty_cleaned   dirty lines at source and destination, cleaned before the copy (what the library does)
 *   reuse           D is written and read through the cache as somebody else's tensor, HVX and scalar, then is a copy's target again
 *   remap           the same after the memory was unmapped, freed and mapped again
 * controls, each must fire in every round: stale lines are really there (source, destination); another pattern is reported in every word; a copy without
 * its last row is reported; dirty lines NOT cleaned: at the source the copy misses them, at the destination they overwrite its data */
enum { C_FRESH, C_STALE_SRC, C_STALE_DST, C_REPEATED, C_READERS, C_CLEANED, C_REUSE, C_REMAP, C_NREQ };
static const char *const CREQ[C_NREQ] = { "fresh", "stale_source", "stale_dest", "repeated", "readers", "dirty_cleaned", "reuse", "remap" };
enum { K_SRC, K_DST, K_PATTERN, K_DROP, K_DIRTY_SRC, K_DIRTY_DST, K_N };
static const char *const CCTL[K_N] = { "stale_at_source", "stale_at_dest", "wrong_pattern", "dropped_row", "dirty_source_missed", "dirty_dest_overwrites" };
static struct { uint32_t sa, so, sn, sd, fill; } g_s; /* patterns: A's view, the rest of A, N, behind D's data, the gaps */
static coh2_lay g_l;

static void w_all(void) { g_s.sa = g_s.so = g_s.sn = g_s.sd = g_s.fill = host_write(); }
static uint64_t cop(uint32_t o, uint32_t flags, uint32_t off, uint32_t n) { g_seed2 = g_s.sn; return (uint64_t) op(o, flags, g_s.sa, off, n); }
static void copy_(uint32_t flags) { cop(COH2_COPY, flags, 0, 0); g_flight += g_r.in_flight; g_hvx += g_r.hvx_moved; g_hmx += g_r.hmx_moved; }
static void clean_all(void) { op(COH2_CLEAN, 0, 0, 0, 0); }
static void store_a(uint32_t flags) { g_s.sa = g_s.so = next(); op(COH2_STORE, flags, g_s.sa, 0, g_l.n - COH2_GAP); }
static void store_n(uint32_t flags) { g_s.sn = next(); op(COH2_STORE, flags, g_s.sn, g_l.n, g_l.d - COH2_GAP - g_l.n); }
static void store_d(uint32_t flags) { g_s.sd = next(); op(COH2_STORE, flags, g_s.sd, g_l.d, g_l.end - COH2_GAP - g_l.d); }
static void rows(void) { g_s.sa = next(); cop(COH2_DMA_ROWS, 0, 0, 0); }
static uint64_t host_d(void) {
    static uint32_t row[COH2_ROW_MAX / 4];
    const uint32_t dw = g_l.d_row / 4;
    uint64_t n = 0;
    for (uint32_t r = 0, j = g_l.d / 4; r < g_l.d_rows * g_geo.heads; r++) {
        coh2_d_row(&g_geo, &g_l, r, g_s.sa, g_s.sn, row);
        for (uint32_t w = 0; w < dw; w++, j++) n += g_w[j] != row[w];
    }
    return n;
}
static uint64_t host_all(void) { /* D, both sources and every byte around them */
    const uint32_t wa = g_geo.ba / 4, a1 = (g_l.n - COH2_GAP) / 4, used = wa * g_geo.S * g_geo.heads, d1 = g_l.d / 4 + g_l.d_words, e = g_l.end / 4, gap = COH2_GAP / 4;
    uint64_t n = host_d();
    for (uint32_t i = 0, r = 0; i < used; r = r + 1 == g_geo.S ? 0 : r + 1) { const uint32_t s = r < g_geo.ra ? g_s.sa : g_s.so; n += host_diff(i, i + wa, s); i += wa; }
    n += host_diff(used, a1, g_s.so) + host_diff(a1, g_l.n / 4, g_s.fill);
    n += host_diff(g_l.n / 4, g_l.d / 4 - gap, g_s.sn) + host_diff(g_l.d / 4 - gap, g_l.d / 4, g_s.fill);
    return n + host_diff(d1, e - gap, g_s.sd) + host_diff(e - gap, e, g_s.fill);
}
static uint64_t right(void) { uint64_t n = cop(COH2_COPY_CHECK, 0, 0, 0); return n + host_all(); }
static void reuse(uint64_t *bad) {
    store_d(COH2_VECTOR | COH2_MAINTAIN); rows(); copy_(0); *bad += right();
    *bad += cop(COH2_COPY_LOAD, COH2_MAINTAIN | COH2_VECTOR, 0, 0);
    store_a(COH2_VECTOR | COH2_MAINTAIN); store_n(COH2_MAINTAIN); copy_(0); *bad += right();
    *bad += cop(COH2_COPY_LOAD, COH2_MAINTAIN, 0, 0);
    store_d(COH2_MAINTAIN); copy_(0); *bad += right();
    clean_all();
}
static int copy_config(uint32_t load, const char *name, const coh2_geo *g, int rounds) {
    uint64_t bad[C_NREQ] = { 0 }, seen[K_N] = { 0 }, x;
    uint32_t fired[K_N] = { 0 }, readers = 0;
    g_geo = *g;
    const coh2_lay l = g_l = coh2_layout(g);
    /* the windows of the stale lines: at most 256 KiB, small enough to stay in the cache, at the end of what the copy reads and writes */
    const uint32_t W = 256u << 10, a1 = (((g->heads - 1) * g->S + g->ra) * g->ba) & ~127u, aw = a1 < W ? a1 : W, a0 = a1 - aw;
    const uint32_t dn = (l.d_words * 4) & ~127u, dw = dn < W ? dn : W, d0 = l.d + dn - dw, nn = (g->bb * g->rb * g->heads) & ~127u, nw = nn < W ? nn : W;
    if (map(l.end) != 0) { printf("RESULT coh2_map_failed\n"); exit(2); }
    g_err = 0; g_flight = g_hvx = g_hmx = 0;
    clean_all();
#define FIRED(k, v) do { x = (v); seen[k] += x; fired[k] += x != 0; } while (0)
    for (int k = 0; k < rounds; k++) {
        w_all(); copy_(0); bad[C_FRESH] += right();
        g_s.sa ^= 0x80000001u; g_s.sn ^= 0x80000001u; x = cop(COH2_COPY_CHECK, 0, 0, 0); g_s.sa ^= 0x80000001u; g_s.sn ^= 0x80000001u;
        seen[K_PATTERN] += x; fired[K_PATTERN] += x == l.d_words;
        w_all(); copy_(COH2_DROP); x = cop(COH2_COPY_CHECK, 0, 0, 0); seen[K_DROP] += x; fired[K_DROP] += x == g->bb / 4;
        clean_all();
        op(COH2_LOAD, 0, g_s.sa, a0, aw); op(COH2_LOAD, 0, g_s.sn, l.n, nw); w_all();
        FIRED(K_SRC, (uint64_t) op(COH2_LOAD, 0, g_s.sa, a0, aw));
        copy_(0); bad[C_STALE_SRC] += right(); clean_all();
        w_all(); op(COH2_LOAD, 0, g_s.sd, d0, dw); copy_(0);
        FIRED(K_DST, cop(COH2_COPY_LOAD, 0, d0, dw));
        bad[C_STALE_DST] += right(); clean_all(); bad[C_STALE_DST] += host_all() + cop(COH2_COPY_LOAD, 0, 0, 0); clean_all();
        w_all(); op(COH2_LOAD, 0, g_s.sa, a0, aw); op(COH2_LOAD, 0, g_s.sd, d0, dw);
        for (int i = 0; i < 4; i++) {
            rows(); copy_(0); bad[C_REPEATED] += cop(COH2_COPY_CHECK, 0, 0, 0);
            cop(COH2_COPY_LOAD, i & 1 ? COH2_VECTOR : 0, d0, dw); op(COH2_LOAD, 0, g_s.sa, a0, aw); /* new lines, old lines: only there to be in the way */
        }
        bad[C_REPEATED] += right(); clean_all(); bad[C_REPEATED] += host_all();
        w_all(); copy_(COH2_READERS); readers += g_r.readers_moved > 0; bad[C_READERS] += right(); rows(); copy_(COH2_READERS); bad[C_READERS] += right();
        bad[C_READERS] += cop(COH2_COPY_LOAD, COH2_MAINTAIN, 0, 0); clean_all(); bad[C_READERS] += host_all();
        store_a(k & 1 ? COH2_VECTOR : 0); store_n(0); copy_(0); FIRED(K_DIRTY_SRC, host_d());
        clean_all(); copy_(0); bad[C_CLEANED] += right();
        store_d(k & 1 ? 0 : COH2_VECTOR); op(COH2_CLEAN, 0, 0, l.d, l.end - COH2_GAP - l.d); copy_(0); bad[C_CLEANED] += right(); clean_all(); bad[C_CLEANED] += host_all();
        store_d(0); copy_(0); clean_all(); FIRED(K_DIRTY_DST, host_d());
        reuse(&bad[C_REUSE]);
    }
    unmap();
    if (map(l.end) != 0) { printf("RESULT coh2_map_failed\n"); exit(2); }
    w_all(); copy_(0); bad[C_REMAP] += right(); reuse(&bad[C_REMAP]);
    unmap();
    int ok = g_err == 0, moved = 1;
    printf("COPY load=%s shape=%s D=%u bytes rounds=%d errors=%u\n  required (wrong words):", load & COH2_HMX ? "hvx+hmx" : load ? "hvx" : "idle", name, l.d_words * 4, rounds, g_err);
    for (int i = 0; i < C_NREQ; i++) { printf(" %s=%llu", CREQ[i], (unsigned long long) bad[i]); ok &= bad[i] == 0; }
    printf("\n  controls (rounds of %d, words):", rounds);
    for (int i = 0; i < K_N; i++) { printf(" %s=%u,%llu", CCTL[i], fired[i], (unsigned long long) seen[i]); if (fired[i] != (uint32_t) rounds) { ok = 0; printf("(CONTROL FAILED)"); } }
    if (load & COH2_HVX) moved &= g_hvx > 0;
    if (load & COH2_HMX) moved &= g_hmx > 0;
    moved &= readers == (uint32_t) rounds;
    printf("\n  copies still running when first looked at: %u; readers ran in %u rounds; load during the copies: %u hvx, %u hmx rounds%s\nRESULT coh2_copy_%s\n", g_flight, readers, g_hvx, g_hmx, moved ? "" : "  NO PROGRESS", ok && moved ? "ok" : "failed");
    fflush(stdout);
    return ok && moved;
}
static const struct { const char *name; coh2_geo g; } SHAPE[] = {
    { "nar_small", { 1, 256, 256, 256, 96, 32, 8 } },     /* the NAR's: F16 rows of 256 bytes, a view of part of the cache */
    { "partial_lines", { 1, 136, 136, 256, 131, 33, 8 } }, /* rows, and so the edges of the copies, inside cache lines */
    { "one_block", { 1, 256, 256, 1024, 1024, 256, 1 } },  /* everything contiguous: 1D transfers */
    { "dim0", { 0, 260, 140, 200, 160, 160, 8 } },         /* interleaved rows: 2D transfers that share lines */
    { "nar_real", { 1, 256, 256, 4096, 1959, 252, 8 } },   /* last: 3B model, 1,959 + 250 positions */
};

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: coh2_host <dir> [rounds=12] [only=<load>] [suite=all|dma|copy] [big=1|0]\n"); return 2; }
    int rounds = 12;
    const char *only = NULL, *suite = "all";
    int big = 1;
    for (int i = 2; i < argc; i++) {
        if (!strncmp(argv[i], "rounds=", 7)) rounds = atoi(argv[i] + 7);
        else if (!strncmp(argv[i], "only=", 5)) only = argv[i] + 5;
        else if (!strcmp(argv[i], "suite=all") || !strcmp(argv[i], "suite=dma") || !strcmp(argv[i], "suite=copy")) suite = argv[i] + 6;
        else if (!strcmp(argv[i], "big=0") || !strcmp(argv[i], "big=1")) big = argv[i][4] == '1';
        else { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
    }
    if (rounds < 2 || rounds > 1000) { fprintf(stderr, "rounds must be 2 to 1000\n"); return 2; }
    setenv("ADSP_LIBRARY_PATH", argv[1], 1);
    setenv("DSP_LIBRARY_PATH", argv[1], 1);
    void *lib = dlopen("libcdsprpc.so", RTLD_NOW);
    if (!lib) { printf("RESULT no_fastrpc: %s\n", dlerror()); return 2; }
#define SYM(v, n) (*(void **) &v = dlsym(lib, n))
    if (!SYM(p_ctl, "remote_session_control") || !SYM(p_open, "remote_handle64_open") || !SYM(p_close, "remote_handle64_close") ||
        !SYM(p_invoke, "remote_handle64_invoke") || !SYM(p_alloc, "rpcmem_alloc") || !SYM(p_free, "rpcmem_free") || !SYM(p_to_fd, "rpcmem_to_fd") ||
        !SYM(p_map, "fastrpc_mmap") || !SYM(p_unmap, "fastrpc_munmap")) { printf("RESULT missing_fastrpc_symbols\n"); return 2; }
    struct unsigned_module um = { CDSP, 1 };
    p_ctl(2, &um, sizeof um);
    int rc = p_open("file:///libcoh2_skel.so?coh2_skel_handle_invoke&_modver=1.0&_dom=cdsp", &g_h);
    if (rc) { printf("RESULT open_failed 0x%x\n", rc); return 2; }
    static const struct { const char *name; uint32_t f; } L[3] = { { "idle", 0 }, { "hvx", COH2_HVX }, { "hvx+hmx", COH2_HVX | COH2_HMX } };
    int failed = 0, untested = 0, ran = 0;
    for (int l = 0; l < 3; l++) {
        if (only && strcmp(only, L[l].name)) continue;
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        op(COH2_START, L[l].f, 0, 0, 0);
        if (g_r.rc) { printf("RESULT coh2_load_%s_not_started rc=%d\n", L[l].name, g_r.rc); untested++; continue; }
        if (g_r.version != COH2_VERSION) { printf("RESULT coh2_version_mismatch\n"); return 2; }
        for (int c = 0; strcmp(suite, "copy") && c < 8; c++) {
            const uint32_t len = c & 4 ? 4u << 20 : 256u << 10;
            if (map(len) != 0) { printf("RESULT coh2_map_failed\n"); return 2; }
            failed += !config(L[l].f, (c & 1 ? COH2_STRIDED : 0) | (c & 2 ? COH2_PROXY : 0), len, c & 4 ? (rounds + 3) / 4 : rounds);
            ran++;
            unmap();
        }
        for (size_t c = 0; strcmp(suite, "dma") && c < sizeof SHAPE / sizeof *SHAPE - !big; c++) {
            failed += !copy_config(L[l].f, SHAPE[c].name, &SHAPE[c].g, c + 1 == sizeof SHAPE / sizeof *SHAPE ? (rounds + 3) / 4 : rounds);
            ran++;
        }
        op(COH2_STOP, 0, 0, 0, 0);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        const coh2_result r = g_r;
        const int hvx = !(L[l].f & COH2_HVX) || (r.hvx_locked == COH2_NHVX && r.hvx_rounds > 0);
        const int hmx = !(L[l].f & COH2_HMX) || (r.power_rc == 0 && r.hmx_active && r.hmx_lock_rc == 0 && r.hmx_rounds > 0);
        const int clean = r.rc == 0 && r.left == 0 && r.release_rc == 0 && (r.hmx_lock_rc != 0 || r.hmx_unlock_rc == 0);
        printf("LOAD %s: %ld s; hvx contexts %u rounds %u wrong %u; hmx power 0x%x active %u lock 0x%x rounds %u wrong %u unlock 0x%x; left %u release 0x%x\n", L[l].name,
               (long) (t1.tv_sec - t0.tv_sec), r.hvx_locked, r.hvx_rounds, r.hvx_bad, r.power_rc, r.hmx_active, r.hmx_lock_rc, r.hmx_rounds, r.hmx_bad, r.hmx_unlock_rc, r.left, r.release_rc);
        if (r.hvx_bad || r.hmx_bad || !clean) { printf("RESULT coh2_load_%s_failed\n", L[l].name); failed++; }
        else if (!hvx || !hmx) { printf("RESULT coh2_load_%s_NOT_TESTED\n", L[l].name); untested++; }
        else printf("RESULT coh2_load_%s_ok\n", L[l].name);
        fflush(stdout);
    }
    p_close(g_h);
    printf("RESULT coh2_all_%s (%d configurations, %d failed, %d loads not tested)\n", failed ? "failed" : untested ? "incomplete" : ran ? "ok" : "nothing_ran", ran, failed, untested);
    return failed ? 1 : untested || !ran ? 3 : 0;
}
