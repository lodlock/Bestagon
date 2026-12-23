/* SPDX-License-Identifier: MIT
 * Fake libcdsprpc.so for desktop unit testing of patched htp-drv.cpp (YHX_OPEN_HOST=1).
 * Built in three variants via compile-time macros:
 *   -DFAKE_MISSING_REQUIRED : omits dspqueue_create (required), keeps dspqueue_read_noblock (optional)
 *   -DFAKE_MINIMAL          : all required symbols, omits rpcmem_alloc2 / dspqueue_read_noblock / remote_system_request
 *   (default)               : all required and optional symbols
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "AEEStdErr.h"
#include "dspqueue.h"
#include "remote.h"
#include "rpcmem.h"

#define EXPORT __attribute__((visibility("default")))

/* Counters exported for test verification */
EXPORT int fake_alloc_calls = 0;
EXPORT int fake_alloc2_calls = 0;
EXPORT int fake_free_calls = 0;
EXPORT int fake_read_calls = 0;
EXPORT int fake_read_noblock_calls = 0;
EXPORT int fake_open_calls = 0;
EXPORT int fake_close_calls = 0;
EXPORT int fake_invoke_calls = 0;
EXPORT int fake_mmap_calls = 0;
EXPORT int fake_munmap_calls = 0;
EXPORT int fake_queue_create_calls = 0;
EXPORT int fake_queue_close_calls = 0;
EXPORT int fake_sysreq_calls = 0;
EXPORT int fake_force_err = 0;

static void *g_fake_mem_ptr = NULL;
static const int g_fake_fd = 17;
static const remote_handle64 g_fake_handle = 0x0102030405060708ULL;
static const uint64_t g_fake_queue_id = 0xabcdef0123456789ULL;

EXPORT void *rpcmem_alloc(int heapid, uint32_t flags, int size) {
    (void) heapid; (void) flags;
    fake_alloc_calls++;
    g_fake_mem_ptr = malloc((size_t) (size > 0 ? size : 1));
    return g_fake_mem_ptr;
}

#if !defined(FAKE_MINIMAL) && !defined(FAKE_MISSING_REQUIRED)
EXPORT void *rpcmem_alloc2(int heapid, uint32_t flags, size_t size) {
    (void) heapid; (void) flags;
    fake_alloc2_calls++;
    g_fake_mem_ptr = malloc(size > 0 ? size : 1);
    return g_fake_mem_ptr;
}
#endif

EXPORT void rpcmem_free(void *po) {
    fake_free_calls++;
    free(po);
    if (po == g_fake_mem_ptr) g_fake_mem_ptr = NULL;
}

EXPORT int rpcmem_to_fd(void *po) {
    return po ? g_fake_fd : -1;
}

EXPORT int fastrpc_mmap(int domain, int fd, void *addr, int offset, size_t length, enum fastrpc_map_flags flags) {
    (void) domain; (void) fd; (void) addr; (void) offset; (void) length; (void) flags;
    fake_mmap_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT int fastrpc_munmap(int domain, int fd, void *addr, size_t length) {
    (void) domain; (void) fd; (void) addr; (void) length;
    fake_munmap_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

#if !defined(FAKE_MISSING_REQUIRED)
EXPORT AEEResult dspqueue_create(int domain, uint32_t flags, uint32_t req_q, uint32_t rsp_q,
                                 dspqueue_callback_t pkt_cb, dspqueue_callback_t err_cb,
                                 void *ctx, dspqueue_t *queue) {
    (void) domain; (void) flags; (void) req_q; (void) rsp_q; (void) pkt_cb; (void) err_cb; (void) ctx;
    fake_queue_create_calls++;
    if (!queue) return AEE_EBADPARM;
    *queue = (dspqueue_t) (uintptr_t) 0x55aa;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}
#endif

EXPORT AEEResult dspqueue_close(dspqueue_t queue) {
    (void) queue;
    fake_queue_close_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT AEEResult dspqueue_export(dspqueue_t queue, uint64_t *queue_id) {
    (void) queue;
    if (!queue_id) return AEE_EBADPARM;
    *queue_id = g_fake_queue_id;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT AEEResult dspqueue_write(dspqueue_t q, uint32_t flags, uint32_t nbuf, struct dspqueue_buffer *bufs,
                                uint32_t mlen, const uint8_t *msg, uint32_t timeout_us) {
    (void) q; (void) flags; (void) nbuf; (void) bufs; (void) mlen; (void) msg; (void) timeout_us;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT AEEResult dspqueue_read(dspqueue_t q, uint32_t *flags, uint32_t maxb, uint32_t *nbuf,
                               struct dspqueue_buffer *bufs, uint32_t maxm, uint32_t *mlen,
                               uint8_t *msg, uint32_t timeout_us) {
    (void) q; (void) flags; (void) maxb; (void) nbuf; (void) bufs; (void) maxm; (void) mlen; (void) msg; (void) timeout_us;
    fake_read_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

#if !defined(FAKE_MINIMAL)
EXPORT AEEResult dspqueue_read_noblock(dspqueue_t q, uint32_t *flags, uint32_t maxb, uint32_t *nbuf,
                                       struct dspqueue_buffer *bufs, uint32_t maxm, uint32_t *mlen,
                                       uint8_t *msg) {
    (void) q; (void) flags; (void) maxb; (void) nbuf; (void) bufs; (void) maxm; (void) mlen; (void) msg;
    fake_read_noblock_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}
#endif

EXPORT int remote_handle64_open(const char *name, remote_handle64 *ph) {
    (void) name;
    fake_open_calls++;
    if (!ph) return AEE_EBADPARM;
    if (fake_force_err) return fake_force_err;
    *ph = g_fake_handle;
    return AEE_SUCCESS;
}

EXPORT int remote_handle64_invoke(remote_handle64 h, uint32_t sc, remote_arg *pra) {
    (void) h;
    fake_invoke_calls++;
    if (fake_force_err) return fake_force_err;
    /* Minimal synthetic answer for hwinfo (method 8) */
    if (REMOTE_SCALARS_METHOD(sc) == 8 && REMOTE_SCALARS_OUTBUFS(sc) == 1 && pra && pra[0].buf.nLen >= 24) {
        uint8_t *o = (uint8_t *) pra[0].buf.pv;
        uint32_t nt = 10, nh = 8, nm = 0;
        uint64_t vt = 8ULL * 1024 * 1024;
        memset(o, 0, 24);
        memcpy(o + 0, &nt, 4);
        memcpy(o + 4, &nh, 4);
        memcpy(o + 8, &nm, 4);
        memcpy(o + 16, &vt, 8);
    }
    return AEE_SUCCESS;
}

EXPORT int remote_handle64_close(remote_handle64 h) {
    (void) h;
    fake_close_calls++;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT int remote_handle_control(uint32_t req, void *data, uint32_t datalen) {
    if (req == DSPRPC_GET_DSP_INFO && data && datalen == sizeof(struct remote_dsp_capability)) {
        struct remote_dsp_capability *cap = (struct remote_dsp_capability *) data;
        if (cap->attribute_ID == ARCH_VER) {
            cap->capability = 0x81; /* BCD v81 */
            return fake_force_err ? fake_force_err : AEE_SUCCESS;
        }
    }
    return AEE_EUNSUPPORTEDAPI;
}

EXPORT int remote_handle64_control(remote_handle64 h, uint32_t req, void *data, uint32_t datalen) {
    (void) h; (void) req; (void) data; (void) datalen;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

EXPORT int remote_session_control(uint32_t req, void *data, uint32_t datalen) {
    (void) req; (void) data; (void) datalen;
    return fake_force_err ? fake_force_err : AEE_SUCCESS;
}

#if !defined(FAKE_MINIMAL) && !defined(FAKE_MISSING_REQUIRED)
EXPORT int remote_system_request(system_req_payload *req) {
    fake_sysreq_calls++;
    if (!req) return AEE_EBADPARM;
    if (fake_force_err) return fake_force_err;
    if (req->id == FASTRPC_GET_DOMAINS) {
        req->sys.num_domains = 1;
        if (req->sys.domains && req->sys.max_domains >= 1) {
            memset(&req->sys.domains[0], 0, sizeof(req->sys.domains[0]));
            req->sys.domains[0].id = CDSP_DOMAIN_ID;
            req->sys.domains[0].instance_id = 0;
            req->sys.domains[0].type = FASTRPC_NSP;
            req->sys.domains[0].status = 1;
            strcpy(req->sys.domains[0].name, CDSP_DOMAIN_NAME);
        }
        return AEE_SUCCESS;
    }
    return AEE_EUNSUPPORTEDAPI;
}
#endif
