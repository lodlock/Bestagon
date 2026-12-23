/* SPDX-License-Identifier: MIT
 * Deterministic interleavings of the real shim/yhx_sync.c: two sessions that BOTH process batches, and mapping changes.
 * The threads are coroutines. They can be switched before every atomic access of yhx_sync.c (yhx_atomic_hook.h) and
 * before every walked range, so also between the eligibility check, the walk and the publication of known ranges. All
 * schedules with at most BOUND preemptions are run (depth-first).
 *
 * Checked for every batch: both edges walk only this session's memory and all of its ordinary memory; the KV tensor is
 * left out only if an earlier batch of this session walked it in full and no mapping or session change completed
 * between the first line that batch walked and the start of this one. (A change that completes while a batch is still
 * deciding is covered by the walk that follows it.)
 *
 * Interleavings are sequentially consistent; test_sync_race.c (ThreadSanitizer) covers the memory orders. This is not a
 * test of Hexagon cache or DMA behaviour.
 *
 * With -DCALLBACK_INC, batches also arrive through htp_packet_callback(), whose text is taken from ggml's main.c by
 * run_sync_test.sh: from the patched file it must pass, and from the file before ggml-hexagon-sync-exp.patch (a callback
 * that does not announce itself) it must fail. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include "htp-ops.h"
#include "yhx_cache.h"
#include "yhx_open.h"
#include "yhx_sync.h"
#include "yhx_sync_plan.h"

#define NTHR   3
#define KVLEN  (64u * 1024)
#define KVL    (KVLEN / 64)
#define MAXSTEP 512
enum { KV, X, IDS, NT };

static ucontext_t g_main, g_ctx[NTHR];
static char g_stack[NTHR][128 * 1024];
static int g_done[NTHR], g_cur, g_n;
/* schedule: g_pick[i] is the choice at step i among g_opt[i] options; option 0 = keep running the same thread */
static uint8_t g_pick[MAXSTEP], g_opt[MAXSTEP];
static int g_step, g_len, g_preempt, g_bound;
static long g_bad, g_overlap, g_skips;

struct walk { uint32_t line[NT]; uint32_t foreign; uint64_t first; };
static struct sess {
    struct htp_tensor t[NT];
    struct htp_op_desc o;
    struct walk w;
    int in_batch;
    uint64_t full_since; /* when the last batch that walked KV in full at both edges began to walk; 0 = none */
} g_s[NTHR];
static uint64_t g_clock, g_changed; /* time of the last completed mapping or session change */

uint64_t HAP_perf_get_qtimer_count(void) { return 0; }
void yhx_cache_sync(void) {}

void yield_point(void) {
    if (g_n == 0) return; /* set-up and tear-down run alone */
    const int me = g_cur;
    swapcontext(&g_ctx[me], &g_main);
}
void yhx_clean_inv_range(uintptr_t a, uint32_t size) {
    if (!a || !size) return;
    yield_point();
    struct sess *s = &g_s[g_cur];
    const uint64_t lo = a / 64, hi = (a + size + 63) / 64;
    uint64_t mine = 0;
    if (!s->w.first) s->w.first = ++g_clock;
    for (int i = 0; i < NT; i++) {
        const uint64_t l = s->t[i].data / 64, h = (s->t[i].data + s->t[i].size + 63) / 64;
        const uint64_t b = lo > l ? lo : l, e = hi < h ? hi : h;
        if (b < e) { s->w.line[i] += (uint32_t) (e - b); mine += e - b; }
    }
    s->w.foreign += (uint32_t) (hi - lo - mine);
}

static void batch(int id) {
    struct sess *s = &g_s[id];
    const uint64_t changed = g_changed; /* completed before this batch */
    uint64_t start = 0;
    int full = 1;
    s->in_batch = 1;
    for (int i = 0; i < NTHR; i++) if (i != id && g_s[i].in_batch) { g_overlap++; break; }
    for (int edge = 0; edge < 2; edge++) {
        memset(&s->w, 0, sizeof s->w);
        if (edge == 0) yhx_sync_begin(s->t, NT, &s->o, 1); else yhx_sync_end(s->t, NT, &s->o, 1);
        if (edge == 0) start = s->w.first;
        if (s->w.foreign || s->w.line[X] != 2 || s->w.line[IDS] != 2) g_bad++;
        if (s->w.line[KV] == KVL) continue;
        full = 0;
        g_skips++;
        if (YHX_SYNC_MODE != YHX_SYNC_KV || s->w.line[KV] != 0 || !s->full_since || changed > s->full_since) g_bad++;
    }
    if (full) s->full_since = start;
    s->in_batch = 0;
}
static int g_batches = 2;
static void announce(int delta) { yhx_sync_session(delta); g_changed = ++g_clock; }
static void session(int id) {
    announce(1);
    for (int i = 0; i < g_batches; i++) batch(id);
    announce(-1);
}
#ifdef CALLBACK_INC
typedef void *dspqueue_t;
struct htp_context { int id; };
struct htp_handle { struct htp_context *ctx; };
static void process_ops(struct htp_context *ctx) { batch(ctx->id); }
#define yhx_sync_session(d) announce(d)
#include CALLBACK_INC
#undef yhx_sync_session
static int g_registered0;
static void callbacks(int id) {
    struct htp_context c = { id };
    struct htp_handle h = { &c }, starting = { NULL };
    htp_packet_callback(NULL, 0, NULL);
    htp_packet_callback(NULL, 0, &starting); /* the queue is imported before h->ctx is set */
    for (int i = 0; i < g_batches; i++) htp_packet_callback(NULL, 0, &h);
}
#endif
static __attribute__((unused)) void remapper(void) {
    yhx_sync_remap_begin();
    yield_point(); /* HAP_mmap / HAP_munmap */
    yhx_sync_remap_end();
    g_changed = ++g_clock;
}
static void entry(int id) {
#ifdef CALLBACK_INC
    if (id || !g_registered0) callbacks(id); else session(id);
#else
    if (id < 2) session(id); else remapper();
#endif
    g_done[id] = 1;
    swapcontext(&g_ctx[id], &g_main);
}

static void run_once(int with_b, int with_remap, int warm) {
    /* From a known state: no session, no known ranges (the epoch only grows). */
    g_n = 0; g_step = g_preempt = 0; g_clock = 1; g_changed = 0;
    memset(g_s, 0, sizeof g_s);
    for (int i = 0; i < NTHR; i++) {
        const uint32_t base = 0x10000000u + (uint32_t) i * 0x100000u;
        g_s[i].t[KV].data = base;            g_s[i].t[KV].size = KVLEN;
        g_s[i].t[X].data = base + 0x20000u;  g_s[i].t[X].size = 128;
        g_s[i].t[IDS].data = base + 0x30000u; g_s[i].t[IDS].size = 128;
        memset(g_s[i].o.src, 0xff, sizeof g_s[i].o.src);
        memset(g_s[i].o.dst, 0xff, sizeof g_s[i].o.dst);
        g_s[i].o.opcode = HTP_OP_SET_ROWS;
        g_s[i].o.src[0] = X; g_s[i].o.src[1] = IDS; g_s[i].o.src[2] = KV; g_s[i].o.dst[0] = KV;
    }
    yhx_sync_remapped();
    if (warm) { /* another session has come and gone and left its plan behind */
        g_cur = 1; yhx_sync_session(1); batch(1); batch(1); yhx_sync_session(-1);
        g_s[1].full_since = 0; g_changed = ++g_clock;
    }
    for (int i = 0; i < NTHR; i++) {
        g_done[i] = (i == 1 && !with_b) || (i == 2 && !with_remap);
        getcontext(&g_ctx[i]);
        g_ctx[i].uc_stack.ss_sp = g_stack[i];
        g_ctx[i].uc_stack.ss_size = sizeof g_stack[i];
        g_ctx[i].uc_link = &g_main;
        makecontext(&g_ctx[i], (void (*)(void)) entry, 1, i);
    }
    g_n = NTHR; g_cur = 0;
    while (!(g_done[0] && g_done[1] && g_done[2])) {
        int order[NTHR], n = 0;
        const int live = !g_done[g_cur];
        if (live) order[n++] = g_cur;
        for (int i = 0; i < NTHR; i++) if (!g_done[i] && !(live && i == g_cur)) order[n++] = i;
        if (live && g_preempt >= g_bound) n = 1;
        if (g_step >= MAXSTEP) { puts("schedule too long"); exit(2); }
        const int p = g_step < g_len ? g_pick[g_step] : 0;
        g_pick[g_step] = (uint8_t) p; g_opt[g_step] = (uint8_t) n;
        g_step++;
        if (live && p) g_preempt++;
        g_cur = order[p];
        swapcontext(&g_main, &g_ctx[g_cur]);
    }
    g_n = 0;
#ifdef CALLBACK_INC
    /* every callback has undone what it announced: a session alone is planned again */
    const uint64_t fb = g_yhx_sync_stats.fallbacks;
    g_cur = 0; g_s[0].full_since = 0;
    session(0);
    if (g_yhx_sync_stats.fallbacks != fb) g_bad++;
#endif
}
static int explore(const char *name, int with_b, int with_remap, int warm, int bound) {
    long runs = 0;
    g_bad = g_overlap = g_skips = 0; g_len = 0; g_bound = bound;
    for (;;) {
        run_once(with_b, with_remap, warm);
        runs++;
        int i = g_step - 1;
        while (i >= 0 && g_pick[i] + 1 >= g_opt[i]) i--;
        if (i < 0) break;
        g_pick[i]++;
        g_len = i + 1;
    }
    printf("%s mode %d %s: %ld schedules, %d preemptions, %ld batch overlaps, %ld KV skips, %ld violations\n",
           g_bad ? "FAIL" : "ok  ", YHX_SYNC_MODE, name, runs, bound, g_overlap, g_skips, g_bad);
    if (with_b && !g_overlap) { puts("FAIL the batches never overlapped"); return 1; }
    return g_bad != 0;
}

int main(void) {
#ifdef CALLBACK_INC
    g_registered0 = 1;
    int bad = explore("registered session and callbacks", 1, 0, 0, 3);
    bad |= explore("registered session and two callback sessions", 1, 1, 0, 2);
    g_registered0 = 0;
    bad |= explore("callback sessions only", 1, 0, 0, 3);
#else
    int bad = explore("two sessions", 1, 0, 0, 3);
    bad |= explore("two sessions after an earlier one", 1, 0, 1, 2);
    bad |= explore("two sessions and a remap", 1, 1, 0, 2);
    g_batches = 3;
    bad |= explore("one session and a remap", 0, 1, 0, 4);
#endif
    return bad;
}
