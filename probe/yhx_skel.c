/*
 * SPDX-License-Identifier: MIT
 *
 * YuE2 open Hexagon probe, DSP side. Built with upstream clang/lld only: no Hexagon SDK header, library
 * or tool. Answers, on the phone, whether the pieces ggml-hexagon needs work from an unsigned user PD
 * with open declarations: VTCM and HMX through the compute-resource manager, an fp16 HMX tile product,
 * user DMA into VTCM, and QuRT threads with HVX contexts.
 *
 * Provenance of every declaration (no Qualcomm-licensed file was used to write this one):
 *   - remote_arg layout, skel entry, freestanding helpers, QuRT thread attribute layout and the
 *     compute_resource_* argument lists: lightforge-hvx dsp/lfhvx_skel.c (MIT, Copyright (c) 2026 FacuM),
 *     which took them from Halide's MIT src/runtime/mini_qurt.h and the call sites in llama.cpp's MIT
 *     ggml-hexagon/htp/main.c.
 *   - compute_resource_attr_set_hmx_param / compute_resource_hmx_lock / _unlock: argument lists from the
 *     HAP_compute_res_* call sites in ggml-hexagon (MIT) main.c and hmx-queue.c, under the PD-exported
 *     compute_resource_* names that lightforge found. Declared weak: a wrong guess shows up as an error code.
 *   - HAP_power_set and the DCVS v2 request: tinygrad tinygrad/runtime/ops_dsp.py (MIT), via shim/include/HAP_power.h.
 *   - HAP_mmap / HAP_munmap: tinygrad's exact prototypes. HAP_mmap2 is not called: it has no open declaration.
 *   - ranged cache maintenance: shim/include/yhx_cache.h, the same code the open ggml-htp library runs.
 *   - fp16 HMX instruction sequence and scale/bias block: ggml-hexagon (MIT) htp/hmx-utils.h and
 *     hmx-mm-f16-kernels.h. Assembled by upstream LLVM (HMX support from llvm-project 34f2fb6b56).
 *   - user DMA descriptor and dmstart/dmwait sequence: ggml-hexagon (MIT) htp/dma-queue.h; the instructions
 *     are in Qualcomm's public Hexagon programmer's reference manuals.
 */
#include <stddef.h>
#include <stdint.h>

#include "yhx_proto.h"
#include "HAP_power.h" /* shim: the DCVS v2 requests the open library sends */
#include "yhx_cache.h" /* shim: the open library's ranged cache maintenance */

#define EXPORT __attribute__((visibility("default")))
#define WEAK __attribute__((weak))

typedef struct {
    void *pv;
    uint32_t nLen;
} dsp_remote_buf;

typedef union {
    dsp_remote_buf buf;
    uint32_t h;
    uint64_t h64;
    struct {
        int32_t fd;
        uint32_t offset;
    } dma;
} dsp_remote_arg;

_Static_assert(sizeof(dsp_remote_arg) == 8, "remote_arg must be 8 bytes on hexagon");

/* ---- OS symbols resolved by the user-PD loader --------------------------------------------------- */
extern void HAP_debug_v2(int level, const char *file, int line, const char *fmt, ...) WEAK;
extern int qurt_hvx_lock(int mode) WEAK;
extern int qurt_hvx_unlock(void) WEAK;
extern int qurt_hvx_get_units(void) WEAK;
extern int HAP_power_set(void *ctx, void *request) WEAK;
/* The offset is passed both in r5 (as a 32-bit long would be) and in r7:6 (as a 64-bit one would be): the
 * real prototypes' offset width is not openly documented, and 0 in both places is right either way. */
/* tinygrad runtime/ops_dsp.py (MIT): exact prototype; long is 32 bits on Hexagon */
extern void *HAP_mmap(void *addr, int len, int prot, int flags, int fd, long offset) WEAK;
extern int qurt_futex_wait(void *addr, int val) WEAK;
extern int qurt_futex_wake(void *addr, int n) WEAK;
extern int qurt_mem_cache_clean(unsigned int addr, unsigned int size, int op, int type) WEAK;
extern int qurt_sysenv_get_max_hw_threads(void *out) WEAK;

typedef struct {
    char name[16];
    unsigned char tcb_partition;
    unsigned char affinity;
    unsigned short priority;
    unsigned char asid;
    unsigned char bus_priority;
    unsigned short timetest_id;
    unsigned int stack_size;
    void *stack_addr;
    unsigned char pad[96];
} yhx_qurt_thread_attr;
extern int qurt_thread_create(unsigned int *tid, yhx_qurt_thread_attr *attr, void (*entry)(void *), void *arg) WEAK;
extern int qurt_thread_join(unsigned int tid, int *status) WEAK;

typedef struct {
    uint64_t opaque[32];
} yhx_cr_attr;
extern int compute_resource_attr_init(yhx_cr_attr *attr) WEAK;
extern int compute_resource_attr_set_serialize(yhx_cr_attr *attr, unsigned char b) WEAK;
extern int compute_resource_attr_set_vtcm_param_v2(yhx_cr_attr *attr, unsigned int size, unsigned int min_page,
                                                   unsigned int min_size) WEAK;
extern int compute_resource_attr_set_hmx_param(yhx_cr_attr *attr, unsigned char hmx) WEAK;
extern unsigned int compute_resource_acquire(yhx_cr_attr *attr, unsigned int timeout_us) WEAK;
extern int compute_resource_attr_get_vtcm_ptr_v2(yhx_cr_attr *attr, void **ptr, unsigned int *size) WEAK;
extern int compute_resource_release(unsigned int ctx) WEAK;
extern int compute_resource_hmx_lock(unsigned int ctx) WEAK;
extern int compute_resource_hmx_unlock(unsigned int ctx) WEAK;
extern int compute_resource_acquire_cached(unsigned int ctx, unsigned int timeout_us) WEAK;
extern int compute_resource_release_cached(unsigned int ctx) WEAK;
extern int compute_resource_update_priority(unsigned int ctx, unsigned short prio) WEAK;
extern int compute_resource_attr_set_release_callback(yhx_cr_attr *attr, int (*cb)(unsigned int, void *), void *ctx) WEAK;
extern int compute_resource_attr_set_cache_mode(yhx_cr_attr *attr, unsigned char mode) WEAK;
extern int HAP_munmap(void *addr, int len) WEAK;
extern void qurt_sleep(unsigned long long us) WEAK;
extern int dspqueue_import(uint64_t id, void *packet_cb, void *error_cb, void *ctx, void **queue) WEAK;
extern int dspqueue_close(void *q) WEAK;
extern int dspqueue_peek(void *q, void *flags, void *nb, void *ml, uint32_t timeout_us) WEAK;
extern int dspqueue_read_noblock(void *q, void *a, uint32_t b, void *c, void *d, uint32_t e, void *f, void *g) WEAK;
extern int dspqueue_write(void *q, uint32_t a, uint32_t b, void *c, uint32_t d, const void *e, uint32_t f) WEAK;
extern unsigned int qurt_thread_get_id(void) WEAK;
extern int qurt_thread_get_priority(unsigned int tid) WEAK;
extern int HAP_setFARFRuntimeLoggingParams(unsigned int mask, const char *files[], unsigned short n) WEAK;
extern void *memalign(size_t a, size_t n) WEAK;
extern int compute_resource_query_VTCM(unsigned int client, unsigned int *total_size, void *total_layout,
                                       unsigned int *avail_size, void *avail_layout) WEAK;

#define LOG(...)                                                                    \
    do {                                                                            \
        if (HAP_debug_v2) HAP_debug_v2(2, "yhx_skel.c", __LINE__, __VA_ARGS__);     \
    } while (0)

#define QURT_HVX_MODE_128B 1
#define NOT_CALLED 0x7fffffff

/* ---- freestanding helpers (the compiler may emit calls to these) --------------------------------- */
__attribute__((visibility("hidden"))) void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *dd = d;
    const uint8_t *ss = s;
    while (n--) *dd++ = *ss++;
    return d;
}
__attribute__((visibility("hidden"))) void *memset(void *d, int c, size_t n) {
    uint8_t *dd = d;
    while (n--) *dd++ = (uint8_t)c;
    return d;
}

static inline uint64_t pcycles(void) {
    uint64_t v;
    __asm__ volatile("%0 = upcycle" : "=r"(v));
    return v;
}

/* ---- VTCM (+HMX) through the compute-resource manager -------------------------------------------- */
typedef struct {
    unsigned int ctx;
    uint8_t *vtcm;
    unsigned int size;
} yhx_vtcm;

static int vtcm_acquire(yhx_vtcm *v, unsigned int want, int hmx) {
    yhx_cr_attr attr;
    memset(v, 0, sizeof(*v));
    memset(&attr, 0, sizeof(attr));
    if (!compute_resource_attr_init || !compute_resource_acquire || !compute_resource_attr_get_vtcm_ptr_v2) return -1;
    compute_resource_attr_init(&attr);
    if (compute_resource_attr_set_serialize) compute_resource_attr_set_serialize(&attr, 0);
    if (compute_resource_attr_set_vtcm_param_v2) compute_resource_attr_set_vtcm_param_v2(&attr, want, want, want);
    if (hmx && compute_resource_attr_set_hmx_param) compute_resource_attr_set_hmx_param(&attr, 1);
    v->ctx = compute_resource_acquire(&attr, 1000000);
    if (!v->ctx) return -2;
    void *p = 0;
    unsigned int sz = 0;
    if (compute_resource_attr_get_vtcm_ptr_v2(&attr, &p, &sz) != 0 || !p) return -3;
    v->vtcm = p;
    v->size = sz;
    return 0;
}

/* ggml-hexagon htp/main.c vtcm_query_size + vtcm_alloc + vtcm_acquire (MIT), call for call and with the same
 * arguments, so the HMX test exercises exactly what the library will do. Each return code is recorded. */
typedef struct {
    uint64_t opaque[32];
} yhx_cr_page;
static volatile uint32_t g_release_cb_calls;
static int yhx_release_cb(unsigned int rctx, void *state) {
    (void)rctx;
    (void)state;
    g_release_cb_calls++;
    return 0;
}
static int vtcm_acquire_ggml(yhx_vtcm *v, yhx_hmx_result *r) {
    memset(v, 0, sizeof(*v));
    for (int i = 0; i < YHX_CR_N; i++) r->cr_rc[i] = NOT_CALLED;
    if (!compute_resource_query_VTCM || !compute_resource_attr_init || !compute_resource_attr_set_serialize ||
        !compute_resource_attr_set_cache_mode || !compute_resource_attr_set_vtcm_param_v2 ||
        !compute_resource_attr_set_release_callback || !compute_resource_attr_set_hmx_param || !compute_resource_acquire ||
        !compute_resource_attr_get_vtcm_ptr_v2 || !compute_resource_acquire_cached || !compute_resource_update_priority ||
        !compute_resource_release_cached || !compute_resource_release)
        return -1;
    unsigned int total = 8u * 1024 * 1024, avail = 0;
    yhx_cr_page total_layout, avail_layout;
    memset(&total_layout, 0, sizeof(total_layout));
    memset(&avail_layout, 0, sizeof(avail_layout));
    r->cr_rc[YHX_CR_QUERY_VTCM] = compute_resource_query_VTCM(0, &total, &total_layout, &avail, &avail_layout);
    r->vtcm_query_total = total;
    yhx_cr_attr attr;
    memset(&attr, 0, sizeof(attr));
    r->cr_rc[YHX_CR_ATTR_INIT] = compute_resource_attr_init(&attr);
    r->cr_rc[YHX_CR_SERIALIZE] = compute_resource_attr_set_serialize(&attr, 0);
    r->cr_rc[YHX_CR_CACHE_MODE] = compute_resource_attr_set_cache_mode(&attr, 1);
    r->cr_rc[YHX_CR_VTCM_PARAM_V2] = compute_resource_attr_set_vtcm_param_v2(&attr, total, total, total);
    r->cr_rc[YHX_CR_RELEASE_CB] = compute_resource_attr_set_release_callback(&attr, yhx_release_cb, 0);
    r->cr_rc[YHX_CR_HMX_PARAM] = compute_resource_attr_set_hmx_param(&attr, 1);
    v->ctx = compute_resource_acquire(&attr, 1000000);
    if (!v->ctx) return -2;
    void *p = 0;
    unsigned int sz = 0;
    r->cr_rc[YHX_CR_GET_PTR_V2] = compute_resource_attr_get_vtcm_ptr_v2(&attr, &p, &sz);
    if (r->cr_rc[YHX_CR_GET_PTR_V2] != 0 || !p) return -3;
    v->vtcm = p;
    v->size = sz;
    r->cr_rc[YHX_CR_ACQUIRE_CACHED] = compute_resource_acquire_cached(v->ctx, 10000000u);
    if (r->cr_rc[YHX_CR_ACQUIRE_CACHED] != 0) return -4;
    r->thread_prio = (qurt_thread_get_priority && qurt_thread_get_id) ? qurt_thread_get_priority(qurt_thread_get_id()) : -1;
    r->cr_rc[YHX_CR_UPDATE_PRIO] =
        compute_resource_update_priority(v->ctx, (unsigned short)((r->thread_prio > 0 ? r->thread_prio : 100) + 10));
    return 0;
}

static int vtcm_release(yhx_vtcm *v) {
    return (v->ctx && compute_resource_release) ? compute_resource_release(v->ctx) : NOT_CALLED;
}

/* ---- INFO ---------------------------------------------------------------------------------------- */
static int do_info(dsp_remote_arg *pra) {
    yhx_info in;
    memset(&in, 0, sizeof(in));
    in.skel_version = YHX_SKEL_VERSION;
    in.syms = (compute_resource_attr_init ? YHX_SYM_CR_ATTR_INIT : 0) | (compute_resource_acquire ? YHX_SYM_CR_ACQUIRE : 0) |
              (compute_resource_attr_get_vtcm_ptr_v2 ? YHX_SYM_CR_VTCM_V2 : 0) |
              (compute_resource_attr_set_hmx_param ? YHX_SYM_CR_HMX_PARAM : 0) |
              (compute_resource_hmx_lock ? YHX_SYM_CR_HMX_LOCK : 0) | (compute_resource_hmx_unlock ? YHX_SYM_CR_HMX_UNLOCK : 0) |
              (compute_resource_query_VTCM ? YHX_SYM_CR_QUERY_VTCM : 0) | (HAP_power_set ? YHX_SYM_HAP_POWER_SET : 0) |
              ((qurt_thread_create && qurt_thread_join) ? YHX_SYM_QURT_THREAD : 0) | (qurt_hvx_lock ? YHX_SYM_QURT_HVX_LOCK : 0) |
              (HAP_mmap ? YHX_SYM_HAP_MMAP : 0) | (qurt_futex_wait ? YHX_SYM_QURT_FUTEX : 0) |
              (qurt_mem_cache_clean ? YHX_SYM_QURT_CACHE_CLEAN : 0) |
              (qurt_sysenv_get_max_hw_threads ? YHX_SYM_QURT_SYSENV_HW : 0) |
              (compute_resource_acquire_cached ? YHX_SYM_CR_ACQUIRE_CACHED : 0) |
              (compute_resource_release_cached ? YHX_SYM_CR_RELEASE_CACHED : 0) |
              (compute_resource_update_priority ? YHX_SYM_CR_UPDATE_PRIO : 0) |
              (compute_resource_attr_set_release_callback ? YHX_SYM_CR_RELEASE_CB : 0) |
              (compute_resource_attr_set_cache_mode ? YHX_SYM_CR_CACHE_MODE : 0) |
              (HAP_munmap ? YHX_SYM_HAP_MUNMAP : 0) | (qurt_sleep ? YHX_SYM_QURT_SLEEP : 0) |
              (dspqueue_import ? YHX_SYM_DSPQUEUE_IMPORT : 0) | (dspqueue_close ? YHX_SYM_DSPQUEUE_CLOSE : 0) |
              (dspqueue_peek ? YHX_SYM_DSPQUEUE_PEEK : 0) | (dspqueue_read_noblock ? YHX_SYM_DSPQUEUE_READ_NB : 0) |
              (dspqueue_write ? YHX_SYM_DSPQUEUE_WRITE : 0) |
              ((qurt_thread_get_id && qurt_thread_get_priority) ? YHX_SYM_QURT_THREAD_ID : 0) |
              (HAP_setFARFRuntimeLoggingParams ? YHX_SYM_HAP_FARF_PARAMS : 0) |
              (memalign ? YHX_SYM_MEMALIGN : 0) | (qurt_futex_wake ? YHX_SYM_QURT_FUTEX_WAKE : 0);
    in.sysenv_word0 = 0xffffffffu;
    if (qurt_sysenv_get_max_hw_threads) {
        uint32_t buf[16];
        memset(buf, 0, sizeof(buf));
        qurt_sysenv_get_max_hw_threads(buf);
        in.sysenv_word0 = buf[0];
    }
    in.hvx_units = qurt_hvx_get_units ? qurt_hvx_get_units() : -1;
    if (compute_resource_query_VTCM) {
        uint64_t layout[16];
        compute_resource_query_VTCM(0, &in.vtcm_total, layout, &in.vtcm_avail, layout);
    }
    memcpy(pra[0].buf.pv, &in, sizeof(in));
    return 0;
}

/* ---- HMX ----------------------------------------------------------------------------------------- */
static int g_power_ctx;

#ifdef YHX_HMX
/*
 * int8 W8A8 known answer, following ggml-hexagon's v79+ single-column-tile path (hmx-mm-w8a8-kernels.h,
 * hmx-utils.h, hmx-w8a8-utils.h; MIT):
 *   activation tile: 2048 B of u8 (64 rows x K 32); weight tile: 1024 B of s8 (K 32 x 32 columns);
 *   ranges hmx_act_sm_range(1) = 2047, hmx_wt_b_range(1024) = 1023, output range 0x3f << 5;
 *   bias banks (256 B each) as hmx_w8a8_emit_scales_and_bias_zp0 with p = 0:
 *     bank 0 = { (16 << 10) x 32, 32768 x 32 }, bank 1 = { (24 << 10) x 32, 32768 x 32 };
 *   cvt.ub = acc(ctrl(bank 0, sat 0, retain 1)) -> hi tile, cvt.ub = acc(ctrl(bank 1, sat 1, clear)) -> lo tile;
 *   value = int16(((hi ^ 0x80) << 8) | lo), which equals the accumulator while |acc| < 32768.
 * With every activation a and every weight w the expected value of all 2048 outputs is 32 * a * w.
 */
static inline uint32_t cvt_ctrl(uint32_t bank, uint32_t frac_only, uint32_t sat_mode, uint32_t retain_acc) {
    return (1u << 15) | ((frac_only & 1u) << 14) | ((bank & 3u) << 12) | ((sat_mode & 1u) << 1) | (retain_acc & 1u);
}

static void hmx_w8a8(yhx_vtcm *v, const yhx_hmx_args *a, yhx_hmx_result *r) {
    /* VTCM: [0,2K) activations, [2K,3K) weights, [4K,4.5K) two bias banks, [8K,10K) hi tile, [10K,12K) lo tile */
    uint8_t *act = v->vtcm;
    int8_t *wt = (int8_t *)(v->vtcm + 2048);
    uint32_t *bank0 = (uint32_t *)(v->vtcm + 4096);
    uint32_t *bank1 = (uint32_t *)(v->vtcm + 4096 + 256);
    uint8_t *out_hi = v->vtcm + 8192;
    uint8_t *out_lo = v->vtcm + 10240;
    for (int i = 0; i < 2048; i++) act[i] = (uint8_t)a->a_bits;
    for (int i = 0; i < 1024; i++) wt[i] = (int8_t)(uint8_t)a->w_bits;
    for (int i = 0; i < 32; i++) {
        bank0[i] = 16u << 10;
        bank0[32 + i] = 32768u;
        bank1[i] = 24u << 10;
        bank1[32 + i] = 32768u;
    }
    for (int i = 0; i < 2048; i++) out_hi[i] = out_lo[i] = 0x5a;
    const uint32_t a_rng = 2047, w_rng = 1023, out_rng = 0x3fu << 5;
    const uint32_t c_hi = cvt_ctrl(0, 0, 0, 1), c_lo = cvt_ctrl(1, 0, 1, 0);
    const uint32_t b0 = ((uint32_t)(uintptr_t)bank0 & ~255u) | 0u;
    const uint32_t b1 = ((uint32_t)(uintptr_t)bank1 & ~255u) | 1u;
    const uint32_t reps = a->reps ? a->reps : 1;
    uint64_t c0 = pcycles();
    for (uint32_t k = 0; k < reps; k++) {
        __asm__ volatile("bias = mxmem2(%0)\n" ::"r"(b0) : "memory");
        __asm__ volatile("bias = mxmem2(%0)\n" ::"r"(b1) : "memory");
        __asm__ volatile("mxclracc\n" ::: "memory");
        __asm__ volatile("{\n activation.ub = mxmem(%0, %1):deep:cm\n weight.b = mxmem(%2, %3)\n}\n" ::"r"(act),
                         "r"(a_rng), "r"(wt), "r"(w_rng) : "memory");
        __asm__ volatile("cvt.ub = acc(%0)\n" ::"r"(c_hi) : "memory");
        __asm__ volatile("mxmem(%0, %1):cm = cvt\n" ::"r"(out_hi), "r"(out_rng) : "memory");
        __asm__ volatile("cvt.ub = acc(%0)\n" ::"r"(c_lo) : "memory");
        __asm__ volatile("mxmem(%0, %1):cm = cvt\n" ::"r"(out_lo), "r"(out_rng) : "memory");
    }
    r->pcycles = pcycles() - c0;
    r->ran = 1;
    int16_t first = (int16_t)(uint16_t)(((uint32_t)(out_hi[0] ^ 0x80) << 8) | out_lo[0]);
    r->out_first = (uint32_t)(int32_t)first;
    for (int i = 0; i < 2048; i++) {
        int16_t x = (int16_t)(uint16_t)(((uint32_t)(out_hi[i] ^ 0x80) << 8) | out_lo[i]);
        r->n_match += (x == first);
    }
}
#endif

static int do_hmx(dsp_remote_arg *pra) {
    yhx_hmx_args a;
    yhx_hmx_result r;
    memcpy(&a, pra[0].buf.pv, sizeof(a));
    memset(&r, 0, sizeof(r));
    r.power_rc = NOT_CALLED;
    r.power2_rc = NOT_CALLED;
    r.hmx_lock_rc = NOT_CALLED;
    if (a.power && HAP_power_set) {
        struct yhx_dcvs_v2_req req = yhx_dcvs_v2_turbo();
        r.power_rc = HAP_power_set(&g_power_ctx, &req);
    }
    g_release_cb_calls = 0;
    yhx_vtcm v;
    int vrc = vtcm_acquire_ggml(&v, &r);
    r.ctx = v.ctx;
    r.vtcm_ptr = (uint32_t)(uintptr_t)v.vtcm;
    r.vtcm_size = v.size;
    if (vrc == 0 && compute_resource_hmx_lock) {
        r.hmx_lock_rc = compute_resource_hmx_lock(v.ctx);
#ifdef YHX_HMX
        if (r.hmx_lock_rc == 0 && a.kind == YHX_HMX_W8A8) {
            hmx_w8a8(&v, &a, &r);
        } else if (r.hmx_lock_rc == 0) {
            /* VTCM layout: [0,2K) activation tile, [2K,4K) weight tile, [4K,4K+256) scales, [8K,10K) output. */
            uint16_t *act = (uint16_t *)(v.vtcm);
            uint16_t *wt = (uint16_t *)(v.vtcm + 2048);
            uint32_t *scales = (uint32_t *)(v.vtcm + 4096);
            uint16_t *out = (uint16_t *)(v.vtcm + 8192);
            for (int i = 0; i < 1024; i++) {
                act[i] = (uint16_t)a.a_bits;
                wt[i] = (uint16_t)a.w_bits;
                out[i] = 0;
            }
            /* scale 1.0 and bias 0.0 in fp16 pairs, then a zero vector (ggml hmx_init_column_scales) */
            for (int i = 0; i < 32; i++) scales[i] = 0x00003c00u;
            for (int i = 32; i < 64; i++) scales[i] = 0;
            const unsigned int range = 2047;
            const uint32_t reps = a.reps ? a.reps : 1;
            uint64_t c0 = pcycles();
            for (uint32_t k = 0; k < reps; k++) {
                __asm__ volatile("bias = mxmem2(%0)\n" ::"r"((unsigned int)(uintptr_t)scales));
                __asm__ volatile("mxclracc.hf\n");
                __asm__ volatile("{\n activation.hf = mxmem(%1, %0):deep\n weight.hf = mxmem(%2, %0)\n}\n" ::"r"(range),
                                 "r"(act), "r"(wt));
                __asm__ volatile("mxmem(%0, %1):after.hf = acc\n" ::"r"(out), "r"(0) : "memory");
            }
            r.pcycles = pcycles() - c0;
            r.ran = 1;
            r.out_first = out[0];
            for (int i = 0; i < 1024; i++) r.n_match += (out[i] == out[0]);
        }
#endif
        if (compute_resource_hmx_unlock && r.hmx_lock_rc == 0) compute_resource_hmx_unlock(v.ctx);
    }
    if (r.cr_rc[YHX_CR_ACQUIRE_CACHED] == 0) r.cr_rc[YHX_CR_RELEASE_CACHED] = compute_resource_release_cached(v.ctx);
    r.release_rc = vtcm_release(&v);
    r.release_cb_calls = g_release_cb_calls;
    if (a.power == 2 && HAP_power_set) {
        struct yhx_dcvs_v2_req req = yhx_dcvs_v2_release();
        r.power2_rc = HAP_power_set(&g_power_ctx, &req);
    }
    memcpy(pra[1].buf.pv, &r, sizeof(r));
    LOG("yhx: hmx power=%d/%d vtcm=%d ctx=%u lock=%d ran=%u out=0x%x match=%u", r.power_rc, r.power2_rc, vrc, r.ctx,
        r.hmx_lock_rc, r.ran, r.out_first, r.n_match);
    return 0;
}

/* ---- DMA ----------------------------------------------------------------------------------------- */
typedef struct {
    void *next;
    uint32_t size : 24;
    uint32_t desc_size : 2;
    uint32_t dst_comp : 1;
    uint32_t src_comp : 1;
    uint32_t dst_bypass : 1;
    uint32_t src_bypass : 1;
    uint32_t order : 1;
    uint32_t done : 1;
    uint32_t src;
    uint32_t dst;
} __attribute__((aligned(64))) yhx_dma_desc_1d;

static int do_dma(dsp_remote_arg *pra) {
    yhx_dma_args a;
    yhx_dma_result r;
    memcpy(&a, pra[0].buf.pv, sizeof(a));
    memset(&r, 0, sizeof(r));
    const uint8_t *src = pra[1].buf.pv;
    uint32_t len = a.len;
    if (len > pra[1].buf.nLen) len = pra[1].buf.nLen;
    if (len > 65536) len = 65536;
    yhx_vtcm v;
    if (vtcm_acquire(&v, 256 * 1024, 0) == 0) {
        r.ctx = v.ctx;
        static yhx_dma_desc_1d desc;
        memset(&desc, 0, sizeof(desc));
        desc.next = 0;
        desc.size = len;
        desc.desc_size = 0;
        desc.src_bypass = 1;
        desc.dst_bypass = 1;
        desc.src = (uint32_t)(uintptr_t)src;
        desc.dst = (uint32_t)(uintptr_t)v.vtcm;
        uint64_t c0 = pcycles();
        __asm__ volatile("release(%0):at" ::"r"(&desc));
        __asm__ volatile("dmstart(%0)" ::"r"(&desc));
        unsigned int st = 0;
        __asm__ volatile("%0 = dmwait" : "=r"(st)::"memory");
        while (!desc.done && r.polls < 1000000) {
            __asm__ volatile("%0 = dmpoll" : "=r"(st)::"memory");
            r.polls++;
        }
        r.pcycles = pcycles() - c0;
        r.done = desc.done;
        for (uint32_t i = 0; i < len; i++) r.mismatches += (v.vtcm[i] != src[i]);
        vtcm_release(&v);
    }
    memcpy(pra[2].buf.pv, &r, sizeof(r));
    LOG("yhx: dma len=%u done=%u mismatches=%u", len, r.done, r.mismatches);
    return 0;
}

/* ---- THREADS ------------------------------------------------------------------------------------- */
#define YHX_MAX_THREADS 8
#define YHX_STACK 16384

typedef struct {
    uint32_t iters;
    int hvx_rc;
    uint64_t sum;
} yhx_thr_job;

static uint8_t g_stacks[YHX_MAX_THREADS][YHX_STACK] __attribute__((aligned(128)));
static yhx_thr_job g_jobs[YHX_MAX_THREADS];

static void thr_entry(void *p) {
    yhx_thr_job *j = p;
    j->hvx_rc = qurt_hvx_lock ? qurt_hvx_lock(QURT_HVX_MODE_128B) : -1;
    uint64_t s = 0;
    for (uint32_t i = 0; i < j->iters; i++) s += (uint64_t)i * 2654435761u;
    j->sum = s;
    if (j->hvx_rc == 0 && qurt_hvx_unlock) qurt_hvx_unlock();
}

static void thr_attr(yhx_qurt_thread_attr *at, uint32_t t) {
    memset(at, 0, sizeof(*at));
    at->name[0] = 'y';
    at->name[1] = 'h';
    at->name[2] = 'x';
    at->name[3] = (char)('0' + t);
    at->tcb_partition = 0;
    at->affinity = 0xff;        /* QURT_THREAD_ATTR_AFFINITY_DEFAULT (-1), Halide mini_qurt.h */
    at->bus_priority = 255;     /* QURT_THREAD_ATTR_BUS_PRIO_DEFAULT */
    at->timetest_id = 0xfffe;   /* QURT_THREAD_ATTR_TIMETEST_ID_DEFAULT (-2) */
    at->priority = 100;
    at->stack_size = YHX_STACK;
    at->stack_addr = g_stacks[t];
}

static int do_threads(dsp_remote_arg *pra) {
    yhx_thr_args a;
    yhx_thr_result r;
    memcpy(&a, pra[0].buf.pv, sizeof(a));
    memset(&r, 0, sizeof(r));
    uint32_t n = a.nthreads;
    if (n < 1) n = 1;
    if (n > YHX_MAX_THREADS) n = YHX_MAX_THREADS;
    unsigned int tids[YHX_MAX_THREADS];
    uint64_t c0 = pcycles();
    if (qurt_thread_create && qurt_thread_join) {
        for (uint32_t t = 0; t < n; t++) {
            yhx_qurt_thread_attr at;
            thr_attr(&at, t);
            g_jobs[t].iters = a.iters;
            g_jobs[t].hvx_rc = -99;
            g_jobs[t].sum = 0;
            if (qurt_thread_create(&tids[t], &at, thr_entry, &g_jobs[t]) == 0) r.created++;
            else tids[t] = 0;
        }
        for (uint32_t t = 0; t < n; t++) {
            int st = 0;
            if (tids[t] && qurt_thread_join(tids[t], &st) >= 0) r.joined++;
            r.hvx_locked += (g_jobs[t].hvx_rc == 0);
            r.checksum += g_jobs[t].sum;
        }
    }
    r.pcycles = pcycles() - c0;
    memcpy(pra[1].buf.pv, &r, sizeof(r));
    LOG("yhx: threads created=%d joined=%d hvx=%d", r.created, r.joined, r.hvx_locked);
    return 0;
}

/* ---- COHERE ------------------------------------------------------------------------------------- */
static uint8_t *g_map_va;
static uint32_t g_map_len;

static inline uint64_t qticks(void) {
    uint64_t v;
    __asm__ volatile("%0 = utimer" : "=r"(v));
    return v;
}

/* The 2D descriptor ggml-hexagon's kernels build on v81 (htp/dma-queue.h, dma_ring_push_single_2d; MIT): every KV
 * access is one of these, with both bypass bits set. */
typedef struct {
    void *next;
    uint32_t dst_stride : 24, desc_size : 2, dst_comp : 1, src_comp : 1, dst_bypass : 1, src_bypass : 1, order : 1, done : 1;
    uint32_t src;
    uint32_t dst;
    uint32_t desc_type : 8, src_upper : 8, dst_upper : 8, allocation : 2, reserved0 : 2, transform : 4;
    uint32_t row_size : 24, nrows_lo : 8;
    uint32_t nrows_hi : 8, src_stride : 24;
    uint32_t offset : 24, reserved1 : 8;
} __attribute__((aligned(64))) yhx_dma_desc_2d;
_Static_assert(sizeof(yhx_dma_desc_2d) == 64, "one descriptor per 64 bytes");

static int dma_2d(uint32_t dst, uint32_t dst_stride, uint32_t src, uint32_t src_stride, uint32_t row, uint32_t nrows) {
    static volatile yhx_dma_desc_2d d;
    d.next = 0;
    d.dst_stride = dst_stride;
    d.desc_size = 1;
    d.dst_comp = d.src_comp = 0;
    d.dst_bypass = d.src_bypass = 1;
    d.order = 0;
    d.done = 0;
    d.src = src;
    d.dst = dst;
    d.desc_type = 9;
    d.src_upper = d.dst_upper = 0;
    d.allocation = d.reserved0 = d.transform = 0;
    d.row_size = row;
    d.nrows_lo = nrows & 0xff;
    d.nrows_hi = nrows >> 8;
    d.src_stride = src_stride;
    d.offset = d.reserved1 = 0;
    unsigned int st = 0;
    __asm__ volatile("release(%0):at" ::"r"(&d) : "memory");
    __asm__ volatile("dmstart(%0)" ::"r"(&d) : "memory");
    __asm__ volatile("%0 = dmwait" : "=r"(st)::"memory");
    for (uint32_t i = 0; !d.done && i < 10000000u; i++) __asm__ volatile("%0 = dmpoll" : "=r"(st)::"memory");
    return d.done ? 0 : -1;
}

/* Cached traffic from other threads while the DMA runs. */
#define BUSY_N 4
static volatile uint32_t g_busy_stop;
static volatile uint32_t g_busy_ran[BUSY_N];
static uint32_t g_busy_buf[BUSY_N][16384] __attribute__((aligned(128)));
static void busy_entry(void *p) {
    const uint32_t t = (uint32_t)(uintptr_t)p;
    volatile uint32_t *b = g_busy_buf[t];
    do {
        for (uint32_t i = 0; i < 16384; i += 8) b[i] += i ^ t;
        g_busy_ran[t] = 1;
    } while (!g_busy_stop);
}

static void coh_dma(const yhx_coh_args *a, yhx_coh_result *r) {
    enum { CHUNK = 128u << 10, ROW = 256, PITCH = 2048 };
    yhx_vtcm v;
    if ((a->len % CHUNK) || vtcm_acquire(&v, 256 * 1024, 0) != 0) {
        r->rc = -3;
        return;
    }
    unsigned int tids[BUSY_N] = {0};
    if (a->flags & YHX_COH_BUSY) {
        g_busy_stop = 0;
        for (uint32_t t = 0; t < BUSY_N; t++) {
            yhx_qurt_thread_attr at;
            thr_attr(&at, t);
            g_busy_ran[t] = 0;
            if (qurt_thread_create(&tids[t], &at, busy_entry, (void *)(uintptr_t)t) != 0) tids[t] = 0;
        }
    }
    volatile uint32_t *vt = (volatile uint32_t *)v.vtcm;
    const uint32_t vta = (uint32_t)(uintptr_t)v.vtcm, base = (uint32_t)(uintptr_t)g_map_va;
    const int strided = (a->flags & YHX_COH_STRIDED) != 0;
    r->words = a->len / 4;
    for (uint32_t off = 0; off < a->len && r->rc == 0; off += CHUNK) {
        if (a->op == YHX_COH_DMA_WRITE)
            for (uint32_t i = 0; i < CHUNK / 4; i++) vt[i] = yhx_coh_word(off / 4 + i, a->seed);
        else
            for (uint32_t i = 0; i < CHUNK / 4; i++) vt[i] = 0xdeadbeefu;
        /* VTCM keeps the buffer's layout, so strided and contiguous transfers are checked the same way */
        for (uint32_t c = 0; c < (strided ? PITCH / ROW : 1u) && r->rc == 0; c++) {
            const uint32_t o = c * ROW, row = strided ? ROW : CHUNK, pitch = strided ? PITCH : CHUNK, n = CHUNK / pitch;
            r->rc = a->op == YHX_COH_DMA_WRITE ? dma_2d(base + off + o, pitch, vta + o, pitch, row, n)
                                               : dma_2d(vta + o, pitch, base + off + o, pitch, row, n);
        }
        if (a->op == YHX_COH_DMA_READ)
            for (uint32_t i = 0; i < CHUNK / 4; i++) r->mismatches += (vt[i] != yhx_coh_word(off / 4 + i, a->seed));
    }
    g_busy_stop = 1;
    for (uint32_t t = 0; t < BUSY_N; t++) {
        int st = 0;
        if (tids[t] && qurt_thread_join(tids[t], &st) >= 0) r->busy += g_busy_ran[t];
    }
    vtcm_release(&v);
}

static int do_cohere(dsp_remote_arg *pra) {
    yhx_coh_args a;
    yhx_coh_result r;
    memcpy(&a, pra[0].buf.pv, sizeof(a));
    memset(&r, 0, sizeof(r));
    r.futex_wake_rc = NOT_CALLED;
    if (a.op == YHX_COH_MAP) {
        if (g_map_va || !HAP_mmap) {
            r.rc = -1;
        } else {
            void *va = HAP_mmap(0, (int)a.len, 3, 0, a.fd, 0);
            r.va = (uint32_t)(uintptr_t)va;
            if (va != (void *)-1 && va != 0) {
                g_map_va = va;
                g_map_len = a.len;
            }
        }
    } else if (!g_map_va || a.len != g_map_len) {
        r.rc = -1;
    } else if (a.op == YHX_COH_READ || a.op == YHX_COH_WRITE) {
        const uint32_t wo = a.win_len ? a.win_off : 0, wl = a.win_len ? a.win_len : g_map_len;
        if ((wo | wl) & 3 || wo + wl > g_map_len || wo + wl < wo) {
            r.rc = -4;
        } else {
            uint8_t *const p = g_map_va + wo;
            volatile uint32_t *w = (volatile uint32_t *)g_map_va;
            const uint32_t i0 = wo / 4, i1 = (wo + wl) / 4;
            r.words = i1 - i0;
            if (a.op == YHX_COH_READ && (a.flags & YHX_COH_MAINTAIN)) {
                const uint64_t c0 = pcycles(), t0 = qticks();
                yhx_clean_inv_range((uintptr_t)p, wl);
                yhx_cache_sync();
                r.flush_pcycles = pcycles() - c0;
                r.flush_ticks = qticks() - t0;
            }
            if (a.op == YHX_COH_READ)
                for (uint32_t i = i0; i < i1; i++) r.mismatches += (w[i] != yhx_coh_word(i, a.seed));
            else
                for (uint32_t i = i0; i < i1; i++) w[i] = yhx_coh_word(i, a.seed);
            if (a.op == YHX_COH_WRITE && (a.flags & YHX_COH_MAINTAIN)) {
                const uint64_t c0 = pcycles(), t0 = qticks();
                yhx_clean_inv_range((uintptr_t)p, wl);
                yhx_cache_sync();
                r.flush_pcycles = pcycles() - c0;
                r.flush_ticks = qticks() - t0;
            }
        }
    } else if (a.op == YHX_COH_DMA_READ || a.op == YHX_COH_DMA_WRITE) {
        coh_dma(&a, &r);
    } else if (a.op == YHX_COH_CLEAN) {
        if (a.win_len && a.win_off + a.win_len <= g_map_len) yhx_clean_inv_range((uintptr_t)g_map_va + a.win_off, a.win_len);
        else yhx_clean_inv_range((uintptr_t)g_map_va, g_map_len);
        yhx_cache_sync();
    } else if (a.op == YHX_COH_UNMAP) {
        r.rc = HAP_munmap ? HAP_munmap(g_map_va, (int)g_map_len) : NOT_CALLED;
        g_map_va = 0;
        g_map_len = 0;
        static int futex_word;
        r.futex_wake_rc = qurt_futex_wake ? qurt_futex_wake(&futex_word, 1) : NOT_CALLED;
    } else {
        r.rc = -2;
    }
    memcpy(pra[1].buf.pv, &r, sizeof(r));
    LOG("yhx: cohere op=%u len=%u flags=%u rc=%d mismatches=%u", a.op, a.len, a.flags, r.rc, r.mismatches);
    return 0;
}

static int g_open_count;

EXPORT int yhx_skel_handle_invoke(uint64_t h, uint32_t sc, dsp_remote_arg *pra) {
    (void)h;
    switch (YHX_SCALARS_METHOD(sc)) {
    case YHX_M_OPEN:
        if (YHX_SCALARS_INBUFS(sc) != 2 || YHX_SCALARS_OUTHANDLES(sc) != 1) return 0x20;
        g_open_count++;
        pra[2].h64 = 0x59480000u + (uint32_t)g_open_count;
        return 0;
    case YHX_M_CLOSE:
        return 0;
    case YHX_M_INFO:
        if (YHX_SCALARS_OUTBUFS(sc) != 1 || pra[0].buf.nLen < sizeof(yhx_info)) return 0x21;
        return do_info(pra);
    case YHX_M_HMX:
        if (YHX_SCALARS_INBUFS(sc) != 1 || YHX_SCALARS_OUTBUFS(sc) != 1 || pra[0].buf.nLen < sizeof(yhx_hmx_args) ||
            pra[1].buf.nLen < sizeof(yhx_hmx_result))
            return 0x22;
        return do_hmx(pra);
    case YHX_M_DMA:
        if (YHX_SCALARS_INBUFS(sc) != 2 || YHX_SCALARS_OUTBUFS(sc) != 1 || pra[2].buf.nLen < sizeof(yhx_dma_result))
            return 0x23;
        return do_dma(pra);
    case YHX_M_THREADS:
        if (YHX_SCALARS_INBUFS(sc) != 1 || YHX_SCALARS_OUTBUFS(sc) != 1 || pra[1].buf.nLen < sizeof(yhx_thr_result))
            return 0x24;
        return do_threads(pra);
    case YHX_M_COHERE:
        if (YHX_SCALARS_INBUFS(sc) != 1 || YHX_SCALARS_OUTBUFS(sc) != 1 || pra[0].buf.nLen < sizeof(yhx_coh_args) ||
            pra[1].buf.nLen < sizeof(yhx_coh_result))
            return 0x25;
        return do_cohere(pra);
    default:
        return 0x1f;
    }
}
