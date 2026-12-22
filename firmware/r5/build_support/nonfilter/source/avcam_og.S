/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic 3:2 Open Gate (3840x2560) & Native 2.35:1 Widescreen (3840x1632)
 * AVCAM encoder hooks for Sony ILCE-7RM5 4.00.
 * Based on Arcane Lantern's work (https://github.com/ArcaneLantern).
 *
 * Self-identifying by incoming request dimensions:
 *   - Stock 4K (3840x2160) & Stock 8K (7680x4320): 100% untouched stock path!
 *   - Open Gate 3:2 (3840x2560): keeps 4K unit class (w26=2), matches 2160 clip
 *     format (code 23) & descriptor, emits 256B profile copy with 2560 heights.
 *   - Native 2.35:1 (3840x1632): stays natively in 4K unit class (6.27M < 8.85M),
 *     matches 2160 clip format (code 23) & descriptor, emits 256B profile copy
 *     with 1632 heights (+0x06, +0x38, +0x56 UseCore-2 1072->816, +0x8c 2160->1632).
 */
.text
.balign 4

/* Hook at 0x197280 (replaces: ldrh w12, [x19, #0xa2]).
 * Maps 3840x2560 and 3840x1632 -> 2160 (0x870) so stock Row 5 (0x38ae28)
 * matches clip format code 23 without modifying the stock clip format table. */
.global avcam_og_clip_hook
avcam_og_clip_hook:
    ldrh    w12, [x19, #0xa2]
    ldrh    w16, [x19, #0xa0]
    cmp     w16, #0xf00
    b.ne    1f
    cmp     w12, #0xa00
    b.eq    2f
    cmp     w12, #0x660
    b.ne    1f
2:
    mov     w12, #0x870
1:
    ret

/* Hook at 0x21b510 (replaces: cmp x24, x8; x8 = 0x870001 > 0).
 * If x24 == 0x960000 (3840 * 2560), compare 0 vs x8 (clears C flag) so
 * subsequent `cinc w26, w8, hs` keeps w26 = 2 (4K unit IDs) instead of 3 (8K). */
.global avcam_og_unit_hook
avcam_og_unit_hook:
    movz    x16, #0x96, lsl #16
    cmp     x24, x16
    csel    x16, xzr, x24, eq
    cmp     x16, x8
    ret

/* Hook at 0x21c174 in setup_imola (replaces: strh w8, [x20, #0xa], ImolaCreateCh.Vsize).
 * Stock setup_imola loads [desc+0x80] (unpatched 2160) at 0x21c154 and stores it to [x20+#0xa]
 * at 0x21c174. NZCV is live across 0x21c154 (for cset w11 at 0x21c15c) but DEAD at 0x21c174,
 * and w8 is immediately overwritten at 0x21c178. Clobbers only w8, x16, x17, NZCV. */
.global avcam_og_vsize_hook
avcam_og_vsize_hook:
    cmp     w8, #0x870
    b.ne    1f
    adrp    x16, avcam_og_rw_base
    add     x16, x16, :lo12:avcam_og_rw_base
    ldr     w17, [x16, #0]
    cmp     w17, #0xa00
    b.eq    2f
    cmp     w17, #0x660
    b.ne    1f
2:
    mov     w8, w17
1:
    strh    w8, [x20, #0xa]
    ret

/* Hook at 0x22323c (replaces: ldrh w17, [x19, #0xa]).
 * CRITICAL: x16 (= 0x90 table stride) is LIVE across 0x22323c for 10 subsequent madd/mul insns!
 * Save/restore x16 cleanly on stack; w15 holds width ([x19, #8]). Stores target_h (0xa00 / 0x660)
 * in og_rw[0] and returns 0x870 for descriptor match; otherwise stores 0 and returns stock w17. */
.global avcam_og_desc_hook
avcam_og_desc_hook:
    str     x16, [sp, #-16]!
    ldrh    w17, [x19, #0xa]
    adrp    x16, avcam_og_rw_base
    add     x16, x16, :lo12:avcam_og_rw_base
    str     wzr, [x16, #0]
    cmp     w15, #0xf00
    b.ne    1f
    cmp     w17, #0xa00
    b.eq    2f
    cmp     w17, #0x660
    b.ne    1f
2:
    str     w17, [x16, #0]
    mov     w17, #0x870
1:
    ldr     x16, [sp], #16
    ret

/* Hooks at 0x223484 (HEVC, replaces: str x14, [x9]) and 0x2234e0 (AVC, str x14, [x10]).
 * In 0x22344c..0x2235c4 (void fn, sole caller 0x21c1fc overwrites x0..x3 immediately),
 * x0..x3, x16, x17, NZCV are dead across both hook sites; x8..x15, x18..x30, sp preserved. */
.global avcam_og_prof_hevc
avcam_og_prof_hevc:
    mov     x17, x9
    b       .Lavcam_prof_common

.global avcam_og_prof_avc
avcam_og_prof_avc:
    mov     x17, x10

.Lavcam_prof_common:
    adrp    x16, avcam_og_rw_base
    add     x16, x16, :lo12:avcam_og_rw_base
    ldr     w3, [x16, #0]
    cmp     w3, #0xa00
    b.eq    1f
    cmp     w3, #0x660
    b.ne    .Lstock_prof
1:
    /* Toggle slot (strictly 0 or 1, immune to cold-boot DRAM garbage) -> dst = og_rw + 0x40 + slot * 0x100 */
    ldr     w0, [x16, #4]
    and     w0, w0, #1
    eor     w0, w0, #1
    str     w0, [x16, #4]
    add     x16, x16, #0x40
    add     x16, x16, x0, lsl #8
    /* Copy 256 bytes (32 x 8B) preserving x14, x16, x17, w3 */
    mov     x2, #256
2:
    subs    x2, x2, #8
    ldr     x0, [x14, x2]
    str     x0, [x16, x2]
    b.ne    2b
    /* Patch exact fields across all A7R5 4.00 4K HEVC (+0x8c) & AVC/S-I (+0x56, +0x90) profiles */
    ldrh    w0, [x16, #0x06]
    cmp     w0, #0x870
    b.ne    3f
    strh    w3, [x16, #0x06]
3:
    ldr     w0, [x16, #0x38]
    cmp     w0, #0x870
    b.ne    4f
    str     w3, [x16, #0x38]
4:
    ldrh    w0, [x16, #0x56]
    sub     w0, w0, #0x430
    tst     w0, #~0x10              /* matches 0x430 (1072) or 0x440 (1088) only */
    b.ne    5f
    lsr     w1, w3, #1              /* 2560->1280 (0x500), 1632->816 (0x330), exact 16-row MB halves */
    strh    w1, [x16, #0x56]
5:
    ldrh    w0, [x16, #0x8c]        /* HEVC (XAVC HS 4K): all 92 profiles store 2160 at +0x8c */
    cmp     w0, #0x870
    b.ne    6f
    strh    w3, [x16, #0x8c]
6:
    ldrh    w0, [x16, #0x90]        /* AVC (XAVC S / S-I 4K): all 86 profiles store 2160 at +0x90 */
    cmp     w0, #0x870
    b.ne    7f
    strh    w3, [x16, #0x90]
7:
    str     x16, [x17]
    ret
.Lstock_prof:
    str     x14, [x17]
    ret
