/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* ETM tracing is not supported by the open build. */
#ifndef YHX_HAP_ETM_H
#define YHX_HAP_ETM_H
#include "AEEStdErr.h"
static inline int HAP_user_etm_enable(void) { return AEE_EVERSIONNOTSUPPORT; }
static inline int HAP_user_etm_disable(void) { return AEE_EVERSIONNOTSUPPORT; }
#endif
