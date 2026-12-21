// Playback UHDR badge hook at 0x23de6b8 (translator_icon_content_info_hlg_still_image::translate).
// Preserves all native HLG still badges untouched; displays UHDR sprite (0x02001e9f) only for
// non-HLG still JPGs present in our lock-free in-memory UHDR index.
.text
.balign 16
.global r5_uhdr_playback_badge
.type r5_uhdr_playback_badge,%function
r5_uhdr_playback_badge:
    stp x29, x30, [sp, #-0x30]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    mov x0, x3
    bl r5_uhdr_playback_badge_id
    mov w8, w0
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x29, x30, [sp], #0x30
    cbz w8, .Lnative
    str w8, [x1, #0x3c]
    ret
.Lnative:
    mov w0, #-1
    b uhdr_hlg_badge_continue
.size r5_uhdr_playback_badge,.-r5_uhdr_playback_badge
