/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* Timing from the public UTIMER register (Hexagon V6x/V7x/V8x programmer's reference: "utimer"), which
 * counts the 19.2 MHz global timer. */
#ifndef YHX_HAP_PERF_H
#define YHX_HAP_PERF_H
#include <stdint.h>
static inline uint64_t HAP_perf_get_qtimer_count(void) {
    uint64_t v;
    __asm__ volatile("%0 = utimer" : "=r"(v));
    return v;
}
static inline uint64_t HAP_perf_qtimer_count_to_us(uint64_t count) { return (count * 10u) / 192u; }
static inline uint64_t HAP_perf_get_time_us(void) { return HAP_perf_qtimer_count_to_us(HAP_perf_get_qtimer_count()); }
static inline uint64_t HAP_perf_get_pcycles(void) {
    uint64_t v;
    __asm__ volatile("%0 = upcycle" : "=r"(v));
    return v;
}
#endif
