/* SPDX-License-Identifier: MIT
 * Opt-in shutdown tracer (YHX_TD_TRACE=1, diagnostic builds only; everything here is a no-op otherwise).
 *
 * The DSP records each teardown step, with a 19.2 MHz timer stamp and the step's return value, into a small
 * rpcmem buffer the host allocated and mapped before htp_iface_start(). The host reads that buffer directly, so
 * looking at a stalled teardown needs no extra FastRPC call (a call may itself wake the DSP and hide the stall). */
#ifndef YHX_TD_TRACE_H
#define YHX_TD_TRACE_H
#include <stdint.h>

#define YHX_TD_MAGIC  0x59485444u /* "YHTD" */
#define YHX_TD_BYTES  4096u
#define YHX_TD_EVENTS 120u

/* One event per 32-byte slot, written once; seq != 0 marks the slot as filled. */
struct yhx_td_event {
    uint32_t seq;
    uint32_t stage;
    int32_t  rc;
    uint32_t tid;
    uint64_t ticks;
    uint64_t _pad;
};
struct yhx_td_buf {
    uint32_t magic; /* written by the DSP when the buffer is mapped */
    uint32_t ctl;   /* written by the host before mapping; experiment switches of diagnostic builds */
    uint32_t _pad[30];
    struct yhx_td_event ev[YHX_TD_EVENTS];
};

enum yhx_td_stage {
    YHX_TD_STOP_ENTER = 1,
    YHX_TD_JOIN_MAIN,        /* before qurt_thread_join(htp-main) */
    YHX_TD_JOINED_MAIN,
    YHX_TD_DSPQUEUE_CLOSED,
    YHX_TD_WORKERS_JOINED,
    YHX_TD_HMX_QUEUE_JOINED,
    YHX_TD_DMA_PROXY_JOINED,
    YHX_TD_DMA_QUEUES_FREED,
    YHX_TD_VTCM_RELEASED,
    YHX_TD_SPAD_FREED,
    YHX_TD_HMX_OFF = 20,     /* before; the next number is after, with the return value */
    YHX_TD_HMX_OFF_RET,
    YHX_TD_HVX_OFF,
    YHX_TD_HVX_OFF_RET,
    YHX_TD_DCVS3_RELEASE,
    YHX_TD_DCVS3_RELEASE_RET,
    YHX_TD_DCVS2,
    YHX_TD_DCVS2_RET,
    YHX_TD_DESTROY,
    YHX_TD_DESTROY_RET,
    YHX_TD_POWER_STOPPED,
    YHX_TD_STOP_RETURN,      /* last statement before the skel returns to FastRPC */
    YHX_TD_MAIN_LOOP_EXIT = 40,
    YHX_TD_START_POWER = 50,
    YHX_TD_START_POWER_RET,
    YHX_TD_START_DONE,
};

#if defined(YHX_TD_TRACE) && defined(__hexagon__)
#include "AEEStdDef.h"
int  yhx_td_map(uint32_t fd, uint32_t size); /* FastRPC method 10 */
void yhx_td_mark(uint32_t stage, int32_t rc);
uint32_t yhx_td_ctl(void);
#define YHX_TD_MARK(stage, rc) yhx_td_mark((stage), (int32_t) (rc))
#else
#define YHX_TD_MARK(stage, rc) ((void) 0)
#endif
#endif
