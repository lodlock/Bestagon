/* SPDX-License-Identifier: MIT
 * Ranged data-cache maintenance for the SDK-free Hexagon build, shared by shim/yhx_open.c and the probe's
 * coherence test so the probe checks the exact code the library runs. Uses the public dccleaninva and
 * syncht instructions (Hexagon programmer's reference). */
#ifndef YHX_CACHE_H
#define YHX_CACHE_H
#include <stdint.h>
#define YHX_DCACHE_STEP 64 /* checked on the phone by the probe's coherence test (every word is compared) */
static inline void yhx_clean_inv_range(uintptr_t addr, uint32_t size) {
    if (!addr || !size) return;
    uintptr_t a = addr & ~(uintptr_t)(YHX_DCACHE_STEP - 1);
    const uintptr_t end = addr + size;
    for (; a < end; a += YHX_DCACHE_STEP) __asm__ volatile("dccleaninva(%0)" ::"r"(a) : "memory");
}
static inline void yhx_cache_sync(void) { __asm__ volatile("syncht" ::: "memory"); }
#endif
