/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.25 Thumb-2 hook bridges for Sony ILCE-7RM5 4.00 RAW 14/12-bit ADC & Electronic Hi+ Burst Boost.
 * All video sensor / IMX451E / VDF / LCD / CalcRC hooks removed (100% stock Sony bytes).
 */
.syntax unified
.arch armv7-a
.thumb

/* 1. RAW 14-bit / 12-bit ADC gate at 0x00b05850 (B.W, replaces: cmp r0,#1; bne #0xb0589a) */
.section .text.r5_burst_bitdepth_hook,"ax",%progbits
.balign 4
.global r5_burst_bitdepth_hook
.thumb_func
r5_burst_bitdepth_hook:
    push    {r0-r3, r4, lr}
    bl      r5_burst_get_bit_mode
    cmp     r0, #0
    beq     1f
    cmp     r0, #1
    beq     2f
    pop     {r0-r3, r4, lr}
    cmp     r0, #1
    ite     eq
    moveq   r0, #1
    movne   r0, #0
    bx      lr
2:
    pop     {r0-r3, r4, lr}
    movs    r0, #0
    bx      lr
1:
    pop     {r0-r3, r4, lr}
    cmp     r0, #1
    bne     3f
    ldr     pc, =0x00b05855
3:
    ldr     pc, =0x00b0589b
    .ltorg

/* 2. Electronic Hi+ burst interval hook at 0x00ae9890 (BL, replaces bl #0x00483eac; r0=CapObj) */
.section .text.r5_burst_interval_hook,"ax",%progbits
.balign 4
.global r5_burst_interval_hook
.thumb_func
r5_burst_interval_hook:
    push    {r4, lr}
    mov     r4, r0
    ldr     r12, =0x00483ead
    blx     r12
    mov     r1, r0
    mov     r0, r4
    bl      r5_burst_interval_adjust
    pop     {r4, pc}
    .ltorg
