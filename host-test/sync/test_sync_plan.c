/* SPDX-License-Identifier: MIT
 * Tests the real yhx_flush_batch() (shim/yhx_open.c), the experimental yhx_sync_begin/end (shim/yhx_sync.c) and the
 * range code (yhx_sync_plan.h) against a byte-exact model of a write-back cache in front of DDR.
 *
 * Model: every operand outside yhx_sync_dma_only() is reached through the cache (the worst case: the real kernels use
 * DMA for most of them); the listed ones go straight to DDR, as bypass DMA is assumed to. Lines are evicted and
 * prefetched at random. The host writes and reads DDR only. A run is right when every byte the DSP and the host read
 * equals a flat memory without caches. It is a model of our assumptions, not of Qualcomm hardware.
 * Built once per mode: -DYHX_SYNC_MODE=1 (merge), 2 (kv). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"

/* What the model takes to be DMA. test_sync_nar.c has its own, so that a wrong classification of the planner is noticed. */
#ifndef MODEL_DMA
#define MODEL_DMA(o, is_dst, j) yhx_sync_dma_only((o)->opcode, is_dst, j)
#endif

static int g_fail, g_checks;
#define CHECK(c, ...) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d ", __func__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

/* ---- cache model ---- */
#define LINE   64u
#define VA0    0x10000000u
#define NLINES 32768u /* 2 MiB */
#define MEM    (NLINES * LINE)
static uint8_t ddr[MEM], cache[MEM], ref[MEM];
static uint8_t valid[NLINES], dirty[NLINES];
static uint64_t steps, calls, syncs;
static uint8_t *walked; /* optional: lines walked */
static int drop_flush;  /* fault injection: 1 = drop every flush, 2 = drop walks of dirty lines */

uint64_t HAP_perf_get_qtimer_count(void) { return 0; }

void yhx_clean_inv_range(uintptr_t addr, uint32_t size) {
    if (!addr || !size) return;
    calls++;
    uintptr_t a = addr & ~(uintptr_t) 63;
    const uintptr_t end = addr + size;
    for (; a < end; a += 64) {
        steps++;
        if (a < VA0 || a >= VA0 + (uintptr_t) MEM) continue;
        const uint32_t l = (uint32_t) (a - VA0) / LINE;
        if (walked) walked[l] = 1;
        if (drop_flush == 1 || (drop_flush == 2 && dirty[l])) continue;
        if (valid[l] && dirty[l]) memcpy(ddr + l * LINE, cache + l * LINE, LINE);
        valid[l] = dirty[l] = 0;
    }
}
void yhx_cache_sync(void) { syncs++; }

static void fill(uint32_t l) { if (!valid[l]) { memcpy(cache + l * LINE, ddr + l * LINE, LINE); valid[l] = 1; dirty[l] = 0; } }
static void evict(uint32_t l) {
    if (valid[l] && dirty[l]) memcpy(ddr + l * LINE, cache + l * LINE, LINE);
    valid[l] = dirty[l] = 0;
}
static uint32_t rnd_state = 1;
static uint32_t rnd(uint32_t n) { rnd_state ^= rnd_state << 13; rnd_state ^= rnd_state >> 17; rnd_state ^= rnd_state << 5; return n ? rnd_state % n : 0; }
static void noise(void) { for (int i = 0; i < 40; i++) { const uint32_t l = rnd(NLINES); if (rnd(2)) evict(l); else fill(l); } }

static long bad_reads;
static void dsp_read(uint32_t off, int dma)  { const uint8_t v = dma ? ddr[off] : (fill(off / LINE), cache[off]); if (v != ref[off]) bad_reads++; }
static void dsp_write(uint32_t off, int dma, uint8_t v) {
    if (dma) ddr[off] = v; else { fill(off / LINE); cache[off] = v; dirty[off / LINE] = 1; }
    ref[off] = v;
}
static void host_write(uint32_t off, uint32_t n) { for (uint32_t i = 0; i < n; i++) ddr[off + i] = ref[off + i] = (uint8_t) rnd(256); }
static void host_read(uint32_t off, uint32_t n)  { for (uint32_t i = 0; i < n; i++) if (ddr[off + i] != ref[off + i]) bad_reads++; }
static void mem_reset(void) { memset(valid, 0, sizeof valid); memset(dirty, 0, sizeof dirty); host_write(0, MEM); bad_reads = 0; }

/* ---- descriptors ---- */
static struct htp_tensor T[256];
static struct htp_op_desc O[256];
static uint32_t nt, no;
static uint32_t tensor(uint32_t off, uint32_t ne0, uint32_t ne1, uint32_t ne2, uint32_t nb0, uint32_t nb1, uint32_t nb2, uint32_t flags) {
    struct htp_tensor *t = &T[nt];
    memset(t, 0, sizeof *t);
    t->data = VA0 + off; t->flags = flags; t->type = HTP_TYPE_F16; t->ti = (uint16_t) nt;
    t->ne[0] = ne0; t->ne[1] = ne1; t->ne[2] = ne2; t->ne[3] = 1;
    t->nb[0] = nb0; t->nb[1] = nb1; t->nb[2] = nb2; t->nb[3] = nb2 * ne2;
    t->size = (ne0 - 1) * nb0 + nb0 + (ne1 - 1) * nb1 + (ne2 - 1) * nb2; /* like ggml_nbytes() */
    return nt++;
}
static uint32_t flat(uint32_t off, uint32_t bytes, uint32_t flags) { return tensor(off, bytes / 2, 1, 1, 2, bytes, bytes, flags); }
static struct htp_op_desc *op(uint32_t opcode) {
    struct htp_op_desc *o = &O[no++];
    memset(o, 0, sizeof *o); memset(o->src, 0xff, sizeof o->src); memset(o->dst, 0xff, sizeof o->dst);
    o->opcode = opcode;
    return o;
}
static void set_rows(uint32_t dst, uint32_t src, uint32_t ids, uint32_t row, uint32_t n) {
    struct htp_op_desc *o = op(HTP_OP_SET_ROWS);
    o->src[0] = (uint16_t) src; o->src[1] = (uint16_t) ids; o->src[2] = o->dst[0] = (uint16_t) dst;
    o->params[0] = (int32_t) row; o->params[1] = (int32_t) n;
}
static void attn(uint32_t q, uint32_t k, uint32_t v, uint32_t mask, uint32_t dst) {
    struct htp_op_desc *o = op(HTP_OP_FLASH_ATTN_EXT);
    o->src[0] = (uint16_t) q; o->src[1] = (uint16_t) k; o->src[2] = (uint16_t) v; o->src[3] = (uint16_t) mask; o->dst[0] = (uint16_t) dst;
}
static void binary(uint32_t opcode, uint32_t a, uint32_t b, uint32_t dst) {
    struct htp_op_desc *o = op(opcode);
    o->src[0] = (uint16_t) a; o->src[1] = (uint16_t) b; o->dst[0] = (uint16_t) dst;
}
#define EACH_BYTE(t, r0, r1, off) \
    for (uint32_t i2_ = 0; i2_ < (t)->ne[2]; i2_++) for (uint32_t i1_ = (r0); i1_ < (r1); i1_++) for (uint32_t i0_ = 0; i0_ < (t)->ne[0] * 2; i0_ += 7) \
        for (uint32_t off = (uint32_t) (t)->data - VA0 + i2_ * (t)->nb[2] + i1_ * (t)->nb[1] + (i0_ / 2) * (t)->nb[0] + i0_ % 2, once_ = 1; once_; once_ = 0)

static uint32_t stop_at = ~0u; /* run only so many ops: a cancelled or failed batch */
static int no_end;             /* and never reach yhx_sync_end() */
static void run_batch(void) {
    yhx_sync_begin(T, nt, O, no);
    for (uint32_t i = 0; i < no && i < stop_at; i++) {
        noise();
        for (int j = 0; j < HTP_OP_MAX_INPUTS; j++) {
            if (O[i].src[j] == 0xffff || (O[i].opcode == HTP_OP_SET_ROWS && j == 2)) continue;
            const struct htp_tensor *t = &T[O[i].src[j]];
            EACH_BYTE(t, 0, t->ne[1], off) dsp_read(off, MODEL_DMA(&O[i], 0, (uint32_t) j));
        }
        for (int j = 0; j < HTP_OP_MAX_OUTPUTS; j++) {
            if (O[i].dst[j] == 0xffff) continue;
            const struct htp_tensor *t = &T[O[i].dst[j]];
            const uint32_t r0 = O[i].opcode == HTP_OP_SET_ROWS ? (uint32_t) O[i].params[0] : 0;
            const uint32_t r1 = O[i].opcode == HTP_OP_SET_ROWS ? r0 + (uint32_t) O[i].params[1] : t->ne[1];
            EACH_BYTE(t, r0, r1, off) dsp_write(off, MODEL_DMA(&O[i], 1, (uint32_t) j), (uint8_t) rnd(256));
        }
    }
    noise();
    if (!no_end) yhx_sync_end(T, nt, O, no);
}
static void fresh_session(void) { yhx_sync_session(1); yhx_sync_remapped(); }
static uint64_t base_steps(void) { uint64_t s0 = steps; yhx_flush_batch(T, nt, O, no); s0 = steps - s0; return s0; }

/* ---- range arithmetic ---- */
static struct yhx_sync_plan P;
static struct yhx_sync_set known;
static void test_sets(void) {
    static uint8_t bits[2048];
    for (int round = 0; round < 3000; round++) {
        struct yhx_sync_set s; s.n = 0;
        memset(bits, 0, sizeof bits);
        const int n = 1 + (int) rnd(60);
        for (int i = 0; i < n; i++) {
            const uint32_t lo = rnd(2000), hi = lo + rnd(1 + rnd(48));
            yhx_sync_add(&s, lo, hi);
            for (uint32_t b = lo; b < hi; b++) bits[b] = 1;
        }
        int ok = 1; uint32_t cnt = 0;
        for (uint32_t i = 0; i < s.n; i++) {
            if (s.r[i].lo >= s.r[i].hi || (i && s.r[i].lo <= s.r[i - 1].hi)) ok = 0;
            for (uint32_t b = s.r[i].lo; b < s.r[i].hi; b++) { if (!bits[b]) ok = 0; cnt++; }
        }
        for (uint32_t b = 0; b < 2048; b++) cnt -= bits[b];
        for (int q = 0; q < 20 && ok; q++) {
            const uint32_t lo = rnd(2000), hi = lo + 1 + rnd(30);
            int any = 0, all = 1;
            for (uint32_t b = lo; b < hi; b++) { any |= bits[b]; all &= bits[b]; }
            if (yhx_sync_overlaps(&s, lo, hi) != any || yhx_sync_contains(&s, lo, hi) != all) ok = 0;
        }
        CHECK(ok && cnt == 0, "round %d", round);
        if (g_fail) return;
    }
    struct yhx_sync_set s; s.n = 0;
    for (uint32_t i = 0; i < YHX_SYNC_MAX_SET; i++) CHECK(yhx_sync_add(&s, i * 4, i * 4 + 1), "fill");
    CHECK(!yhx_sync_add(&s, 9000, 9001) && s.n == YHX_SYNC_MAX_SET, "a full set refuses a new range");
    CHECK(yhx_sync_add(&s, 0, 5) && s.n == YHX_SYNC_MAX_SET - 1, "a full set still merges");
}

static void clear(void) { nt = no = 0; }

/* The merged plan walks exactly the lines the baseline walks, each once. */
static void test_same_lines(void) {
    static uint8_t a[NLINES], b[NLINES];
    for (int round = 0; round < 400; round++) {
        clear();
        const int n = 1 + (int) rnd(120);
        for (int i = 0; i < n; i++) flat(rnd(MEM / 2), 2 + 2 * rnd(1 + rnd(60000)), rnd(4) == 0 ? HTP_TENSOR_WEIGHT : 0);
        for (int i = 0; i < 30; i++) binary(HTP_OP_ADD, rnd(nt), rnd(nt), rnd(nt));
        memset(a, 0, sizeof a); memset(b, 0, sizeof b);
        walked = a; yhx_flush_batch(T, nt, O, no);
        walked = b;
        const uint64_t s0 = steps; uint64_t cnt = 0;
        CHECK(yhx_sync_plan_build(&P, YHX_SYNC_MERGE, NULL, T, nt, O, no), "plan");
        for (uint32_t i = 0; i < P.sync.n; i++) yhx_clean_inv_range((uintptr_t) P.sync.r[i].lo * 64, (P.sync.r[i].hi - P.sync.r[i].lo) * 64);
        walked = NULL;
        for (uint32_t l = 0; l < NLINES; l++) cnt += b[l];
        CHECK(memcmp(a, b, sizeof a) == 0, "round %d: different lines", round);
        CHECK(steps - s0 == cnt, "round %d: a line was walked twice", round);
    }
}

static void test_edges(void) {
    clear();
    const uint32_t t = flat(100, 200, 0);
    CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 1 && P.sync.r[0].lo == VA0 / 64 + 1 && P.sync.r[0].hi == VA0 / 64 + 5, "unaligned ends round outwards");
    T[t].size = 0;  CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 0, "empty tensor");
    T[t].size = 64; T[t].data = 0; CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 0, "null tensor");
    T[t].data = 0xfffff000u; T[t].size = 0x2000; CHECK(!yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no), "end past 4 GiB is refused");
    T[t].data = 0x123450000ull; T[t].size = 64;  CHECK(!yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no), "address above 4 GiB is refused");
    T[t].flags = HTP_TENSOR_WEIGHT;              CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 0, "an extended weight is not walked, as in the baseline");
    T[t].data = VA0; T[t].flags = 0; T[t].size = 0xffffffffu - VA0 - 63; CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no), "largest range");
    T[t].size = 64;
    binary(HTP_OP_ADD, 0, 77, 0); CHECK(!yhx_sync_plan_build(&P, 2, &known, T, nt, O, no), "bad source index");
    clear(); flat(0, 64, 0); binary(HTP_OP_ADD, 0, 0, 9); CHECK(!yhx_sync_plan_build(&P, 2, &known, T, nt, O, no), "bad output index");
    CHECK(!yhx_sync_plan_build(&P, 2, &known, T, YHX_SYNC_MAX_TENS + 1, O, 0), "too many tensors");
    clear(); for (uint32_t i = 0; i < 256; i++) flat(i * 256, 64, 0);
    CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 256, "adjacent but separate lines stay separate");
    clear(); flat(0, 128, 0); flat(128, 64, 0); flat(192, 10, 0);
    CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.sync.n == 1 && yhx_sync_lines(&P.sync) == 4, "touching ranges merge");
}

/* ---- KV cache shapes: [D, S, heads] per layer for K and V, F16 or a quantized row size ---- */
struct kv { uint32_t layers, row, S, heads, ids, q, mask, out, kfull[8], vfull[8], fresh; };
static uint32_t kv_off(const struct kv *c, uint32_t l, int v) { return (2 * l + (uint32_t) v) * c->row * c->S * c->heads; }
static void kv_batch(struct kv *c, uint32_t pos, uint32_t n, uint32_t pad) {
    clear();
    const uint32_t base = kv_off(c, c->layers, 0) + 4096;
    c->ids = flat(base, 8 * n, 0);
    c->mask = flat(base + 65536, 2 * pad, 0);
    c->fresh = tensor(base + 131072, c->row / 2, n, c->heads, 2, c->row, c->row * n, 0);
    c->q = flat(base + 262144, 4096, 0);
    c->out = flat(base + 270336, 4096, 0);
    for (uint32_t l = 0; l < c->layers; l++) {
        uint32_t view[2];
        binary(HTP_OP_ADD, c->q, c->out, c->fresh);
        for (int v = 0; v < 2; v++) {
            const uint32_t full = tensor(kv_off(c, l, v), c->row / 2, c->S, c->heads, 2, c->row, c->row * c->S, 0);
            view[v] = pad == c->S ? full : tensor(kv_off(c, l, v), c->row / 2, pad, c->heads, 2, c->row, c->row * c->S, 0);
            set_rows(full, c->fresh, c->ids, pos, n);
        }
        attn(c->q, view[0], view[1], c->mask, c->out);
    }
}
static uint32_t round_up(uint32_t a, uint32_t b) { return (a + b - 1) / b * b; }

static void test_kv_run(uint32_t layers, uint32_t row, uint32_t S, uint32_t heads, const char *what) {
    struct kv c = { .layers = layers, .row = row, .S = S, .heads = heads };
    CHECK(kv_off(&c, layers, 0) + 300000 < MEM, "test memory");
    mem_reset(); fresh_session();
    kv_batch(&c, 0, S / 4, round_up(S / 4, 16)); /* prefill */
    run_batch();
    uint64_t b = 0, e = 0;
    uint32_t pos = S / 4;
    for (int i = 0; i < 24; i++, pos++) {
        kv_batch(&c, pos, 1, round_up(pos + 1, 16) < S ? round_up(pos + 1, 16) : S);
        host_write((uint32_t) T[c.ids].data - VA0, T[c.ids].size);
        host_write((uint32_t) T[c.mask].data - VA0, T[c.mask].size);
        const uint64_t s0 = steps; run_batch(); e += steps - s0;
        host_read((uint32_t) T[c.out].data - VA0, T[c.out].size);
    }
    CHECK(bad_reads == 0, "%s decode: %ld wrong bytes", what, bad_reads);
    for (int i = 0; i < 24; i++) b += 2 * base_steps();
    printf("  %-34s decode steps: baseline %llu, mode %d %llu\n", what, (unsigned long long) b, YHX_SYNC_MODE, (unsigned long long) e);
    CHECK(e < b, "%s", what);
    /* rewind (qw3lm_kv_trim), then reuse the rows, then the host clears the cache and starts again */
    kv_batch(&c, 2, S / 8, round_up(2 + S / 8, 16)); run_batch();
    host_write(0, kv_off(&c, layers, 0));
    kv_batch(&c, 0, S / 4, S); run_batch();
    /* the last row of the cache */
    kv_batch(&c, S - 1, 1, S); run_batch();
    CHECK(bad_reads == 0, "%s reuse: %ld wrong bytes", what, bad_reads);
    /* the host copies one KV layer to another (qw3lm_kv_copy) */
    host_read(0, kv_off(&c, 1, 0)); host_write(0, kv_off(&c, 1, 0));
    kv_batch(&c, 5, 1, S); run_batch();
    CHECK(bad_reads == 0, "%s copy: %ld wrong bytes", what, bad_reads);
    yhx_sync_session(-1);
}

/* Any other use of KV memory, even of one line next to it, makes that tensor synced in full. */
static void test_other_use(void) {
#if YHX_SYNC_MODE == YHX_SYNC_KV
    struct kv c = { .layers = 2, .row = 256, .S = 128, .heads = 4 };
    const uint32_t one = 256 * 128 * 4 / 64; /* lines of one K or V tensor */
    known.n = 0; yhx_sync_add(&known, VA0 / 64, VA0 / 64 + 4 * one);
    kv_batch(&c, 9, 1, 128);
    CHECK(yhx_sync_plan_build(&P, 2, &known, T, nt, O, no) && P.skipped == 4 * one, "all four left out: %llu", (unsigned long long) P.skipped);
    struct yhx_sync_set none; none.n = 0;
    CHECK(yhx_sync_plan_build(&P, 2, &none, T, nt, O, no) && P.skipped == 0, "memory not seen before is synced");
    CHECK(yhx_sync_plan_build(&P, 2, NULL, T, nt, O, no) && P.skipped == 0, "no knowledge: everything is synced");
    none.n = 0; yhx_sync_add(&none, VA0 / 64, VA0 / 64 + one - 1);
    CHECK(yhx_sync_plan_build(&P, 2, &none, T, nt, O, no) && P.skipped == 0, "partly known is not known");
    const uint32_t ops0 = no, nt0 = nt;
#define WITH(expr, want, what) do { no = ops0; nt = nt0; expr; CHECK(yhx_sync_plan_build(&P, 2, &known, T, nt, O, no) && P.skipped == (uint64_t) (want) * one, what ": %llu", (unsigned long long) P.skipped); } while (0)
    WITH(binary(HTP_OP_GET_ROWS, flat(4096, 512, 0), c.ids, c.out), 3, "a read of part of layer 0 K");
    WITH(binary(HTP_OP_CONCAT, tensor(one * 64, 128, 32, 4, 2, 256, 256 * 128, 0), c.q, c.out), 3, "a NAR-style prefix view of layer 0 V");
    WITH(binary(HTP_OP_CPY, c.q, c.ids, flat(one * 64 * 2 + 64, 64, 0)), 3, "a write into layer 1 K");
    WITH(binary(HTP_OP_ADD, c.q, c.q, flat(4 * one * 64, 64, 0)), 4, "the line after the cache, 128-byte aligned");
    WITH((T[flat(4 * one * 64, 64, 0)].data -= 2, binary(HTP_OP_ADD, c.q, c.q, nt - 1)), 3, "two bytes into the last line");
    WITH(binary(HTP_OP_ADD, c.q, c.q, flat(one * 64 - 2, 4, 0)), 2, "across the border of two tensors");
    WITH(binary(HTP_OP_ADD, flat(0, 4 * one * 64, 0), c.q, c.out), 0, "one alias over everything");
    /* Round 39: a read-only weight overlapping known disables KV for the batch (skipped=0),
     * force-syncs the weight range, and clears g_known to prevent cross-batch stale reads. */
    WITH(binary(HTP_OP_ADD, flat(64, 64, HTP_TENSOR_WEIGHT), c.q, c.out), 0, "a weight inside the cache");
    WITH(flat(64, 64, 0), 3, "a tensor no op uses");
    WITH(op(HTP_OP_MDEV_GROUP), 0, "several devices");
    WITH(flat(1024 * 1024, 128, HTP_TENSOR_FENCE), 0, "a fence");
    WITH(set_rows(c.q, c.fresh, c.ids, 0, 1), 4, "a small SET_ROWS target is not a candidate");
    /* K used as an ordinary source by the same op that also gets it as K */
    WITH((attn(5, 5, 5, c.mask, c.out)), 3, "a tensor that is both Q and K");
#endif
}

/* Sessions, remapping, refusals. */
static void test_lifecycle(void) {
    struct kv c = { .layers = 2, .row = 256, .S = 128, .heads = 4 };
    mem_reset();
    kv_batch(&c, 0, 1, 64);
    const uint64_t base = 2 * base_steps();
#define COST(x) ({ const uint64_t s_ = steps; run_batch(); x; steps - s_; })
    CHECK(COST() == base, "no session: baseline");
    yhx_sync_session(1);
    const uint64_t first = COST(), next = COST();
    CHECK(first < base && next <= first, "one session");
#if YHX_SYNC_MODE == YHX_SYNC_KV
    CHECK(next * 10 < first, "second batch leaves the KV cache out: %llu then %llu", (unsigned long long) first, (unsigned long long) next);
#endif
    yhx_sync_remapped();
    CHECK(COST() == first && COST() == next, "a new mapping is synced once in full");
    yhx_sync_session(1);
    CHECK(COST() == base, "two sessions: baseline");
    yhx_sync_session(-1);
    CHECK(COST() == first && COST() == next, "back to one session: nothing is remembered");
    /* a mapping change or a second session in the middle of a batch */
    uint64_t s0 = steps; yhx_sync_begin(T, nt, O, no); yhx_sync_remapped(); yhx_sync_end(T, nt, O, no);
    CHECK(steps - s0 == next / 2 + base / 2, "remapped inside a batch: the end is the baseline");
    CHECK(COST() == first, "and nothing is remembered");
    (void) COST();
    s0 = steps; yhx_sync_begin(T, nt, O, no); yhx_sync_session(1); yhx_sync_end(T, nt, O, no); yhx_sync_session(-1);
    CHECK(steps - s0 == next / 2 + base / 2, "session started inside a batch");
    /* cancelled between begin and end (the DSP died or the host stopped): the next begin starts clean */
    yhx_sync_remapped(); yhx_sync_begin(T, nt, O, no); 
    CHECK(COST() == first, "a batch without an end proves nothing");
    O[0].src[0] = 200;
    CHECK(COST() == base - 0, "refused batch: baseline");
    kv_batch(&c, 0, 1, 64);
    CHECK(COST() == first, "after a refusal nothing is remembered");
    yhx_sync_session(-1);
    CHECK(bad_reads == 0, "%ld wrong bytes", bad_reads);
}

/* Random programs. The contract is ggml's: inside one batch, memory is not reached both through the cache and by DMA. */
static long fuzz(uint32_t seed, int rounds) {
    rnd_state = seed; mem_reset(); fresh_session();
    for (int r = 0; r < rounds; r++) {
        if (rnd(12) == 0) yhx_sync_remapped();
        clear();
        /* 8 regions of 192 KiB; each is DMA-only or ordinary for this batch */
        uint32_t reg[8][3], ids = flat(1600 * 1024, 64, 0);
        const uint32_t dma_mask = rnd(256);
        for (uint32_t g = 0; g < 8; g++) for (int k = 0; k < 3; k++) {
            const uint32_t rows = 1 + rnd(24), row = 2 * (1 + rnd(1700)), off = g * 192 * 1024 + 2 * rnd(30000);
            reg[g][k] = tensor(off, row / 2, rows, 1, 2, row + 2 * rnd(200), 0, 0);
            while ((uint32_t) T[reg[g][k]].data - VA0 + T[reg[g][k]].size > (g + 1) * 192 * 1024 - 128) { T[reg[g][k]].ne[1] = 1; T[reg[g][k]].size = row; T[reg[g][k]].data = VA0 + off; }
        }
        for (int i = 0, n = 1 + (int) rnd(12); i < n; i++) {
            uint32_t a = rnd(8), b = rnd(8), d = rnd(8);
            const int da = dma_mask >> a & 1, db = dma_mask >> b & 1, dd = dma_mask >> d & 1;
            const uint32_t A = reg[a][rnd(3)], B = reg[b][rnd(3)], D = reg[d][rnd(3)];
            if (dd && !da) set_rows(D, A, ids, 0, 1 + rnd(T[D].ne[1]));
            else if (!dd && da && db) attn(ids, A, B, ids, D);
            else if (!dd && !da && !db) binary(HTP_OP_ADD, A, B, D);
        }
        if (rnd(2)) host_write(1600 * 1024, 64);
        if (rnd(3) == 0) { const uint32_t t = rnd(nt); host_write((uint32_t) T[t].data - VA0, T[t].size); } /* any memory, the KV cache included */
        run_batch();
        for (uint32_t t = 0; t < nt; t++) host_read((uint32_t) T[t].data - VA0, T[t].size);
    }
    yhx_sync_session(-1);
    return bad_reads;
}

int main(void) {
    printf("mode %d (%s)\n", YHX_SYNC_MODE, YHX_SYNC_MODE == 1 ? "merge" : "kv");
    test_sets(); test_same_lines(); test_edges();
    test_kv_run(4, 256, 256, 2, "F16 rows, 256 B");
    test_kv_run(2, 96, 512, 4, "F16 rows, 96 B (partial lines)");
    test_kv_run(3, 136, 256, 8, "Q8_0 rows, 136 B");
    test_kv_run(1, 72, 1024, 8, "Q4_0 rows, 72 B, one layer");
    test_other_use(); test_lifecycle();
    long bad = 0;
    for (uint32_t s = 1; s <= 60; s++) bad += fuzz(s * 7919, 25);
    CHECK(bad == 0, "fuzz: %ld wrong bytes", bad);
    /* the model must notice missing maintenance */
    drop_flush = 1; CHECK(fuzz(7919, 25) > 0, "no flush at all is not noticed");
    drop_flush = 2; CHECK(fuzz(7919, 25) > 0, "missing clean of dirty lines is not noticed");
    drop_flush = 0; CHECK(fuzz(7919, 25) == 0, "control");
    printf("%s: %d checks, %d failed\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail != 0;
}
