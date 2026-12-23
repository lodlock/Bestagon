/* SPDX-License-Identifier: MIT
 * The CONCAT rule of phone/NAR_SYNC_DESIGN.md (SYNC_EXP=kv-nar: -DYHX_SYNC_MODE=2 -DYHX_SYNC_NAR=1) on the cache model of test_sync_plan.c.
 * MODEL_DMA below says by itself which operands go by DMA; everything else goes through the cache. So a planner that takes a cached operand for a DMA
 * one leaves wrong bytes. run_sync_test.sh also builds this file with mutated planners, each of which must fail.
 * It tests the bookkeeping. Whether the hardware copies DDR to DDR as the model does is for probe/coh2. */
#define MODEL_DMA(o, is_dst, j) model_dma(o, is_dst, j)
#include <stdint.h>
#include "htp-ops.h"
static int model_dma(const struct htp_op_desc *o, int is_dst, uint32_t j);
#define main plan_main
#include "test_sync_plan.c"
#undef main

enum { REGULAR = 1, TRANSPOSED = 2, GATHER = 3 }; /* checked by audit_concat_dma.py for the first */
static int model_dma(const struct htp_op_desc *o, int is_dst, uint32_t j) {
    switch (o->opcode) {
        case HTP_OP_SET_ROWS:       return is_dst;
        /* CONCAT reads the new rows by DMA in the batch that CPY made them in, with no maintenance between, in every cache mode. So CPY has to write
         * by DMA (audit_concat_dma.py checks it). The planner does not know and walks them. */
        case HTP_OP_CPY:            return is_dst;
        case HTP_OP_FLASH_ATTN_EXT: return !is_dst && (j == 1 || j == 2);
        case HTP_OP_CONCAT: {
            const uint32_t d = T[o->dst[0]].type;
            return *(const uint8_t *) o->kernel_params == REGULAR && T[o->src[0]].type == d && T[o->src[1]].type == d;
        }
        default: return 0;
    }
}
static struct htp_op_desc *concat(uint32_t a, uint32_t b, uint32_t d, uint8_t kernel) {
    binary(HTP_OP_CONCAT, a, b, d);
    O[no - 1].kernel_params[0] = (int32_t) (0x5a5a5a00u | kernel); /* the other bytes are other fields */
    return &O[no - 1];
}

/* Layers of K and V as in kv_batch(). The NAR's scratch: K_full and V_full of two layers in turn, as the graph allocator reuses them. */
enum { L = 3, ROW = 256, S = 96, H = 4, NEW = 24 };
#define ONE 98304u /* ROW * S * H: bytes of one K or V tensor */
#define SCR (2 * L * ONE + 512u * 1024)
static struct kv C = { .layers = L, .row = ROW, .S = S, .heads = H };
static uint32_t n_view[2 * L], n_full[2 * L], n_new[2 * L], n_x, n_out;
static uint32_t full_off(uint32_t l, uint32_t v) { return SCR + ((l & 1) * 2 + v) * ONE; }
static void nar_batch(uint32_t ar) {
    clear();
    const uint32_t base = SCR + 4 * ONE + 4096;
    n_x = flat(base, 8192, 0); n_out = flat(base + 8192, 8192, 0);
    const uint32_t q = flat(base + 16384, 8192, 0), mask = flat(base + 24576, 512, 0);
    for (uint32_t l = 0; l < L; l++) {
        for (uint32_t v = 0; v < 2; v++) {
            const uint32_t i = 2 * l + v;
            n_new[i]  = tensor(base + 32768 + v * 65536, ROW / 2, NEW, H, 2, ROW, ROW * NEW, 0);
            n_view[i] = tensor(kv_off(&C, l, (int) v), ROW / 2, ar, H, 2, ROW, ROW * S, 0);
            n_full[i] = tensor(full_off(l, v), ROW / 2, ar + NEW, H, 2, ROW, ROW * (ar + NEW), 0);
            binary(HTP_OP_CPY, l ? n_out : n_x, q, n_new[i]);
            concat(n_view[i], n_new[i], n_full[i], REGULAR);
        }
        attn(q, n_full[2 * l], n_full[2 * l + 1], mask, n_out);
    }
}
static void host_in(void) { host_write((uint32_t) T[n_x].data - VA0, T[n_x].size); }
static void host_out(void) { host_read((uint32_t) T[n_out].data - VA0, T[n_out].size); }
static void nar_step(uint32_t ar) { nar_batch(ar); host_in(); run_batch(); host_out(); }
static uint64_t cost(void) { const uint64_t s0 = steps; run_batch(); return steps - s0; }
static uint64_t left_out(uint32_t ar) { /* lines of the views and the results, each once */
    const uint64_t view = ((H - 1) * S + ar) * ROW / 64, full = (ar + NEW) * H * ROW / 64;
    return 2 * L * view + 4 * full;
}

static void test_counts(void) {
    mem_reset(); fresh_session();
    nar_batch(64);
    const uint64_t first = cost(), next = cost();
    CHECK(first - next == 2 * left_out(64), "the second batch leaves out %llu lines, want %llu", (unsigned long long) (first - next), (unsigned long long) (2 * left_out(64)));
    CHECK(cost() == next, "and so does the third");
    printf("  NAR batch: %llu lines at first, then %llu\n", (unsigned long long) first, (unsigned long long) next);
    yhx_sync_remapped();
    CHECK(cost() == first && cost() == next, "a remap between two NAR batches: walked in full once");
    yhx_sync_session(1);
    CHECK(cost() == 2 * base_steps(), "a second session: the baseline");
    yhx_sync_session(-1);
    CHECK(cost() == first && cost() == next, "alone again: nothing is remembered");
    nar_batch(72); /* a longer prefix: the views stick out of what is known */
    const uint64_t grown = cost();
    nar_batch(72);
    CHECK(grown > cost(), "a view that sticks out of the known range is walked");
    CHECK(bad_reads == 0, "%ld wrong bytes", bad_reads);
    yhx_sync_session(-1);
}

/* What the planner must not take for DMA, and what must be walked all the same. */
static void test_rule(void) {
    known.n = 0; yhx_sync_add(&known, VA0 / 64, VA0 / 64 + (SCR + 4 * ONE) / 64);
    const uint64_t all = left_out(64), view = ((H - 1) * S + 64) * ROW / 64, full = (64 + NEW) * H * ROW / 64;
#define PLAN(expr, want, what) do { nar_batch(64); expr; const uint64_t w_ = (want); \
        CHECK(yhx_sync_plan_build(&P, 2, &known, T, nt, O, no) && P.skipped == w_, what ": %llu, want %llu", (unsigned long long) P.skipped, (unsigned long long) w_); } while (0)
    /* op 1 is the first CONCAT: layer 0, K. Its result shares its memory with that of layer 2 */
    PLAN((void) 0, all, "all regular");
    for (int k = 0; k < 256; k++) if (k != REGULAR) PLAN(O[1].kernel_params[0] = (int32_t) (0x01010100u | (uint32_t) k), all - view - full, "another kernel type");
    PLAN(T[n_new[0]].type = HTP_TYPE_F32, all - view - full, "src1 has another type");
    PLAN(T[n_view[0]].type = HTP_TYPE_F32, all - view - full, "src0 has another type");
    PLAN(T[n_full[0]].type = HTP_TYPE_F32, all - view - full, "the result has another type");
    PLAN(O[1].src[2] = (uint16_t) n_view[1], all - view, "an operand CONCAT does not have");
    PLAN(O[1].dst[1] = (uint16_t) n_view[1], all - view, "a second result");
    PLAN(binary(HTP_OP_ADD, n_x, n_x, flat(full_off(0, 0) + 4096, 64, 0)), all - full, "a cached tensor inside a result");
    PLAN(binary(HTP_OP_ADD, n_x, n_x, flat(full_off(0, 0) + ONE - 64, 64, 0)), all - full * (full * 64 > ONE - 128), "the last line of its slot");
    PLAN(binary(HTP_OP_ADD, flat(0, 256, 0), n_x, n_out), all - view, "a cached read of the KV cache");
    PLAN(flat(kv_off(&C, 1, 0), 64, 0), all - view, "a tensor no op uses");
    PLAN(binary(HTP_OP_ADD, flat(64, 64, HTP_TENSOR_WEIGHT), n_x, n_out), 0, "a weight inside the KV cache");
    PLAN(op(HTP_OP_MDEV_GROUP), 0, "several devices");
    PLAN(flat(SCR + 4 * ONE + 400000, 128, HTP_TENSOR_FENCE), 0, "a fence");
    PLAN(T[n_full[0]].flags = HTP_TENSOR_TILED, all - full, "a tiled tensor");
    nar_batch(64); O[1].src[1] = 200; CHECK(!yhx_sync_plan_build(&P, 2, &known, T, nt, O, no), "a source index out of range");
    nar_batch(64); O[1].dst[0] = 200; CHECK(!yhx_sync_plan_build(&P, 2, &known, T, nt, O, no), "a result index out of range");
    nar_batch(64); O[1].src[1] = 0xffff; CHECK(yhx_sync_plan_build(&P, 2, &known, T, nt, O, no) && P.skipped == all - view - full, "a missing source");
    nar_batch(64); CHECK(yhx_sync_plan_build(&P, 1, NULL, T, nt, O, no) && P.skipped == 0, "merge leaves nothing out");
}

/* A CONCAT that does go through the cache, on memory that stays the same from batch to batch: taken for a DMA one, it leaves wrong bytes. */
static void test_cached_concat(void) {
    for (int kind = 0; kind < 5; kind++) {
        mem_reset(); fresh_session();
        for (int i = 0; i < 6; i++) {
            clear();
            const uint32_t a = flat(0, ONE, 0), b = flat(ONE, ONE, 0), d = flat(2 * ONE, 2 * ONE, 0);
            if (kind == 2) T[a].type = HTP_TYPE_F32;
            if (kind == 3) T[b].type = HTP_TYPE_F32;
            if (kind == 4) T[d].type = HTP_TYPE_F32;
            concat(a, b, d, kind == 0 ? TRANSPOSED : kind == 1 ? GATHER : REGULAR);
            host_write(0, 2 * ONE); run_batch(); host_read(2 * ONE, 2 * ONE);
        }
        CHECK(bad_reads == 0, "kind %d: %ld wrong bytes", kind, bad_reads);
        yhx_sync_session(-1);
    }
}

/* Songs: prefill, decode, NAR, the next song in the same memory, two takes, state restore by the host, a graph that puts cached tensors where K_full was. */
static void test_songs(void) {
    mem_reset(); fresh_session();
    for (int song = 0; song < 6; song++) {
        uint32_t pos = 24 + rnd(16);
        kv_batch(&C, 0, pos, round_up(pos, 16)); run_batch();
        for (int i = 0; i < 6; i++, pos++) { kv_batch(&C, pos, 1, round_up(pos + 1, 16)); run_batch(); host_read((uint32_t) T[C.out].data - VA0, T[C.out].size); }
        for (int i = 0; i < 4; i++) nar_step(pos);
        if (song & 1) { kv_batch(&C, pos, 1, S); run_batch(); nar_step(pos + 1); }
        if (song == 2) { host_read(0, 2 * L * ONE); host_write(0, 2 * L * ONE); nar_step(pos); }
        if (song == 3) { /* the scratch buffer now holds somebody's cached tensors */
            clear();
            for (uint32_t i = 0; i < 8; i++) flat(SCR + i * ONE / 2 + 2 * rnd(500), ONE / 2 - 2000, 0);
            for (int i = 0; i < 10; i++) binary(HTP_OP_ADD, rnd(8), rnd(8), rnd(8));
            run_batch();
            for (uint32_t t = 0; t < nt; t++) host_read((uint32_t) T[t].data - VA0, T[t].size);
            nar_step(pos);
        }
        if (song == 4) { yhx_sync_remapped(); nar_step(pos); }
        CHECK(bad_reads == 0, "song %d: %ld wrong bytes", song, bad_reads);
    }
    yhx_sync_session(-1);
}

/* Inside one batch the allocator gives K_full's memory to a cached tensor once K_full is dead. That batch must clean the range at its end. */
static void test_reuse_inside(void) {
    mem_reset(); fresh_session();
    for (int i = 0; i < 12; i++) {
        nar_batch(64);
        if (i % 3 == 1) for (uint32_t v = 0; v < 2; v++) { /* all of it, so that no dead byte is left in a dirty line */
            const uint32_t t = tensor(full_off(0, v), ROW / 2, 64 + NEW, H, 2, ROW, ROW * (64 + NEW), 0);
            binary(HTP_OP_ADD, n_out, n_out, t); binary(HTP_OP_ADD, t, t, n_out);
        }
        host_in(); run_batch(); host_out();
    }
    CHECK(bad_reads == 0, "%ld wrong bytes", bad_reads);
    yhx_sync_session(-1);
}

/* Cancelled or failed at any op, with the normal end of the batch, and without it. The host then writes over the scratch (another graph's inputs). */
static void test_stopped(void) {
    for (int kind = 0; kind < 2; kind++) {
        mem_reset(); fresh_session();
        nar_step(64); nar_step(64);
        nar_batch(64);
        const uint32_t ops = no;
        const uint64_t normal = cost(), full = normal + 2 * left_out(64);
        for (uint32_t at = 0; at <= ops; at++) {
            nar_batch(64); host_in();
            stop_at = at; no_end = kind; run_batch(); stop_at = ~0u; no_end = 0;
            if (!kind) { nar_batch(64); host_write(full_off(0, 0), 4 * ONE); }
            const uint64_t c = cost();
            CHECK(c == (kind ? full : normal), "%s at op %u: the next batch walks %llu lines", kind ? "abandoned" : "stopped", at, (unsigned long long) c);
            host_out(); nar_step(64);
            CHECK(bad_reads == 0, "%s at op %u: %ld wrong bytes", kind ? "abandoned" : "stopped", at, bad_reads);
            if (g_fail) return;
        }
        yhx_sync_session(-1);
    }
}
/* An abandoned batch leaves dirty lines on a K_full slot that it used for a cached tensor. Nothing remembered may be trusted afterwards. */
static void test_abandoned_dirty(void) {
    mem_reset(); fresh_session();
    for (int i = 0; i < 8; i++) {
        nar_step(64); nar_step(64);
        clear(); flat(full_off(0, 0), ONE, 0); flat(SCR + 4 * ONE + 4096, 8192, 0);
        binary(HTP_OP_ADD, 1, 1, 0);
        no_end = 1; run_batch(); no_end = 0;
        nar_step(64); nar_step(64);
    }
    CHECK(bad_reads == 0, "%ld wrong bytes", bad_reads);
    yhx_sync_session(-1);
}

/* Random programs as in test_sync_plan.c, with CONCATs of every kind. In one batch a region is reached by DMA or through the cache, not both. */
static long fuzz_nar(uint32_t seed, int rounds) {
    rnd_state = seed; mem_reset(); fresh_session();
    for (int r = 0; r < rounds; r++) {
        if (rnd(12) == 0) yhx_sync_remapped();
        clear();
        uint32_t reg[8][3], ids = flat(1600 * 1024, 64, 0);
        const uint32_t dma_mask = rnd(256);
        for (uint32_t g = 0; g < 8; g++) for (int k = 0; k < 3; k++) {
            const uint32_t bytes = 2 * (1 + rnd(75000)), off = g * 192 * 1024 + (rnd(3) ? 64 * rnd(64) : 2 * rnd(20000));
            reg[g][k] = flat(off, bytes, 0);
            T[reg[g][k]].type = rnd(4) ? HTP_TYPE_F16 : HTP_TYPE_F32; /* only for the classification: the model counts bytes */
        }
        for (int i = 0, n = 1 + (int) rnd(14); i < n; i++) {
            const uint32_t a = rnd(8), b = rnd(8), d = rnd(8), A = reg[a][rnd(3)], B = reg[b][rnd(3)], D = reg[d][rnd(3)];
            const int da = dma_mask >> a & 1, db = dma_mask >> b & 1, dd = dma_mask >> d & 1;
            const int same = T[A].type == T[D].type && T[B].type == T[D].type;
            if (da && db && dd && same) concat(A, B, D, REGULAR);
            else if (!da && !db && !dd) {
                if (rnd(2)) concat(A, B, D, same ? (rnd(2) ? TRANSPOSED : GATHER) : (uint8_t) (1 + rnd(3)));
                else binary(HTP_OP_ADD, A, B, D);
            } else if (dd && !da) set_rows(D, A, ids, 0, 1);
            else if (!dd && da && db) attn(ids, A, B, ids, D);
        }
        if (rnd(2)) host_write(1600 * 1024, 64);
        if (rnd(3) == 0) { const uint32_t t = rnd(nt); host_write((uint32_t) T[t].data - VA0, T[t].size); }
        run_batch();
        for (uint32_t t = 0; t < nt; t++) host_read((uint32_t) T[t].data - VA0, T[t].size);
    }
    yhx_sync_session(-1);
    return bad_reads;
}

int main(void) {
    test_counts(); test_rule(); test_cached_concat(); test_songs(); test_reuse_inside(); test_stopped(); test_abandoned_dirty();
    long bad = 0;
    for (uint32_t s = 1; s <= 80; s++) bad += fuzz_nar(s * 7919, 25);
    CHECK(bad == 0, "fuzz: %ld wrong bytes", bad);
    drop_flush = 1; CHECK(fuzz_nar(7919, 25) > 0, "no flush at all is not noticed");
    drop_flush = 0;
    printf("NAR rule %s: %d checks, %d failed\n", g_fail ? "FAILED" : "PASSED", g_checks, g_fail);
    return g_fail != 0;
}
