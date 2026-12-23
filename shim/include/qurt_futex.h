/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* Names from ggml-hexagon's calls (MIT). Argument meaning (address, expected value / number to wake) is
 * the conventional futex one and is checked on the phone by tools/hexagon-open/probe. */
#ifndef YHX_QURT_FUTEX_H
#define YHX_QURT_FUTEX_H
extern int qurt_futex_wait(void *addr, int expected);
extern int qurt_futex_wake(void *addr, int count);
#endif
