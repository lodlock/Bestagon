/* SPDX-License-Identifier: MIT
 * See yhx_open.h. DCVS v2 layout/values: tinygrad runtime/ops_dsp.py (MIT).
 * HMX v2 power-vote layout: freesilicon/freesched f4a816839544 (Apache-2.0); see probe/NOTICE-freesched.txt.
 * Cache maintenance: yhx_cache.h (shared with the probe). */
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <HAP_farf.h>
#include <HAP_power.h>
#include "htp-ops.h"
#include "yhx_open.h"
#include "yhx_cache.h"
#include "yhx_hmx_attest.h"
#include "yhx_td_trace.h"

#define YHX_MAX_PWR_SESSIONS 8

struct yhx_pwr_state {
    void    *ctx;
    uint8_t  dcvs_v3;
    uint8_t  hvx_up;
    uint8_t  hmx_up;
    uint8_t  hmx_pick_def;
};

static struct yhx_pwr_state g_pwr[YHX_MAX_PWR_SESSIONS];
static atomic_flag g_pwr_lock = ATOMIC_FLAG_INIT;

static inline void yhx_pwr_lock_acquire(void) {
    while (atomic_flag_test_and_set_explicit(&g_pwr_lock, memory_order_acquire)) {
    }
}

static inline void yhx_pwr_lock_release(void) {
    atomic_flag_clear_explicit(&g_pwr_lock, memory_order_release);
}

static struct yhx_pwr_state *yhx_pwr_acquire_slot(void *ctx) {
    yhx_pwr_lock_acquire();
    for (int i = 0; i < YHX_MAX_PWR_SESSIONS; i++) {
        if (g_pwr[i].ctx == ctx) {
            yhx_pwr_lock_release();
            return &g_pwr[i];
        }
    }
    for (int i = 0; i < YHX_MAX_PWR_SESSIONS; i++) {
        if (g_pwr[i].ctx == NULL) {
            g_pwr[i].ctx = ctx;
            g_pwr[i].dcvs_v3 = 0u;
            g_pwr[i].hvx_up = 0u;
            g_pwr[i].hmx_up = 0u;
            g_pwr[i].hmx_pick_def = 0u;
            yhx_pwr_lock_release();
            return &g_pwr[i];
        }
    }
    yhx_pwr_lock_release();
    return NULL;
}

static int yhx_pwr_take_slot(void *ctx, struct yhx_pwr_state *out) {
    int found = 0;
    yhx_pwr_lock_acquire();
    for (int i = 0; i < YHX_MAX_PWR_SESSIONS; i++) {
        if (g_pwr[i].ctx == ctx) {
            *out = g_pwr[i];
            g_pwr[i].ctx = NULL;
            g_pwr[i].dcvs_v3 = 0u;
            g_pwr[i].hvx_up = 0u;
            g_pwr[i].hmx_up = 0u;
            g_pwr[i].hmx_pick_def = 0u;
            found = 1;
            break;
        }
    }
    yhx_pwr_lock_release();
    return found;
}

static void yhx_dcvs(void *ctx, int turbo) { YHX_PWR_EXP_DCVS(ctx, turbo);
    struct yhx_dcvs_v2_req req = turbo ? yhx_dcvs_v2_turbo() : yhx_dcvs_v2_release();
    YHX_TD_MARK(YHX_TD_DCVS2, turbo);
    int err = HAP_power_set(ctx, &req);
    YHX_TD_MARK(YHX_TD_DCVS2_RET, err);
    if (err != 0) FARF(ERROR, "yhx: DCVS v2 %s request refused: 0x%x", turbo ? "turbo" : "release", err);
}

static void yhx_profile_for_mode(uint32_t power_mode,
                                 uint8_t *dcvs_en, uint8_t *min_c, uint8_t *max_c, uint8_t *tgt_c,
                                 uint8_t *sleep_dis, uint32_t *lat_us,
                                 uint8_t *hmx_pick_def, uint16_t *hmx_corner) {
    /* Mirrors ggml-hexagon htp_power_profiles without forcing BURST/MAX on lower modes. */
    *dcvs_en = 1u;
    *sleep_dis = 0u;
    *lat_us = 0u;
    *hmx_pick_def = 1u;
    *hmx_corner = 0u;
    switch (power_mode) {
    case 0: /* LOW_POWER_SAVER */
        *min_c = *max_c = *tgt_c = YHX_PWR_CORNER_SVS2;
        break;
    case 1: /* POWER_SAVER */
        *min_c = YHX_PWR_CORNER_SVS; *max_c = *tgt_c = YHX_PWR_CORNER_SVS_P;
        break;
    case 2: /* HIGH_POWER_SAVER */
        *min_c = YHX_PWR_CORNER_SVS_P; *max_c = *tgt_c = YHX_PWR_CORNER_NOM;
        break;
    case 3: /* LOW_BALANCED */
        *min_c = YHX_PWR_CORNER_NOM; *max_c = *tgt_c = YHX_PWR_CORNER_NOM_P;
        break;
    case 4: /* BALANCED */
        *min_c = YHX_PWR_CORNER_NOM_P; *max_c = *tgt_c = YHX_PWR_CORNER_TURBO;
        break;
    case 5: /* HIGH_PERFORMANCE */
        *min_c = YHX_PWR_CORNER_TURBO; *max_c = *tgt_c = YHX_PWR_CORNER_TURBO_P;
        *sleep_dis = 1u; *lat_us = 100u;
        *hmx_pick_def = 0u; *hmx_corner = YHX_PWR_HMX_CORNER_TL2;
        break;
    case 6: /* SUSTAINED_HIGH_PERFORMANCE */
        *min_c = YHX_PWR_CORNER_NOM_P; *max_c = *tgt_c = YHX_PWR_CORNER_TURBO_P;
        *sleep_dis = 1u; *lat_us = 100u;
        *hmx_pick_def = 0u; *hmx_corner = YHX_PWR_HMX_CORNER_TL2;
        break;
    default: /* BURST (7) */
        *dcvs_en = 0u;
        *min_c = *max_c = *tgt_c = YHX_PWR_CORNER_TURBO_P;
        *sleep_dis = 1u; *lat_us = 10u;
        *hmx_pick_def = 0u; *hmx_corner = YHX_PWR_HMX_CORNER_MAX;
        break;
    }
}

int yhx_power_start(void *ctx, uint32_t power_mode, uint32_t n_hmx, uint32_t *hmx_active_out) {
    if (hmx_active_out) *hmx_active_out = 0u;
    if (!ctx) {
        FARF(ERROR, "yhx: yhx_power_start called with NULL ctx");
        return -1;
    }
    if (n_hmx == 0u) {
        /* Preserve existing validated HVX-only DCVS v2 behavior unchanged. */
        const int fast = power_mode >= HTP_POWER_MODE_HIGH_PERFORMANCE;
        FARF(ALWAYS, "yhx: power-mode %u (HVX-only) -> %s", (unsigned) power_mode, fast ? "DCVS off, turbo" : "DCVS managed");
        yhx_dcvs(ctx, fast);
        return 0;
    }

    struct yhx_pwr_state *st = yhx_pwr_acquire_slot(ctx);
    if (!st) {
        FARF(ERROR, "yhx: power session table full; FALLBACK to HVX-only");
        yhx_dcvs(ctx, power_mode >= HTP_POWER_MODE_HIGH_PERFORMANCE);
        return 0;
    }

    uint8_t dcvs_en = 1u, min_c = 0u, max_c = 0u, tgt_c = 0u, sleep_dis = 0u, hmx_def = 1u;
    uint32_t lat_us = 0u;
    uint16_t hmx_corner = 0u;
    yhx_profile_for_mode(power_mode, &dcvs_en, &min_c, &max_c, &tgt_c, &sleep_dis, &lat_us, &hmx_def, &hmx_corner);

    int err = yhx_pwr_apptype(ctx, YHX_PWR_CLIENT_COMPUTE);
    if (err != 0) FARF(ERROR, "yhx: apptype vote refused: 0x%x", err);

    err = yhx_pwr_dcvs_v3(ctx, dcvs_en, min_c, max_c, tgt_c, sleep_dis, lat_us);
    if (err != 0 && max_c == YHX_PWR_CORNER_TURBO_P) {
        err = yhx_pwr_dcvs_v3(ctx, dcvs_en, min_c, YHX_PWR_CORNER_TURBO, YHX_PWR_CORNER_TURBO, sleep_dis, lat_us);
    }
    if (err == 0) {
        st->dcvs_v3 = 1u;
    } else {
        FARF(ERROR, "yhx: DCVS v3 vote refused: 0x%x; trying DCVS v2", err);
        yhx_dcvs(ctx, power_mode >= HTP_POWER_MODE_HIGH_PERFORMANCE);
    }

    err = yhx_pwr_hvx(ctx, 1u);
    if (err == 0) {
        st->hvx_up = 1u;
    } else {
        YHX_ATT_INC(pwr_hvx_fail);
        YHX_ATT_INC(pwr_hmx_fallback);
        FARF(ERROR, "yhx: HVX power-up refused (0x%x); skipping HMX_v2 vote (FALLBACK to HVX-only)", err);
        if (hmx_active_out) *hmx_active_out = 0u;
        return 0;
    }

    if (!hmx_def) {
        err = yhx_pwr_hmx_v2(ctx, 1u, 1u, 0u, hmx_corner);
        if (err != 0) {
            YHX_ATT_INC(pwr_hmx_corner_retry);
            FARF(ERROR, "yhx: HMX_v2 corner=0x%x refused (0x%x); retrying pick_default", (unsigned) hmx_corner, err);
            hmx_def = 1u;
            err = yhx_pwr_hmx_v2(ctx, 1u, 1u, 1u, 0u);
        }
    } else {
        err = yhx_pwr_hmx_v2(ctx, 1u, 1u, 1u, 0u);
    }
    if (err == 0) {
        st->hmx_up = 1u;
        st->hmx_pick_def = hmx_def;
        YHX_ATT_INC(pwr_hmx_on_ok);
        if (hmx_active_out) *hmx_active_out = 1u;
        FARF(ALWAYS, "yhx: HMX_v2 powered on (power-mode=%u, dcvs_en=%u, sleep_dis=%u, hmx_def=%u, hmx_corner=0x%x)",
             (unsigned) power_mode, (unsigned) dcvs_en, (unsigned) sleep_dis, (unsigned) hmx_def, (unsigned) hmx_corner);
    } else {
        YHX_ATT_INC(pwr_hmx_on_fail);
        YHX_ATT_INC(pwr_hmx_fallback);
        FARF(ERROR, "yhx: HMX_v2 power vote failed (0x%x); FALLBACK to HVX-only (n_hmx=0)", err);
        if (hmx_active_out) *hmx_active_out = 0u;
    }
    return 0;
}

void yhx_power_stop(void *ctx) {
    if (!ctx) return;
    struct yhx_pwr_state st;
    if (!yhx_pwr_take_slot(ctx, &st)) {
        yhx_dcvs(ctx, 0); YHX_PWR_EXP_END(ctx);
        YHX_ATT_INC(power_stopped);
        return;
    }
    if (st.hmx_up) {
        YHX_TD_MARK(YHX_TD_HMX_OFF, 0);
        int err = yhx_pwr_hmx_v2(ctx, 0u, 0u, 0u, 0u);
        YHX_TD_MARK(YHX_TD_HMX_OFF_RET, err);
        if (err != 0) {
            YHX_ATT_INC(pwr_hmx_off_fail);
            FARF(ERROR, "yhx: HMX_v2 power-off refused: 0x%x", err);
        } else {
            YHX_ATT_INC(pwr_hmx_off_ok);
            FARF(ALWAYS, "yhx: HMX_v2 powered off");
        }
    }
    if (st.hvx_up) {
        YHX_TD_MARK(YHX_TD_HVX_OFF, 0);
        int err = yhx_pwr_hvx(ctx, 0u);
        YHX_TD_MARK(YHX_TD_HVX_OFF_RET, err);
        if (err != 0) FARF(ERROR, "yhx: HVX power-off refused: 0x%x", err);
    }
    if (st.dcvs_v3) {
        YHX_TD_MARK(YHX_TD_DCVS3_RELEASE, 0);
        int err = yhx_pwr_dcvs_v3(ctx, 1u, YHX_PWR_CORNER_SVS2, YHX_PWR_CORNER_TURBO, YHX_PWR_CORNER_SVS2, 0u, 0u);
        YHX_TD_MARK(YHX_TD_DCVS3_RELEASE_RET, err);
        if (err != 0) yhx_dcvs(ctx, 0);
    } else {
        yhx_dcvs(ctx, 0);
    }
    if (HAP_power_destroy_client) {
        YHX_TD_MARK(YHX_TD_DESTROY, 0);
        int err = HAP_power_destroy_client(ctx);
        YHX_TD_MARK(YHX_TD_DESTROY_RET, err);
        if (err != 0) {
            YHX_ATT_INC(pwr_destroy_fail);
            FARF(ERROR, "yhx: HAP_power_destroy_client refused: 0x%x", err);
        } else {
            YHX_ATT_INC(pwr_destroy_ok);
        }
    }
    YHX_ATT_INC(power_stopped);
}

void yhx_flush_batch(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops) {
    for (uint32_t i = 0; i < n_tens; i++) {
        if (!(tens[i].flags & HTP_TENSOR_WEIGHT)) yhx_clean_inv_range((uintptr_t) tens[i].data, tens[i].size);
    }
    for (uint32_t i = 0; i < n_ops; i++) {
        for (uint32_t j = 0; j < HTP_OP_MAX_OUTPUTS; j++) {
            const uint16_t d = ops[i].dst[j];
            if (d != 0xffff && d < n_tens && (tens[d].flags & HTP_TENSOR_WEIGHT)) yhx_clean_inv_range((uintptr_t) tens[d].data, tens[d].size);
        }
    }
    yhx_cache_sync();
}

/* picolibc's isnan() for float calls __isnanf; the PD's C library is not known to export it. */
__attribute__((visibility("hidden"))) int __isnanf(float x) { return __builtin_isnan(x); }
