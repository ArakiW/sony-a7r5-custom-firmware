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

// Movie REC Start (0x34c3424) & REC Stop (0x34ec590) audio gate hooks.
// Preserves x0..x7 and caller SP ([sp], [sp,#8]) on stock fallthrough to 0x2dc363c
// when custom REC Start/Stop sound is OFF; when custom REC sound is armed, fires
// kind17/18 directly (bypassing native Movie Audio Signals Start/End=Off gate)
// and returns 0 so stock kind5/6 beep is skipped.
.balign 16
.global r5_dispatch_rec_start_gate
.type r5_dispatch_rec_start_gate,%function
r5_dispatch_rec_start_gate:
    stp x29, x30, [sp, #-0x50]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    bl r5sound_rec_start_gate
    mov w9, w0
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x29, x30, [sp], #0x50
    cbz w9, .Lrec_start_handled
    b r5ss_native_rec_audio_gate
.Lrec_start_handled:
    mov w0, #0
    ret
.size r5_dispatch_rec_start_gate,.-r5_dispatch_rec_start_gate

.balign 16
.global r5_dispatch_rec_stop_gate
.type r5_dispatch_rec_stop_gate,%function
r5_dispatch_rec_stop_gate:
    stp x29, x30, [sp, #-0x50]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    bl r5sound_rec_stop_gate
    mov w9, w0
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x29, x30, [sp], #0x50
    cbz w9, .Lrec_stop_handled
    b r5ss_native_rec_audio_gate
.Lrec_stop_handled:
    mov w0, #0
    ret
.size r5_dispatch_rec_stop_gate,.-r5_dispatch_rec_stop_gate
