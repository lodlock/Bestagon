/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
#ifndef YHX_QURT_H
#define YHX_QURT_H
#include "qurt_thread.h"
#include "qurt_hvx.h"
#include "qurt_futex.h"
#include "qurt_memory.h"
#include <HAP_farf.h>
/* qurt_sysenv_get_max_hw_threads: no open layout. ggml reads one field, max_hthreads; here it is the first word
 * of a 64-byte zeroed buffer (the probe records that word on the phone first). The wrapper stops the PD with an
 * error if the value is outside 3..32 (ggml subtracts 2 from it), so a wrong layout cannot pass unnoticed. */
typedef struct { unsigned int max_hthreads; unsigned int yhx_reserved[15]; } qurt_sysenv_max_hthreads_t;
extern int qurt_sysenv_get_max_hw_threads(qurt_sysenv_max_hthreads_t *out);
extern void abort(void);
static inline int yhx_sysenv_max_hthreads(qurt_sysenv_max_hthreads_t *out) {
    for (unsigned i = 0; i < 15; i++) out->yhx_reserved[i] = 0;
    out->max_hthreads = 0;
    int rc = (qurt_sysenv_get_max_hw_threads)(out);
    if (out->max_hthreads < 3 || out->max_hthreads > 32) {
        FARF(ERROR, "yhx: qurt_sysenv_get_max_hw_threads gave %u (rc %d): layout not as expected", out->max_hthreads, rc);
        abort();
    }
    return rc;
}
#define qurt_sysenv_get_max_hw_threads(out) yhx_sysenv_max_hthreads(out)
extern void qurt_sleep(unsigned long long duration_us);
#endif
