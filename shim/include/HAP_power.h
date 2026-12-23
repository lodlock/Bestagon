/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from.
 *
 * DCVS v2 request (type 7, corner 6 = turbo): tinygrad runtime/ops_dsp.py (MIT).
 * Shared-context apptype (3), DCVS v3 (12), HVX (2), and HMX v2 (14, -fshort-enums offsets +0x08..+0x12):
 * freesilicon/freesched @ f4a81683954425d9c8d45e46946c39d39c6c6ea8 (Apache-2.0, Copyright 2026
 * FreeSilicon Contributors); see probe/NOTICE-freesched.txt. */
#ifndef YHX_HAP_POWER_H
#define YHX_HAP_POWER_H
#include <stdint.h>

extern int HAP_power_set(void *ctx, void *request);
extern int HAP_power_destroy_client(void *ctx) __attribute__((weak));

struct yhx_dcvs_v2_req {
    int type;
    int _pad;
    _Bool dcvs_enable;
    char dcvs_option;
    _Bool set_latency;
    int latency;
    _Bool set_dcvs_params;
    short _pad2;
    char target_corner;
    char min_corner;
    char max_corner;
    int _pad3[3];
};
#define YHX_POWER_SET_DCVS_V2 7
static inline struct yhx_dcvs_v2_req yhx_dcvs_v2_turbo(void) {
    struct yhx_dcvs_v2_req r = {.type = YHX_POWER_SET_DCVS_V2, .dcvs_enable = 0, .set_latency = 1, .latency = 100,
                                .set_dcvs_params = 1, .target_corner = 6};
    return r;
}
static inline struct yhx_dcvs_v2_req yhx_dcvs_v2_release(void) {
    struct yhx_dcvs_v2_req r = {.type = YHX_POWER_SET_DCVS_V2, .dcvs_enable = 1};
    return r;
}

/* HMX v2 power-vote ABI (Apache-2.0, freesilicon/freesched f4a816839544; 120 B, 8-B aligned). */
#define YHX_PWR_REQ_BYTES       120u
#define YHX_PWR_TYPE_HVX        2u
#define YHX_PWR_TYPE_APPTYPE    3u
#define YHX_PWR_TYPE_DCVS_V3    12u
#define YHX_PWR_TYPE_HMX_V2     14u

#define YHX_PWR_CLIENT_COMPUTE  4u
#define YHX_PWR_DCVS_PERF_MODE  16u
#define YHX_PWR_CORNER_SVS2     1u
#define YHX_PWR_CORNER_SVS      2u
#define YHX_PWR_CORNER_SVS_P    3u
#define YHX_PWR_CORNER_NOM      4u
#define YHX_PWR_CORNER_NOM_P    5u
#define YHX_PWR_CORNER_TURBO    6u
#define YHX_PWR_CORNER_TURBO_P  7u
#define YHX_PWR_HMX_CORNER_TL2  0x02B0u
#define YHX_PWR_HMX_CORNER_MAX  0xFFFFu

static inline void yhx_pwr_zero(uint8_t *b, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) b[i] = 0u;
}
static inline void yhx_pwr_u16_le(uint8_t *d, uint16_t v) {
    d[0] = (uint8_t)(v & 0xffu);
    d[1] = (uint8_t)((v >> 8) & 0xffu);
}
static inline void yhx_pwr_u32_le(uint8_t *d, uint32_t v) {
    d[0] = (uint8_t)(v & 0xffu);
    d[1] = (uint8_t)((v >> 8) & 0xffu);
    d[2] = (uint8_t)((v >> 16) & 0xffu);
    d[3] = (uint8_t)((v >> 24) & 0xffu);
}
static inline int yhx_pwr_apptype(void *ctx, uint8_t client_class) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_pwr_zero(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_APPTYPE;
    req[0x08] = client_class;
    return HAP_power_set(ctx, req);
}
static inline int yhx_pwr_dcvs_v3(void *ctx, uint8_t dcvs_enable, uint8_t min_c, uint8_t max_c,
                                  uint8_t tgt_c, uint8_t sleep_disable, uint32_t lat_us) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_pwr_zero(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_DCVS_V3;
    req[0x08] = 1u;
    req[0x09] = dcvs_enable;
    req[0x0a] = YHX_PWR_DCVS_PERF_MODE;
    if (lat_us > 0u) {
        req[0x0b] = 1u;
        yhx_pwr_u32_le(&req[0x0c], lat_us);
    }
    req[0x10] = 1u;
    req[0x14] = min_c;
    req[0x15] = max_c;
    req[0x16] = tgt_c;
    req[0x24] = 1u;
    req[0x28] = min_c;
    req[0x29] = max_c;
    req[0x2a] = tgt_c;
    if (sleep_disable) {
        req[0x54] = 1u;
        req[0x55] = 1u;
    }
    return HAP_power_set(ctx, req);
}
static inline int yhx_pwr_hvx(void *ctx, uint8_t power_up) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_pwr_zero(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_HVX;
    req[0x08] = power_up;
    return HAP_power_set(ctx, req);
}
static inline int yhx_pwr_hmx_v2(void *ctx, uint8_t power_up, uint8_t set_clock,
                                 uint8_t pick_default, uint16_t corner) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_pwr_zero(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_HMX_V2;
    req[0x08] = 1u;
    req[0x09] = power_up;
    req[0x0a] = set_clock;
    req[0x0b] = pick_default;
    if (set_clock != 0u && pick_default == 0u) {
        yhx_pwr_u16_le(&req[0x0c], corner);
        yhx_pwr_u16_le(&req[0x0e], corner);
        yhx_pwr_u16_le(&req[0x10], corner);
        req[0x12] = 0u; /* HAP_CLK_PERF_HIGH */
    }
    return HAP_power_set(ctx, req);
}

/* Hooks of shim/yhx_open.c. They sit on existing lines there: its log calls carry line numbers, so the ordinary build stays byte-identical. */
#ifdef YHX_PWR_EXP
/* EXPERIMENTAL (build-dsp.sh PWR_EXP=1), run on one v81 phone only (phone/PERF_R43_SESSION.md): TURBO_PLUS for core and bus, by the exact DCVS v3
 * request that the separate HMX probe had accepted (probe/HMX_V2.md, dcvs=0 c=7). The profile requests of yhx_profile_for_mode()
 * differ from it (DCVS on, min below max, latency 100) and were refused. If refused, DCVS v2 turbo follows as always. */
#include "HAP_farf.h"
static inline int yhx_dcvs_exp(void *ctx, int turbo) {
    const int err = turbo ? yhx_pwr_dcvs_v3(ctx, 0u, YHX_PWR_CORNER_TURBO_P, YHX_PWR_CORNER_TURBO_P, YHX_PWR_CORNER_TURBO_P, 1u, 10u)
                          : yhx_pwr_dcvs_v3(ctx, 1u, YHX_PWR_CORNER_SVS2, YHX_PWR_CORNER_TURBO, YHX_PWR_CORNER_SVS2, 0u, 0u);
    FARF(ALWAYS, "yhx: PWR_EXP DCVS v3 %s: 0x%x", turbo ? "turbo plus" : "release", err);
    return err;
}
#define YHX_PWR_EXP_DCVS(ctx, turbo) do { if (yhx_dcvs_exp(ctx, turbo) == 0 && (turbo)) return; } while (0)
/* The raised vote must not outlive the session. */
static inline void yhx_pwr_exp_end(void *ctx) {
    const int err = HAP_power_destroy_client ? HAP_power_destroy_client(ctx) : -1; /* not inside FARF(): a build may drop its arguments */
    FARF(ALWAYS, "yhx: PWR_EXP destroy client: 0x%x", err);
}
#define YHX_PWR_EXP_END(ctx) yhx_pwr_exp_end(ctx)
#else
#define YHX_PWR_EXP_DCVS(ctx, turbo) ((void) 0)
#define YHX_PWR_EXP_END(ctx) ((void) 0)
#endif
#endif
