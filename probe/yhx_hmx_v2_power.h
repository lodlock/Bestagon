/* SPDX-License-Identifier: Apache-2.0 */
/* Standalone HMX v2 power-vote helper for isolated probe testing ONLY.
 * Reconciled with tools/hexagon-open/shim/include/HAP_power.h (tinygrad DCVS v2, MIT):
 * both place discriminator `type` at +0x00 and union payload at +0x08.
 * Layout sourced from freesilicon/freesched @ f4a81683954425d9c8d45e46946c39d39c6c6ea8
 * (src/freehexagon_v81_hmx_skel.c, Copyright 2026 FreeSilicon Contributors, Apache-2.0).
 * See NOTICE-freesched.txt for full provenance and caveats. */
#ifndef YHX_HMX_V2_POWER_H
#define YHX_HMX_V2_POWER_H

#include <stdint.h>

#define YHX_PWR_REQ_BYTES       120u
#define YHX_PWR_TYPE_HVX        2u
#define YHX_PWR_TYPE_APPTYPE    3u
#define YHX_PWR_TYPE_DCVS_V2    7u   /* matches HAP_power.h (tinygrad MIT) */
#define YHX_PWR_TYPE_DCVS_V3    12u
#define YHX_PWR_TYPE_HMX_V1     13u
#define YHX_PWR_TYPE_HMX_V2     14u

#define YHX_PWR_CLIENT_COMPUTE  4u
#define YHX_PWR_DCVS_PERF_MODE  16u
#define YHX_PWR_CORNER_TURBO    6u
#define YHX_PWR_CORNER_TURBO_P  7u
#define YHX_PWR_HMX_CORNER_MAX  0xFFFFu
#define YHX_PWR_HMX_CORNER_TL2  0x02B0u

typedef int (*yhx_hap_power_set_fn)(void *ctx, void *req);

static inline void yhx_zero_req(uint8_t *buf, uint32_t n) {
    for (uint32_t i = 0u; i < n; i++) buf[i] = 0u;
}

static inline void yhx_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
    dst[2] = (uint8_t)((v >> 16) & 0xffu);
    dst[3] = (uint8_t)((v >> 24) & 0xffu);
}

static inline void yhx_u16_le(uint8_t *dst, uint16_t v) {
    dst[0] = (uint8_t)(v & 0xffu);
    dst[1] = (uint8_t)((v >> 8) & 0xffu);
}

static inline int yhx_pwr_set_apptype(yhx_hap_power_set_fn fn, void *ctx, uint8_t client_class) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_zero_req(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_APPTYPE;
    req[0x08] = client_class;
    return fn(ctx, req);
}

static inline int yhx_pwr_set_dcvs_v3(yhx_hap_power_set_fn fn, void *ctx,
                                      uint8_t dcvs_enable, uint8_t min_corner,
                                      uint8_t max_corner, uint8_t target_corner,
                                      uint8_t sleep_disable, uint32_t lat_us) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_zero_req(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_DCVS_V3;
    req[0x08] = 1u; /* set_dcvs_enable */
    req[0x09] = dcvs_enable;
    req[0x0a] = YHX_PWR_DCVS_PERF_MODE;
    if (lat_us > 0u) {
        req[0x0b] = 1u; /* set_latency */
        yhx_u32_le(&req[0x0c], lat_us);
    }
    req[0x10] = 1u; /* set_core_params */
    req[0x14] = min_corner;
    req[0x15] = max_corner;
    req[0x16] = target_corner;
    req[0x24] = 1u; /* set_bus_params */
    req[0x28] = min_corner;
    req[0x29] = max_corner;
    req[0x2a] = target_corner;
    if (sleep_disable) {
        req[0x54] = 1u; /* set_sleep_disable */
        req[0x55] = 1u; /* sleep_disable = true */
    }
    return fn(ctx, req);
}

static inline int yhx_pwr_set_hvx(yhx_hap_power_set_fn fn, void *ctx, uint8_t power_up) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_zero_req(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_HVX;
    req[0x08] = power_up;
    return fn(ctx, req);
}

static inline int yhx_pwr_set_hmx_v2(yhx_hap_power_set_fn fn, void *ctx,
                                     uint8_t power_up, uint8_t set_clock,
                                     uint8_t pick_default, uint16_t corner) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_zero_req(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_HMX_V2;
    req[0x08] = 1u; /* set_power */
    req[0x09] = power_up;
    req[0x0a] = set_clock;
    req[0x0b] = pick_default;
    if (set_clock != 0u && pick_default == 0u) {
        yhx_u16_le(&req[0x0c], corner); /* target_corner */
        yhx_u16_le(&req[0x0e], corner); /* min_corner */
        yhx_u16_le(&req[0x10], corner); /* max_corner */
        req[0x12] = 0u;                 /* perf_mode = HAP_CLK_PERF_HIGH */
    }
    return fn(ctx, req);
}

static inline int yhx_pwr_set_hmx_v1(yhx_hap_power_set_fn fn, void *ctx, uint8_t power_up) {
    uint8_t req[YHX_PWR_REQ_BYTES] __attribute__((aligned(8)));
    yhx_zero_req(req, sizeof(req));
    req[0x00] = YHX_PWR_TYPE_HMX_V1;
    req[0x08] = power_up;
    return fn(ctx, req);
}

#endif
