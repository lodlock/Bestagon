// SPDX-License-Identifier: MIT
// Reads and multiplies with some rows of a weight that ggml-hexagon keeps in the NPU's tiles. Run by test-weight-rows.sh on ggml's stub
// driver, which computes nothing: the multiplications here are the CPU's, with rows it gets from the NPU's buffer.
#include "ggml.h"
#include "ggml-alloc.h"
#include "ggml-backend.h"
#include "ggml-cpp.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

static int fails;
static void check(bool ok, ggml_type type, const char * what) {
    if (!ok) { printf("FAIL %s: %s\n", ggml_type_name(type), what); fails++; }
}
static std::vector<float> to_float(ggml_type type, const uint8_t * p, int64_t n) {
    std::vector<float> f(n);
    if (type == GGML_TYPE_F32) memcpy(f.data(), p, n * sizeof(float)); else ggml_get_type_traits(type)->to_float(p, f.data(), n);
    return f;
}
static bool close_to(const std::vector<float> & want, const std::vector<float> & got, double limit) {
    double e = 0, s = 0;
    for (size_t i = 0; i < want.size(); i++) { const double d = want[i] - got[i]; e += d * d; s += (double) want[i] * want[i]; }
    return e <= limit * limit * s; // false for NaN
}

struct rows { int64_t first, n, part; };

int main() {
    setbuf(stdout, nullptr);
    ggml_backend_dev_t dev = nullptr;
    for (size_t i = 0; i < ggml_backend_dev_count(); i++) if (!strncmp(ggml_backend_dev_name(ggml_backend_dev_get(i)), "HTP", 3)) dev = ggml_backend_dev_get(i);
    if (!dev) { puts("FAIL no HTP device"); return 1; }
    ggml_backend_ptr npu(ggml_backend_dev_init(dev, nullptr)), cpu(ggml_backend_init_by_type(GGML_BACKEND_DEVICE_TYPE_CPU, nullptr));
    ggml_backend_buffer_type_t buft = ggml_backend_dev_buffer_type(dev);
    const int64_t C = 512, R = 203, M = 2;
    std::mt19937 rng(7); std::normal_distribution<float> bell(0, 0.1f);
    std::vector<float> src(C * R * M); for (auto & x : src) x = bell(rng);

    for (ggml_type type : { GGML_TYPE_Q4_0, GGML_TYPE_IQ4_NL, GGML_TYPE_Q8_0, GGML_TYPE_Q2_K, GGML_TYPE_Q3_K, GGML_TYPE_Q4_K, GGML_TYPE_Q5_K, GGML_TYPE_Q6_K, GGML_TYPE_F16, GGML_TYPE_F32 }) {
        ggml_context_ptr wc(ggml_init({ 1 << 20, nullptr, true })), vc(ggml_init({ 1 << 20, nullptr, true }));
        ggml_tensor * w = ggml_new_tensor_3d(wc.get(), type, C, R, M), * big = ggml_new_tensor_2d(wc.get(), type, C, 40000), * w2 = ggml_new_tensor_2d(wc.get(), type, C, R);
        ggml_backend_buffer_ptr wb(ggml_backend_alloc_ctx_tensors_from_buft(wc.get(), buft));
        ggml_backend_buffer_set_usage(wb.get(), GGML_BACKEND_BUFFER_USAGE_WEIGHTS);
        std::vector<uint8_t> raw(ggml_nbytes(w)), raw_big(ggml_nbytes(big));
        ggml_quantize_chunk(type, src.data(), raw.data(), 0, R * M, C, nullptr);
        for (size_t i = 0; i < raw_big.size(); i++) raw_big[i] = raw[i % raw.size()];
        ggml_backend_tensor_set(w, raw.data(), 0, raw.size());
        ggml_backend_tensor_set(big, raw_big.data(), 0, raw_big.size());
        ggml_backend_tensor_set(w2, raw.data(), 0, ggml_nbytes(w2));
        const size_t row = w->nb[1];
        // the tiles of these four keep rounded values
        const bool exact = type != GGML_TYPE_Q2_K && type != GGML_TYPE_Q4_K && type != GGML_TYPE_Q5_K && type != GGML_TYPE_F32;
        auto same = [&](const uint8_t * want, const uint8_t * got, int64_t n) {
            return exact ? !memcmp(want, got, n * row) : close_to(to_float(type, want, C * n), to_float(type, got, C * n), 2e-3);
        };

        for (rows v : { rows{0, R, 0}, rows{0, 64, 0}, rows{32, 64, 0}, rows{11, 70, 0}, rows{150, 53, 0}, rows{202, 1, 0}, rows{11, 70, 1}, rows{0, R, 1} }) {
            char what[64]; snprintf(what, sizeof what, "rows %d to %d of part %d", (int) v.first, (int) (v.first + v.n - 1), (int) v.part);
            const size_t at = v.part * w->nb[2] + v.first * row;
            ggml_tensor * t = ggml_view_2d(vc.get(), w, C, v.n, row, at); ggml_backend_view_init(t);
            std::vector<uint8_t> got(v.n * row + 64, 0xEE); ggml_backend_tensor_get(t, got.data(), 0, v.n * row);
            check(same(raw.data() + at, got.data(), v.n), type, what);
            bool past = false; for (int i = 0; i < 64; i++) past |= got[v.n * row + i] != 0xEE;
            check(!past, type, "wrote past the end");
            if (v.n < 10) continue;
            std::vector<uint8_t> part(5 * row, 0xEE); ggml_backend_tensor_get(t, part.data(), 5 * row + 10, 2 * row + 6);
            check(!memcmp(part.data(), got.data() + 5 * row + 10, 2 * row + 6) && part[2 * row + 6] == 0xEE, type, "a part that starts and ends inside a row");
            std::vector<uint8_t> second(3 * row); ggml_backend_tensor_get_2d(t, second.data(), row, row, 3, 2 * row, row);
            for (int i = 0; i < 3; i++) check(!memcmp(second.data() + i * row, got.data() + (1 + 2 * i) * row, row), type, "every second row");
        }
        { // large enough to be read by several threads
            const int64_t first = 1003, n = 38001; ggml_tensor * t = ggml_view_2d(vc.get(), big, C, n, row, first * row); ggml_backend_view_init(t);
            std::vector<uint8_t> got(n * row); ggml_backend_tensor_get(t, got.data(), 0, got.size());
            check(got.size() > 4 * 1024 * 1024 && same(raw_big.data() + first * row, got.data(), n), type, "many rows");
        }
        for (rows v : { rows{11, 70, 0}, rows{32, 64, 0} }) { // the scheduler gives the multiplication to the CPU
            ggml_context_ptr gc(ggml_init({ 1 << 20, nullptr, true }));
            ggml_tensor * x = ggml_new_tensor_2d(gc.get(), GGML_TYPE_F32, C, 1); ggml_set_input(x);
            ggml_tensor * m = ggml_mul_mat(gc.get(), ggml_view_2d(gc.get(), w2, C, v.n, row, v.first * row), x); ggml_set_output(m);
            const bool on_npu = ggml_backend_dev_supports_op(dev, m); check(!on_npu, type, "the NPU takes some rows of a tiled weight");
            if (on_npu) continue;
            ggml_cgraph * g = ggml_new_graph(gc.get()); ggml_build_forward_expand(g, m);
            ggml_backend_t both[2] = { npu.get(), cpu.get() }; ggml_backend_sched_ptr s(ggml_backend_sched_new(both, nullptr, 2, 64, false, true));
            ggml_backend_sched_alloc_graph(s.get(), g); ggml_backend_tensor_set(x, src.data(), 0, C * sizeof(float));
            check(ggml_backend_sched_graph_compute(s.get(), g) == GGML_STATUS_SUCCESS, type, "the graph");
            std::vector<float> got(v.n), want(v.n); ggml_backend_tensor_get(m, got.data(), 0, v.n * sizeof(float));
            const auto f = to_float(type, raw.data() + v.first * row, C * v.n);
            for (int64_t i = 0; i < v.n; i++) { double d = 0; for (int64_t k = 0; k < C; k++) d += f[i * C + k] * src[k]; want[i] = (float) d; }
            check(close_to(want, got, 0.05), type, "a multiplication with some rows");
        }
        { // rows of a cache are not rows of a weight: the NPU keeps them
            ggml_context_ptr cc(ggml_init({ 1 << 20, nullptr, true })); ggml_tensor * kv = ggml_new_tensor_2d(cc.get(), GGML_TYPE_F16, C, R);
            ggml_backend_buffer_ptr cb(ggml_backend_alloc_ctx_tensors_from_buft(cc.get(), buft));
            ggml_tensor * m = ggml_mul_mat(cc.get(), ggml_view_2d(cc.get(), kv, C, 64, kv->nb[1], 32 * kv->nb[1]), ggml_new_tensor_2d(cc.get(), GGML_TYPE_F32, C, 4));
            if (type == GGML_TYPE_F16) check(ggml_backend_dev_supports_op(dev, m), type, "the NPU no longer takes some rows of a cache");
        }
    }
    puts(fails ? "WEIGHT ROW TEST FAILED" : "WEIGHT ROW TEST PASSED");
    return fails != 0;
}
