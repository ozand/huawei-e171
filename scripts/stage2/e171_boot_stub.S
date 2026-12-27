@ Huawei E171 Stage 2 zImage boot stub + OEMSBL return trampoline.
@ Loaded at 0x01000000. Entry at 0x01000010 (header +0x0c).
@ Memory layout in reserved 0x01f1ff00..0x01f1ffff:
@   0x01f1ff00..0x01f1ff7f: copied trampoline code + its private literal pool
@   0x01f1ff80..0x01f1ffa7: saved OEMSBL {r4-r11, sp, lr} (40 bytes)
@   0x01f1ffb0..0x01f1ffbf: saved CP15 {SCTLR, TTBR, DACR, CPSR} (16 bytes)
    .syntax unified
    .cpu arm926ej-s
    .text
    .global _start

_start:
    .word 0x01000000          @ +0x00 base
    .word 0x00000000          @ +0x04
    .word 0x00000000          @ +0x08
    .word 0x01000010          @ +0x0c entry

    @ Save OEMSBL callee-saved regs, sp, lr at 0x01f1ff80
    ldr r0, =0x01f1ff80
    stmia r0, {r4-r11, sp, lr}

    @ Save CP15 SCTLR (c1), TTBR (c2), DACR (c3), CPSR at 0x01f1ffb0
    ldr r0, =0x01f1ffb0
    mrc p15, 0, r1, c1, c0, 0
    mrc p15, 0, r2, c2, c0, 0
    mrc p15, 0, r3, c3, c0, 0
    mrs r4, cpsr
    stmia r0, {r1-r4}

    @ Copy self-contained trampoline to 0x01f1ff00 (position-independent via adr)
    ldr r0, =0x01f1ff00
    adr r1, tramp_start
    adr r2, tramp_end
copy_tramp:
    cmp r1, r2
    bge copy_done
    ldr r3, [r1], #4
    str r3, [r0], #4
    b copy_tramp
copy_done:

    @ Restore OEMSBL callback [0x00054d0c]=0x00037630 & mode [0x0005ec12]=2 now
    ldr r0, =0x00054d0c
    ldr r1, =0x00037630
    str r1, [r0]
    ldr r0, =0x0005ec12
    mov r1, #2
    strb r1, [r0]

    @ Init E171LOG1 header at 0x01f10000
    ldr r0, =0x01f10000
    ldr r1, =0x31474f4c       @ "LOG1"
    str r1, [r0, #0]
    mov r1, #0
    str r1, [r0, #4]          @ wpos
    str r1, [r0, #8]          @ total
    ldr r1, =0x0000fe00
    str r1, [r0, #12]         @ cap

    @ Pet watchdog
    ldr r0, =0x8000540c
    mov r1, #1
    str r1, [r0]

    @ Switch to SVC mode with IRQ/FIQ disabled (0xd3)
    msr cpsr_c, #0xd3

    @ ARM926EJ-S: clean & invalidate entire D-cache, drain WB, inv I-cache/TLB
1:  mrc p15, 0, r15, c7, c14, 3
    bne 1b
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c8, c7, 0

    @ Disable MMU (bit 0), alignment check (bit 1), D-cache (bit 2), I-cache (bit 12)
    mrc p15, 0, r1, c1, c0, 0
    bic r1, r1, #0x0007
    bic r1, r1, #0x1000
    mcr p15, 0, r1, c1, c0, 0
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c8, c7, 0

    @ Standard ARM Linux boot protocol: r0=0, r1=0xffffffff, r2=DTB, jump zImage
    mov r0, #0
    mvn r1, #0
    ldr r2, =0x01f80000
    ldr pc, =0x01200000
    .ltorg

    .balign 4
tramp_start:
    @ Restore CP15 TTBR/DACR/SCTLR saved at 0x01f1ffb0 (MMU currently OFF)
    ldr r0, =0x01f1ffb0
    ldmia r0, {r1-r4}
    mov r5, #0
    mcr p15, 0, r5, c7, c10, 4 @ drain write buffer
    mcr p15, 0, r5, c7, c5, 0  @ invalidate I-cache
    mcr p15, 0, r5, c8, c7, 0  @ invalidate TLB
    mcr p15, 0, r3, c3, c0, 0  @ DACR
    mcr p15, 0, r2, c2, c0, 0  @ TTBR
    mcr p15, 0, r1, c1, c0, 0  @ SCTLR
    nop
    nop
    msr cpsr_c, r4
    ldr r0, =0x01f1ff80
    ldmia r0, {r4-r11, sp, lr}
    mvn r0, #1                 @ return -2 (same as original 0x00037630)
    bx lr                      @ resume OEMSBL caller at 0x000378ec
    .ltorg
tramp_end:
