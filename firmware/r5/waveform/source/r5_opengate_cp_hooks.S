/* SPDX-License-Identifier: GPL-3.0-only
 * Thumb-2 hook bridges for Sony ILCE-7RM5 4.00 Dynamic 3:2 Open Gate CP driver.
 * Based on Arcane Lantern's work <https://github.com/ArcaneLantern>.
 */
.syntax unified
.arch armv7-a
.thumb

/* 1. Epilogue hook of 0x0095f94c (ImagerDrvParam_IMX451E ctor) at 0x0095f9c6 (B.W, replaces add sp,#0x30; pop {r7,pc}) */
.section .text.r5_og_pobj_init_hook,"ax",%progbits
.balign 4
.global r5_og_pobj_init_hook
.thumb_func
r5_og_pobj_init_hook:
    add     sp, #0x30
    pop     {r7, lr}
    push    {r0-r3, r4, lr}
    bl      r5_og_on_pobj_init
    pop     {r0-r3, r4, pc}

/* 2. Picture record 0 hook at 0x00266916 (B.W, replaces movw/movt r0, 0x00d15650; bx lr) */
.section .text.r5_og_pic0_hook,"ax",%progbits
.balign 4
.global r5_og_pic0_hook
.thumb_func
r5_og_pic0_hook:
    b.w     r5_og_get_pic0

/* 3. Picture record 1 hook at 0x00266b6a (B.W, replaces movw/movt r0, 0x00d16208; bx lr) */
.section .text.r5_og_pic1_hook,"ax",%progbits
.balign 4
.global r5_og_pic1_hook
.thumb_func
r5_og_pic1_hook:
    b.w     r5_og_get_pic1

/* 4. Reg-matrix loader hook at 0x0095f462 (B.W, full replacement) */
.section .text.r5_og_regmat_hook,"ax",%progbits
.balign 4
.global r5_og_regmat_hook
.thumb_func
r5_og_regmat_hook:
    b.w     r5_og_regmat_load

/* 5. Geometry table hook at 0x008a15ec (B.W, replaces str r4,[r0,#0x18]; pop {r4,r6,r7,pc})
 * Placed AFTER 0x008a15e8 stm.w r6,{r1,r2,r3,ip,lr} so live lr=0x00e9eeb8 is completely untouched.
 * Ver. 4.23: Passes r0=geom_obj_va into r5_og_on_geom_init so r5_og_cp_set() can dynamically swap [obj+0x18]! */
.section .text.r5_og_geom_hook,"ax",%progbits
.balign 4
.global r5_og_geom_hook
.thumb_func
r5_og_geom_hook:
    mov     r4, r0
    bl      r5_og_on_geom_init
    str     r0, [r4, #0x18]
    mov     r0, r4
    pop     {r4, r6, r7, pc}

/* 6. Output size hook at 0x004b5940 (B.W, replaces ldr.w r0, [r0, #0x88]; r6=fmt_state; returns to 0x004b5945) */
.section .text.r5_og_outsz_hook,"ax",%progbits
.balign 4
.global r5_og_outsz_hook
.thumb_func
r5_og_outsz_hook:
    push    {r1-r3, r4, r12, lr}
    mov     r1, r6
    bl      r5_og_get_outsz
    pop     {r1-r3, r4, r12, lr}
    ldr     pc, =0x004b5945
    .ltorg

/* 7. Rear LCD fill hook at 0x001f0e82 (B.W, replaces ldr.w r0, [r0, r2, lsl #2]; leaf fn, returns to caller via pop pc) */
.section .text.r5_og_lcdfill_hook,"ax",%progbits
.balign 4
.global r5_og_lcdfill_hook
.thumb_func
r5_og_lcdfill_hook:
    ldr.w   r0, [r0, r2, lsl #2]
    push    {r1-r3, r4, r12, lr}
    mov     r1, r2
    bl      r5_og_lcdfill_filter
    pop     {r1-r3, r4, r12, pc}

/* 8a. LCD focus rect table 0 hook at 0x00128560 (B.W, replaces movt r2,#0xe8; preserves ALL regs incl. lr) */
.section .text.r5_og_lcd0_hook,"ax",%progbits
.balign 4
.global r5_og_lcd0_hook
.thumb_func
r5_og_lcd0_hook:
    push    {r0, r1, r3, r4, r12, lr}
    movs    r0, #0
    bl      r5_og_get_lcd
    mov     r2, r0
    pop     {r0, r1, r3, r4, r12, lr}
    ldr     pc, =0x00128565
    .ltorg

/* 8b. LCD focus rect table 1 hook at 0x00128e30 (B.W, replaces movt r2,#0xe8; preserves ALL regs incl. lr) */
.section .text.r5_og_lcd1_hook,"ax",%progbits
.balign 4
.global r5_og_lcd1_hook
.thumb_func
r5_og_lcd1_hook:
    push    {r0, r1, r3, r4, r12, lr}
    movs    r0, #1
    bl      r5_og_get_lcd
    mov     r2, r0
    pop     {r0, r1, r3, r4, r12, lr}
    ldr     pc, =0x00128e35
    .ltorg

/* 8c. LCD focus rect table 2 hook at 0x00129952 (B.W, replaces movt r2,#0xe8; preserves ALL regs incl. lr) */
.section .text.r5_og_lcd2_hook,"ax",%progbits
.balign 4
.global r5_og_lcd2_hook
.thumb_func
r5_og_lcd2_hook:
    push    {r0, r1, r3, r4, r12, lr}
    movs    r0, #2
    bl      r5_og_get_lcd
    mov     r2, r0
    pop     {r0, r1, r3, r4, r12, lr}
    ldr     pc, =0x00129957
    .ltorg

/* 9. 4.18 RAW 14-bit / 12-bit ADC gate at 0x00b05850 (B.W, replaces: cmp r0,#1; bne #0xb0589a) */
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

/* 10. 4.18 Electronic Hi+ burst interval hook at 0x00ae9890 (BL, replaces bl #0x00483eac; r0=CapObj) */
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

/* 11. 4.21 Native 2.35:1 CalcRC_core pre-hook (hooked at ALL 3 bl #0x00b074a0 sites:
 *     0x00b07a84 Recording, 0x00b07b42 LiveView GetCutOutParam, 0x00b07bee Aux).
 *     Preserves r0..r3 AND exact stack layout ([sp+0]=OUTB, [sp+4]=AUX) into CalcRC_core (0x00b074a1). */
.section .text.r5_og_calcrc_hook,"ax",%progbits
.balign 4
.global r5_og_calcrc_hook
.thumb_func
r5_og_calcrc_hook:
    push    {r0-r3, r4, lr}
    bl      r5_og_calcrc_prepare
    pop     {r0-r3, r4, lr}
    ldr     r12, =0x00b074a1
    bx      r12
    .ltorg

/* 12. 4.21 Unified VDF aspect ratio hook at 0x001f10a0 (B.W, replaces mov.w lr,#9; returns to 0x001f10b9).
 *     Handles 3:2 Open Gate (lcdfill_a7r5_v2), 2.35:1 Native (40:17), and all 9 De-Squeeze modes. */
.section .text.r5_og_vdf_ratio_hook,"ax",%progbits
.balign 4
.global r5_og_vdf_ratio_hook
.thumb_func
r5_og_vdf_ratio_hook:
    push    {r1-r3, r12}
    bl      r5_og_vdf_get_ratio
    pop     {r1-r3, r12}
    cmp     r0, #0
    beq     1f
    lsr.w   lr, r0, #16
    uxth    r0, r0
    ldr     pc, =0x001f10b9
1:
    mov.w   lr, #9
    movs    r0, #16
    ldr     pc, =0x001f10b9
    .ltorg

/* 13. 4.21 Post-init_table_records hook at 0x0096053c (B.W, replaces ldr r8,[sp],#4; r5=pobj).
 *     Re-applies 3:2 Open Gate stored record overrides right after Sony populates recs_base (0x024d506c). */
.section .text.r5_og_table_init_hook,"ax",%progbits
.balign 4
.global r5_og_table_init_hook
.thumb_func
r5_og_table_init_hook:
    push    {r0-r3, r4, lr}
    mov     r0, r5
    bl      r5_og_on_table_init
    pop     {r0-r3, r4, lr}
    ldr     r8, [sp], #4
    pop     {r4, r5, r6, r7, pc}
