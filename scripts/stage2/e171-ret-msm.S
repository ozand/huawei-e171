/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Return helper from Linux virtual space (0xc0xxxxxx) back to the Stage 2
 * OEMSBL trampoline at 0x01f1ff00. Installs a temporary 1:1 L1 section for
 * 0x00200000..0x002fffff in active TTBR0, flushes D-cache, disables MMU/caches
 * in .idmap.text, pets the MSM6290 watchdog, and jumps to 0x01f1ff00.
 */
#include <linux/linkage.h>

	.pushsection .idmap.text, "ax"
ENTRY(e171_idmap_ret)
	mrc	p15, 0, r1, c1, c0, 0
	bic	r1, r1, #0x0007		@ clear M, A, C
	bic	r1, r1, #0x1000		@ clear I
	mcr	p15, 0, r1, c1, c0, 0
	mov	r1, #0
	mcr	p15, 0, r1, c7, c5, 0	@ invalidate I-cache
	mcr	p15, 0, r1, c8, c7, 0	@ invalidate TLB
	mov	r1, #0x01f00000
	orr	r1, r1, #0x10000
	add	r1, r1, #0xff00
	str	r0, [r1, #0x60]		@ leave optional tag at 0x01f1ff60
	ldr	r3, =0x8000540c		@ MSM6290 watchdog pet
	mov	r4, #1
	str	r4, [r3]
	ldr	pc, =0x01f1ff00		@ Stage 2 trampoline
	.ltorg
ENDPROC(e171_idmap_ret)
	.popsection

ENTRY(e171_early_ret)
	msr	cpsr_c, #0xd3		@ SVC mode, IRQ/FIQ disabled (ARMv5)
	mrc	p15, 0, r2, c2, c0, 0
	bic	r2, r2, #0x3f
	ldr	r3, =0xbfe00000		@ PAGE_OFFSET - PHYS_OFFSET (0xc0000000 - 0x00200000)
	add	r2, r2, r3
	ldr	r3, =0x00200c12		@ 1 MiB 1:1 section, RW, uncached
	str	r3, [r2, #8]		@ MB 2 (0x00200000..0x002fffff)
1:	mrc	p15, 0, r15, c7, c14, 3	@ ARM926 test/clean/invalidate D-cache
	bne	1b
	mov	r2, #0
	mcr	p15, 0, r2, c7, c10, 4	@ drain write buffer
	mcr	p15, 0, r2, c8, c7, 0	@ invalidate TLB
	ldr	r1, =e171_idmap_ret
	sub	r1, r1, #0xc0000000
	add	r1, r1, #0x00200000
	mov	pc, r1
	.ltorg
ENDPROC(e171_early_ret)
