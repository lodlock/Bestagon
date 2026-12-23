/* SPDX-License-Identifier: MIT */
/* Standalone arm64 runner for yhx_hmx_v2_skel.c (uses phone's libcdsprpc.so directly).
 * usage: yhx_hmx_v2_host <dir> [mode: lock | kat] [cycles=5] */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "yhx_hmx_v2_proto.h"

typedef struct { void *pv; size_t nLen; } remote_buf;
typedef union { remote_buf buf; uint32_t h; uint64_t h64; } remote_arg;
struct remote_rpc_control_unsigned_module { int domain; int enable; };

typedef int (*pfn_ctl)(uint32_t req, void *data, uint32_t len);
typedef int (*pfn_open)(const char *uri, uint64_t *h);
typedef int (*pfn_invoke)(uint64_t h, uint32_t sc, remote_arg *pra);
typedef int (*pfn_close)(uint64_t h);

static pfn_invoke p_invoke;

static int call_1_1(uint64_t h, uint32_t m, void *in, size_t ni, void *out, size_t no) {
    remote_arg pra[2];
    pra[0].buf.pv = in;  pra[0].buf.nLen = ni;
    pra[1].buf.pv = out; pra[1].buf.nLen = no;
    return p_invoke(h, YHV2_SCALARS_MAKE(m, 1, 1), pra);
}

static float f16_to_f32(uint16_t h) {
    uint32_t s = (h >> 15) & 1u, e = (h >> 10) & 0x1fu, m = h & 0x3ffu, f;
    if (e == 0u) {
        if (m == 0u) f = s << 31;
        else { while ((m & 0x400u) == 0u) { m <<= 1; e--; } e++; m &= 0x3ffu; f = (s << 31) | ((e + 112u) << 23) | (m << 13); }
    } else if (e == 31u) f = (s << 31) | 0x7f800000u | (m << 13);
    else f = (s << 31) | ((e + 112u) << 23) | (m << 13);
    float o; memcpy(&o, &f, 4); return o;
}

static uint32_t lcg_next(uint32_t *s) { *s = (*s * 1664525u) + 1013904223u; return *s; }

static int16_t decode_w8(const yhv2_w8a8_out *out, uint32_t m, uint32_t n) {
    /* Output tile matches row-major 4-row quads: (m >> 2)*128 + (m & 3)*32 + n. */
    uint32_t idx = (((m >> 2) & 15u) << 7) | ((m & 3u) << 5) | (n & 31u);
    return (int16_t)(uint16_t)(((uint32_t)(out->out_hi[idx] ^ 0x80u) << 8) | out->out_lo[idx]);
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *what = argc > 2 ? argv[2] : "lock";
    int cycles = argc > 3 ? atoi(argv[3]) : 5;
    setenv("ADSP_LIBRARY_PATH", dir, 1);
    setenv("DSP_LIBRARY_PATH", dir, 1);

    void *lib = dlopen("libcdsprpc.so", RTLD_NOW);
    if (!lib) { printf("FAIL no_fastrpc: %s\n", dlerror()); return 2; }
    pfn_ctl p_ctl = (pfn_ctl)dlsym(lib, "remote_session_control");
    pfn_open p_open = (pfn_open)dlsym(lib, "remote_handle64_open");
    pfn_close p_close = (pfn_close)dlsym(lib, "remote_handle64_close");
    p_invoke = (pfn_invoke)dlsym(lib, "remote_handle64_invoke");
    if (!p_ctl || !p_open || !p_close || !p_invoke) { printf("FAIL missing_syms\n"); return 2; }

    struct remote_rpc_control_unsigned_module ctl = {3, 1};
    printf("unsigned_module rc=0x%x\n", p_ctl(2, &ctl, sizeof(ctl)));
    uint64_t h = 0;
    int rc = p_open("file:///libyhx_hmx_v2.so?yhv2_skel_handle_invoke&_modver=1.0&_dom=cdsp", &h);
    printf("open rc=0x%x h=0x%" PRIx64 "\n", rc, h);
    if (rc) return 3;

    int exit_rc = 0;
    if (strcmp(what, "lock") == 0) {
        yhv2_lock_in cin = {.mode = 1u};
        yhv2_lock_out cout;
        memset(&cout, 0, sizeof(cout));
        rc = call_1_1(h, YHV2_M_LOCK_CYCLE, &cin, sizeof(cin), &cout, sizeof(cout));
        printf("CTRL(no_hmx_v2) rc=0x%x live_isa=%u insns=%u apptype=%d dcvs=%d(c=%u) hvx=%d ctx=%u lock=%d unlock=%d rel=%d hvx_off=%d destroy=%d\n",
               rc, cout.live_isa_compiled, cout.hmx_instructions_executed,
               cout.apptype_rc, cout.dcvs_v3_rc, cout.dcvs_corner_used, cout.hvx_pwr_rc,
               cout.ctx_id, cout.lock_rc, cout.unlock_rc, cout.release_rc, cout.hvx_off_rc, cout.destroy_rc);

        int ok_cycles = 0;
        for (int i = 0; i < cycles; i++) {
            yhv2_lock_in in = {.mode = 0u};
            yhv2_lock_out out;
            memset(&out, 0, sizeof(out));
            rc = call_1_1(h, YHV2_M_LOCK_CYCLE, &in, sizeof(in), &out, sizeof(out));
            int ok = (rc == 0 && out.hmx_mode_used >= 1u && out.ctx_id != 0u &&
                      out.lock_rc == 0 && out.unlock_rc == 0 && out.release_rc == 0 &&
                      out.hmx_off_rc == 0 && out.hvx_off_rc == 0 && out.hmx_instructions_executed == 0u);
            ok_cycles += ok;
            printf("CYCLE %d/%d rc=0x%x ok=%d live_isa=%u insns=%u mode=%u max=%d ctx=%u vtcm=0x%x/%u lock=%d unlock=%d rel=%d hmx_off=%d hvx_off=%d destroy=%d lock_ticks=%" PRIu64 "\n",
                   i + 1, cycles, rc, ok, out.live_isa_compiled, out.hmx_instructions_executed,
                   out.hmx_mode_used, out.hmx_v2_max_rc, out.ctx_id, out.vtcm_ptr, out.vtcm_size,
                   out.lock_rc, out.unlock_rc, out.release_rc, out.hmx_off_rc, out.hvx_off_rc, out.destroy_rc,
                   out.lock_utimer_ticks);
        }
        printf("LOCK_SUMMARY ok=%d/%d\n", ok_cycles, cycles);
        if (ok_cycles != cycles) exit_rc = 4;
    } else if (strcmp(what, "kat") == 0) {
        const uint16_t f16_cases[2][3] = {{0x3c00, 0x3c00, 0x5000}, {0x3800, 0x4200, 0x5200}};
        for (int c = 0; c < 2; c++) {
            yhv2_f16_in in = {.kind = 0u, .a_bits = f16_cases[c][0], .w_bits = f16_cases[c][1], .reps = 1000u};
            yhv2_f16_out *out = calloc(1, sizeof(*out));
            rc = call_1_1(h, YHV2_M_KAT_F16, &in, sizeof(in), out, sizeof(*out));
            int match = 0; float max_err = 0.0f; float exp_f = f16_to_f32(f16_cases[c][2]);
            for (int i = 0; i < 1024; i++) {
                if (out->out_c[i] == f16_cases[c][2]) match++;
                float e = fabsf(f16_to_f32(out->out_c[i]) - exp_f);
                if (e > max_err) max_err = e;
            }
            printf("KAT_F16_UNIF case=%d rc=0x%x used_hmx=%u mode=%u lock=%d unlock=%d rel=%d off=%d destroy=%d match=%d/1024 max_err=%.6f pcycles=%" PRIu64 " uticks=%" PRIu64 " (%.3f us)\n",
                   c, rc, out->used_hmx, out->hmx_mode_used, out->lock_rc, out->unlock_rc, out->release_rc, out->hmx_off_rc, out->destroy_rc,
                   match, max_err, out->pcycles, out->utimer_ticks, (double)out->utimer_ticks / 19.2);
            if (rc != 0 || !out->used_hmx || match != 1024) exit_rc = 5;
            free(out);
        }
        {
            const uint32_t seed = 0x12345678u;
            uint32_t st = seed;
            float A[32][32], W[32][32];
            for (int m = 0; m < 32; m++) for (int k = 0; k < 32; k++) A[m][k] = (float)((int)(lcg_next(&st) % 9u) - 4);
            for (int k = 0; k < 32; k++) for (int n = 0; n < 32; n++) W[k][n] = (float)((int)(lcg_next(&st) % 9u) - 4);
            yhv2_f16_in in = {.kind = 1u, .reps = 100u, .seed = seed};
            yhv2_f16_out *out = calloc(1, sizeof(*out));
            rc = call_1_1(h, YHV2_M_KAT_F16, &in, sizeof(in), out, sizeof(*out));
            int exact = 0, finite_ok = 1; float max_err = 0.0f; double se = 0.0, ref_e = 0.0;
            for (int m = 0; m < 32; m++) for (int n = 0; n < 32; n++) {
                float ref = 0.0f; for (int k = 0; k < 32; k++) ref += A[m][k] * W[k][n];
                float got = f16_to_f32(out->out_c[m * 32 + n]);
                if (!isfinite(got)) finite_ok = 0;
                float e = fabsf(got - ref);
                if (e == 0.0f) exact++;
                if (e > max_err) max_err = e;
                se += (double)e * (double)e; ref_e += (double)ref * (double)ref;
            }
            printf("KAT_F16_NONUNIF rc=0x%x used_hmx=%u mode=%u lock=%d unlock=%d rel=%d off=%d destroy=%d exact=%d/1024 finite=%d max_err=%.6f nmse=%.3e pcycles=%" PRIu64 " uticks=%" PRIu64 " (%.3f us)\n",
                   rc, out->used_hmx, out->hmx_mode_used, out->lock_rc, out->unlock_rc, out->release_rc, out->hmx_off_rc, out->destroy_rc,
                   exact, finite_ok, max_err, ref_e > 0 ? se / ref_e : 0.0, out->pcycles, out->utimer_ticks, (double)out->utimer_ticks / 19.2);
            if (rc != 0 || !out->used_hmx || exact != 1024 || !finite_ok) exit_rc = 5;
            free(out);
        }
        const int w8[4][2] = {{3, -5}, {100, 7}, {17, -29}, {1, 1}};
        for (int c = 0; c < 4; c++) {
            const int av = w8[c][0], wv = w8[c][1], expv = 32 * av * wv;
            yhv2_w8a8_in in = {.kind = 0u, .a_bits = (uint32_t)av, .w_bits = (uint32_t)(uint8_t)(int8_t)wv, .reps = 1000u};
            yhv2_w8a8_out *out = calloc(1, sizeof(*out));
            rc = call_1_1(h, YHV2_M_KAT_W8A8, &in, sizeof(in), out, sizeof(*out));
            int match = 0;
            for (int i = 0; i < 2048; i++) {
                int16_t v = (int16_t)(uint16_t)(((uint32_t)(out->out_hi[i] ^ 0x80u) << 8) | out->out_lo[i]);
                if ((int)v == expv) match++;
            }
            printf("KAT_W8A8_UNIF case=%d (a=%d,w=%d) rc=0x%x used_hmx=%u lock=%d unlock=%d rel=%d off=%d destroy=%d match=%d/2048 exp=%d pcycles=%" PRIu64 " uticks=%" PRIu64 " (%.3f us)\n",
                   c, av, wv, rc, out->used_hmx, out->lock_rc, out->unlock_rc, out->release_rc, out->hmx_off_rc, out->destroy_rc,
                   match, expv, out->pcycles, out->utimer_ticks, (double)out->utimer_ticks / 19.2);
            if (rc != 0 || !out->used_hmx || match != 2048) exit_rc = 6;
            free(out);
        }
        /* Non-uniform mixed-sign INT8 W8A8 (kind=1) */
        {
            const uint32_t seed = 0x2468ace1u;
            uint32_t st = seed;
            int32_t A[64][32], W[32][32];
            for (int m = 0; m < 64; m++) for (int k = 0; k < 32; k++) A[m][k] = (int32_t)(lcg_next(&st) % 64u);
            for (int k = 0; k < 32; k++) for (int n = 0; n < 32; n++) W[k][n] = (int32_t)((int)(lcg_next(&st) % 32u) - 16);
            yhv2_w8a8_in in = {.kind = 1u, .reps = 100u, .seed = seed};
            yhv2_w8a8_out *out = calloc(1, sizeof(*out));
            rc = call_1_1(h, YHV2_M_KAT_W8A8, &in, sizeof(in), out, sizeof(*out));
            int exact = 0, max_abs_err = 0, shown = 0;
            for (uint32_t m = 0; m < 64; m++) for (uint32_t n = 0; n < 32; n++) {
                int32_t ref = 0; for (int k = 0; k < 32; k++) ref += A[m][k] * W[k][n];
                int32_t got = (int32_t)decode_w8(out, m, n);
                int err = abs(got - ref);
                if (err == 0) exact++;
                else if (shown < 4) { printf("  W8_NONUNIF_DIFF m=%u n=%u got=%d ref=%d\n", m, n, got, ref); shown++; }
                if (err > max_abs_err) max_abs_err = err;
            }
            printf("KAT_W8A8_NONUNIF rc=0x%x used_hmx=%u lock=%d unlock=%d rel=%d off=%d destroy=%d exact=%d/2048 max_abs_err=%d pcycles=%" PRIu64 " uticks=%" PRIu64 " (%.3f us)\n",
                   rc, out->used_hmx, out->lock_rc, out->unlock_rc, out->release_rc, out->hmx_off_rc, out->destroy_rc,
                   exact, max_abs_err, out->pcycles, out->utimer_ticks, (double)out->utimer_ticks / 19.2);
            if (rc != 0 || !out->used_hmx || exact != 2048) exit_rc = 7;
            free(out);
        }
        /* Boundary & lane-ordering INT8 W8A8 (kind=2) */
        {
            int32_t A[64][32], W[32][32];
            memset(A, 0, sizeof(A));
            for (uint32_t m = 0; m < 64; m++) A[m][m & 31u] = (m < 32u) ? 255 : 1;
            for (uint32_t k = 0; k < 32; k++) for (uint32_t n = 0; n < 32; n++) {
                int32_t v = ((k + n) & 1u) ? -128 : 127;
                if (((k * 3u + n) & 7u) == 0u) v = 0;
                else if (((k + n * 5u) & 7u) == 3u) v = -1;
                else if (((k * 7u + n) & 7u) == 5u) v = 1;
                W[k][n] = v;
            }
            yhv2_w8a8_in in = {.kind = 2u, .reps = 100u};
            yhv2_w8a8_out *out = calloc(1, sizeof(*out));
            rc = call_1_1(h, YHV2_M_KAT_W8A8, &in, sizeof(in), out, sizeof(*out));
            int exact = 0, max_abs_err = 0, shown = 0;
            for (uint32_t m = 0; m < 64; m++) for (uint32_t n = 0; n < 32; n++) {
                int32_t ref = 0; for (int k = 0; k < 32; k++) ref += A[m][k] * W[k][n];
                int32_t got = (int32_t)decode_w8(out, m, n);
                int err = abs(got - ref);
                if (err == 0) exact++;
                else if (shown < 4) { printf("  W8_BOUND_DIFF m=%u n=%u got=%d ref=%d\n", m, n, got, ref); shown++; }
                if (err > max_abs_err) max_abs_err = err;
            }
            printf("KAT_W8A8_BOUND rc=0x%x used_hmx=%u lock=%d unlock=%d rel=%d off=%d destroy=%d exact=%d/2048 max_abs_err=%d pcycles=%" PRIu64 " uticks=%" PRIu64 " (%.3f us)\n",
                   rc, out->used_hmx, out->lock_rc, out->unlock_rc, out->release_rc, out->hmx_off_rc, out->destroy_rc,
                   exact, max_abs_err, out->pcycles, out->utimer_ticks, (double)out->utimer_ticks / 19.2);
            if (rc != 0 || !out->used_hmx || exact != 2048) exit_rc = 8;
            free(out);
        }
    }
    printf("close rc=0x%x\n", p_close(h));
    return exit_rc;
}
