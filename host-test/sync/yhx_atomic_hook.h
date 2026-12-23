/* SPDX-License-Identifier: MIT
 * Force-included (-include) when test_sync_interleave.c builds the unmodified shim/yhx_sync.c: every atomic access of the
 * file first gives the scheduler a chance to run another thread. The access itself is the real one. */
#ifndef YHX_ATOMIC_HOOK_H
#define YHX_ATOMIC_HOOK_H
#include <stdatomic.h>
void yield_point(void);
#undef atomic_load_explicit
#undef atomic_fetch_add_explicit
#undef atomic_fetch_sub_explicit
#define atomic_load_explicit(p, o)         ({ yield_point(); __atomic_load_n((p), __ATOMIC_SEQ_CST); })
#define atomic_fetch_add_explicit(p, v, o) ({ yield_point(); __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST); })
#define atomic_fetch_sub_explicit(p, v, o) ({ yield_point(); __atomic_fetch_sub((p), (v), __ATOMIC_SEQ_CST); })
#endif
