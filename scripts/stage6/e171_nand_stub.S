@ Huawei E171 (CD1E153M, MSM6290) 0:AMSS NAND boot stub.
@ Loaded at 0x00100000 (matching stock 0:AMSS PH[0] p_paddr).
@ Entry state from QCSBL: r0..r14 = 0, MMU OFF, caches invalidated.
@
@ Also safe to jump to from OEMSBL RAM-boot trampoline at 0x01000000:
@ disables IRQ/FIQ, cleans/invalidates caches & TLB, turns MMU off,
@ initializes E171LOG1 header, pets WDT, and enters zImage at 0x01200000.
    .syntax unified
    .cpu arm926ej-s
    .text
    .global _start

_start:
    @ Switch to SVC mode, disable IRQ and FIQ (0xd3)
    msr cpsr_c, #0xd3

    @ Pet MSM6290 watchdog immediately
    ldr r0, =0x8000540c
    mov r1, #1
    str r1, [r0]

    @ ARM926EJ-S: clean & invalidate D-cache, drain WB, inv I-cache & TLB
1:  mrc p15, 0, r15, c7, c14, 3
    bne 1b
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c8, c7, 0

    @ Disable MMU (0), alignment check (1), D-cache (2), I-cache (12)
    mrc p15, 0, r1, c1, c0, 0
    bic r1, r1, #0x0007
    bic r1, r1, #0x1000
    mcr p15, 0, r1, c1, c0, 0
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c8, c7, 0

    @ Init E171LOG1 ring-log header at 0x01f10000
    ldr r0, =0x01f10000
    ldr r1, =0x31474f4c       @ "LOG1"
    str r1, [r0, #0]
    mov r1, #0
    str r1, [r0, #4]          @ wpos
    str r1, [r0, #8]          @ total
    ldr r1, =0x0000fe00
    str r1, [r0, #12]         @ cap

    @ Standard ARM Linux boot handoff: r0=0, r1=0xffffffff, r2=DTB
    mov r0, #0
    mvn r1, #0
    ldr r2, =0x01f80000
    ldr pc, =0x01200000
    .ltorg
