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

/* 3. Ver. 4.27 Half-Shutter High-Res LiveView hook at 0x004a0876 (BL, replaces bl #0x00af746e)
 *    Preserves r0, r2, r3, lr and exact stack [sp+0]=crop, [sp+4]=outptr, adjusts r1=mode,
 *    then tail-jumps into stock 0x00af746e so 60fps callback (0x4ae9a9/0x4ad8dd) & 0xaf7610 run natively. */
.section .text.r5_s1_hires_lv_hook,"ax",%progbits
.balign 4
.global r5_s1_hires_lv_hook
.thumb_func
r5_s1_hires_lv_hook:
    push    {r0, r2, r3, lr}
    mov     r0, r1
    bl      r5_s1_hires_adjust
    mov     r1, r0
    pop     {r0, r2, r3, lr}
    ldr     pc, =0x00af746f
    .ltorg

/* 4. Ver. 4.30 Smart Electronic-Shutter Ceiling hooks (preserve r0-r3, r12, lr; write r5 or r6) */
.section .text.r5_eshut_tvmax_r5_hook,"ax",%progbits
.balign 4
.global r5_eshut_tvmax_r5_hook
.thumb_func
r5_eshut_tvmax_r5_hook:
    push    {r0-r3, r12, lr}
    bl      r5_eshut_max_tv
    mov     r5, r0
    pop     {r0-r3, r12, pc}

.section .text.r5_eshut_tvmax_r6_hook,"ax",%progbits
.balign 4
.global r5_eshut_tvmax_r6_hook
.thumb_func
r5_eshut_tvmax_r6_hook:
    push    {r0-r3, r12, lr}
    bl      r5_eshut_max_tv
    mov     r6, r0
    pop     {r0-r3, r12, pc}
