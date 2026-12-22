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

/* Hook at 0x21b510 (replaces: cmp x24, x8).
 * If x24 == 0x960000 (3840 * 2560), clear C flag (cmp xzr, #1) so
 * subsequent `cinc w26, w8, hs` keeps w26 = 2 (4K unit IDs) instead of 3 (8K). */
.global avcam_og_unit_hook
avcam_og_unit_hook:
    movz    x16, #0x96, lsl #16
    cmp     x24, x16
    b.ne    1f
    cmp     xzr, x16
    ret
1:
    cmp     x24, x8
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
 * Preserves x0..x15, x18..x30, sp (clobbers only x16, x17, NZCV). */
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
    stp     x0, x1, [sp, #-0x20]!
    ldr     w0, [x16, #0]
    cmp     w0, #0xa00
    b.eq    1f
    cmp     w0, #0x660
    b.ne    .Lstock_prof
1:
    stp     x2, x3, [sp, #0x10]
    mov     w3, w0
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
    /* Patch exact 4 fields across all A7R5 4.00 4K HEVC (+0x8c) & AVC/S-I (+0x90) profiles */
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
    lsr     w1, w3, #1              /* 2560->1280 (0x500), 1632->816 (0x330) */
    cmp     w0, #0x430
    b.eq    42f
    cmp     w0, #0x440
    b.ne    5f
    cmp     w3, #0xa00
    b.eq    42f
    add     w1, w1, #0x10           /* 1088 -> 832 (0x340) for 1632 */
42:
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
    ldp     x2, x3, [sp, #0x10]
    ldp     x0, x1, [sp], #0x20
    ret
.Lstock_prof:
    str     x14, [x17]
    ldp     x0, x1, [sp], #0x20
    ret
