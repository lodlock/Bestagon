/* SPDX-License-Identifier: MIT
 * Hand-written equivalent of the header QAIC generates from ggml-hexagon's htp/htp_iface.idl (MIT), for
 * building without the Hexagon SDK. Method numbers and argument packing are documented in
 * htp_iface_skel_open.c, which implements the DSP side. */
#ifndef _HTP_IFACE_H
#define _HTP_IFACE_H
#include <stdint.h>
#include "AEEStdDef.h"
#include "remote.h"
#ifdef __cplusplus
extern "C" {
#endif
#ifndef YHX_HAVE_IDL_INTS
#define YHX_HAVE_IDL_INTS
#ifdef YHX_OPEN_HOST
/* Matches legacy QAIC IDL typedefs (unsigned int / unsigned long long) used by ggml-hexagon.cpp
 * on LP64 hosts (e.g. Android arm64), without altering the DSP-side ILP32 typedefs. */
typedef unsigned int uint32;
typedef unsigned long long uint64;
#else
typedef uint32_t uint32;
typedef uint64_t uint64;
#endif
#endif
typedef struct htp_iface_pmu_conf {
    uint32 events[8];
} htp_iface_pmu_conf;
int htp_iface_open(const char *uri, remote_handle64 *h);
int htp_iface_close(remote_handle64 h);
AEEResult htp_iface_start(remote_handle64 _h, uint32 sess_id, uint64 dsp_queue_id, uint32 n_hvx, uint32 n_hmx,
                          uint64 vtcm_size, uint64 max_vmem, uint32 power_mode);
AEEResult htp_iface_stop(remote_handle64 _h);
AEEResult htp_iface_mmap(remote_handle64 _h, uint32 fd, uint64 size);
AEEResult htp_iface_munmap(remote_handle64 _h, uint32 fd);
AEEResult htp_iface_profiler(remote_handle64 _h, uint32 mode, const htp_iface_pmu_conf *pmu);
AEEResult htp_iface_etm(remote_handle64 _h, uint32 enable);
AEEResult htp_iface_hwinfo(remote_handle64 _h, uint32 *n_threads, uint32 *n_hvx, uint32 *n_hmx, uint64 *vtcm_size);
#ifdef YHX_HMX_ATTEST
AEEResult htp_iface_yhx_attest(remote_handle64 _h, void *snap_out, uint32 snap_bytes);
#endif
#ifndef htp_iface_URI
#define htp_iface_URI "file:///libhtp_iface_skel.so?htp_iface_skel_handle_invoke&_modver=1.0"
#endif
#ifdef __cplusplus
}
#endif
#endif
