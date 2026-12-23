/*
 * SPDX-License-Identifier: MIT
 *
 * Wire protocol of the YuE2 open Hexagon probe (yhx): shared by the arm64 runner and the DSP skel.
 * Hand-written instead of QAIC output, following the FastRPC conventions of quic/fastrpc (BSD-3-Clause):
 * the scalars word packs the method index and buffer counts; for remote_handle64 interfaces method 0
 * is open and method 1 is close. The macro layout follows lightforge-hvx inc/lfhvx_proto.h (MIT).
 */
#ifndef YHX_PROTO_H
#define YHX_PROTO_H

#include <stdint.h>

#define YHX_SCALARS_MAKEX(attr, method, nin, nout, nhin, nhout)                                  \
    ((((uint32_t)(attr) & 0x7) << 29) | (((uint32_t)(method) & 0x1f) << 24) |                     \
     (((uint32_t)(nin) & 0xff) << 16) | (((uint32_t)(nout) & 0xff) << 8) |                        \
     (((uint32_t)(nhin) & 0x0f) << 4) | ((uint32_t)(nhout) & 0x0f))
#define YHX_SCALARS_MAKE(method, nin, nout) YHX_SCALARS_MAKEX(0, method, nin, nout, 0, 0)
#define YHX_SCALARS_METHOD(sc) (((sc) >> 24) & 0x1f)
#define YHX_SCALARS_INBUFS(sc) (((sc) >> 16) & 0xff)
#define YHX_SCALARS_OUTBUFS(sc) (((sc) >> 8) & 0xff)
#define YHX_SCALARS_OUTHANDLES(sc) ((sc) & 0x0f)

#define YHX_SKEL_VERSION 5

enum yhx_method {
    YHX_M_OPEN = 0,
    YHX_M_CLOSE = 1,
    YHX_M_INFO = 2,    /* out[0] = yhx_info */
    YHX_M_HMX = 3,     /* in[0] = yhx_hmx_args, out[0] = yhx_hmx_result */
    YHX_M_DMA = 4,     /* in[0] = yhx_dma_args, in[1] = src (DDR), out[0] = yhx_dma_result */
    YHX_M_THREADS = 5, /* in[0] = yhx_thr_args, out[0] = yhx_thr_result */
    YHX_M_COHERE = 6,  /* in[0] = yhx_coh_args, out[0] = yhx_coh_result */
    YHX_M_LOCKDIAG = 7, /* in[0] = yhx_ld_args, out[0] = yhx_ld_result (sdk-diag skel only) */
};

/* Which OS symbols the user-PD shell resolved (bit set = present). */
enum yhx_sym {
    YHX_SYM_CR_ATTR_INIT = 1u << 0,
    YHX_SYM_CR_ACQUIRE = 1u << 1,
    YHX_SYM_CR_VTCM_V2 = 1u << 2,
    YHX_SYM_CR_HMX_PARAM = 1u << 3,
    YHX_SYM_CR_HMX_LOCK = 1u << 4,
    YHX_SYM_CR_HMX_UNLOCK = 1u << 5,
    YHX_SYM_CR_QUERY_VTCM = 1u << 6,
    YHX_SYM_HAP_POWER_SET = 1u << 7,
    YHX_SYM_QURT_THREAD = 1u << 8,
    YHX_SYM_QURT_HVX_LOCK = 1u << 9,
    YHX_SYM_HAP_MMAP = 1u << 10,
    YHX_SYM_QURT_FUTEX = 1u << 11,
    YHX_SYM_QURT_CACHE_CLEAN = 1u << 12,
    YHX_SYM_QURT_SYSENV_HW = 1u << 13,
    YHX_SYM_CR_ACQUIRE_CACHED = 1u << 14,
    YHX_SYM_CR_RELEASE_CACHED = 1u << 15,
    YHX_SYM_CR_UPDATE_PRIO = 1u << 16,
    YHX_SYM_CR_RELEASE_CB = 1u << 17,
    YHX_SYM_CR_CACHE_MODE = 1u << 18,
    YHX_SYM_UNUSED_19 = 1u << 19, /* was HAP_mmap2: no open declaration, not used */
    YHX_SYM_HAP_MUNMAP = 1u << 20,
    YHX_SYM_QURT_SLEEP = 1u << 21,
    YHX_SYM_DSPQUEUE_IMPORT = 1u << 22,
    YHX_SYM_DSPQUEUE_CLOSE = 1u << 23,
    YHX_SYM_DSPQUEUE_PEEK = 1u << 24,
    YHX_SYM_DSPQUEUE_READ_NB = 1u << 25,
    YHX_SYM_DSPQUEUE_WRITE = 1u << 26,
    YHX_SYM_QURT_THREAD_ID = 1u << 27,   /* qurt_thread_get_id and qurt_thread_get_priority */
    YHX_SYM_HAP_FARF_PARAMS = 1u << 28,  /* HAP_setFARFRuntimeLoggingParams */
    YHX_SYM_UNUSED_29 = 1u << 29, /* was HAP_munmap2 */
    YHX_SYM_MEMALIGN = 1u << 30,
    YHX_SYM_QURT_FUTEX_WAKE = 1u << 31,
};
/* All the non-C-library symbols the open libggml-htp-v81.so imports (see README). */
#define YHX_SYM_GGML_NEEDS                                                                                          \
    (YHX_SYM_CR_ATTR_INIT | YHX_SYM_CR_ACQUIRE | YHX_SYM_CR_VTCM_V2 | YHX_SYM_CR_HMX_PARAM | YHX_SYM_CR_HMX_LOCK |    \
     YHX_SYM_CR_HMX_UNLOCK | YHX_SYM_CR_QUERY_VTCM | YHX_SYM_HAP_POWER_SET | YHX_SYM_QURT_THREAD | YHX_SYM_QURT_FUTEX | \
     YHX_SYM_QURT_SYSENV_HW | YHX_SYM_CR_ACQUIRE_CACHED | YHX_SYM_CR_RELEASE_CACHED | YHX_SYM_CR_UPDATE_PRIO |       \
     YHX_SYM_CR_RELEASE_CB | YHX_SYM_CR_CACHE_MODE | YHX_SYM_HAP_MMAP | YHX_SYM_QURT_SLEEP | YHX_SYM_DSPQUEUE_IMPORT | \
     YHX_SYM_DSPQUEUE_CLOSE | YHX_SYM_DSPQUEUE_PEEK | YHX_SYM_DSPQUEUE_READ_NB | YHX_SYM_DSPQUEUE_WRITE |              \
     YHX_SYM_QURT_THREAD_ID | YHX_SYM_HAP_FARF_PARAMS | YHX_SYM_HAP_MUNMAP | YHX_SYM_MEMALIGN | YHX_SYM_QURT_FUTEX_WAKE)

typedef struct {
    uint32_t skel_version;
    uint32_t syms;          /* yhx_sym bits */
    int32_t hvx_units;      /* qurt_hvx_get_units() (128 B contexts in bits 8..), -1 if absent */
    uint32_t vtcm_total;    /* compute_resource_query_VTCM total, 0 if absent */
    uint32_t vtcm_avail;
    uint32_t sysenv_word0;  /* first word written by qurt_sysenv_get_max_hw_threads, 0xffffffff if absent */
    uint32_t pad[2];
} yhx_info;

typedef struct {
    uint32_t power;   /* 0 = no power request; 1 = DCVS v2 turbo before HMX (tinygrad's request); 2 = as 1, then the
                         DCVS v2 release request after HMX (the two requests shim/yhx_open.c sends) */
    uint32_t a_bits;  /* every activation element: fp16 bits (kind 0) or a u8 value (kind 1) */
    uint32_t w_bits;  /* every weight element: fp16 bits (kind 0) or an s8 value in the low byte (kind 1) */
    uint32_t reps;    /* timed repetitions of the tile product */
    uint32_t kind;    /* YHX_HMX_F16: 32x32 fp16 tile, K = 32; YHX_HMX_W8A8: 64x32 output, u8 x s8, K = 32 */
    uint32_t pad[3];
} yhx_hmx_args;

enum { YHX_HMX_F16 = 0, YHX_HMX_W8A8 = 1 };

/* compute-resource calls of ggml-hexagon's vtcm_alloc / vtcm_acquire / vtcm_release, in its order */
enum {
    YHX_CR_QUERY_VTCM, YHX_CR_ATTR_INIT, YHX_CR_SERIALIZE, YHX_CR_CACHE_MODE, YHX_CR_VTCM_PARAM_V2,
    YHX_CR_RELEASE_CB, YHX_CR_HMX_PARAM, YHX_CR_GET_PTR_V2, YHX_CR_ACQUIRE_CACHED, YHX_CR_UPDATE_PRIO,
    YHX_CR_RELEASE_CACHED, YHX_CR_N
};

typedef struct {
    int32_t power_rc;     /* HAP_power_set return for the turbo request, or 0x7fffffff if not called */
    uint32_t ctx;         /* compute_resource_acquire context (0 = acquire failed) */
    uint32_t vtcm_ptr;
    uint32_t vtcm_size;
    int32_t hmx_lock_rc;  /* compute_resource_hmx_lock return, or 0x7fffffff if not called */
    uint32_t ran;         /* 1 if the HMX sequence was executed */
    uint32_t out_first;   /* kind 0: fp16 bits of out[0]; kind 1: out[0] as int16 (sign-extended) */
    uint32_t n_match;     /* output elements equal to out[0] (kind 0: of 1024, kind 1: of 2048) */
    uint64_t pcycles;     /* pcycles over reps products */
    int32_t release_rc;   /* compute_resource_release */
    int32_t power2_rc;    /* HAP_power_set return for the release request (power 2), or 0x7fffffff */
    int32_t cr_rc[YHX_CR_N]; /* return of each call above, 0x7fffffff if not reached */
    uint32_t vtcm_query_total;
    uint32_t release_cb_calls;
    int32_t thread_prio;
    uint32_t pad;
} yhx_hmx_result;

typedef struct {
    uint32_t len;   /* bytes, multiple of 128, at most 64 KiB */
    uint32_t pad[3];
} yhx_dma_args;

typedef struct {
    uint32_t ctx;
    uint32_t done;      /* 1 if the descriptor reported done */
    uint32_t mismatches;
    uint32_t polls;
    uint64_t pcycles;
} yhx_dma_result;

typedef struct {
    uint32_t nthreads;  /* 1..8 */
    uint32_t iters;
    uint32_t pad[2];
} yhx_thr_args;

typedef struct {
    int32_t created;
    int32_t joined;
    int32_t hvx_locked; /* threads whose qurt_hvx_lock(128B) returned 0 */
    uint32_t pad;
    uint64_t checksum;
    uint64_t pcycles;
} yhx_thr_result;

/* Coherence of a host buffer mapped as ggml maps its tensors (rpcmem + fastrpc_mmap(FASTRPC_MAP_FD) on the host,
 * HAP_mmap on the DSP), and of the ranged cache maintenance in shim/include/yhx_cache.h that replaces ggml's
 * whole-cache flush. The mapping stays open between calls so DSP cache lines can go stale. */
enum {
    YHX_COH_MAP = 1, YHX_COH_READ = 2, YHX_COH_WRITE = 3, YHX_COH_UNMAP = 4,
    YHX_COH_DMA_READ = 5,  /* bypass DMA buffer -> VTCM, compared in VTCM; no cache maintenance */
    YHX_COH_DMA_WRITE = 6, /* pattern in VTCM, bypass DMA VTCM -> buffer; no cache maintenance */
    YHX_COH_CLEAN = 7      /* yhx_clean_inv_range + sync only: leaves no line of the buffer in the caches */
};
#define YHX_COH_MAINTAIN 1u /* READ: yhx_clean_inv_range + sync first; WRITE: yhx_clean_inv_range + sync after */
#define YHX_COH_STRIDED 2u /* DMA_*: 256-byte rows, 2 KiB apart (the shape of a KV access), else contiguous */
#define YHX_COH_BUSY 4u    /* DMA_*: four other threads load and store cached memory of their own meanwhile */
typedef struct {
    int32_t fd;
    uint32_t len;    /* bytes, multiple of 4 */
    uint32_t op;     /* YHX_COH_* */
    uint32_t seed;   /* word i of the buffer is yhx_coh_word(i, seed) */
    uint32_t flags;  /* YHX_COH_* flags */
    uint32_t win_off; /* READ, WRITE, CLEAN: only bytes [win_off, win_off + win_len) when win_len != 0 (word index */
    uint32_t win_len; /* stays the buffer's, so the pattern is the same); DMA_* always cover the whole buffer */
    uint32_t pad;
} yhx_coh_args;

typedef struct {
    uint32_t va;          /* mapped address (MAP), 0 or 0xffffffff on failure */
    int32_t rc;           /* HAP_munmap return (UNMAP); -1 if no mapping is open */
    uint32_t words;       /* words compared or written */
    uint32_t mismatches;  /* READ: words that differ from the expected pattern */
    uint64_t flush_pcycles;
    uint64_t flush_ticks; /* qtimer ticks (19.2 MHz) spent in the maintenance */
    int32_t futex_wake_rc;/* UNMAP: qurt_futex_wake(&word, 1) with nobody waiting; 0x7fffffff if absent */
    uint32_t busy;        /* DMA_*: other threads that ran */
} yhx_coh_result;

static inline uint32_t yhx_coh_word(uint32_t i, uint32_t seed) { return (i * 2654435761u) ^ seed; }

/* LOCKDIAG (sdk-diag/): HMX lock only. The skel never executes an HMX instruction, also after a successful lock:
 * it unlocks at once. Each flag adds one step of ggml-hexagon's htp_iface_start power sequence (MIT). */
enum yhx_ld_flags {
    YHX_LD_APPTYPE = 1u << 0,   /* HAP_power_set_apptype, compute client class */
    YHX_LD_DCVS = 1u << 1,      /* DCVS v3, ggml's burst profile */
    YHX_LD_HVX = 1u << 2,       /* HVX power up */
    YHX_LD_HMX_POWER = 1u << 3, /* HMX v2 power up and clock, ggml's burst corners */
    YHX_LD_LOCK2 = 1u << 4,     /* hmx_lock2(non-shared) instead of hmx_lock */
    YHX_LD_NO_HMX_PARAM = 1u << 5, /* acquire without the HMX attribute (control: the lock should then fail) */
};
typedef struct {
    uint32_t flags;
} yhx_ld_args;
typedef struct {
    int32_t cap_preempt_rc, cap_mcast_rc; /* HAP_compute_res_query_capability */
    uint32_t cap_preempt, cap_mcast;
    int32_t apptype_rc, dcvs_rc, hvx_rc, hmx_power_rc;
    int32_t cr_rc[YHX_CR_N]; /* the same calls as the HMX test, in ggml's order */
    uint32_t ctx;
    int32_t lock_rc, unlock_rc;
    int32_t release_rc, hmx_power_off_rc, hvx_power_off_rc, dcvs_restore_rc;
    int32_t thread_prio;
    uint32_t hmx_instructions_executed; /* always 0: the skel has no HMX code */
} yhx_ld_result;

#endif
