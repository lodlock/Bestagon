/* SPDX-License-Identifier: MIT
 * Desktop stand-in for the few names of ggml's dma-queue.h that dma-copy.h uses; see coh2_model.h. */
#ifndef COH2_MODEL_QUEUE_H
#define COH2_MODEL_QUEUE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint64_t dma_addr_t;
typedef struct { dma_addr_t dst, src; } dma_data;
typedef struct dma_queue_s dma_queue; /* always the model's queue 0 */
#define DMA_SAFE_CHUNK_SIZE 0x00F00000u
#define DMA_MAX_NROWS 0xFFFFu
static inline dma_data dma_make_data(dma_addr_t dst, dma_addr_t src) { dma_data d = { dst, src }; return d; }
static inline bool dma_queue_push(dma_queue *q, dma_data d, size_t dst_stride, size_t src_stride, size_t row, size_t rows) {
    (void) q;
    return hw_push2((uint8_t *) (uintptr_t) d.dst, (const uint8_t *) (uintptr_t) d.src, (uint32_t) dst_stride, (uint32_t) src_stride, (uint32_t) row, (uint32_t) rows);
}
static inline void dma_queue_flush(dma_queue *q) { (void) q; while (!hw_done(0)) { } hw_drain(0); }
#endif
