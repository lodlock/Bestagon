/* SPDX-License-Identifier: MIT
 * Open declaration for building ggml-hexagon without the Hexagon SDK (YuE2-Android tools/hexagon-open).
 * Written for this project; see tools/hexagon-open/README.md for where each fact comes from. */
/* HAP_mmap / HAP_munmap: the exact prototypes tinygrad declares and calls on phones (runtime/ops_dsp.py, MIT);
 * prot 3 = read|write as tinygrad passes it. `long` is 32 bits on Hexagon.
 * HAP_mmap2 / HAP_munmap2 and HAP_mem_request have no open declaration, so they are deliberately not declared:
 * the open build maps with HAP_mmap (patches/ggml-hexagon-open.patch). ggml's host caps buffers at 1 GiB by
 * default, below HAP_mmap's 2 GiB limit, which ggml's v73 path already checks. */
#ifndef YHX_HAP_MEM_H
#define YHX_HAP_MEM_H
#define HAP_PROT_READ 1
#define HAP_PROT_WRITE 2
extern void *HAP_mmap(void *addr, int len, int prot, int flags, int fd, long offset);
extern int HAP_munmap(void *addr, int len);
#endif
