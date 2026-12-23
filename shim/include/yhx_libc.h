/* SPDX-License-Identifier: MIT
 * C library functions the DSP code uses that the picolibc headers shipped with upstream clang do not
 * declare; they are provided at run time by the user PD's C library (the SDK-built library imports the same
 * names). Force-included by the open build. */
#ifndef YHX_LIBC_H
#define YHX_LIBC_H
#include <stddef.h>
void *memalign(size_t alignment, size_t size);
#endif
