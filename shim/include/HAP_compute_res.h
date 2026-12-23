/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* The user PD exports a compute_resource_* family (found by lightforge-hvx, MIT) and the SDK-built
 * ggml-hexagon library imports exactly these names, all weak. Argument lists follow ggml-hexagon's call
 * sites (MIT). The attribute block is opaque here (256 bytes, as lightforge uses); this code never reads
 * or writes its fields itself. */
#ifndef YHX_HAP_COMPUTE_RES_H
#define YHX_HAP_COMPUTE_RES_H
typedef struct { unsigned long long opaque[32]; } compute_res_attr_t;
typedef struct { unsigned long long opaque[32]; } compute_res_vtcm_page_t;
#define YHX_W __attribute__((weak))
extern int compute_resource_attr_init(compute_res_attr_t *a) YHX_W;
extern int compute_resource_attr_set_serialize(compute_res_attr_t *a, unsigned char b) YHX_W;
extern int compute_resource_attr_set_cache_mode(compute_res_attr_t *a, unsigned char mode) YHX_W;
extern int compute_resource_attr_set_vtcm_param_v2(compute_res_attr_t *a, unsigned int size, unsigned int min_page,
                                                   unsigned int min_size) YHX_W;
extern int compute_resource_attr_set_release_callback(compute_res_attr_t *a, int (*cb)(unsigned int, void *),
                                                      void *ctx) YHX_W;
extern int compute_resource_attr_set_hmx_param(compute_res_attr_t *a, unsigned char hmx) YHX_W;
extern int compute_resource_attr_get_vtcm_ptr_v2(compute_res_attr_t *a, void **ptr, unsigned int *size) YHX_W;
extern unsigned int compute_resource_acquire(compute_res_attr_t *a, unsigned int timeout_us) YHX_W;
extern int compute_resource_acquire_cached(unsigned int ctx, unsigned int timeout_us) YHX_W;
extern int compute_resource_release(unsigned int ctx) YHX_W;
extern int compute_resource_release_cached(unsigned int ctx) YHX_W;
extern int compute_resource_update_priority(unsigned int ctx, unsigned short prio) YHX_W;
extern int compute_resource_hmx_lock(unsigned int ctx) YHX_W;
extern int compute_resource_hmx_unlock(unsigned int ctx) YHX_W;
extern int compute_resource_query_VTCM(unsigned int client, unsigned int *total, compute_res_vtcm_page_t *total_layout,
                                       unsigned int *avail, compute_res_vtcm_page_t *avail_layout) YHX_W;
#define YHX_CR_CALL(fn, fail, ...) ((fn) ? fn(__VA_ARGS__) : (fail))
#define HAP_compute_res_attr_init(a) YHX_CR_CALL(compute_resource_attr_init, -1, a)
#define HAP_compute_res_attr_set_serialize(a, b) YHX_CR_CALL(compute_resource_attr_set_serialize, -1, a, b)
#define HAP_compute_res_attr_set_cache_mode(a, m) YHX_CR_CALL(compute_resource_attr_set_cache_mode, -1, a, m)
#define HAP_compute_res_attr_set_vtcm_param_v2(a, s, p, m) YHX_CR_CALL(compute_resource_attr_set_vtcm_param_v2, -1, a, s, p, m)
#define HAP_compute_res_attr_set_release_callback(a, cb, c) YHX_CR_CALL(compute_resource_attr_set_release_callback, -1, a, cb, c)
#define HAP_compute_res_attr_set_hmx_param(a, h) YHX_CR_CALL(compute_resource_attr_set_hmx_param, -1, a, h)
#define HAP_compute_res_attr_get_vtcm_ptr_v2(a, p, s) YHX_CR_CALL(compute_resource_attr_get_vtcm_ptr_v2, -1, a, p, s)
#define HAP_compute_res_acquire(a, t) YHX_CR_CALL(compute_resource_acquire, 0u, a, t)
#define HAP_compute_res_acquire_cached(c, t) YHX_CR_CALL(compute_resource_acquire_cached, -1, c, t)
#define HAP_compute_res_release(c) YHX_CR_CALL(compute_resource_release, -1, c)
#define HAP_compute_res_release_cached(c) YHX_CR_CALL(compute_resource_release_cached, -1, c)
#define HAP_compute_res_update_priority(c, p) YHX_CR_CALL(compute_resource_update_priority, -1, c, p)
#define HAP_compute_res_hmx_lock(c) YHX_CR_CALL(compute_resource_hmx_lock, -1, c)
#define HAP_compute_res_hmx_unlock(c) YHX_CR_CALL(compute_resource_hmx_unlock, -1, c)
#define HAP_compute_res_query_VTCM(cl, t, tl, a, al) YHX_CR_CALL(compute_resource_query_VTCM, -1, cl, t, tl, a, al)
#endif
