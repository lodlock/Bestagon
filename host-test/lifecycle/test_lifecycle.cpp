// SPDX-License-Identifier: MIT
// The real host backend on fake_npu.c. One case per run, because a fault can end the process: test_lifecycle <case>
#include "ggml.h"
#include "ggml-alloc.h"
#include "ggml-backend.h"
#include "ggml-hexagon.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
extern "C" int npu_bad;
static int bad;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); bad++; } } while (0)
static ggml_backend_dev_t dev;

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

int main(int, char ** v) {
    setvbuf(stdout, nullptr, _IONBF, 0); const std::string k = v[1]; ggml_backend_reg_t reg = ggml_backend_hexagon_reg(); if (!reg) { puts("FAIL no backend"); return 1; } dev = ggml_backend_reg_dev_get(reg, 0);
    const struct { const char * n; void (*f)(); } cases[] = { { "waits_device", [] { waits(false); } }, { "waits_host", [] { waits(true); } },
#define C(x) { #x, x }
        C(weights_thread) };
    for (auto & c : cases) if (k == c.n) { c.f(); CHECK(npu_bad == 0); if (!bad) printf("ok   %s\n", c.n); fflush(stdout); _Exit(bad != 0); }
    printf("FAIL no case %s\n", v[1]); return 1;
}
