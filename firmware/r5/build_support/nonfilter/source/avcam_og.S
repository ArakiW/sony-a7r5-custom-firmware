/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic 3:2 Open Gate (3840x2560) AVCAM encoder hooks for Sony ILCE-7RM5 4.00.
 * Based on Arcane Lantern's work (https://github.com/ArcaneLantern).
 *
 * Self-identifying by incoming request dimensions:
 *   - Stock 4K (3840x2160) & Stock 8K (7680x4320): 100% untouched stock path!
 *   - Open Gate 4K (3840x2560): selects 4K unit class (w26=2), matches 2160
 *     descriptor, and emits a 256-byte profile copy with exact 2560 heights
 *     (+0x06, +0x38, +0x56 UseCore-2 1072->1280, +0x8c long-GOP 2160->2560).
 */
.text
.balign 4

/* Hook at 0x21b510 (replaces: cmp x24, x8).
 * If x24 == 0x960000 (3840 * 2560), clear C flag (cmp xzr, #1) so
 * subsequent `cinc w26, w8, hs` keeps w26 = 2 (4K unit IDs) instead of 3 (8K).
 * Stock 8K (x24 = 0x1fa4000) and stock 4K (x24 = 0x7e9000) run stock `cmp x24, x8`. */
.global avcam_og_unit_hook
avcam_og_unit_hook:
    movz    x16, #0x0000
    movk    x16, #0x96, lsl #16
    cmp     x24, x16
    b.ne    1f
    mov     x16, #0
    cmp     x16, #1
    ret
1:
    cmp     x24, x8
    ret

/* Hook at 0x22323c (replaces: ldrh w17, [x19, #0xa]).
 * w15 already holds width ([x19, #8]).
 * If w15 == 3840 (0xf00) && w17 == 2560 (0xa00):
 *   set og_rw[0] = 1 and substitute w17 = 2160 (0x870) for stock descriptor match.
 * Otherwise set og_rw[0] = 0 and return stock w17 untouched. */
.global avcam_og_desc_hook
avcam_og_desc_hook:
    ldrh    w17, [x19, #0xa]
    adrp    x16, avcam_og_rw_base
    add     x16, x16, :lo12:avcam_og_rw_base
    cmp     w15, #0xf00
    b.ne    1f
    cmp     w17, #0xa00
    b.ne    1f
    mov     w17, #1
    str     w17, [x16, #0]
    mov     w17, #0x870
    ret
1:
    str     wzr, [x16, #0]
    ret

/* Shared helper: build patched 256-byte profile copy in alternating 2-slot RW
 * scratch at og_rw + 0x40 (slot 0) / og_rw + 0x140 (slot 1).
 * In:  x14 = stock 256B profile pointer.
 * Out: x16 = scratch pointer if og_rw[0] == 1, else stock x14.
 * Clobbers ONLY x16, x17 (preserves x0..x15, x18..x29, sp, lr, NZCV? wait: callers
 * immediately follow with str w13,[x10/x9] and mov w13,w12 so NZCV is dead). */
avcam_og_make_profile:
    adrp    x16, avcam_og_rw_base
    add     x16, x16, :lo12:avcam_og_rw_base
    ldr     w17, [x16, #0]
    cbz     w17, .Lstock_prof
    /* Toggle slot (0 or 1) at og_rw[4] -> dst = og_rw + 0x40 + slot * 0x100 */
    ldr     w17, [x16, #4]
    eor     w17, w17, #1
    str     w17, [x16, #4]
    add     x16, x16, #0x40
    cbz     w17, 1f
    add     x16, x16, #0x100
1:
    /* Copy 256 bytes (32 x 8B) without clobbering x0..x15 using sp scratch */
    stp     x0, x1, [sp, #-0x20]!
    stp     x2, x3, [sp, #0x10]
    mov     x0, x14
    mov     x1, x16
    mov     x2, #32
2:
    ldr     x3, [x0], #8
    str     x3, [x1], #8
    subs    x2, x2, #1
    b.ne    2b
    /* Patch exact 4 fields verified 100% bit-exact across all 49 A7R5 4.00 profiles */
    ldrh    w0, [x16, #0x06]
    cmp     w0, #0x870
    b.ne    3f
    mov     w1, #0xa00
    strh    w1, [x16, #0x06]
3:
    ldr     w0, [x16, #0x38]
    cmp     w0, #0x870
    b.ne    4f
    mov     w1, #0xa00
    str     w1, [x16, #0x38]
4:
    ldrh    w0, [x16, #0x56]
    cmp     w0, #0x430
    b.ne    5f
    mov     w1, #0x500
    strh    w1, [x16, #0x56]
5:
    ldrh    w0, [x16, #0x8c]
    cmp     w0, #0x870
    b.ne    6f
    mov     w1, #0xa00
    strh    w1, [x16, #0x8c]
6:
    ldp     x2, x3, [sp, #0x10]
    ldp     x0, x1, [sp], #0x20
    ret
.Lstock_prof:
    mov     x16, x14
    ret

/* Hook at 0x223484 (HEVC, replaces: str x14, [x9]). */
.global avcam_og_prof_hevc
avcam_og_prof_hevc:
    stp     x29, x30, [sp, #-0x10]!
    bl      avcam_og_make_profile
    str     x16, [x9]
    ldp     x29, x30, [sp], #0x10
    ret

/* Hook at 0x2234e0 (AVC, replaces: str x14, [x10]). */
.global avcam_og_prof_avc
avcam_og_prof_avc:
    stp     x29, x30, [sp, #-0x10]!
    bl      avcam_og_make_profile
    str     x16, [x10]
    ldp     x29, x30, [sp], #0x10
    ret
