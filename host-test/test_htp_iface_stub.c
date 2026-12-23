/* SPDX-License-Identifier: MIT
 * Desktop unit test for shim/htp_iface_stub_open.c round-tripped through shim/htp_iface_skel_open.c
 * using a mock remote_handle64_{open,close,invoke} transport. Synthetic inputs only; no DSP or SDK. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "AEEStdErr.h"
#include "htp_iface.h"

/* Declared in shim/htp_iface_skel_open.c */
int htp_iface_skel_handle_invoke(remote_handle64 h, uint32_t sc, remote_arg *pra);

/* ---- Mock state captured on both transport and skel sides ---- */
static int g_checks = 0;
static int g_open_calls = 0;
static int g_close_calls = 0;
static int g_invoke_calls = 0;
static int g_force_err = 0;
static char g_last_uri[256];
static uint32_t g_last_sc = 0;
static size_t g_last_nlen = 0;
static uint8_t g_last_in[64];
static remote_handle64 g_last_h = 0;
static int g_skel_closed = 0;

static struct {
    int calls;
    uint32 sess_id;
    uint64 queue_id;
    uint32 n_hvx, n_hmx;
    uint64 vtcm, max_vmem;
    uint32 power_mode;
} g_start;

static int g_stop_calls = 0;
static struct { int calls; uint32 fd; uint64 size; } g_mmap;
static struct { int calls; uint32 fd; } g_munmap;
static struct { int calls; uint32 mode; htp_iface_pmu_conf pmu; } g_prof;
static struct { int calls; uint32 enable; } g_etm;
static int g_hwinfo_calls = 0;

#define CHECK(cond) do {                                                                 \
    g_checks++;                                                                          \
    if (!(cond)) {                                                                       \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                  \
        return 1;                                                                        \
    }                                                                                    \
} while (0)

/* ---- Mock DSP implementation called by htp_iface_skel_open.c ---- */
static const remote_handle64 MOCK_HANDLE = 0x1122334455667788ULL;

int htp_iface_skel_open_fn(const char *uri, remote_handle64 *h) {
    if (!uri || !h) return AEE_EBADPARM;
    *h = MOCK_HANDLE;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}

/* Note: skel calls htp_iface_* symbols of the same names as the stub. We compile skel with
 * -Dhtp_iface_open=skel_htp_iface_open ... so stub and skel coexist in one test binary. */
int skel_htp_iface_open(const char *uri, remote_handle64 *h) {
    return htp_iface_skel_open_fn(uri, h);
}
int skel_htp_iface_close(remote_handle64 h) {
    assert(h == MOCK_HANDLE);
    g_skel_closed++;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_start(remote_handle64 h, uint32 sess_id, uint64 dsp_queue_id, uint32 n_hvx, uint32 n_hmx,
                               uint64 vtcm_size, uint64 max_vmem, uint32 power_mode) {
    assert(h == MOCK_HANDLE);
    g_start.calls++;
    g_start.sess_id = sess_id;
    g_start.queue_id = dsp_queue_id;
    g_start.n_hvx = n_hvx;
    g_start.n_hmx = n_hmx;
    g_start.vtcm = vtcm_size;
    g_start.max_vmem = max_vmem;
    g_start.power_mode = power_mode;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_stop(remote_handle64 h) {
    assert(h == MOCK_HANDLE);
    g_stop_calls++;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_mmap(remote_handle64 h, uint32 fd, uint64 size) {
    assert(h == MOCK_HANDLE);
    g_mmap.calls++;
    g_mmap.fd = fd;
    g_mmap.size = size;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_munmap(remote_handle64 h, uint32 fd) {
    assert(h == MOCK_HANDLE);
    g_munmap.calls++;
    g_munmap.fd = fd;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_profiler(remote_handle64 h, uint32 mode, const htp_iface_pmu_conf *pmu) {
    assert(h == MOCK_HANDLE);
    g_prof.calls++;
    g_prof.mode = mode;
    g_prof.pmu = *pmu;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_etm(remote_handle64 h, uint32 enable) {
    assert(h == MOCK_HANDLE);
    g_etm.calls++;
    g_etm.enable = enable;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}
AEEResult skel_htp_iface_hwinfo(remote_handle64 h, uint32 *n_threads, uint32 *n_hvx, uint32 *n_hmx, uint64 *vtcm_size) {
    assert(h == MOCK_HANDLE);
    g_hwinfo_calls++;
    *n_threads = 10;
    *n_hvx = 8;
    *n_hmx = 0;
    *vtcm_size = 0x0000000100800000ULL;
    return g_force_err ? g_force_err : AEE_SUCCESS;
}

/* ---- Mock FastRPC transport called by htp_iface_stub_open.c ---- */
int remote_handle64_open(const char *name, remote_handle64 *ph) {
    g_open_calls++;
    if (!name || !ph) return AEE_EBADPARM;
    snprintf(g_last_uri, sizeof(g_last_uri), "%s", name);
    /* Exercise skel method 0 (open) wire format too */
    uint32_t ulen = (uint32_t)strlen(name) + 1;
    remote_arg pra[3];
    memset(pra, 0, sizeof(pra));
    pra[0].buf.pv = &ulen;
    pra[0].buf.nLen = sizeof(ulen);
    pra[1].buf.pv = (void *)name;
    pra[1].buf.nLen = ulen;
    int rc = htp_iface_skel_handle_invoke(0, REMOTE_SCALARS_MAKEX(0, 0, 2, 0, 0, 1), pra);
    if (rc == AEE_SUCCESS) *ph = pra[2].h64;
    return rc;
}

int remote_handle64_close(remote_handle64 h) {
    g_close_calls++;
    g_last_h = h;
    remote_arg pra[1];
    memset(pra, 0, sizeof(pra));
    pra[0].h64 = h;
    return htp_iface_skel_handle_invoke(h, REMOTE_SCALARS_MAKEX(0, 1, 0, 0, 1, 0), pra);
}

int remote_handle64_invoke(remote_handle64 h, uint32_t sc, remote_arg *pra) {
    g_invoke_calls++;
    g_last_h = h;
    g_last_sc = sc;
    g_last_nlen = (REMOTE_SCALARS_INBUFS(sc) > 0 || REMOTE_SCALARS_OUTBUFS(sc) > 0) ? pra[0].buf.nLen : 0;
    memset(g_last_in, 0xaa, sizeof(g_last_in));
    if (REMOTE_SCALARS_INBUFS(sc) > 0 && pra[0].buf.nLen <= sizeof(g_last_in)) {
        memcpy(g_last_in, pra[0].buf.pv, pra[0].buf.nLen);
    }
    return htp_iface_skel_handle_invoke(h, sc, pra);
}

int main(void) {
    remote_handle64 h = 0;

    /* NULL argument guards */
    CHECK(htp_iface_open(NULL, &h) == AEE_EBADPARM);
    CHECK(htp_iface_open("file:///x", NULL) == AEE_EBADPARM);
    CHECK(htp_iface_profiler(MOCK_HANDLE, 1, NULL) == AEE_EBADPARM);
    {
        uint32 nt = 99, nh = 88, nm = 77; uint64 vt = 66;
        CHECK(htp_iface_hwinfo(MOCK_HANDLE, NULL, &nh, &nm, &vt) == AEE_EBADPARM);
        CHECK(htp_iface_hwinfo(MOCK_HANDLE, &nt, NULL, &nm, &vt) == AEE_EBADPARM);
        CHECK(htp_iface_hwinfo(MOCK_HANDLE, &nt, &nh, NULL, &vt) == AEE_EBADPARM);
        CHECK(htp_iface_hwinfo(MOCK_HANDLE, &nt, &nh, &nm, NULL) == AEE_EBADPARM);
    }
    CHECK(g_open_calls == 0 && g_invoke_calls == 0);

    /* Method 0: open */
    const char *uri = "file:///libggml-htp-v81.so?htp_iface_skel_handle_invoke&_modver=1.0&_dom=cdsp";
    CHECK(htp_iface_open(uri, &h) == AEE_SUCCESS);
    CHECK(h == MOCK_HANDLE && g_open_calls == 1 && strcmp(g_last_uri, uri) == 0);

    /* Method 2: start */
    const uint64 qid = 0xfeedfacecafebabeULL;
    const uint64 vtcm = 0x0000000100800000ULL;
    const uint64 maxv = 0x0000000240000000ULL;
    CHECK(htp_iface_start(h, 7, qid, 8, 0, vtcm, maxv, 6) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD_ATTR(g_last_sc) == 0);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 2);
    CHECK(REMOTE_SCALARS_INBUFS(g_last_sc) == 1 && REMOTE_SCALARS_OUTBUFS(g_last_sc) == 0);
    CHECK(REMOTE_SCALARS_INHANDLES(g_last_sc) == 0 && REMOTE_SCALARS_OUTHANDLES(g_last_sc) == 0);
    CHECK(g_last_nlen == 44);
    CHECK(g_last_in[4] == 0 && g_last_in[5] == 0 && g_last_in[6] == 0 && g_last_in[7] == 0);
    CHECK(g_start.calls == 1 && g_start.sess_id == 7 && g_start.queue_id == qid);
    CHECK(g_start.n_hvx == 8 && g_start.n_hmx == 0 && g_start.vtcm == vtcm && g_start.max_vmem == maxv && g_start.power_mode == 6);

    /* Method 3: stop */
    CHECK(htp_iface_stop(h) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 3 && g_last_sc == REMOTE_SCALARS_MAKEX(0, 3, 0, 0, 0, 0));
    CHECK(g_stop_calls == 1);

    /* Method 4: mmap */
    CHECK(htp_iface_mmap(h, 42, 0x0000000312345678ULL) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 4 && g_last_nlen == 16);
    CHECK(g_last_in[4] == 0 && g_last_in[5] == 0 && g_last_in[6] == 0 && g_last_in[7] == 0);
    CHECK(g_mmap.calls == 1 && g_mmap.fd == 42 && g_mmap.size == 0x0000000312345678ULL);

    /* Method 5: munmap */
    CHECK(htp_iface_munmap(h, 42) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 5 && g_last_nlen == 4);
    CHECK(g_munmap.calls == 1 && g_munmap.fd == 42);

    /* Method 6: profiler */
    htp_iface_pmu_conf pmu = {{ 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88 }};
    CHECK(htp_iface_profiler(h, 2, &pmu) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 6 && g_last_nlen == 36);
    CHECK(g_prof.calls == 1 && g_prof.mode == 2);
    CHECK(memcmp(g_prof.pmu.events, pmu.events, sizeof(pmu.events)) == 0);

    /* Method 7: etm */
    CHECK(htp_iface_etm(h, 1) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 7 && g_last_nlen == 4);
    CHECK(g_etm.calls == 1 && g_etm.enable == 1);

    /* Method 8: hwinfo */
    uint32 nt = 0, nh = 0, nm = 0;
    uint64 vt = 0;
    CHECK(htp_iface_hwinfo(h, &nt, &nh, &nm, &vt) == AEE_SUCCESS);
    CHECK(REMOTE_SCALARS_METHOD(g_last_sc) == 8);
    CHECK(REMOTE_SCALARS_INBUFS(g_last_sc) == 0 && REMOTE_SCALARS_OUTBUFS(g_last_sc) == 1);
    CHECK(g_last_nlen == 24 && g_hwinfo_calls == 1);
    CHECK(nt == 10 && nh == 8 && nm == 0 && vt == 0x0000000100800000ULL);

    /* Error propagation & hwinfo does not clobber outputs on failure */
    g_force_err = AEE_EFAILED;
    nt = 111; nh = 222; nm = 333; vt = 444;
    CHECK(htp_iface_hwinfo(h, &nt, &nh, &nm, &vt) == AEE_EFAILED);
    CHECK(nt == 111 && nh == 222 && nm == 333 && vt == 444);
    CHECK(htp_iface_start(h, 1, 2, 3, 4, 5, 6, 7) == AEE_EFAILED);
    CHECK(htp_iface_stop(h) == AEE_EFAILED);
    CHECK(htp_iface_mmap(h, 1, 2) == AEE_EFAILED);
    CHECK(htp_iface_munmap(h, 1) == AEE_EFAILED);
    CHECK(htp_iface_profiler(h, 1, &pmu) == AEE_EFAILED);
    CHECK(htp_iface_etm(h, 1) == AEE_EFAILED);
    g_force_err = 0;

    /* Method 1: close */
    CHECK(htp_iface_close(h) == AEE_SUCCESS);
    CHECK(g_close_calls == 1 && g_skel_closed == 1 && g_last_h == MOCK_HANDLE);

    printf("test_htp_iface_stub: PASS (%d checks)\n", g_checks);
    return 0;
}
