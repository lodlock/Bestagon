/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* qurt_hvx_* : Halide mini_qurt.h (MIT); qurt_hvx_get_units: name and use from ggml-hexagon (MIT). */
#ifndef YHX_QURT_HVX_H
#define YHX_QURT_HVX_H
typedef enum { QURT_HVX_MODE_64B = 0, QURT_HVX_MODE_128B = 1 } qurt_hvx_mode_t;
extern int qurt_hvx_lock(qurt_hvx_mode_t mode);
extern int qurt_hvx_unlock(void);
extern int qurt_hvx_get_mode(void);
extern int qurt_hvx_get_units(void); /* 128-byte contexts in bits 8..15 (as ggml reads it) */
#endif
