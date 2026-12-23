/* SPDX-License-Identifier: MIT
 * DSP side of the opt-in shutdown tracer; see yhx_td_trace.h. */
#if defined(YHX_TD_TRACE) && defined(__hexagon__)
#include <stdatomic.h>
#include <string.h>
#include <HAP_mem.h>
#include <HAP_perf.h>
#include <qurt_thread.h>
#include "AEEStdErr.h"
#include "yhx_cache.h"
#include "yhx_td_trace.h"

_Static_assert(sizeof(struct yhx_td_buf) <= YHX_TD_BYTES, "trace buffer too small");
_Static_assert(sizeof(struct yhx_td_event) == 32, "trace event layout");

static struct yhx_td_buf *g_td;
static uint32_t g_ctl;
static atomic_uint g_n;

int yhx_td_map(uint32_t fd, uint32_t size) {
    if (size < sizeof(struct yhx_td_buf)) return AEE_EBADPARM;
    void *va = HAP_mmap(0, (int) size, HAP_PROT_READ | HAP_PROT_WRITE, 0, (int) fd, 0);
    if (va == 0 || va == (void *) -1) return AEE_ENOMEMORY;
    struct yhx_td_buf *b = va;
    yhx_clean_inv_range((uintptr_t) b, sizeof(*b));
    yhx_cache_sync();
    g_ctl = b->ctl;
    b->magic = YHX_TD_MAGIC;
    yhx_clean_inv_range((uintptr_t) b, 64);
    yhx_cache_sync();
    atomic_store(&g_n, 0);
    g_td = b;
    return 0;
}

uint32_t yhx_td_ctl(void) { return g_ctl; }

void yhx_td_mark(uint32_t stage, int32_t rc) {
    struct yhx_td_buf *b = g_td;
    if (!b) return;
    const uint32_t i = atomic_fetch_add(&g_n, 1);
    if (i >= YHX_TD_EVENTS) return;
    /* Two events share a 64-byte line, but events of one thread are in order and other threads mark rarely:
     * the line is written back after each event, so a lost neighbour could only be a concurrent one. */
    struct yhx_td_event *e = &b->ev[i];
    e->stage = stage;
    e->rc = rc;
    e->tid = qurt_thread_get_id();
    e->ticks = HAP_perf_get_qtimer_count();
    e->seq = i + 1;
    yhx_clean_inv_range((uintptr_t) e, sizeof(*e));
    yhx_cache_sync();
}
#endif
