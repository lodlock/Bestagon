/* SPDX-License-Identifier: MIT
 * coh2 on the DSP: ggml-hexagon's own dma-queue and dma-proxy (compiled from the patched pinned source by build.sh), the
 * library's power votes (shim/yhx_open.c) and its cache maintenance (shim/include/yhx_cache.h). */
#ifndef COH2_HW_H
#define COH2_HW_H
#include <HAP_compute_res.h>
#include <HAP_farf.h>
#include <HAP_mem.h>
#include <HAP_perf.h>
#include <qurt_hvx.h>
#include <qurt_thread.h>
#include <stdatomic.h>
#include <string.h>
#include "dma-copy.h" /* the code CONCAT and CPY run */
#include "dma-proxy.h"
#include "dma-queue.h"
#include "htp-ops.h"
#include "htp-thread.h"
#include "yhx_cache.h"
#include "yhx_open.h"

atomic_uint htp_thread_count;
static inline uint32_t ld32(const volatile uint32_t *p) { return *p; }
static inline void st32(volatile uint32_t *p, uint32_t v) { *p = v; }
static inline uint32_t now_us(void) { return (uint32_t) HAP_perf_qtimer_count_to_us(HAP_perf_get_qtimer_count()); }

#define HW_QCAP 64
static uint8_t g_qmem[2][16384] __attribute__((aligned(128)));
static uint8_t g_pmem[24576] __attribute__((aligned(128)));
static struct htp_thread_trace g_trace[2]; /* max_events 0: off */
static dma_queue_t g_q[2];
static dma_proxy_t g_p;
static int hw_dma_start(void) {
    if (dma_queue_sizeof(HW_QCAP) > sizeof g_qmem[0] || dma_proxy_sizeof(HW_QCAP, 16384) > sizeof g_pmem) return -1;
    for (int i = 0; i < 2; i++) g_q[i] = dma_queue_init(g_qmem[i], HW_QCAP, &g_trace[i]);
    htp_thread_reset();
    (void) htp_thread_alloc_id(); /* 0 = this thread; the proxy gets 1 and with it g_q[1] */
    g_p = dma_proxy_init(g_pmem, HW_QCAP, 16384, g_q, g_trace);
    return g_p ? 0 : -2;
}
static void hw_dma_stop(void) { dma_proxy_free(g_p); g_p = NULL; }
static int hw_push(int proxy, uint8_t *d, const uint8_t *s, uint32_t stride, uint32_t row, uint32_t rows) {
    const dma_data dd = dma_make_data((uintptr_t) d, (uintptr_t) s);
    return proxy ? dma_proxy_push(g_p, dd, stride, stride, row, rows) : dma_queue_push(g_q[0], dd, stride, stride, row, rows);
}
static int hw_push2(uint8_t *d, const uint8_t *s, uint32_t dstride, uint32_t sstride, uint32_t row, uint32_t rows) {
    return dma_queue_push(g_q[0], dma_make_data((uintptr_t) d, (uintptr_t) s), dstride, sstride, row, rows);
}
static dma_queue *hw_queue(void) { return g_q[0]; }
static void hw_model_lock(int on) { (void) on; }
static uint32_t hw_depth(int proxy) {
    return proxy ? atomic_load(&g_p->idx_write) - g_p->idx_pop : dma_queue_depth(g_q[0]);
}
/* Is everything queued done? Looks only, so that a transfer that never ends is reported and not waited for. */
static int hw_done(int proxy) {
    if (proxy) return atomic_load(&g_p->idx_done) == atomic_load(&g_p->idx_write);
    const dma_ring *r = g_q[0]->ring0;
    (void) dmpoll();
    for (uint32_t i = r->pop_idx; i != r->push_idx; i = (i + 1) & r->idx_mask)
        if (!((volatile dma_descriptor_2d *) &r->desc[i])->done) return 0;
    return 1;
}
static void hw_drain(int proxy) { if (proxy) dma_proxy_flush(g_p); else dma_queue_flush(g_q[0]); }

typedef HVX_Vector vec_t;
typedef HVX_UVector uvec_t;
#define VW 32u
static uint32_t vec_diff(HVX_Vector a, HVX_Vector b) { /* words that differ */
    uint32_t t[32] __attribute__((aligned(128))), n = 0;
    *(HVX_Vector *) t = Q6_V_vmux_QVV(Q6_Q_vcmp_eq_VwVw(a, b), Q6_V_vzero(), Q6_V_vsplat_R(1));
    for (int i = 0; i < 32; i++) n += t[i];
    return n;
}
#define VLD(p) (*(const volatile vec_t *) (p))
#define VST(p, v) (*(volatile vec_t *) (p) = (v))
#define VXOR(a, b) Q6_V_vxor_VV(a, b)
#define VSPLAT(x) Q6_V_vsplat_R((int) (x))

/* The FP16 product validated on SM8850 by yhx_hmx_v2_skel.c. Only called by the thread that holds the HMX lock. */
static void hw_hmx_tile(uint8_t *act, uint8_t *wt, uint8_t *scales, uint8_t *out, uint32_t reps) {
    for (uint32_t k = 0; k < reps; k++) {
        __asm__ volatile("bias = mxmem2(%0)\n" ::"r"((uint32_t) (uintptr_t) scales) : "memory");
        __asm__ volatile("mxclracc.hf\n" ::: "memory");
        __asm__ volatile("{\n activation.hf = mxmem(%1, %0):deep\n weight.hf = mxmem(%2, %0)\n}\n" ::"r"(2047u), "r"(act), "r"(wt) : "memory");
        __asm__ volatile("mxmem(%0, %1):after.hf = acc\n" ::"r"(out), "r"(0) : "memory");
    }
    __asm__ volatile("syncht\n" ::: "memory");
}
static void hw_pause(void) { hex_pause(); }
static int hw_thread(qurt_thread_t *t, void *stack, uint32_t size, void (*fn)(void *), void *arg) {
    qurt_thread_attr_t a;
    int prio = qurt_thread_get_priority(qurt_thread_get_id());
    qurt_thread_attr_init(&a);
    qurt_thread_attr_set_name(&a, "coh2");
    qurt_thread_attr_set_stack_addr(&a, stack);
    qurt_thread_attr_set_stack_size(&a, size);
    qurt_thread_attr_set_priority(&a, (unsigned short) (prio < 1 ? 1 : prio > 254 ? 254 : prio)); /* as ggml's workers */
    return qurt_thread_create(t, &a, fn, arg);
}
#endif
