/* SPDX-License-Identifier: Apache-2.0 */
/* Standalone Hexagon v81 HMX v2 lock & known-answer diagnostic skeleton.
 * Built purely with upstream LLVM clang/ld.lld (zero Hexagon SDK).
 *
 * When YHV2_LIVE_ISA=0 (lock-only build), NO HMX instructions are compiled in.
 * When YHV2_LIVE_ISA=1 (KAT build), HMX instructions execute STRICTLY behind
 *   pwr == 0 && ctx != 0 && lock_rc == 0. Never bypasses a failed lock.
 *
 * Power-vote ABI & FP16 swizzle provenance: freesilicon/freesched
 * f4a81683954425d9c8d45e46946c39d39c6c6ea8 (Apache-2.0); see NOTICE-freesched.txt.
 * W8A8/FP16 instruction sequences: YuE2-Android tools/hexagon-open/probe/yhx_skel.c (MIT). */
#include <stddef.h>
#include <stdint.h>

#include "yhx_hmx_v2_proto.h"
#include "yhx_hmx_v2_power.h"

#ifndef YHV2_LIVE_ISA
#define YHV2_LIVE_ISA 0
#endif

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
} dsp_remote_arg;

_Static_assert(sizeof(dsp_remote_arg) == 8, "remote_arg must be 8 bytes on hexagon");

typedef struct {
    uint64_t opaque[32];
} yhv2_cr_attr;

extern void HAP_debug_v2(int level, const char *file, int line, const char *fmt, ...) WEAK;
extern int HAP_power_set(void *ctx, void *req) WEAK;
extern int HAP_power_destroy_client(void *ctx) WEAK;
extern int compute_resource_attr_init(yhv2_cr_attr *attr) WEAK;
extern int compute_resource_attr_set_serialize(yhv2_cr_attr *attr, uint8_t b) WEAK;
extern int compute_resource_attr_set_vtcm_param_v2(yhv2_cr_attr *attr, uint32_t sz, uint32_t min_pg, uint32_t min_sz) WEAK;
extern int compute_resource_attr_set_hmx_param(yhv2_cr_attr *attr, uint8_t hmx) WEAK;
extern uint32_t compute_resource_acquire(yhv2_cr_attr *attr, uint32_t timeout_us) WEAK;
extern int compute_resource_attr_get_vtcm_ptr_v2(yhv2_cr_attr *attr, void **ptr, uint32_t *sz) WEAK;
extern int compute_resource_hmx_lock(uint32_t ctx_id) WEAK;
extern int compute_resource_hmx_unlock(uint32_t ctx_id) WEAK;
extern int compute_resource_release(uint32_t ctx_id) WEAK;

#define LOG(...) do { if (HAP_debug_v2) HAP_debug_v2(2, "yhx_hmx_v2_skel.c", __LINE__, __VA_ARGS__); } while (0)

__attribute__((visibility("hidden"))) void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *dd = (uint8_t *)d; const uint8_t *ss = (const uint8_t *)s;
    while (n--) *dd++ = *ss++;
    return d;
}
__attribute__((visibility("hidden"))) void *memset(void *d, int c, size_t n) {
    uint8_t *dd = (uint8_t *)d;
    while (n--) *dd++ = (uint8_t)c;
    return d;
}

static inline uint64_t read_utimer(void) { uint64_t v; __asm__ volatile("%0 = utimer" : "=r"(v)); return v; }
#if YHV2_LIVE_ISA
static inline uint64_t read_upcycle(void) { uint64_t v; __asm__ volatile("%0 = upcycle" : "=r"(v)); return v; }
static inline uint32_t lcg_next(uint32_t *s) { *s = (*s * 1664525u) + 1013904223u; return *s; }
#endif

static int acquire_power(int *pwr_ctx, int want_hmx_vote,
                         int32_t *apptype_rc, int32_t *dcvs_rc, uint32_t *corner_used, int32_t *hvx_rc,
                         int32_t *max_rc, int32_t *tl2_rc, int32_t *def_rc, int32_t *v1_rc,
                         uint32_t *mode_used) {
    *apptype_rc = *dcvs_rc = *hvx_rc = YHV2_NOT_CALLED;
    *max_rc = *tl2_rc = *def_rc = *v1_rc = YHV2_NOT_CALLED;
    *corner_used = 0u;
    *mode_used = 0u;
    if (!HAP_power_set) return -1;
    *pwr_ctx = 1;
    *apptype_rc = yhx_pwr_set_apptype(HAP_power_set, pwr_ctx, YHX_PWR_CLIENT_COMPUTE);
    *dcvs_rc = yhx_pwr_set_dcvs_v3(HAP_power_set, pwr_ctx, 0u, YHX_PWR_CORNER_TURBO_P, YHX_PWR_CORNER_TURBO_P, YHX_PWR_CORNER_TURBO_P, 1u, 10u);
    *corner_used = YHX_PWR_CORNER_TURBO_P;
    if (*dcvs_rc != 0) {
        *dcvs_rc = yhx_pwr_set_dcvs_v3(HAP_power_set, pwr_ctx, 0u, YHX_PWR_CORNER_TURBO, YHX_PWR_CORNER_TURBO, YHX_PWR_CORNER_TURBO, 1u, 10u);
        *corner_used = YHX_PWR_CORNER_TURBO;
    }
    *hvx_rc = yhx_pwr_set_hvx(HAP_power_set, pwr_ctx, 1u);
    if (!want_hmx_vote) return 0;

    *max_rc = yhx_pwr_set_hmx_v2(HAP_power_set, pwr_ctx, 1u, 1u, 0u, YHX_PWR_HMX_CORNER_MAX);
    if (*max_rc == 0) { *mode_used = 1u; return 0; }
    *tl2_rc = yhx_pwr_set_hmx_v2(HAP_power_set, pwr_ctx, 1u, 1u, 0u, YHX_PWR_HMX_CORNER_TL2);
    if (*tl2_rc == 0) { *mode_used = 2u; return 0; }
    *def_rc = yhx_pwr_set_hmx_v2(HAP_power_set, pwr_ctx, 1u, 1u, 1u, 0u);
    if (*def_rc == 0) { *mode_used = 3u; return 0; }
    *v1_rc = yhx_pwr_set_hmx_v1(HAP_power_set, pwr_ctx, 1u);
    if (*v1_rc == 0) { *mode_used = 4u; return 0; }
    return -2;
}

static void release_power(int *pwr_ctx, uint32_t mode_used,
                          int32_t *hmx_off_rc, int32_t *hvx_off_rc, int32_t *destroy_rc) {
    *hmx_off_rc = *hvx_off_rc = *destroy_rc = YHV2_NOT_CALLED;
    if (HAP_power_set && *pwr_ctx != 0) {
        if (mode_used >= 1u && mode_used <= 3u) {
            *hmx_off_rc = yhx_pwr_set_hmx_v2(HAP_power_set, pwr_ctx, 0u, 0u, 0u, 0u);
        } else if (mode_used == 4u) {
            *hmx_off_rc = yhx_pwr_set_hmx_v1(HAP_power_set, pwr_ctx, 0u);
        }
        *hvx_off_rc = yhx_pwr_set_hvx(HAP_power_set, pwr_ctx, 0u);
    }
    if (HAP_power_destroy_client && *pwr_ctx != 0) {
        *destroy_rc = HAP_power_destroy_client(pwr_ctx);
        *pwr_ctx = 0;
    }
}

static int acquire_vtcm(uint32_t *ctx_out, uint8_t **ptr_out, uint32_t *sz_out,
                        int32_t *init_rc, int32_t *ser_rc, int32_t *vp_rc, int32_t *hp_rc, int32_t *gp_rc) {
    *ctx_out = 0u; *ptr_out = NULL; *sz_out = 0u;
    *init_rc = *ser_rc = *vp_rc = *hp_rc = *gp_rc = YHV2_NOT_CALLED;
    if (!compute_resource_attr_init || !compute_resource_acquire || !compute_resource_attr_get_vtcm_ptr_v2) return -1;
    yhv2_cr_attr attr;
    memset(&attr, 0, sizeof(attr));
    *init_rc = compute_resource_attr_init(&attr);
    if (compute_resource_attr_set_serialize) *ser_rc = compute_resource_attr_set_serialize(&attr, 0u);
    const uint32_t req = 8u * 1024u * 1024u;
    if (compute_resource_attr_set_vtcm_param_v2) {
        *vp_rc = compute_resource_attr_set_vtcm_param_v2(&attr, req, req, req);
        if (*vp_rc != 0) *vp_rc = compute_resource_attr_set_vtcm_param_v2(&attr, req, 4096u, 1u * 1024u * 1024u);
    }
    if (compute_resource_attr_set_hmx_param) *hp_rc = compute_resource_attr_set_hmx_param(&attr, 1u);
    uint32_t ctx = compute_resource_acquire(&attr, 2000000u);
    *ctx_out = ctx;
    if (ctx == 0u) return -2;
    void *p = NULL; uint32_t sz = 0u;
    *gp_rc = compute_resource_attr_get_vtcm_ptr_v2(&attr, &p, &sz);
    if (*gp_rc != 0 || !p || sz < 65536u) return -3;
    uintptr_t base = (uintptr_t)p;
    uintptr_t aligned = (base + 2047u) & ~(uintptr_t)2047u;
    uint32_t pad = (uint32_t)(aligned - base);
    *ptr_out = (uint8_t *)aligned;
    *sz_out = (sz > pad) ? (sz - pad) : 0u;
    return 0;
}

static int do_lock_cycle(dsp_remote_arg *pra) {
    yhv2_lock_in in;
    yhv2_lock_out out;
    memcpy(&in, pra[0].buf.pv, sizeof(in));
    memset(&out, 0, sizeof(out));
    out.live_isa_compiled = (uint32_t)YHV2_LIVE_ISA;
    out.hmx_instructions_executed = 0u;
    out.lock_rc = out.unlock_rc = out.release_rc = YHV2_NOT_CALLED;
    out.hmx_off_rc = out.hvx_off_rc = out.destroy_rc = YHV2_NOT_CALLED;

    int pwr_ctx = 0;
    int want_vote = (in.mode == 0u) ? 1 : 0;
    (void)acquire_power(&pwr_ctx, want_vote,
                        &out.apptype_rc, &out.dcvs_v3_rc, &out.dcvs_corner_used, &out.hvx_pwr_rc,
                        &out.hmx_v2_max_rc, &out.hmx_v2_tl2_rc, &out.hmx_v2_def_rc, &out.hmx_v1_rc,
                        &out.hmx_mode_used);
    uint8_t *vtcm = NULL; uint32_t vsz = 0u;
    int vrc = acquire_vtcm(&out.ctx_id, &vtcm, &vsz,
                           &out.attr_init_rc, &out.serialize_rc, &out.vtcm_param_rc,
                           &out.hmx_param_rc, &out.get_vtcm_rc);
    out.vtcm_ptr = (uint32_t)(uintptr_t)vtcm;
    out.vtcm_size = vsz;

    if (vrc == 0 && compute_resource_hmx_lock && compute_resource_hmx_unlock) {
        uint64_t t0 = read_utimer();
        out.lock_rc = compute_resource_hmx_lock(out.ctx_id);
        out.lock_utimer_ticks = read_utimer() - t0;
        if (out.lock_rc == 0) out.unlock_rc = compute_resource_hmx_unlock(out.ctx_id);
    }
    if (out.ctx_id != 0u && compute_resource_release) out.release_rc = compute_resource_release(out.ctx_id);
    release_power(&pwr_ctx, out.hmx_mode_used, &out.hmx_off_rc, &out.hvx_off_rc, &out.destroy_rc);
    memcpy(pra[1].buf.pv, &out, sizeof(out));
    LOG("yhv2: lock mode=%u pwr_mode=%u max=0x%x ctx=%u lock=%d unlock=%d rel=%d off=0x%x destroy=%d",
        in.mode, out.hmx_mode_used, out.hmx_v2_max_rc, out.ctx_id,
        out.lock_rc, out.unlock_rc, out.release_rc, out.hmx_off_rc, out.destroy_rc);
    return 0;
}

#if YHV2_LIVE_ISA
static inline uint32_t f16_act_idx(uint32_t m, uint32_t k) {
    return (((m >> 2) & 7u) << 7) | (((m >> 1) & 1u) << 6) | ((k & 31u) << 1) | (m & 1u);
}
static inline uint32_t f16_wt_idx(uint32_t k, uint32_t n) {
    return (((k >> 1) & 15u) << 6) | ((n & 31u) << 1) | (k & 1u);
}
/* W8A8 byte layout matching ggml-hexagon hmx-w8a8-utils.h (deep:cm activation, weight.b):
 * act: 64 rows x 32 K = 2048 u8; 16 quads of 4 contiguous 32-B rows = ((m >> 2) << 7) | ((m & 3) << 5) | (k & 31)
 * wt:  32 K x 32 N = 1024 s8; 8 groups of 4 K x 32 N = ((k >> 2) << 7) | ((n & 31) << 2) | (k & 3) */
static inline uint32_t w8_act_idx(uint32_t m, uint32_t k) {
    return (((m >> 2) & 15u) << 7) | ((m & 3u) << 5) | (k & 31u);
}
static inline uint32_t w8_wt_idx(uint32_t k, uint32_t n) {
    return (((k >> 2) & 7u) << 7) | ((n & 31u) << 2) | (k & 3u);
}
static uint16_t small_int_to_f16(int v) {
    if (v == 0) return 0u;
    uint16_t sign = (v < 0) ? 0x8000u : 0u;
    uint32_t mag = (uint32_t)(v < 0 ? -v : v);
    int msb = 31;
    while (msb > 0 && ((mag >> msb) & 1u) == 0u) msb--;
    uint32_t exp = (uint32_t)(msb + 15);
    uint32_t frac = (msb <= 10) ? ((mag << (10 - msb)) & 0x03ffu) : ((mag >> (msb - 10)) & 0x03ffu);
    return (uint16_t)(sign | (exp << 10) | frac);
}
static inline uint32_t cvt_ctrl(uint32_t bank, uint32_t frac_only, uint32_t sat_mode, uint32_t retain_acc) {
    return (1u << 15) | ((frac_only & 1u) << 14) | ((bank & 3u) << 12) | ((sat_mode & 1u) << 1) | (retain_acc & 1u);
}

static int do_kat_f16(dsp_remote_arg *pra) {
    yhv2_f16_in in; yhv2_f16_out out;
    memcpy(&in, pra[0].buf.pv, sizeof(in));
    memset(&out, 0, sizeof(out));
    out.lock_rc = out.unlock_rc = out.release_rc = out.hmx_off_rc = out.destroy_rc = YHV2_NOT_CALLED;
    int pwr_ctx = 0; int32_t dummy; uint32_t dc = 0u;
    int prc = acquire_power(&pwr_ctx, 1, &dummy, &dummy, &dc, &dummy, &out.hmx_v2_rc, &dummy, &dummy, &dummy, &out.hmx_mode_used);
    uint8_t *vtcm = NULL; uint32_t vsz = 0u;
    int vrc = acquire_vtcm(&dc, &vtcm, &vsz, &dummy, &dummy, &dummy, &dummy, &dummy);
    uint32_t ctx = dc;

    if (prc == 0 && vrc == 0 && ctx != 0u && compute_resource_hmx_lock && compute_resource_hmx_unlock) {
        uint16_t *act = (uint16_t *)vtcm;
        uint16_t *wt  = (uint16_t *)(vtcm + 2048);
        uint32_t *bs  = (uint32_t *)(vtcm + 4096);
        uint16_t *dst = (uint16_t *)(vtcm + 8192);
        if (in.kind == 0u) {
            for (int i = 0; i < 1024; i++) { act[i] = (uint16_t)in.a_bits; wt[i] = (uint16_t)in.w_bits; dst[i] = 0; }
        } else {
            uint32_t st = in.seed;
            for (uint32_t m = 0; m < 32; m++)
                for (uint32_t k = 0; k < 32; k++)
                    act[f16_act_idx(m, k)] = small_int_to_f16((int)(lcg_next(&st) % 9u) - 4);
            for (uint32_t k = 0; k < 32; k++)
                for (uint32_t n = 0; n < 32; n++)
                    wt[f16_wt_idx(k, n)] = small_int_to_f16((int)(lcg_next(&st) % 9u) - 4);
            for (int i = 0; i < 1024; i++) dst[i] = 0;
        }
        for (int i = 0; i < 32; i++) bs[i] = 0x00003c00u;
        for (int i = 32; i < 64; i++) bs[i] = 0u;

        out.lock_rc = compute_resource_hmx_lock(ctx);
        if (out.lock_rc == 0) {
            const uint32_t range = 2047u;
            const uint32_t reps = in.reps ? in.reps : 1u;
            uint64_t c0 = read_upcycle(), t0 = read_utimer();
            for (uint32_t k = 0; k < reps; k++) {
                __asm__ volatile("bias = mxmem2(%0)\n" :: "r"((uint32_t)(uintptr_t)bs) : "memory");
                __asm__ volatile("mxclracc.hf\n" ::: "memory");
                __asm__ volatile("{\n activation.hf = mxmem(%1, %0):deep\n weight.hf = mxmem(%2, %0)\n}\n"
                                 :: "r"(range), "r"(act), "r"(wt) : "memory");
                __asm__ volatile("mxmem(%0, %1):after.hf = acc\n" :: "r"(dst), "r"(0) : "memory");
            }
            __asm__ volatile("syncht\n" ::: "memory");
            out.pcycles = read_upcycle() - c0;
            out.utimer_ticks = read_utimer() - t0;
            out.used_hmx = 1u;
            out.unlock_rc = compute_resource_hmx_unlock(ctx);
            for (uint32_t m = 0; m < 32; m++)
                for (uint32_t n = 0; n < 32; n++)
                    out.out_c[m * 32u + n] = dst[f16_act_idx(m, n)];
        }
    }
    if (ctx != 0u && compute_resource_release) out.release_rc = compute_resource_release(ctx);
    int32_t hvx_off = 0;
    release_power(&pwr_ctx, out.hmx_mode_used, &out.hmx_off_rc, &hvx_off, &out.destroy_rc);
    memcpy(pra[1].buf.pv, &out, sizeof(out));
    return 0;
}

static int do_kat_w8a8(dsp_remote_arg *pra) {
    yhv2_w8a8_in in; yhv2_w8a8_out out;
    memcpy(&in, pra[0].buf.pv, sizeof(in));
    memset(&out, 0, sizeof(out));
    out.lock_rc = out.unlock_rc = out.release_rc = out.hmx_off_rc = out.destroy_rc = YHV2_NOT_CALLED;
    int pwr_ctx = 0; int32_t dummy; uint32_t dc = 0u;
    int prc = acquire_power(&pwr_ctx, 1, &dummy, &dummy, &dc, &dummy, &out.hmx_v2_rc, &dummy, &dummy, &dummy, &out.hmx_mode_used);
    uint8_t *vtcm = NULL; uint32_t vsz = 0u;
    int vrc = acquire_vtcm(&dc, &vtcm, &vsz, &dummy, &dummy, &dummy, &dummy, &dummy);
    uint32_t ctx = dc;

    if (prc == 0 && vrc == 0 && ctx != 0u && compute_resource_hmx_lock && compute_resource_hmx_unlock) {
        uint8_t *act = vtcm;
        int8_t  *wt  = (int8_t *)(vtcm + 2048);
        uint32_t *bank0 = (uint32_t *)(vtcm + 4096);
        uint32_t *bank1 = (uint32_t *)(vtcm + 4096 + 256);
        uint8_t *out_hi = vtcm + 8192;
        uint8_t *out_lo = vtcm + 10240;
        memset(act, 0, 2048);
        memset(wt, 0, 1024);
        if (in.kind == 0u) {
            for (int i = 0; i < 2048; i++) act[i] = (uint8_t)in.a_bits;
            for (int i = 0; i < 1024; i++) wt[i] = (int8_t)(uint8_t)in.w_bits;
        } else if (in.kind == 1u) {
            /* Dense mixed-sign non-uniform: A in [0, 63], W in [-16, 15], max |dot| <= 32256 < 32768. */
            uint32_t st = in.seed;
            for (uint32_t m = 0; m < 64; m++)
                for (uint32_t k = 0; k < 32; k++)
                    act[w8_act_idx(m, k)] = (uint8_t)(lcg_next(&st) % 64u);
            for (uint32_t k = 0; k < 32; k++)
                for (uint32_t n = 0; n < 32; n++)
                    wt[w8_wt_idx(k, n)] = (int8_t)((int)(lcg_next(&st) % 32u) - 16);
        } else {
            /* Boundary & lane-ordering test: u8={0,1,255}, s8={-128,-1,0,1,127}, no i16 overflow. */
            for (uint32_t m = 0; m < 64; m++) {
                uint32_t k_hot = m & 31u;
                act[w8_act_idx(m, k_hot)] = (m < 32u) ? 255u : 1u;
            }
            for (uint32_t k = 0; k < 32; k++) {
                for (uint32_t n = 0; n < 32; n++) {
                    int8_t v = ((k + n) & 1u) ? -128 : 127;
                    if (((k * 3u + n) & 7u) == 0u) v = 0;
                    else if (((k + n * 5u) & 7u) == 3u) v = -1;
                    else if (((k * 7u + n) & 7u) == 5u) v = 1;
                    wt[w8_wt_idx(k, n)] = v;
                }
            }
        }
        for (int i = 0; i < 32; i++) {
            bank0[i] = 16u << 10; bank0[32 + i] = 32768u;
            bank1[i] = 24u << 10; bank1[32 + i] = 32768u;
        }
        for (int i = 0; i < 2048; i++) out_hi[i] = out_lo[i] = 0x5au;

        out.lock_rc = compute_resource_hmx_lock(ctx);
        if (out.lock_rc == 0) {
            const uint32_t a_rng = 2047u, w_rng = 1023u, out_rng = 0x3fu << 5;
            const uint32_t c_hi = cvt_ctrl(0, 0, 0, 1), c_lo = cvt_ctrl(1, 0, 1, 0);
            const uint32_t b0 = ((uint32_t)(uintptr_t)bank0 & ~255u) | 0u;
            const uint32_t b1 = ((uint32_t)(uintptr_t)bank1 & ~255u) | 1u;
            const uint32_t reps = in.reps ? in.reps : 1u;
            uint64_t c0 = read_upcycle(), t0 = read_utimer();
            for (uint32_t k = 0; k < reps; k++) {
                __asm__ volatile("bias = mxmem2(%0)\n" :: "r"(b0) : "memory");
                __asm__ volatile("bias = mxmem2(%0)\n" :: "r"(b1) : "memory");
                __asm__ volatile("mxclracc\n" ::: "memory");
                __asm__ volatile("{\n activation.ub = mxmem(%0, %1):deep:cm\n weight.b = mxmem(%2, %3)\n}\n"
                                 :: "r"(act), "r"(a_rng), "r"(wt), "r"(w_rng) : "memory");
                __asm__ volatile("cvt.ub = acc(%0)\n" :: "r"(c_hi) : "memory");
                __asm__ volatile("mxmem(%0, %1):cm = cvt\n" :: "r"(out_hi), "r"(out_rng) : "memory");
                __asm__ volatile("cvt.ub = acc(%0)\n" :: "r"(c_lo) : "memory");
                __asm__ volatile("mxmem(%0, %1):cm = cvt\n" :: "r"(out_lo), "r"(out_rng) : "memory");
            }
            __asm__ volatile("syncht\n" ::: "memory");
            out.pcycles = read_upcycle() - c0;
            out.utimer_ticks = read_utimer() - t0;
            out.used_hmx = 1u;
            out.unlock_rc = compute_resource_hmx_unlock(ctx);
            memcpy(out.out_hi, out_hi, 2048);
            memcpy(out.out_lo, out_lo, 2048);
        }
    }
    if (ctx != 0u && compute_resource_release) out.release_rc = compute_resource_release(ctx);
    int32_t hvx_off = 0;
    release_power(&pwr_ctx, out.hmx_mode_used, &out.hmx_off_rc, &hvx_off, &out.destroy_rc);
    memcpy(pra[1].buf.pv, &out, sizeof(out));
    return 0;
}
#endif

static int g_open_count;

EXPORT int yhv2_skel_handle_invoke(uint64_t h, uint32_t sc, dsp_remote_arg *pra) {
    (void)h;
    switch (YHV2_SCALARS_METHOD(sc)) {
    case YHV2_M_OPEN:
        g_open_count++;
        pra[2].h64 = 0x59560000u + (uint32_t)g_open_count;
        return 0;
    case YHV2_M_CLOSE:
        return 0;
    case YHV2_M_LOCK_CYCLE:
        return do_lock_cycle(pra);
#if YHV2_LIVE_ISA
    case YHV2_M_KAT_F16:
        return do_kat_f16(pra);
    case YHV2_M_KAT_W8A8:
        return do_kat_w8a8(pra);
#endif
    default:
        return 0x1f;
    }
}
