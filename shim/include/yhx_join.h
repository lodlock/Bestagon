/* SPDX-License-Identifier: MIT
 * Bounded wait for the DSP main thread to leave its loop, used by htp_iface_stop() before qurt_thread_join()
 * (patches/ggml-hexagon-shutdown.patch).
 *
 * Measured on the phone (v81, OnePlus 15): once an HVX-only session has been idle for about a second, the DSP
 * sleeps whenever all of its threads are blocked, and a sleeping DSP does not run the 50 ms dspqueue_peek() timer
 * the main thread waits on. Joining straight away blocks the last awake thread, so the timer that should end the
 * main thread stops, until something unrelated wakes the DSP (another FastRPC call, or about 10 s later).
 * Staying awake until the main thread is out of its loop keeps that timer running; it takes at most one peek
 * timeout. The wait is bounded: when it runs out the caller goes on to the ordinary join. */
#ifndef YHX_JOIN_H
#define YHX_JOIN_H
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <HAP_perf.h>

/* Four times the main thread's 50 ms peek timeout. */
#define YHX_MAIN_EXIT_WAIT_US 200000u

static inline bool yhx_wait_exited(atomic_bool *exited, uint32_t max_us) {
    const uint64_t t0 = HAP_perf_get_qtimer_count();
    while (!atomic_load_explicit(exited, memory_order_acquire)) {
        if (HAP_perf_qtimer_count_to_us(HAP_perf_get_qtimer_count() - t0) >= max_us) return false;
#ifdef __hexagon__
        __asm__ volatile("pause(#255)");
#endif
    }
    return true;
}
#endif
