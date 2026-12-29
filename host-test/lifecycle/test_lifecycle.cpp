// SPDX-License-Identifier: MIT
// The real host backend on fake_npu.c. One case per run, because a fault can end the process: test_lifecycle <case>
#include "ggml.h"
#include "ggml-alloc.h"
#include "ggml-backend.h"
#include "ggml-hexagon.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include "AEEStdErr.h"
extern "C" int npu_allocated, npu_mapped, npu_sessions, npu_bad, npu_fail_mmap, npu_fail_stop, npu_stop_ms, npu_alloc_calls; extern "C" long long npu_mem_total, npu_mem_avail, npu_steal; extern "C" void npu_meminfo(void);
static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static ggml_backend_reg_t reg; static ggml_backend_dev_t dev;
template <class F> static F fn(const char * n) { auto p = (F) ggml_backend_reg_get_proc_address(reg, n); if (!p) { printf("FAIL no %s\n", n); exit(1); } return p; }
static int shut() { return fn<int (*)()>("ggml_backend_hexagon_shutdown")(); }
static int reset() { return fn<int (*)(ggml_backend_dev_t)>("ggml_backend_hexagon_reset_session")(dev); }
static int reinit() { return fn<int (*)()>("ggml_backend_hexagon_reinit")(); }

// z = x + y in a buffer of the given type
struct Add {
    ggml_context * c; ggml_tensor * x, * y, * z; ggml_cgraph * g; ggml_backend_buffer_t b;
    explicit Add(ggml_backend_buffer_type_t bt) {
        c = ggml_init({ ggml_tensor_overhead() * 8 + ggml_graph_overhead(), nullptr, true });
        x = ggml_new_tensor_2d(c, GGML_TYPE_F32, 256, 8); y = ggml_new_tensor_2d(c, GGML_TYPE_F32, 256, 8); z = ggml_add(c, x, y);
        g = ggml_new_graph(c); ggml_build_forward_expand(g, z); b = ggml_backend_alloc_ctx_tensors_from_buft(c, bt);
    }
    ~Add() { ggml_backend_buffer_free(b); ggml_free(c); }
};
static bool all(const float * v, size_t n, float x) { for (size_t i = 0; i < n; i++) if (v[i] != x) return false; return true; }
static bool works() { // a graph on a new backend
    ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); if (!b) return false;
    bool ok; { Add a(ggml_backend_dev_buffer_type(dev)); ggml_backend_graph_compute(b, a.g); ok = all((float *) a.z->data, 2048, 42); }
    ggml_backend_free(b); return ok;
}

static void waits(bool host) {
    ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); ggml_backend_buffer_type_t bt = host ? ggml_backend_dev_host_buffer_type(dev) : ggml_backend_dev_buffer_type(dev); CHECK(bt); if (!bt) return;
    { Add a(bt); std::vector<float> v(2048); const size_t row = a.z->nb[1];
      auto run = [&] { ggml_backend_synchronize(b); memset(a.z->data, 0, ggml_nbytes(a.z)); std::fill(v.begin(), v.end(), 0.f); ggml_backend_graph_compute_async(b, a.g); };
      run(); ggml_backend_tensor_get(a.z, v.data(), 0, ggml_nbytes(a.z)); CHECK(all(v.data(), 2048, 42)); // get
      run(); ggml_backend_tensor_get_2d(a.z, v.data(), 0, row, 4, row * 2, row); CHECK(all(v.data(), 1024, 42)); // get_2d
      run(); ggml_backend_buffer_clear(a.b, 0); ggml_backend_synchronize(b); CHECK(all((float *) a.z->data, 2048, 0)); } // clear is not overwritten later
    ggml_backend_free(b);
}
// Weights may be read by another thread while graphs run; the thread checker judges it.
static void weights_thread() {
    ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); { Add a(ggml_backend_dev_buffer_type(dev)), w(ggml_backend_dev_buffer_type(dev)); ggml_backend_buffer_set_usage(w.b, GGML_BACKEND_BUFFER_USAGE_WEIGHTS);
      std::atomic<bool> end{ false }; std::thread t([&] { std::vector<char> q(8192); while (!end) ggml_backend_tensor_get(w.x, q.data(), 0, 8192); });
      for (int i = 0; i < 300; i++) { ggml_backend_graph_compute_async(b, a.g); ggml_backend_synchronize(b); } end = true; t.join(); }
    ggml_backend_free(b);
}

static void busy_buffer() { { Add a(ggml_backend_dev_buffer_type(dev)); std::vector<char> q(8192); CHECK(shut() == AEE_EITEMBUSY); CHECK(reset() == AEE_EITEMBUSY); ggml_backend_tensor_get(a.x, q.data(), 0, 8192); CHECK(works()); } CHECK(reset() == 0); CHECK(shut() == 0); CHECK(npu_sessions == 0); }
static void busy_backend() { ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); CHECK(reset() == AEE_EITEMBUSY); CHECK(shut() == AEE_EITEMBUSY); CHECK(!strcmp(ggml_backend_name(b), "HTP0")); ggml_backend_synchronize(b); ggml_backend_free(b); CHECK(reset() == 0); CHECK(npu_sessions == 0); CHECK(works()); CHECK(shut() == 0); }
static void busy_event() { ggml_backend_event_t e = ggml_backend_event_new(dev); CHECK(e); CHECK(reset() == AEE_EITEMBUSY); CHECK(shut() == AEE_EITEMBUSY); ggml_backend_event_free(e); CHECK(shut() == 0); }
static void after_shutdown() {
    ggml_backend_buffer_type_t bt = ggml_backend_dev_buffer_type(dev), hb = ggml_backend_dev_host_buffer_type(dev); CHECK(works()); CHECK(shut() == 0); CHECK(shut() == 0); CHECK(npu_allocated == 0 && npu_mapped == 0 && npu_sessions == 0);
    CHECK(!ggml_backend_dev_init(dev, nullptr)); CHECK(!ggml_backend_event_new(dev)); CHECK(!ggml_backend_buft_alloc_buffer(bt, 4096)); CHECK(!ggml_backend_buft_alloc_buffer(hb, 4096));
    CHECK(!strcmp(ggml_backend_dev_name(dev), "HTP0")); CHECK(!strcmp(ggml_backend_buft_name(bt), "HTP0")); CHECK(ggml_backend_dev_supports_buft(dev, bt)); CHECK(ggml_backend_reg_dev_get(reg, 0) == dev); CHECK(reset() == AEE_EBADSTATE);
    ggml_context * c = ggml_init({ ggml_tensor_overhead() * 4, nullptr, true }); ggml_tensor * x = ggml_new_tensor_1d(c, GGML_TYPE_F32, 64); CHECK(!ggml_backend_dev_supports_op(dev, ggml_add(c, x, x))); ggml_free(c); CHECK(npu_sessions == 0);
    CHECK(reinit() == 0); CHECK(ggml_backend_dev_buffer_type(dev) == bt); CHECK(works()); CHECK(shut() == 0);
}
static void cycles() { for (int i = 0; i < 100; i++) { CHECK(works()); CHECK(i & 1 ? reset() == 0 : shut() == 0 && reinit() == 0); CHECK(npu_allocated == 0 && npu_mapped == 0 && npu_sessions == 0); if (bad) return; } }
static void stop_error() { CHECK(works()); npu_fail_stop = 1; CHECK(reset() == AEE_EFAILED); npu_fail_stop = 0; CHECK(works()); CHECK(reset() == 0); CHECK(works()); npu_fail_stop = 1; CHECK(shut() == AEE_EFAILED); CHECK(shut() == AEE_EFAILED); npu_fail_stop = 0; CHECK(reinit() == 0); CHECK(works()); CHECK(shut() == 0); }
// Creating in one thread while another shuts down: either it is refused, or shutdown is.
static void race_create() {
    for (int i = 0; i < 40 && !bad; i++) { std::atomic<bool> go{ false }, end{ false }; CHECK(works());
        std::thread t([&] { while (!go) {} while (!end) { if (auto b = ggml_backend_dev_init(dev, nullptr)) { CHECK(!strcmp(ggml_backend_name(b), "HTP0")); ggml_backend_free(b); } if (auto e = ggml_backend_event_new(dev)) ggml_backend_event_free(e); if (auto b = ggml_backend_buft_alloc_buffer(ggml_backend_dev_buffer_type(dev), 64)) ggml_backend_buffer_free(b); } });
        go = true; int rc; while ((rc = shut()) == AEE_EITEMBUSY) std::this_thread::yield(); CHECK(rc == 0); end = true; t.join(); CHECK(npu_sessions == 0); CHECK(reinit() == 0); }
}
// A restart, or a second shutdown, during a slow shutdown waits until it is complete.
static void race_restart() {
    npu_stop_ms = 40; for (int i = 0; i < 5 && !bad; i++) { CHECK(works()); std::atomic<int> s{ 0 }; std::thread t([&] { s = 1; shut(); s = 2; }); while (!s) {} std::this_thread::sleep_for(std::chrono::milliseconds(15));
        if (i & 1) { CHECK(shut() == 0); CHECK(npu_sessions == 0); t.join(); CHECK(reinit() == 0); } else { CHECK(reinit() == 0); CHECK(npu_sessions == 0); t.join(); } CHECK(works()); CHECK(reset() == 0); } npu_stop_ms = 0;
}

typedef uint64_t (*detach_t)(ggml_backend_buffer_t); typedef ggml_backend_buffer_t (*attach_t)(ggml_backend_dev_t, uint64_t); typedef int (*info_t)(uint64_t, void **, int *, size_t *); typedef int (*drop_t)(uint64_t);
struct Det { detach_t detach = fn<detach_t>("ggml_backend_hexagon_detach_buffer"); attach_t attach = fn<attach_t>("ggml_backend_hexagon_reattach_buffer"); info_t info = fn<info_t>("ggml_backend_hexagon_detached_buffer_info"); drop_t drop = fn<drop_t>("ggml_backend_hexagon_free_detached_buffer"); };
static ggml_backend_buffer_t filled(bool host, size_t n, float x) { auto b = ggml_backend_buft_alloc_buffer(host ? ggml_backend_dev_host_buffer_type(dev) : ggml_backend_dev_buffer_type(dev), n * 4); auto p = (float *) ggml_backend_buffer_get_base(b); for (size_t i = 0; i < n; i++) p[i] = x + i; return b; }
static bool holds(ggml_backend_buffer_t b, size_t n, float x) { auto p = (float *) ggml_backend_buffer_get_base(b); for (size_t i = 0; i < n; i++) if (p[i] != x + i) return false; return true; }
static bool compute_in(ggml_backend_buffer_t buf) { // the NPU uses this very buffer
    ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); ggml_context * c = ggml_init({ ggml_tensor_overhead() * 8 + ggml_graph_overhead(), nullptr, true }); ggml_tensor * x = ggml_new_tensor_1d(c, GGML_TYPE_F32, 1024), * y = ggml_new_tensor_1d(c, GGML_TYPE_F32, 1024), * z = ggml_add(c, x, y); auto g = ggml_new_graph(c); ggml_build_forward_expand(g, z);
    ggml_tallocr a = ggml_tallocr_new(buf); for (auto t : { x, y, z }) ggml_tallocr_alloc(&a, t); ggml_backend_graph_compute(b, g); const bool ok = all((float *) z->data, 1024, 42); ggml_free(c); ggml_backend_free(b); return ok; }
static void detach_keeps() { Det d; for (int host = 0; host < 2; host++) for (int full = 0; full < 2; full++) { auto b = filled(host, 1 << 16, 7); auto base = ggml_backend_buffer_get_base(b); auto h = d.detach(b); CHECK(h); CHECK(npu_mapped == 1); // the session's own
        void * p; int fd; size_t n; CHECK(d.info(h, &p, &fd, &n) == 0 && p == base && fd > 0 && n == 4 << 16); CHECK((full ? shut() : reset()) == 0); CHECK(npu_mapped == 0 && npu_allocated == 1); if (full) { CHECK(!d.attach(dev, h)); CHECK(reinit() == 0); }
        b = d.attach(dev, h); CHECK(b); if (!b) return; CHECK(ggml_backend_buffer_get_base(b) == base); CHECK(ggml_backend_buffer_is_host(b) == !!host); CHECK(holds(b, 1 << 16, 7)); CHECK(compute_in(b)); CHECK(reset() == AEE_EITEMBUSY); ggml_backend_buffer_free(b); CHECK(reset() == 0); CHECK(npu_allocated == 0 && npu_mapped == 0); } }
static void detach_once() { Det d; auto h = d.detach(filled(false, 4096, 1)); auto a = d.attach(dev, h); CHECK(a); CHECK(!d.attach(dev, h)); CHECK(d.drop(h) == AEE_EBADPARM); CHECK(d.info(h, nullptr, nullptr, nullptr) == AEE_EBADPARM); CHECK(compute_in(a)); ggml_backend_buffer_free(a); h = d.detach(filled(false, 4096, 1)); CHECK(d.drop(h) == 0); CHECK(d.drop(h) == AEE_EBADPARM); CHECK(!d.attach(dev, h)); CHECK(!d.attach(dev, 0)); }
static void detach_failed_start() { Det d; auto h = d.detach(filled(false, 4096, 3)); CHECK(reset() == 0); npu_fail_mmap = 1; for (int i = 0; i < 3; i++) { ggml_backend_buffer_t a = nullptr; try { a = d.attach(dev, h); } catch (const std::exception &) {} CHECK(!a); } npu_fail_mmap = 0; CHECK(npu_allocated == 1); auto a = d.attach(dev, h); CHECK(a && holds(a, 4096, 3)); ggml_backend_buffer_free(a); }
static void detach_weights() { Det d; Add w(ggml_backend_dev_buffer_type(dev)); ggml_backend_buffer_set_usage(w.b, GGML_BACKEND_BUFFER_USAGE_WEIGHTS); CHECK(!d.detach(w.b)); CHECK(!d.detach(nullptr)); float x = 5, y = 0; ggml_backend_tensor_set(w.x, &x, 0, 4); ggml_backend_tensor_get(w.x, &y, 0, 4); CHECK(y == 5); }
static void detach_pending() { Det d; ggml_backend_t b = ggml_backend_dev_init(dev, nullptr); auto a = new Add(ggml_backend_dev_buffer_type(dev)); ggml_backend_graph_compute_async(b, a->g); const size_t off = (char *) a->z->data - (char *) ggml_backend_buffer_get_base(a->b); auto h = d.detach(a->b); a->b = nullptr; ggml_backend_free(b); auto r = d.attach(dev, h); CHECK(all((float *) ((char *) ggml_backend_buffer_get_base(r) + off), 2048, 42)); ggml_backend_buffer_free(r); delete a; }

// The memory limit. phone(x): x bytes are free beyond the reserve; a phone of 8 GiB keeps 1 GiB, holds 6 GiB at most, and 512 MiB are critical.
// hard(x): a small phone that can hold x bytes more and no other app uses memory.
struct State { size_t used, now, most, window, refused_size; int refused_why, window_measured; };
extern "C" long long npu_low; extern "C" void npu_give(long long);
static State state() { State s; fn<void (*)(State *)>("ggml_backend_hexagon_memory_state")(&s); return s; }
static int fits(size_t size, size_t n = 0) { return fn<int (*)(size_t, size_t)>("ggml_backend_hexagon_memory_fits")(size, n); }
static const long long GiB = 1ll << 30; static const size_t PAGE = 4096, M = 1 << 20;
static size_t used() { return state().used; }
static size_t left() { const State s = state(); return s.now > s.used ? s.now - s.used : 0; }
static void phone(long long x, long long total = 8 * GiB, long long reserve = GiB) { npu_mem_total = total; npu_mem_avail = reserve + x + (long long) used(); npu_give(0); npu_low = 1ll << 62; }
static void hard(size_t x) { npu_mem_total = 2 * GiB + (long long) (used() + x); npu_mem_avail = npu_mem_total + (long long) used(); npu_give(0); }
static bool why(int code) { const State s = state(); if (s.refused_why != code) printf("refused for %d\n", s.refused_why); return s.refused_why == code; }
static ggml_backend_buffer_t take(size_t real, bool host = false) { return ggml_backend_buft_alloc_buffer(host ? ggml_backend_dev_host_buffer_type(dev) : ggml_backend_dev_buffer_type(dev), real - PAGE); } // real: with the guard page
static void limit_exact() { CHECK(npu_sessions == 0); CHECK(fits(M) == 1); CHECK(npu_sessions == 0 && npu_alloc_calls == 0); CHECK(works()); const size_t base = used(); CHECK(base > 0);
    for (int host = 0; host < 2; host++) { hard(M); CHECK(left() == M && state().most == base + M); CHECK(fits(M) == 1); CHECK(fits(M + 1) == 0); CHECK(fits(M - 8191, 1) == 1); CHECK(fits(M - 8190, 1) == 0); CHECK(fits(SIZE_MAX, SIZE_MAX) == 0);
        const int calls = npu_alloc_calls; CHECK(!take(M + 1, host)); CHECK(why(1)); CHECK(!take(M + PAGE, host)); CHECK(!take(M * 10, host)); CHECK(state().refused_size == 10 * M); CHECK(!ggml_backend_buft_alloc_buffer(ggml_backend_dev_buffer_type(dev), SIZE_MAX - 10)); CHECK(npu_alloc_calls == calls && used() == base); // the driver was not asked
        auto b = take(M, host); CHECK(b); CHECK(used() == base + M && left() == 0); CHECK(!take(2 * PAGE)); ggml_backend_buffer_free(b); CHECK(used() == base && left() == M); b = take(M, host); CHECK(b); ggml_backend_buffer_free(b); }
    phone(M, 20 * GiB, 2 * GiB); CHECK(left() == M && state().most == 15 * GiB); phone(4 * GiB); const int calls = npu_alloc_calls; CHECK(!take(2 * GiB)); CHECK(why(7)); CHECK(!take(3 * GiB)); CHECK(npu_alloc_calls == calls);
    phone(3 * GiB, 15 * GiB, 3 * GiB / 2); CHECK(left() == 3 * GiB); CHECK(fits(3 * GiB) == 1 && fits(3 * GiB + 1) == 2 && fits(9000000000) == 2 && fits(12 * GiB) == 0); // 9 GB on a phone of 15 GiB with 4.5 GiB free: yes, if apps are closed
    CHECK(works()); CHECK(shut() == 0); CHECK(used() == 0); }
static void limit_many() { CHECK(works()); const size_t base = used(); hard(64 * 8192); std::vector<ggml_backend_buffer_t> v; while (auto b = take(8192)) { v.push_back(b); if (v.size() > 100) break; } CHECK(v.size() == 64); ggml_backend_buffer_free(v.back()); v.pop_back(); auto b = take(8192); CHECK(b); v.push_back(b); CHECK(!take(8192)); for (auto x : v) ggml_backend_buffer_free(x); CHECK(used() == base); }
// A model in several buffers: refused before the first one, or, if memory goes away meanwhile, given back.
static void limit_model() { CHECK(works()); const size_t base = used(); ggml_context * c = ggml_init({ ggml_tensor_overhead() * 8, nullptr, true }); ggml_tensor * t[4]; for (auto & x : t) x = ggml_new_tensor_1d(c, GGML_TYPE_I8, 600 * M);
    auto bt = ggml_backend_dev_buffer_type(dev); const size_t need = 4 * (600 * M + PAGE); hard(need - 1024); int calls = npu_alloc_calls; CHECK(!ggml_backend_alloc_ctx_tensors_from_buft(c, bt)); CHECK(npu_alloc_calls == calls && used() == base); CHECK(state().refused_size == need);
    hard(need); auto b = ggml_backend_alloc_ctx_tensors_from_buft(c, bt); CHECK(b); CHECK(used() == base + need); ggml_backend_buffer_free(b); CHECK(used() == base); ggml_free(c);
    c = ggml_init({ ggml_tensor_overhead() * 8, nullptr, true }); for (auto & x : t) x = ggml_new_tensor_1d(c, GGML_TYPE_I8, 600 * M); phone((long long) need); npu_steal = 700 * M; calls = npu_alloc_calls; // after the first buffer another app takes memory
    CHECK(!ggml_backend_alloc_ctx_tensors_from_buft(c, bt)); CHECK(why(2)); CHECK(npu_alloc_calls > calls); CHECK(used() == base); ggml_free(c); }
static void limit_falls() { CHECK(works()); const size_t base = used(); phone(10 * M); auto a = take(4 * M); CHECK(a); npu_give(-4 * (long long) M); CHECK(left() == 2 * M); CHECK(!take(3 * M)); CHECK(why(2)); auto b = take(2 * M); CHECK(b); npu_give(-GiB); CHECK(left() == 0); CHECK(!take(2 * PAGE)); CHECK(why(3)); ggml_backend_buffer_free(a); ggml_backend_buffer_free(b); CHECK(used() == base); }
static void limit_unknown() { CHECK(works()); const size_t base = used(); npu_mem_total = 0; auto put = [](const char * s) { FILE * f = fopen("meminfo", "w"); fputs(s, f); fclose(f); };
    for (const char * s : { "", "MemTotal: 8388608 kB\n", "MemAvailable: 8388608 kB\n", "nonsense" }) { put(s); CHECK(left() == 0 && fits(1) == 0); CHECK(!take(2 * PAGE)); CHECK(why(6)); } remove("meminfo"); CHECK(left() == 0); CHECK(!take(2 * PAGE)); CHECK(used() == base); phone(1 << 20); auto b = take(1 << 20); CHECK(b); ggml_backend_buffer_free(b); }
// More than is free. Android closes apps: slowly, not enough, not at all, or another app takes even more. Never below the critical level.
struct Android { std::atomic<bool> end{ false }; std::thread t; Android(long long step, int n) : t([=] { for (int i = 0; i < n && !end; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(60)); npu_give(step); } }) {} ~Android() { end = true; t.join(); } };
static void room_slow() { CHECK(works()); const size_t base = used(); for (int i = 0; i < 2; i++) { phone(100 * M); CHECK(fits(1000 * M) == 2); { Android a(100 * M, 12); auto b = take(1000 * M); CHECK(b); CHECK(used() == base + 1000 * M); CHECK(npu_low >= GiB / 2); if (b) ggml_backend_buffer_free(b); } CHECK(used() == base && npu_allocated == 1); } }
// Android closes an app only while less than 800 MiB are free, below the reserve: the pressure has to go on until there is room.
static void room_lazy() { CHECK(works()); const size_t base = used(); phone(100 * M); std::atomic<bool> end{ false }; std::thread a([&] { for (int i = 0; i < 40 && !end; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(60)); FILE * f = fopen("meminfo", "r"); long long t = 0, v = 0; if (f) { if (fscanf(f, "MemTotal: %lld kB MemFree: %*d kB MemAvailable: %lld", &t, &v) != 2) v = 0; fclose(f); } if (v && v * 1024 < 800 * (long long) M) npu_give(100 * M); } });
    auto b = take(1000 * M); end = true; a.join(); CHECK(b); CHECK(npu_low >= GiB / 2); if (b) ggml_backend_buffer_free(b); CHECK(used() == base && npu_allocated == 1); }
static void room_part() { CHECK(works()); const size_t base = used(); phone(100 * M); Android a(100 * M, 4); CHECK(!take(1000 * M)); CHECK(why(2)); CHECK(npu_low >= GiB / 2); CHECK(used() == base && npu_allocated == 1); }
static void room_none() { CHECK(works()); const size_t base = used(); phone(100 * M); const size_t before = left(); const int calls = npu_alloc_calls; std::atomic<bool> end{ false }; const auto t = std::chrono::steady_clock::now();
    std::thread q([&] { while (!end) { const auto s = std::chrono::steady_clock::now(); state(); CHECK(std::chrono::steady_clock::now() - s < std::chrono::milliseconds(150)); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } }); // the question does not wait
    CHECK(!take(1000 * M)); end = true; q.join(); CHECK(why(2)); CHECK(state().refused_size == 1000 * M); CHECK(std::chrono::steady_clock::now() - t < std::chrono::seconds(4)); CHECK(npu_alloc_calls > calls); CHECK(npu_low >= GiB / 2 && npu_low < GiB); CHECK(used() == base && npu_allocated == 1 && left() == before); CHECK(works()); }
static void room_falls() { CHECK(works()); const size_t base = used(); phone(100 * M); { Android a(-150 * (long long) M, 8); CHECK(!take(1000 * M)); CHECK(why(3)); } CHECK(used() == base && npu_allocated == 1); phone(100 * M); CHECK(works()); }
static void room_never() { CHECK(works()); phone(100 * M); const int calls = npu_alloc_calls; auto a = take(90 * M); CHECK(a); CHECK(npu_alloc_calls == calls + 1); ggml_context * c = ggml_init({ ggml_tensor_overhead() * 16, nullptr, true }); for (int i = 0; i < 8; i++) ggml_new_tensor_1d(c, GGML_TYPE_I8, 900 * M); CHECK(!ggml_backend_alloc_ctx_tensors_from_buft(c, ggml_backend_dev_buffer_type(dev))); CHECK(why(1)); CHECK(npu_alloc_calls == calls + 1); ggml_free(c); ggml_backend_buffer_free(a); }
static void limit_detached() { Det d; CHECK(works()); const size_t base = used(); hard(2 * M); auto h = d.detach(take(M)); CHECK(h && used() == base + M); CHECK(!take(2 * M)); auto r = d.attach(dev, h); CHECK(r && used() == base + M); ggml_backend_buffer_free(r); h = d.detach(take(M)); CHECK(reset() == 0); CHECK(used() == M); CHECK(d.drop(h) == 0); CHECK(used() == 0); }
static void limit_threads() { CHECK(works()); const size_t base = used(); for (int i = 0; i < 20 && !bad; i++) { hard(40 * 8192); std::vector<ggml_backend_buffer_t> v[2]; std::atomic<int> go{ 0 }; std::thread t[2]; for (int k = 0; k < 2; k++) t[k] = std::thread([&, k] { go++; while (go < 2) {} for (int n = 0; n < 40; n++) if (auto b = take(8192)) v[k].push_back(b); }); for (auto & x : t) x.join(); CHECK(v[0].size() + v[1].size() == 40); CHECK(left() == 0); std::thread f([&] { for (auto b : v[0]) ggml_backend_buffer_free(b); }); for (auto b : v[1]) ggml_backend_buffer_free(b); f.join(); CHECK(used() == base); } }
// Too little even for a session: every way in answers with an error, and it works once there is memory.
static void limit_session() { phone(0); CHECK(!ggml_backend_dev_init(dev, nullptr)); CHECK(!ggml_backend_event_new(dev)); CHECK(!take(8192)); CHECK(!take(8192, true)); ggml_context * c = ggml_init({ ggml_tensor_overhead() * 4, nullptr, true }); ggml_tensor * x = ggml_new_tensor_1d(c, GGML_TYPE_F32, 64); CHECK(!ggml_backend_dev_supports_op(dev, ggml_add(c, x, x))); ggml_free(c); CHECK(npu_sessions == 0 && npu_allocated == 0 && used() == 0); phone(1 << 26); CHECK(works()); CHECK(shut() == 0); }
// GGML_HEXAGON_MBUF and _MEM_RESERVE are set by the caller of this program: args = what must be left of 1 GiB

// The window of a session. win(x): the driver maps x MiB beside the session's own buffer.
extern "C" long long npu_window, npu_mapped_bytes; extern "C" int npu_hang_at, npu_hang_ms, npu_map_calls;
typedef int (*measure_t)(ggml_backend_dev_t, uint32_t, char *, size_t); typedef int (*use_t)(ggml_backend_dev_t, const char *);
static const size_t MB = M, ASSUMED = 3355443200u; static char rec[1024];
static int measure(uint32_t ms = 0) { return fn<measure_t>("ggml_backend_hexagon_measure_window")(dev, ms, rec, sizeof rec); }
static int use(const std::string & s) { return fn<use_t>("ggml_backend_hexagon_use_window_record")(dev, s.c_str()); }
static bool window(size_t want, int kind) { const State s = state(); const int m = s.window_measured; const size_t w = s.window; if (w != want || m != kind) printf("window %zu, kind %d\n", w, m); return w == want && m == kind; }
static bool has(const char * s) { return strstr(rec, s) != nullptr; }
static bool clean() { return npu_allocated == 0 && npu_mapped == 0 && npu_sessions == 0 && npu_mapped_bytes == 0 && used() == 0; }
static std::string resum(std::string s) { s.resize(s.rfind(";sum=")); uint64_t h = 14695981039346656037ull; for (unsigned char c : s) h = (h ^ c) * 1099511628211ull; char t[32]; snprintf(t, sizeof t, ";sum=%016llx", (unsigned long long) h); return s + t; }
static std::string swap(std::string s, const std::string & a, const std::string & b) { const size_t i = s.find(a); CHECK(i != std::string::npos); return i == std::string::npos ? s : s.replace(i, a.size(), b); }
static void win(size_t mb) { npu_window = (long long) ((mb + 64) * MB); } // the session's own buffer is below 64 MiB
static void window_sizes() { CHECK(window(ASSUMED, 0));
    for (size_t mb : { 768, 900, 2048, 3000, 3400, 3584 }) { win(mb); CHECK(measure() == 0); const size_t w = mb / 256 * 256 - 256; CHECK(window(w * MB, 1)); CHECK(has(("window=" + std::to_string(w * MB) + ";kind=measured").c_str())); CHECK(clean()); }
    npu_window = 0; CHECK(measure() == 0); CHECK(window(3840 * MB, 1)); CHECK(clean()); CHECK(works()); CHECK(reset() == 0); CHECK(shut() == 0); CHECK(measure() == 4); }
static void window_first_piece() { npu_window = (long long) (40 * MB); CHECK(measure() == 3); CHECK(has("kind=assumed")); CHECK(window(ASSUMED, 0)); CHECK(clean()); npu_fail_mmap = 1; CHECK(measure() == 3); npu_fail_mmap = 0; CHECK(window(ASSUMED, 0)); CHECK(clean()); CHECK(!use(rec)); CHECK(works()); }
static void window_little_memory() { // phone memory ends first: only what was reached, and the window in use stays
    win(3000); for (size_t mb : { 2000, 1100 }) { phone(mb * MB); const long long before = npu_mem_avail; const size_t w = (mb - 64) / 256 * 256 - 256; CHECK(measure() == 1); CHECK(has(("window=" + std::to_string(w * MB) + ";kind=at_least").c_str())); CHECK(window(ASSUMED, 0)); CHECK(!use(rec)); CHECK(window(ASSUMED, 0)); CHECK(clean()); CHECK(npu_mem_avail == before && npu_low >= GiB); }
    for (size_t mb : { 600, 0 }) { phone(mb * MB); CHECK(measure() != 0); CHECK(has("kind=assumed")); CHECK(window(ASSUMED, 0)); CHECK(clean()); } }
static void window_tight() { // the first large piece does not fit any more, smaller ones find the same window as with plenty
    win(3200); CHECK(measure() == 0); const size_t w = 2816 * MB; CHECK(window(w, 1)); for (size_t mb : { 3300, 3400, 4000, 5000 }) { phone(mb * MB); CHECK(measure() == 0); CHECK(window(w, 1)); CHECK(npu_low >= GiB); CHECK(clean()); } }
static void settle() { for (int i = 0; i < 200 && !clean(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100)); std::this_thread::sleep_for(std::chrono::milliseconds(200)); CHECK(clean()); }
static void window_hang() { win(3000); npu_hang_at = 4; npu_hang_ms = 2100; // slow: this measurement ends by itself
    CHECK(measure(2000) == 2); CHECK(has("kind=assumed")); CHECK(window(ASSUMED, 0)); settle(); CHECK(works()); CHECK(reset() == 0);
    npu_hang_at = npu_map_calls + 4; npu_hang_ms = 4000; const auto t = std::chrono::steady_clock::now(); CHECK(measure(500) == 2); CHECK(std::chrono::steady_clock::now() - t < std::chrono::milliseconds(3000));
    CHECK(!ggml_backend_dev_init(dev, nullptr)); CHECK(!take(8192)); CHECK(measure(500) == 4); CHECK(shut() == AEE_EITEMBUSY); CHECK(!use(rec)); // until the driver answers
    settle(); CHECK(window(ASSUMED, 0)); CHECK(works()); CHECK(reset() == 0); CHECK(measure() == 0); CHECK(window(2560 * MB, 1)); }
static void library(const char * s) { FILE * f = fopen("libggml-htp-v81.so", "w"); fputs(s, f); fclose(f); }
static void window_record() { library("one"); win(2048); CHECK(measure() == 0); const std::string r = rec, w = "window=" + std::to_string(1792 * MB); win(3000); CHECK(measure() == 0); CHECK(window(2560 * MB, 1));
    CHECK(use(r) == 1); CHECK(window(1792 * MB, 1)); CHECK(use(r + "\n") == 1); CHECK(measure() == 0);
    for (const std::string & x : { std::string(), std::string("nonsense"), r.substr(0, 60), swap(r, w, "window=3000000000"), r + ";", // damaged
             resum(swap(r, w, "window=5000000000")), resum(swap(r, w, "window=99999999999999999999999")), resum(swap(r, w, "window=1000")), resum(swap(r, w, "window=-5")), // implausible
             resum(swap(r, "kind=measured", "kind=assumed")), resum(swap(r, "device=", "device=x")), resum(swap(r, ";build=", ";build=x")), resum(swap(r, ";driver=", ";driver=x")) }) { CHECK(use(x) == 0); CHECK(window(2560 * MB, 1)); }
    library("two"); CHECK(use(r) == 0); remove("libggml-htp-v81.so"); CHECK(use(r) == 0); library("one"); CHECK(use(r) == 1); CHECK(fn<use_t>("ggml_backend_hexagon_use_window_record")(dev, nullptr) == 0);
    CHECK(works()); CHECK(use(r) == 0); CHECK(measure() == 4); CHECK(reset() == 0); // not while a session runs
    CHECK(fn<measure_t>("ggml_backend_hexagon_measure_window")(dev, 0, rec, 10) == 5); setenv("GGML_HEXAGON_VMEM_RECORD", r.c_str(), 1); CHECK(shut() == 0); CHECK(reinit() == 0); }
static void window_warns() { win(1024); CHECK(measure() == 0); npu_window = 0; CHECK(window(768 * MB, 1)); CHECK(works()); const size_t base = used(); auto a = take(600 * MB), b = take(600 * MB); CHECK(a && b); hard(0); CHECK(fits(1) == 0 && !take(8192)); ggml_backend_buffer_free(a); ggml_backend_buffer_free(b); CHECK(used() == base); } // over the window is allowed, over what the phone can hold never
static void window_env() { const char * w = getenv("WANT"); CHECK(window(strtoull(w, nullptr, 10), 0)); }
static void window_env_measure() { win(3000); CHECK(window(ASSUMED, 0)); CHECK(works()); CHECK(window(2560 * MB, 1)); }

static void limit_env() { phone(GiB); const char * w = getenv("WANT"); CHECK(w); const size_t want = strtoull(w, nullptr, 10); CHECK(left() == want); const size_t most = state().most; size_t f = 1, t = 1; ggml_backend_dev_memory(dev, &f, &t); if (getenv("STATED")) CHECK(f == want && t == most); else CHECK(f == 0 && t == 0); const int calls = npu_alloc_calls; if (most == want) { CHECK(works()); CHECK(!take(want)); CHECK(why(4)); auto b = take(left()); CHECK(b); ggml_backend_buffer_free(b); } else { CHECK(most == (size_t) (getenv("KEEPS_MORE") ? 5 * GiB : 6 * GiB)); CHECK(fits(want + 1) == 2); } (void) calls; }

int main(int, char ** v) {
    npu_mem_total = 64 * GiB; npu_mem_avail = 60 * GiB; npu_meminfo();
    setvbuf(stdout, nullptr, _IONBF, 0); const std::string k = v[1]; reg = ggml_backend_hexagon_reg(); if (!reg) { puts("FAIL no backend"); return 1; } dev = ggml_backend_reg_dev_get(reg, 0);
    const struct { const char * n; void (*f)(); } cases[] = { { "waits_device", [] { waits(false); } }, { "waits_host", [] { waits(true); } },
#define C(x) { #x, x }
        C(weights_thread), C(busy_buffer), C(busy_backend), C(busy_event), C(after_shutdown), C(cycles), C(stop_error), C(race_create), C(race_restart), C(detach_keeps), C(detach_once), C(detach_failed_start), C(detach_weights), C(detach_pending),
        C(limit_exact), C(limit_many), C(limit_model), C(limit_falls), C(limit_unknown), C(limit_detached), C(limit_threads), C(limit_session), C(limit_env), C(room_slow), C(room_part), C(room_lazy), C(room_none), C(room_falls), C(room_never),
        C(window_sizes), C(window_first_piece), C(window_little_memory), C(window_tight), C(window_hang), C(window_record), C(window_warns), C(window_env), C(window_env_measure) };
    for (auto & c : cases) if (k == c.n) { c.f(); CHECK(npu_bad == 0); if (!bad) printf("ok   %s\n", c.n); fflush(stdout); _Exit(bad != 0); }
    printf("FAIL no case %s\n", v[1]); return 1;
}
