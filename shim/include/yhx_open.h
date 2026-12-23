/* SPDX-License-Identifier: MIT
 * Replacements used by the SDK-free build of ggml-hexagon's DSP library (patch ggml-hexagon-open.patch)
 * for interfaces that have no open declaration. Implemented in yhx_open.c.
 * HMX v2 power-vote layout: freesilicon/freesched @ f4a81683954425d9c8d45e46946c39d39c6c6ea8
 * (Apache-2.0, Copyright 2026 FreeSilicon Contributors); see probe/NOTICE-freesched.txt. */
#ifndef YHX_OPEN_H
#define YHX_OPEN_H
#include <stdint.h>
struct htp_tensor;
struct htp_op_desc;
/* Power setup for ggml-hexagon open build.
 * When n_hmx == 0: preserves existing DCVS v2 HVX-only behavior unchanged.
 * When n_hmx > 0: votes apptype(COMPUTE), power-mode-scaled DCVS v3, HVX, and HMX v2 on ctx.
 * Sets *hmx_active_out = 1 only when the HMX v2 vote succeeds; on failure logs an explicit
 * error/fallback diagnostic and sets *hmx_active_out = 0 so HMX is never enabled. */
int yhx_power_start(void *ctx, uint32_t power_mode, uint32_t n_hmx, uint32_t *hmx_active_out);
void yhx_power_stop(void *ctx);
/* Clean and invalidate the data cache over every non-weight tensor of a batch and over every op
 * output; replaces qurt_mem_cache_clean(..., FLUSH_INVALIDATE_ALL, DCACHE). */
void yhx_flush_batch(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops);
#endif
