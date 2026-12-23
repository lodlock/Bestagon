/* SPDX-License-Identifier: MIT
 *
 * DSP-side FastRPC entry for ggml-hexagon's htp_iface, written by hand for the SDK-free build. It accepts
 * the same messages as the skel QAIC 01.00.51 generates from htp/htp_iface.idl, so the host stub (QAIC
 * output, or the hand-written htp_iface_stub_open.c) talks to it unchanged:
 *
 *   method  call        in buffers                                   out buffers / handles
 *   0       open        [0] = u32 uri length, [1] = uri (NUL-ended)  1 out handle (h64)
 *   1       close       -                                            1 in handle (h64)
 *   2       start       [0] 44 B: sess_id@0 u32, dsp_queue_id@8 u64, n_hvx@16 u32, n_hmx@20 u32,
 *                               vtcm_size@24 u64, max_vmem@32 u64, power_mode@40 u32
 *   3       stop        -
 *   4       mmap        [0] 16 B: fd@0 u32, size@8 u64
 *   5       munmap      [0] 4 B: fd@0 u32
 *   6       profiler    [0] 36 B: mode@0 u32, pmu events@4 (8 x u32)
 *   7       etm         [0] 4 B: enable@0 u32
 *   8       hwinfo      -                                            [0] 24 B: n_threads@0, n_hvx@4,
 *                                                                        n_hmx@8 (u32), vtcm_size@16 u64
 *
 * The scalars word layout is quic/fastrpc's (BSD-3-Clause) REMOTE_SCALARS_* macros in remote.h.
 */
#include <stdint.h>
#include <string.h>
#include "AEEStdErr.h"
#include "htp_iface.h"
#include "yhx_td_trace.h"

#define EXPORT __attribute__((visibility("default")))

static inline uint32_t ld32(const void *p, unsigned off) { uint32_t v; memcpy(&v, (const uint8_t *)p + off, 4); return v; }
static inline uint64_t ld64(const void *p, unsigned off) { uint64_t v; memcpy(&v, (const uint8_t *)p + off, 8); return v; }

static int need(uint32_t sc, unsigned in, unsigned out, unsigned hin, unsigned hout) {
    return REMOTE_SCALARS_INBUFS(sc) == in && REMOTE_SCALARS_OUTBUFS(sc) == out && REMOTE_SCALARS_INHANDLES(sc) == hin &&
           REMOTE_SCALARS_OUTHANDLES(sc) == hout;
}

EXPORT int htp_iface_skel_handle_invoke(remote_handle64 h, uint32_t sc, remote_arg *pra) {
    switch (REMOTE_SCALARS_METHOD(sc)) {
    case 0: {
        if (!need(sc, 2, 0, 0, 1) || pra[0].buf.nLen < 4) return AEE_EBADPARM;
        uint32_t len = ld32(pra[0].buf.pv, 0);
        const char *uri = (const char *)pra[1].buf.pv;
        if (len == 0 || pra[1].buf.nLen < len || uri[len - 1] != 0) return AEE_EBADPARM;
        remote_handle64 out = 0;
        int err = htp_iface_open(uri, &out);
        if (err == 0) pra[2].h64 = out;
        return err;
    }
    case 1:
        if (!need(sc, 0, 0, 1, 0)) return AEE_EBADPARM;
        return htp_iface_close(pra[0].h64);
    case 2: {
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 44) return AEE_EBADPARM;
        const void *p = pra[0].buf.pv;
        return htp_iface_start(h, ld32(p, 0), ld64(p, 8), ld32(p, 16), ld32(p, 20), ld64(p, 24), ld64(p, 32), ld32(p, 40));
    }
    case 3:
        if (!need(sc, 0, 0, 0, 0)) return AEE_EBADPARM;
        return htp_iface_stop(h);
    case 4:
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 16) return AEE_EBADPARM;
        return htp_iface_mmap(h, ld32(pra[0].buf.pv, 0), ld64(pra[0].buf.pv, 8));
    case 5:
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 4) return AEE_EBADPARM;
        return htp_iface_munmap(h, ld32(pra[0].buf.pv, 0));
    case 6: {
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 36) return AEE_EBADPARM;
        htp_iface_pmu_conf pmu;
        memcpy(&pmu, (const uint8_t *)pra[0].buf.pv + 4, sizeof(pmu));
        return htp_iface_profiler(h, ld32(pra[0].buf.pv, 0), &pmu);
    }
    case 7:
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 4) return AEE_EBADPARM;
        return htp_iface_etm(h, ld32(pra[0].buf.pv, 0));
    case 8: {
        if (!need(sc, 0, 1, 0, 0) || pra[0].buf.nLen < 24) return AEE_EBADPARM;
        uint32 nt = 0, nh = 0, nm = 0;
        uint64 vt = 0;
        int err = htp_iface_hwinfo(h, &nt, &nh, &nm, &vt);
        uint8_t *o = pra[0].buf.pv;
        memcpy(o + 0, &nt, 4);
        memcpy(o + 4, &nh, 4);
        memcpy(o + 8, &nm, 4);
        memset(o + 12, 0, 4);
        memcpy(o + 16, &vt, 8);
        return err;
    }
#ifdef YHX_HMX_ATTEST
    case 9: {
        if (!need(sc, 0, 1, 0, 0) || pra[0].buf.nLen < 320) return AEE_EBADPARM;
        return htp_iface_yhx_attest(h, pra[0].buf.pv, (uint32) pra[0].buf.nLen);
    }
#endif
#ifdef YHX_TD_TRACE
    case 10:
        if (!need(sc, 1, 0, 0, 0) || pra[0].buf.nLen < 8) return AEE_EBADPARM;
        return yhx_td_map(ld32(pra[0].buf.pv, 0), ld32(pra[0].buf.pv, 4));
#endif
    }
    return AEE_EUNSUPPORTED;
}
