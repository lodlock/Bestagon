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
extern "C" int npu_allocated, npu_mapped, npu_sessions, npu_bad, npu_fail_mmap, npu_fail_stop, npu_stop_ms;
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

int main(int, char ** v) {
    setvbuf(stdout, nullptr, _IONBF, 0); const std::string k = v[1]; reg = ggml_backend_hexagon_reg(); if (!reg) { puts("FAIL no backend"); return 1; } dev = ggml_backend_reg_dev_get(reg, 0);
    const struct { const char * n; void (*f)(); } cases[] = { { "waits_device", [] { waits(false); } }, { "waits_host", [] { waits(true); } },
#define C(x) { #x, x }
        C(weights_thread), C(busy_buffer), C(busy_backend), C(busy_event), C(after_shutdown), C(cycles), C(stop_error), C(race_create), C(race_restart) };
    for (auto & c : cases) if (k == c.n) { c.f(); CHECK(npu_bad == 0); if (!bad) printf("ok   %s\n", c.n); fflush(stdout); _Exit(bad != 0); }
    printf("FAIL no case %s\n", v[1]); return 1;
}
