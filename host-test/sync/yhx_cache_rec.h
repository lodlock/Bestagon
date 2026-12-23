/* SPDX-License-Identifier: MIT
 * Host stand-in for shim/include/yhx_cache.h: the walk goes to the test instead of dccleaninva. */
#ifndef YHX_CACHE_H
#define YHX_CACHE_H
#include <stdint.h>
#define YHX_DCACHE_STEP 64
void yhx_clean_inv_range(uintptr_t addr, uint32_t size);
void yhx_cache_sync(void);
#endif
