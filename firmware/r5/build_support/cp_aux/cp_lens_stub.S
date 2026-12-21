/* A-mount LA-EA5 AF stub (relocated from 0xbef780 into 4.77 CP resident RX).
 * Original caller sites (0x3f4db0, 0x3f3fec, 0x3f47b6, 0xa64db4, 0xa64f48) BL here. */
.syntax unified
.arch armv7-a
.thumb
.section .text.cp_lens_af_stub,"ax",%progbits
.balign 4
.global cp_lens_af_stub
.thumb_func
cp_lens_af_stub:
    push    {r1, r2}
    mrs     r2, apsr
    ldr     r0, =0x19ce5b1
    ldrb    r0, [r0]
    cmp     r0, #1
    bne     1f
    ldr     r1, =0x119e357
    ldrb    r1, [r1]
    cbnz    r1, 1f
    movs    r0, #0
1:
    msr     APSR_nzcvq, r2
    pop     {r1, r2}
    bx      lr
    .ltorg
