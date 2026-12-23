/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
#ifndef YHX_QURT_MEMORY_H
#define YHX_QURT_MEMORY_H
typedef unsigned int qurt_addr_t;
typedef unsigned int qurt_size_t;
/* No open source gives qurt_mem_cache_clean's operation and cache-type values. The open build does not
 * call it: whole-cache maintenance is replaced by ranged dccleaninva / dcinva (public ISA) in
 * yhx_cache.h, applied through the hexagon-open patch to main.c. */
#endif
