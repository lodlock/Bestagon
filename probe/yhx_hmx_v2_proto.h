/* SPDX-License-Identifier: MIT */
#ifndef YHX_HMX_V2_PROTO_H
#define YHX_HMX_V2_PROTO_H

#include <stdint.h>

#define YHV2_SCALARS_MAKEX(attr, method, nin, nout, nhin, nhout) \
    ((((uint32_t)(attr) & 0x7u) << 29) | (((uint32_t)(method) & 0x1fu) << 24) | \
     (((uint32_t)(nin) & 0xffu) << 16) | (((uint32_t)(nout) & 0xffu) << 8) | \
     (((uint32_t)(nhin) & 0x0fu) << 4) | ((uint32_t)(nhout) & 0x0fu))
#define YHV2_SCALARS_MAKE(method, nin, nout) YHV2_SCALARS_MAKEX(0, method, nin, nout, 0, 0)
#define YHV2_SCALARS_METHOD(sc) (((sc) >> 24) & 0x1fu)

#define YHV2_NOT_CALLED 0x7fffffff

enum {
    YHV2_M_OPEN = 0,
    YHV2_M_CLOSE = 1,
    YHV2_M_LOCK_CYCLE = 2, /* power + CRM + lock + unlock + release + power-off (0 HMX ops) */
    YHV2_M_KAT_F16 = 3,    /* FP16 32x32x32 HMX known-answer test */
    YHV2_M_KAT_W8A8 = 4,   /* INT8 W8A8 64x32x32 HMX known-answer test */
};

typedef struct {
    uint32_t mode;   /* 0 = standard HMX_v2 sequence; 1 = control without HMX_v2 vote */
    uint32_t pad[3];
} yhv2_lock_in;

typedef struct {
    uint32_t live_isa_compiled;
    uint32_t hmx_instructions_executed;
    int32_t apptype_rc;
    int32_t dcvs_v3_rc;
    uint32_t dcvs_corner_used;
    int32_t hvx_pwr_rc;
    int32_t hmx_v2_max_rc;
    int32_t hmx_v2_tl2_rc;
    int32_t hmx_v2_def_rc;
    int32_t hmx_v1_rc;
    uint32_t hmx_mode_used; /* 1=v2 MAX, 2=v2 TL2, 3=v2 default, 4=v1 */
    int32_t attr_init_rc;
    int32_t serialize_rc;
    int32_t vtcm_param_rc;
    int32_t hmx_param_rc;
    uint32_t ctx_id;
    int32_t get_vtcm_rc;
    uint32_t vtcm_ptr;
    uint32_t vtcm_size;
    int32_t lock_rc;
    int32_t unlock_rc;
    int32_t release_rc;
    int32_t hmx_off_rc;
    int32_t hvx_off_rc;
    int32_t destroy_rc;
    uint64_t lock_utimer_ticks;
} yhv2_lock_out;

/* FP16 32x32, K=32 (1024 outputs) */
typedef struct {
    uint32_t kind;   /* 0 = uniform (a_bits, w_bits), 1 = non-uniform deterministic seed */
    uint32_t a_bits;
    uint32_t w_bits;
    uint32_t reps;
    uint32_t seed;
    uint32_t pad[3];
} yhv2_f16_in;

typedef struct {
    uint32_t used_hmx;
    int32_t hmx_v2_rc;
    int32_t lock_rc;
    int32_t unlock_rc;
    int32_t release_rc;
    int32_t hmx_off_rc;
    int32_t destroy_rc;
    uint32_t hmx_mode_used;
    uint64_t pcycles;
    uint64_t utimer_ticks;
    uint16_t out_c[1024]; /* unpacked row-major [32][32] */
} yhv2_f16_out;

/* INT8 W8A8 64x32, K=32 (2048 outputs) */
typedef struct {
    uint32_t kind;   /* 0 = uniform, 1 = non-uniform mixed-sign, 2 = boundary/lane test */
    uint32_t a_bits;
    uint32_t w_bits;
    uint32_t reps;
    uint32_t seed;
    uint32_t pad[3];
} yhv2_w8a8_in;

typedef struct {
    uint32_t used_hmx;
    int32_t hmx_v2_rc;
    int32_t lock_rc;
    int32_t unlock_rc;
    int32_t release_rc;
    int32_t hmx_off_rc;
    int32_t destroy_rc;
    uint32_t hmx_mode_used;
    uint64_t pcycles;
    uint64_t utimer_ticks;
    uint8_t out_hi[2048];
    uint8_t out_lo[2048];
} yhv2_w8a8_out;

#endif
