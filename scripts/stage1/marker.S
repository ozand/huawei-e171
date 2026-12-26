@ Huawei E171 Stage-1 RAM-only marker stub (ARMv5, no IRQ/MMU assumptions)
@ Loaded at 0x01000000. Entry at 0x01000010 (header +0x0c).
@ Writes marker + two timer reads + XOR check + watchdog pet to 0x01f10000.
@ Restores [0x54d0c]=0x37628 and [0x5ec12]=2, then returns via bx lr.
    .syntax unified
    .cpu arm926ej-s
    .text
    .global _start

    .section .text
    .balign 4
_start:
    .word 0x01000000          @ +0x00 base
    .word 0x00000008          @ +0x04 size (informational)
    .word 0                   @ +0x08 padding
    .word 0x01000010          @ +0x0c entry point

    @ ---- entry ----
    push {r0-r4, lr}
    ldr r0, =0x01f10000       @ r0 = 0x01f10000 marker output base
    mov r1, #0x45             @ 'E'
    strb r1, [r0, #0]
    mov r1, #0x31             @ '1'
    strb r1, [r0, #1]
    mov r1, #0x37             @ '7'
    strb r1, [r0, #2]
    mov r1, #0x31             @ '1'
    strb r1, [r0, #3]
    mov r1, #0x4d             @ 'M'
    strb r1, [r0, #4]
    mov r1, #0x41             @ 'A'
    strb r1, [r0, #5]
    mov r1, #0x52             @ 'R'
    strb r1, [r0, #6]
    mov r1, #0x4b             @ 'K'
    strb r1, [r0, #7]

    @ ---- timer read 1 ----
    ldr r1, =0x80005408       @ r1 = 0x80005408 timer
    ldr r2, [r1]              @ t1
    str r2, [r0, #8]

    @ ---- delay loop (~4s @32768Hz) ----
    mov r3, #0x40000
1:  subs r3, r3, #1
    bne 1b

    @ ---- timer read 2 ----
    ldr r2, [r1]              @ t2
    str r2, [r0, #12]

    @ ---- XOR check word: t1 ^ 0xA55A1234 ----
    ldr r3, =0xA55A1234
    ldr r4, [r0, #8]          @ load saved t1 from [r0, #8]
    eor r3, r4, r3            @ r3 = t1 ^ 0xA55A1234
    str r3, [r0, #16]

    @ ---- watchdog pet ----
    ldr r1, =0x8000540c       @ r1 = 0x8000540c watchdog
    mov r2, #1
    str r2, [r1]

    @ ---- restore callback pointer [0x54d0c] = 0x37628 ----
    ldr r1, =0x00054d0c
    ldr r2, =0x00037628
    str r2, [r1]

    @ ---- restore mode [0x5ec12] = 2 ----
    ldr r1, =0x0005ec12
    mov r2, #2
    strb r2, [r1]

    @ ---- return cleanly to DMSS loop ----
    pop {r0-r4, lr}
    bx lr
    .pool
    .size _start, .-_start