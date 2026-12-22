/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic 3:2 Open Gate (3840x2560) libmpr.so hooks for Sony ILCE-7RM5 4.00.
 * Based on Arcane Lantern's work (https://github.com/ArcaneLantern).
 *
 * Reads runtime RW flag at LOAD[7] (mpr_og_rw_va = 0x470000):
 *   0           -> 100% stock g_videoParamComb (2160) & stock MP4 height (2160)
 *   0x3233474f  -> og_videoParamComb (2560 on rows 0,2,5,7,9) & MP4 height (2560)
 * CalcCodecLevel hook maps height 2560 -> 2160 for Level 5.0/5.1 while keeping
 * 1080, 2160, and 8K (4320) 100% untouched.
 */
.text
.balign 4

.macro DEFINE_COMB_GETTER reg
.global mpr_og_comb_\reg
mpr_og_comb_\reg:
    adrp    x16, mpr_og_rw_va
    add     x16, x16, :lo12:mpr_og_rw_va
    ldr     w16, [x16]
    movz    w17, #0x474f
    movk    w17, #0x3233, lsl #16
    sub     w16, w16, w17
    cbnz    w16, 1f
    adrp    \reg, mpr_og_comb_va
    add     \reg, \reg, :lo12:mpr_og_comb_va
    ret
1:
    ldr     \reg, [\reg, #0xa50]
    ret
.endm

DEFINE_COMB_GETTER x0
DEFINE_COMB_GETTER x1
DEFINE_COMB_GETTER x24
DEFINE_COMB_GETTER x25

/* Hook at 0x222a34 and 0x222a80 (replaces: mov w6, #0x870).
 * Preserves NZCV and all regs except w6, x16, x17. */
.global mpr_og_mp4_height
mpr_og_mp4_height:
    adrp    x16, mpr_og_rw_va
    add     x16, x16, :lo12:mpr_og_rw_va
    ldr     w16, [x16]
    movz    w17, #0x474f
    movk    w17, #0x3233, lsl #16
    sub     w16, w16, w17
    cbnz    w16, 1f
    mov     w6, #0xa00
    ret
1:
    mov     w6, #0x870
    ret

/* Hook at 0x2225e4 (avc1) and 0x222748 (hvc1) in CalcCodecLevel
 * (replaces: ldrh w0, [x1, #0x28]). Maps 2560 -> 2160 for Level 5.0/5.1;
 * 1080, 2160, and 8K (4320) pass through unchanged. */
.global mpr_og_codec_level_h
mpr_og_codec_level_h:
    ldrh    w0, [x1, #0x28]
    cmp     w0, #0xa00
    b.ne    1f
    mov     w0, #0x870
1:
    ret
