/* SPDX-License-Identifier: MIT
 * EXPERIMENTAL cache synchronization around an opbatch (build-dsp.sh SYNC_EXP=merge|kv, SYNC_STATS=1).
 * Not part of the baseline library. See yhx_sync_plan.h. */
#ifndef YHX_SYNC_H
#define YHX_SYNC_H
#include <stdint.h>
struct htp_tensor;
struct htp_op_desc;
void yhx_sync_session(int delta); /* +1 before the first batch of a session, -1 after its last */
/* yhx_sync_session(+YHX_SYNC_CALLBACK) / (-YHX_SYNC_CALLBACK) around batches that run in a dspqueue callback. The weight is
 * 2 because the queue library, not we, decides which thread runs a callback and whether two overlap: the count is then
 * never 1 while a callback runs, so its batches and those of a session next to it use the baseline. A callback-only device
 * keeps the baseline it always had. */
#define YHX_SYNC_CALLBACK 2
void yhx_sync_remap_begin(void);  /* entering htp_mmap/htp_munmap: disable optimization and bump epoch */
void yhx_sync_remap_end(void);    /* leaving htp_mmap/htp_munmap (even on error): bump epoch and release */
void yhx_sync_remapped(void);     /* single-point epoch bump (host tests / legacy callers) */
void yhx_sync_begin(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops);
void yhx_sync_end(const struct htp_tensor *tens, uint32_t n_tens, const struct htp_op_desc *ops, uint32_t n_ops);

/* Per boundary: [0] = start, [1] = end of a batch. A step is one 64-byte dccleaninva. */
struct yhx_sync_stats {
    uint64_t batches, fallbacks;
    uint64_t base_calls[2], base_steps[2]; /* what the baseline would do (incl. written weights) */
    uint64_t calls[2], steps[2];           /* what was done */
    uint64_t skipped[2];                   /* lines left out by the KV rule */
    uint64_t ticks[2];                     /* 19.2 MHz, planning included */
};
extern struct yhx_sync_stats g_yhx_sync_stats;
#endif
