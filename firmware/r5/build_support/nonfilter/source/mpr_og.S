/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic 3:2 Open Gate (3840x2560), Native 2.35:1 Widescreen (3840x1632), and
 * Clip XML VideoLayout metadata hooks for Sony ILCE-7RM5 4.00 libmpr.so.
 * Based on Arcane Lantern's work (https://github.com/ArcaneLantern) and
 * contributor lynchseattle (xmlmeta_a7r5_v1 PR #9, placed cleanly in LOAD[6] RX
 * without touching .rela.dyn).
 *
 * Reads runtime RW flag at LOAD[7] (mpr_og_rw_va = 0x470000):
 *   0           -> 100% stock g_videoParamComb (2160), MP4 height (2160), & Clip XML
 *   0x3233474f  -> og_videoParamComb (2560), MP4 height (2560), XML height=2560 aspect="3:2"
 *   0x35333257  -> w235_videoParamComb (1632), MP4 height (1632), XML height=1632 aspect="2.35:1"
 * CalcCodecLevel hook maps 2560 & 1632 -> 2160 for clean Level 5.0/5.1/5.2 while keeping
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
    sub     w17, w16, w17
    cbz     w17, 2f
    movz    w17, #0x3257
    movk    w17, #0x3533, lsl #16
    sub     w17, w16, w17
    cbz     w17, 3f
    ldr     \reg, [\reg, #0xa50]
    ret
2:
    adrp    \reg, mpr_og_comb_va
    add     \reg, \reg, :lo12:mpr_og_comb_va
    ret
3:
    adrp    \reg, mpr_w235_comb_va
    add     \reg, \reg, :lo12:mpr_w235_comb_va
    ret
.endm

DEFINE_COMB_GETTER x0
DEFINE_COMB_GETTER x1
DEFINE_COMB_GETTER x25

/* Ver. 4.23: Height-reading g_videoParamComb getters at 0x0d2e38 (Main, fps=[x20+#0x770])
 * and 0x0d3118 (Sub, fps=[x20+#0x78c]). DefStruct::FrameRate: 0=23.976p, 1=24p, 2=25p, 3=29.97p
 * are 3:2 Open Gate safe; >= 4 (50i/50p/59.94i/59.94p/100p/120p/200p/240p) MUST stay stock 2160! */
.macro DEFINE_COMB_X24_GUARDED name, fps_off
.global \name
\name:
    adrp    x16, mpr_og_rw_va
    add     x16, x16, :lo12:mpr_og_rw_va
    ldr     w16, [x16]
    movz    w17, #0x474f
    movk    w17, #0x3233, lsl #16
    sub     w17, w16, w17
    cbz     w17, 2f
    movz    w17, #0x3257
    movk    w17, #0x3533, lsl #16
    sub     w17, w16, w17
    cbz     w17, 3f
1:
    ldr     x24, [x24, #0xa50]
    ret
2:
    ldr     w17, [x20, #\fps_off]
    cmp     w17, #3
    b.hi    1b
    adrp    x24, mpr_og_comb_va
    add     x24, x24, :lo12:mpr_og_comb_va
    ret
3:
    adrp    x24, mpr_w235_comb_va
    add     x24, x24, :lo12:mpr_w235_comb_va
    ret
.endm

DEFINE_COMB_X24_GUARDED mpr_og_comb_x24_main, 0x770
DEFINE_COMB_X24_GUARDED mpr_og_comb_x24_sub,  0x78c

/* Hooks at 0x222a34 and 0x222a80 in pure leaf function 0x2229bc (B, NOT BL! replaces: mov w6, #0x870).
 * NEVER touches x30 (caller return address); preserves NZCV and all regs except w6, x16, x17.
 * Ver. 4.23: Guard OG32 against [x1 + 0x18] > 3 (50p/60p/100p/120p+ -> stock 2160). */
.macro DEFINE_MP4_HEIGHT name, ret_sym
.global \name
\name:
    adrp    x16, mpr_og_rw_va
    add     x16, x16, :lo12:mpr_og_rw_va
    ldr     w16, [x16]
    movz    w17, #0x474f
    movk    w17, #0x3233, lsl #16
    sub     w17, w16, w17
    cbz     w17, 2f
    movz    w17, #0x3257
    movk    w17, #0x3533, lsl #16
    sub     w17, w16, w17
    cbz     w17, 3f
1:
    mov     w6, #0x870
    b       \ret_sym
2:
    ldr     w17, [x1, #0x18]
    cmp     w17, #3
    b.hi    1b
    mov     w6, #0xa00
    b       \ret_sym
3:
    mov     w6, #0x660
    b       \ret_sym
.endm

DEFINE_MP4_HEIGHT mpr_og_mp4_height_1, mpr_mp4_h1_ret
DEFINE_MP4_HEIGHT mpr_og_mp4_height_2, mpr_mp4_h2_ret

/* Hooks at 0x2225e4 (avc1) and 0x222748 (hvc1) in pure leaf function 0x2225b8 CalcCodecLevel
 * (B, NOT BL! replaces: ldrh w0, [x1, #0x28]). NEVER touches x30!
 * Maps 2560 & 1632 -> 2160 for Level 5.0/5.1/5.2; 1080, 2160, and 8K (4320) pass through unchanged. */
.macro DEFINE_CODEC_LEVEL_H name, ret_sym
.global \name
\name:
    ldrh    w0, [x1, #0x28]
    cmp     w0, #0xa00
    b.eq    1f
    cmp     w0, #0x660
    b.ne    2f
1:
    mov     w0, #0x870
2:
    b       \ret_sym
.endm

DEFINE_CODEC_LEVEL_H mpr_og_codec_level_avc1, mpr_cl_avc1_ret
DEFINE_CODEC_LEVEL_H mpr_og_codec_level_hvc1, mpr_cl_hvc1_ret

/* Hook at 0x252e40 (B, replaces: ldrh w0, [x20, #0x5e]; returns to 0x252e64).
 * Rewrites NrtMetaWrapper::Init VideoLayout height & aspectRatio enum for 3840-wide
 * 4K clips when active flag is OG32 (2560 / enum 5 -> "3:2") or W235 (1632 / enum 6 -> "2.35:1").
 * Preserves x1..x7, x19..x30, sp identically to stock. */
.global mpr_og_xml_init
mpr_og_xml_init:
    ldrh    w0, [x20, #0x5e]
    ldr     w9, [x20, #0x48]
    ldrh    w8, [x20, #0x5c]
    cmp     w8, #0xf00
    b.ne    .Lxml_done
    adrp    x10, mpr_og_rw_va
    add     x10, x10, :lo12:mpr_og_rw_va
    ldr     w10, [x10]
    movz    w8, #0x474f
    movk    w8, #0x3233, lsl #16
    cmp     w10, w8
    b.ne    .Lxml_chk_w235
    /* Ver. 4.23: Guard OG32 XML against 50/60/100/120p (num=[x20+#0x54], den=[x20+#0x58]; allow num <= 31*den). */
    ldr     w10, [x20, #0x54]
    ldr     w11, [x20, #0x58]
    cbz     w11, .Lxml_done
    mov     w8, #31
    mul     w8, w8, w11
    cmp     w10, w8
    b.hi    .Lxml_done
    cmp     w0, #0x870
    b.eq    .Lxml_set_og32
    cmp     w0, #0xa00
    b.ne    .Lxml_done
.Lxml_set_og32:
    mov     w0, #0xa00
    mov     w9, #5
    b       .Lxml_done
.Lxml_chk_w235:
    movz    w8, #0x3257
    movk    w8, #0x3533, lsl #16
    cmp     w10, w8
    b.ne    .Lxml_done
    cmp     w0, #0x870
    b.eq    .Lxml_set_w235
    cmp     w0, #0x660
    b.ne    .Lxml_done
.Lxml_set_w235:
    mov     w0, #0x660
    mov     w9, #6
.Lxml_done:
    strb    wzr, [x29, #0x80]
    str     w0,  [x29, #0x74]
    mov     w8,  #1
    strb    w8,  [x29, #0x78]
    strb    wzr, [x29, #0xa8]
    str     wzr, [x29, #0xac]
    str     w9,  [x29, #0x7c]
    b       mpr_xml_init_ret

/* Hook at 0x247638 (B, replaces: stp x29, x30, [sp, #-0x20]!).
 * Clip-XML aspect enum -> SSO std::string (returned via x8, x0 = x8):
 *   enum 5 -> "3:2"    (len 3)
 *   enum 6 -> "2.35:1" (len 6)
 *   all other enums -> stock function at 0x24763c. */
.global mpr_og_xml_aspect
mpr_og_xml_aspect:
    ldr     w9, [x0]
    cmp     w9, #5
    b.eq    1f
    cmp     w9, #6
    b.eq    2f
    stp     x29, x30, [sp, #-0x20]!
    b       mpr_xml_asp_ret
1:
    add     x9, x8, #0x10
    str     x9, [x8]
    mov     x9, #3
    str     x9, [x8, #8]
    movz    w9, #0x3a33
    movk    w9, #0x0032, lsl #16
    str     w9, [x8, #0x10]
    mov     x0, x8
    ret
2:
    add     x9, x8, #0x10
    str     x9, [x8]
    mov     x9, #6
    str     x9, [x8, #8]
    movz    x9, #0x2e32
    movk    x9, #0x3533, lsl #16
    movk    x9, #0x313a, lsl #32
    str     x9, [x8, #0x10]
    mov     x0, x8
    ret
