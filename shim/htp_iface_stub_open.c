/* SPDX-License-Identifier: MIT
 *
 * Host-side FastRPC stub for ggml-hexagon's htp_iface (htp/htp_iface.idl, MIT), written by hand for the
 * opt-in SDK-free host build (YHX_OPEN_HOST=1). Companion to shim/include/htp_iface.h and
 * shim/htp_iface_skel_open.c.
 *
 * Independently verified against:
 *   - ggml-hexagon htp/htp_iface.idl (MIT)
 *   - qualcomm/fastrpc cee3789f0dad7238908acf3c6fded7d17a71ba6a inc/remote.h, AEEStdDef.h, AEEStdErr.h
 *     (BSD-3-Clause)
 *   - qualcomm/QAIC a66a0019fb488abae955bbc9b3a9de3dc15962d0 src/Language/SO/ToCStub.hs,
 *     src/Language/Slim/Serialize.hs and src/Language/Slim/Alignment.hs (BSD-3-Clause-Clear)
 *
 * No Hexagon SDK header, tool, or generated file is used.
 *
 * Wire contract (little-endian, natural field alignment, no trailing round-up):
 *   method  call        scalars (attr,mid,in,out,hin,hout)   buffers
 *   0       open        handled by remote_handle64_open()
 *   1       close       handled by remote_handle64_close()
 *   2       start       (0, 2, 1, 0, 0, 0)                   in[0] 44 B: sess_id@0 u32, pad@4 4B,
 *                                                              dsp_queue_id@8 u64, n_hvx@16 u32,
 *                                                              n_hmx@20 u32, vtcm_size@24 u64,
 *                                                              max_vmem@32 u64, power_mode@40 u32
 *   3       stop        (0, 3, 0, 0, 0, 0)                   none
 *   4       mmap        (0, 4, 1, 0, 0, 0)                   in[0] 16 B: fd@0 u32, pad@4 4B, size@8 u64
 *   5       munmap      (0, 5, 1, 0, 0, 0)                   in[0] 4 B:  fd@0 u32
 *   6       profiler    (0, 6, 1, 0, 0, 0)                   in[0] 36 B: mode@0 u32, pmu.events@4 (8 x u32)
 *   7       etm         (0, 7, 1, 0, 0, 0)                   in[0] 4 B:  enable@0 u32
 *   8       hwinfo      (0, 8, 0, 1, 0, 0)                   out[0] 24 B: n_threads@0 u32, n_hvx@4 u32,
 *                                                              n_hmx@8 u32, pad@12 4B, vtcm_size@16 u64
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "AEEStdErr.h"
#include "htp_iface.h"

#define HTP_METHOD_START    2u
#define HTP_METHOD_STOP     3u
#define HTP_METHOD_MMAP     4u
#define HTP_METHOD_MUNMAP   5u
#define HTP_METHOD_PROFILER 6u
#define HTP_METHOD_ETM      7u
#define HTP_METHOD_HWINFO     8u
#ifdef YHX_HMX_ATTEST
#define HTP_METHOD_YHX_ATTEST 9u
#endif

static inline void st32(void *p, size_t off, uint32_t v) {
    memcpy((uint8_t *)p + off, &v, sizeof(v));
}

static inline void st64(void *p, size_t off, uint64_t v) {
    memcpy((uint8_t *)p + off, &v, sizeof(v));
}

static inline uint32_t ld32(const void *p, size_t off) {
    uint32_t v;
    memcpy(&v, (const uint8_t *)p + off, sizeof(v));
    return v;
}

static inline uint64_t ld64(const void *p, size_t off) {
    uint64_t v;
    memcpy(&v, (const uint8_t *)p + off, sizeof(v));
    return v;
}

int htp_iface_open(const char *uri, remote_handle64 *h) {
    if (!uri || !h) {
        return AEE_EBADPARM;
    }
    return remote_handle64_open(uri, h);
}

int htp_iface_close(remote_handle64 h) {
    return remote_handle64_close(h);
}

AEEResult htp_iface_start(remote_handle64 _h, uint32 sess_id, uint64 dsp_queue_id, uint32 n_hvx, uint32 n_hmx,
                          uint64 vtcm_size, uint64 max_vmem, uint32 power_mode) {
    uint8_t in[44];
    remote_arg pra[1];
    memset(in, 0, sizeof(in));
    st32(in, 0,  sess_id);
    st64(in, 8,  dsp_queue_id);
    st32(in, 16, n_hvx);
    st32(in, 20, n_hmx);
    st64(in, 24, vtcm_size);
    st64(in, 32, max_vmem);
    st32(in, 40, power_mode);
    pra[0].buf.pv   = in;
    pra[0].buf.nLen = sizeof(in);
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_START, 1, 0, 0, 0), pra);
}

AEEResult htp_iface_stop(remote_handle64 _h) {
    remote_arg pra[1];
    memset(pra, 0, sizeof(pra));
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_STOP, 0, 0, 0, 0), pra);
}

AEEResult htp_iface_mmap(remote_handle64 _h, uint32 fd, uint64 size) {
    uint8_t in[16];
    remote_arg pra[1];
    memset(in, 0, sizeof(in));
    st32(in, 0, fd);
    st64(in, 8, size);
    pra[0].buf.pv   = in;
    pra[0].buf.nLen = sizeof(in);
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_MMAP, 1, 0, 0, 0), pra);
}

AEEResult htp_iface_munmap(remote_handle64 _h, uint32 fd) {
    uint8_t in[4];
    remote_arg pra[1];
    memset(in, 0, sizeof(in));
    st32(in, 0, fd);
    pra[0].buf.pv   = in;
    pra[0].buf.nLen = sizeof(in);
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_MUNMAP, 1, 0, 0, 0), pra);
}

AEEResult htp_iface_profiler(remote_handle64 _h, uint32 mode, const htp_iface_pmu_conf *pmu) {
    uint8_t in[36];
    remote_arg pra[1];
    if (!pmu) {
        return AEE_EBADPARM;
    }
    memset(in, 0, sizeof(in));
    st32(in, 0, mode);
    for (size_t i = 0; i < 8; i++) {
        st32(in, 4 + i * 4, pmu->events[i]);
    }
    pra[0].buf.pv   = in;
    pra[0].buf.nLen = sizeof(in);
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_PROFILER, 1, 0, 0, 0), pra);
}

AEEResult htp_iface_etm(remote_handle64 _h, uint32 enable) {
    uint8_t in[4];
    remote_arg pra[1];
    memset(in, 0, sizeof(in));
    st32(in, 0, enable);
    pra[0].buf.pv   = in;
    pra[0].buf.nLen = sizeof(in);
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_ETM, 1, 0, 0, 0), pra);
}

AEEResult htp_iface_hwinfo(remote_handle64 _h, uint32 *n_threads, uint32 *n_hvx, uint32 *n_hmx, uint64 *vtcm_size) {
    uint8_t out[24];
    remote_arg pra[1];
    AEEResult err;
    if (!n_threads || !n_hvx || !n_hmx || !vtcm_size) {
        return AEE_EBADPARM;
    }
    memset(out, 0, sizeof(out));
    pra[0].buf.pv   = out;
    pra[0].buf.nLen = sizeof(out);
    err = remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_HWINFO, 0, 1, 0, 0), pra);
    if (err == AEE_SUCCESS) {
        *n_threads = ld32(out, 0);
        *n_hvx     = ld32(out, 4);
        *n_hmx     = ld32(out, 8);
        *vtcm_size = ld64(out, 16);
    }
    return err;
}

#ifdef YHX_HMX_ATTEST
AEEResult htp_iface_yhx_attest(remote_handle64 _h, void *snap_out, uint32 snap_bytes) {
    remote_arg pra[1];
    if (!snap_out || snap_bytes < 320u) {
        return AEE_EBADPARM;
    }
    memset(snap_out, 0, snap_bytes);
    pra[0].buf.pv   = snap_out;
    pra[0].buf.nLen = snap_bytes;
    return remote_handle64_invoke(_h, REMOTE_SCALARS_MAKEX(0, HTP_METHOD_YHX_ATTEST, 0, 1, 0, 0), pra);
}
#endif
