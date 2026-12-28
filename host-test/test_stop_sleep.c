/* SPDX-License-Identifier: MIT
 * Runs the real htp_iface_stop() and htp_main_thread() (cut out of the patched htp/main.c into stop_under_test.inc
 * by run_stop_test.sh) against a small model of what the phone showed: while every DSP thread is blocked the DSP
 * sleeps, and the dspqueue_peek() timeout does not advance. An unrelated wake ends the stall (here after 700 ms,
 * about 10 s on the phone).
 *   argv[1] = "fixed": stop returns within a few peek timeouts, no stall, every resource released, also when
 *             dspqueue_close fails, when the timers never stop (HMX), when the main thread never started, and when
 *             a batch outlasts the bounded wait.
 *   argv[1] = "unfixed" (functions built without ggml-hexagon-shutdown.patch): the stall must appear, which shows
 *             the model can fail.
 *   argv[1] = "uncleaned" (built without ggml-hexagon-dsp-mmap-cleanup.patch): mappings must be left behind after stop. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "yhx_join.h" /* the real wait; HAP_perf.h is the mock in this folder's build directory */

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define FARF(...) ((void) 0)
#define YHX_ATT_INC(x) ((void) 0)
#define AEE_SUCCESS 0
#define AEE_EBADPARM 14
#define AEE_EWOULDBLOCK ((int) 0x8000040a)
#define AEE_EEXPIRED ((int) 0x8000040c)
typedef int AEEResult;
typedef uint64_t remote_handle64;
typedef void * dspqueue_t;
typedef uint32_t uint32;
#define AEE_EFAILED 1
#define AEE_ENOMEMORY 2
#define HTP_MAX_MMAPS 8
struct htp_mmap { uint64_t base, size; uint32_t fd, flags; };

struct htp_context {
    pthread_t   main_thread;
    atomic_bool killed, main_exited;
    dspqueue_t  dsp_queue;
    void *      hvx_queue;
    void *      hmx_queue;
    void *      dma_proxy;
    void *      dma[2];
    int         n_threads;
    bool        hmx_enabled;
    void *      ddr_spad_base;
    size_t      ddr_spad_size;
    struct htp_mmap mmap[HTP_MAX_MMAPS];
};
struct htp_handle { struct htp_context * ctx; };

/* --- model --- */
static atomic_int g_awake, g_stalls, g_released;
static bool g_sleeps;      /* HVX-only idle session; false = votes keep the DSP awake (HMX) */
static int  g_close_err, g_batch_ms;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
uint64_t HAP_perf_get_qtimer_count(void) { return (uint64_t) (now_ms() * 19200.0); }

static int dspqueue_peek(dspqueue_t q, uint32_t * f, uint32_t * n, uint32_t * l, uint32_t timeout_us) {
    (void) q; (void) f; (void) n; (void) l;
    if (g_batch_ms) return 0; /* a batch is waiting */
    double left = timeout_us / 1e3, asleep = 0, last = now_ms();
    atomic_fetch_sub(&g_awake, 1);
    while (left > 0) {
        usleep(500);
        const double t = now_ms(), d = t - last; last = t;
        if (!g_sleeps || atomic_load(&g_awake) > 0) { left -= d; asleep = 0; }
        else if ((asleep += d) > 700) { atomic_fetch_add(&g_stalls, 1); break; } /* unrelated wake */
    }
    atomic_fetch_add(&g_awake, 1);
    return AEE_EEXPIRED;
}
static void process_ops(struct htp_context * ctx) { (void) ctx; usleep(g_batch_ms * 1000); g_batch_ms = 0; }
static int qurt_thread_join(pthread_t t, int * st) {
    atomic_fetch_sub(&g_awake, 1); pthread_join(t, NULL); atomic_fetch_add(&g_awake, 1); *st = 0; return 0;
}
static int  dspqueue_close(dspqueue_t q) { CHECK(q != NULL); atomic_fetch_or(&g_released, 1); return g_close_err; }
static void work_queue_free(void * p) { if (p) atomic_fetch_or(&g_released, 2); }
static void hmx_queue_free(void * p) { CHECK(p); atomic_fetch_or(&g_released, 4); }
static void dma_proxy_free(void * p) { CHECK(p); atomic_fetch_or(&g_released, 8); }
static void dma_queue_free(void * p) { CHECK(p); }
static void vtcm_free(struct htp_context * c) { (void) c; atomic_fetch_or(&g_released, 16); }
static int g_maps, g_bad_unmap;
static uint64_t htp_mmap(uint32_t fd, uint64_t size, uint32_t flags) { (void) flags; CHECK(size); g_maps++; return 0x1000000ull * (fd & 0xff) + 0x1000; }
static void htp_munmap(uint64_t va, uint64_t size, uint32_t flags) { (void) flags; if (!va || !size) g_bad_unmap++; g_maps--; }
static void yhx_power_stop(void * c) { CHECK(c); atomic_fetch_or(&g_released, 32); }

#define YHX_OPEN 1
#include "stop_under_test.inc"

static void * main_entry(void * a) { htp_main_thread(a); atomic_fetch_sub(&g_awake, 1); return NULL; }

static double run(bool sleeps, bool hmx, bool with_main, int close_err, int batch_ms, int want_rc, int want_released) {
    g_sleeps = sleeps; g_close_err = close_err; g_batch_ms = batch_ms;
    atomic_store(&g_stalls, 0); atomic_store(&g_released, 0); atomic_store(&g_awake, 1);
    struct htp_context * c = calloc(1, sizeof(*c));
    struct htp_handle h = { c };
    static int dummy;
    c->dsp_queue = &dummy; c->hvx_queue = &dummy; c->dma_proxy = &dummy; c->n_threads = 2; c->dma[0] = c->dma[1] = &dummy;
    if (hmx) c->hmx_queue = &dummy;
    c->ddr_spad_base = malloc(16);
    if (with_main) { atomic_fetch_add(&g_awake, 1); CHECK(pthread_create(&c->main_thread, NULL, main_entry, c) == 0); usleep(20000); }
    const double t = now_ms();
    CHECK(htp_iface_stop((remote_handle64) (uintptr_t) &h) == want_rc);
    const double took = now_ms() - t;
    CHECK(h.ctx == NULL && atomic_load(&g_released) == want_released);
    CHECK(htp_iface_stop((remote_handle64) (uintptr_t) &h) == AEE_EBADPARM); /* a second stop touches nothing */
    return took;
}

/* Two mappings, one given back by the host. cleaned = with the cleanup patch. */
static void mappings(bool cleaned) {
    static int dummy;
    struct htp_context * c = calloc(1, sizeof(*c));
    struct htp_handle h = { c };
    const remote_handle64 rh = (remote_handle64) (uintptr_t) &h;
    for (int i = 0; i < HTP_MAX_MMAPS; i++) c->mmap[i].fd = (uint32_t) -1;
    c->dsp_queue = c->hvx_queue = c->dma_proxy = &dummy;
    CHECK(htp_iface_mmap(rh, 10, 4096) == 0 && htp_iface_mmap(rh, 11, 4096) == 0 && htp_iface_mmap(rh, 11, 4096) == 0 && g_maps == 2);
    CHECK(htp_iface_munmap(rh, 10) == 0 && g_maps == 1);
    CHECK(htp_iface_munmap(rh, (uint32_t) -1) == 0 && !g_bad_unmap == cleaned); /* empty slots are not touched */
    g_maps = 1; g_bad_unmap = 0;
    CHECK(htp_iface_stop(rh) == 0 && h.ctx == NULL && g_bad_unmap == 0);
    CHECK(g_maps == (cleaned ? 0 : 1));
    puts(cleaned ? "PASS: stop gives back every mapping" : "PASS: without the cleanup patch a mapping is left behind");
}

int main(int argc, char ** argv) {
    const bool fixed = argc > 1 && !strcmp(argv[1], "fixed");
    if (argc > 1 && strcmp(argv[1], "unfixed")) mappings(fixed);
    if (argc > 1 && !strcmp(argv[1], "uncleaned")) return 0;
    const int all = 1 | 2 | 8 | 16 | 32;
    const double idle = run(true, false, true, 0, 0, 0, all);
    printf("idle HVX-only stop: %.0f ms, stalls %d\n", idle, atomic_load(&g_stalls));
    if (!fixed) {
        CHECK(atomic_load(&g_stalls) > 0 && idle > 600);
        printf("PASS: without the patch the stall is reproduced\n");
        return 0;
    }
    CHECK(atomic_load(&g_stalls) == 0 && idle < 150);
    double t = run(false, true, true, 0, 0, 0, all | 4);
    CHECK(atomic_load(&g_stalls) == 0 && t < 150);
    printf("PASS: HMX session (timers keep running): %.0f ms\n", t);
    t = run(true, true, true, -5, 0, -5, all | 4);
    CHECK(atomic_load(&g_stalls) == 0);
    printf("PASS: dspqueue_close error is returned after everything else was released: %.0f ms\n", t);
    t = run(true, false, false, 0, 0, 0, all);
    CHECK(t < 20);
    printf("PASS: no main thread (partial start): %.0f ms\n", t);
    t = run(true, false, true, 0, 400, 0, all); /* longer than the bounded wait */
    CHECK(atomic_load(&g_stalls) == 0 && t > 200 && t < 600);
    printf("PASS: a batch longer than the bounded wait still ends in the join: %.0f ms\n", t);
    atomic_bool never = false;
    t = now_ms();
    CHECK(!yhx_wait_exited(&never, YHX_MAIN_EXIT_WAIT_US));
    t = now_ms() - t;
    CHECK(t >= 199 && t < 400);
    printf("PASS: the wait is bounded: %.0f ms\n", t);
    return 0;
}
