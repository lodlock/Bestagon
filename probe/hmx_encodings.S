// SPDX-License-Identifier: MIT
// Every HMX / user-DMA instruction form ggml-hexagon uses (from its MIT htp sources), for comparing the
// encodings of upstream LLVM against another assembler. Assemble: clang --target=hexagon -mcpu=hexagonv81 -mhvx -mhmx -c
	.text
	.globl t
t:
	{ activation.hf = mxmem(r1,r0):deep
	  weight.hf = mxmem(r2,r0) }
	{ activation.hf = mxmem(r1,r0)
	  weight.hf = mxmem(r2,r3) }
	{ activation.hf = mxmem(r4,r5):single
	  weight.hf = mxmem(r6,r7) }
	{ activation.ub = mxmem(r1,r3):deep
	  weight.b = mxmem(r2,r4):deep }
	{ activation.ub = mxmem(r1,r3):deep
	  weight.b = mxmem(r2,r4) }
	{ activation.ub = mxmem(r1,r3):deep:cm
	  weight.b = mxmem(r2,r4) }
	{ bias = mxmem2(r9) }
	{ mxclracc.hf }
	{ mxclracc }
	{ mxswapacc }
	{ mxmem(r10,r11):after.hf = acc }
	{ mxmem(r10,r0):after:pos.hf = acc }
	{ cvt.ub = acc(r12) }
	{ mxmem(r13,r14) = cvt }
	{ mxmem(r13,r14):cm = cvt }
	{ release(r0):at }
	{ dmstart(r0) }
	{ dmlink(r0,r1) }
	{ r2 = dmpoll }
	{ r3 = dmwait }
	{ dccleaninva(r4) }
	{ r5:4 = upcycle }
	jumpr r31
