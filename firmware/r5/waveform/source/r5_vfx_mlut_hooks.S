/* SPDX-License-Identifier: Apache-2.0
 * Thumb-2 hook bridges for Sony ILCE-7RM5 4.00 Native 17^3 VFX MLUT driver.
 * Adapted from xcsilent/a7iv-video-extensions (Apache-2.0).
 */
.syntax unified
.arch armv7-a
.thumb

/* 1. Boot init bridge at 0x00657074 (replaces bl #0x0051fe30) */
.section .text.r5_mlut_boot_bridge,"ax",%progbits
.balign 4
.global r5_mlut_boot_bridge
.thumb_func
r5_mlut_boot_bridge:
    push    {r4, lr}
    ldr     r4, =0x0051fe31
    blx     r4
    bl      r5_mlut_boot_init
    pop     {r4, pc}
    .ltorg

/* 2. Task 171 124B config DMA bridge at 0x00b4374e (replaces bl #0x0050cfc4, r0=msg) */
.section .text.r5_mlut_task_bridge,"ax",%progbits
.balign 4
.global r5_mlut_task_bridge
.thumb_func
r5_mlut_task_bridge:
    ldr     r1, [r0]
    ldr     r2, =0x4C334443
    cmp     r1, r2
    beq     1f
    ldr     pc, =0x0050cfc5
1:
    b.w     r5_mlut_config_enable
    .ltorg

/* 3. VSYNC VFX+0x10FC routing bridge at 0x00b73866 (replaces bl #0x00b72442, r0=v13, r1=ch, r5=a1) */
.section .text.r5_mlut_frame_bridge,"ax",%progbits
.balign 4
.global r5_mlut_frame_bridge
.thumb_func
r5_mlut_frame_bridge:
    push    {r0-r3, r4, lr}
    mov     r2, r5
    bl      r5_mlut_frame_apply
    pop     {r0-r3, r4, lr}
    ldr     pc, =0x00b72443
    .ltorg

/* 4. VFX_SH1100 bit21/28 preserve bridge at 0x00b764f2 (replaces bl #0x00b71076, r0=a1, r1=ch) */
.section .text.r5_mlut_preserve_bridge,"ax",%progbits
.balign 4
.global r5_mlut_preserve_bridge
.thumb_func
r5_mlut_preserve_bridge:
    push    {r0-r3, r4, lr}
    bl      r5_mlut_preserve_bits
    pop     {r0-r3, r4, lr}
    ldr     pc, =0x00b71077
    .ltorg

/* 5. VFX_SH1100 bit21/28 preserve bridge at 0x00b764fc (replaces bl #0x00b72034, r0=a1+0x264, r1=ch) */
.section .text.r5_mlut_preserve_sub_bridge,"ax",%progbits
.balign 4
.global r5_mlut_preserve_sub_bridge
.thumb_func
r5_mlut_preserve_sub_bridge:
    push    {r0-r3, r4, lr}
    bl      r5_mlut_preserve_bits_sub
    pop     {r0-r3, r4, lr}
    ldr     pc, =0x00b72035
    .ltorg
