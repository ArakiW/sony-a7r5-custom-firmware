/* Ver. 4.18: Dedicated 70x60 custom Fn tile icons (0x02001E70..0x02001E7F) in Bank 0
 * (image_00_23_IPSX.uxc & image_00_32_IPSX.uxc) for all 16 custom firmware features.
 * Preserve selection, text and every other MID. The displaced CMP sets the original
 * NZCV before the branch at 0x1bd63b8. */
.section .text.r5_filter_menu_icon_query434,"ax",@progbits
.p2align 2
.global r5_filter_menu_icon_query434
.type r5_filter_menu_icon_query434,@function
r5_filter_menu_icon_query434:
 cmp w1, #0x635
 b.eq .Licon_filter
 cmp w1, #0x63b
 b.eq .Licon_uhdr
 cmp w1, #0x63e
 b.eq .Licon_mexp
 cmp w1, #0x63c
 b.eq .Licon_rf
 cmp w1, #0x63f
 b.eq .Licon_fstack
 cmp w1, #0x640
 b.eq .Licon_pxshift
 cmp w1, #0x63d
 b.eq .Licon_spot
 cmp w1, #0x430
 b.eq .Licon_wfm
 cmp w1, #0x443
 b.eq .Licon_wfm
 cmp w1, #0x641
 b.eq .Licon_dcal
 cmp w1, #0x638
 b.eq .Licon_lenswb
 cmp w1, #0x64a
 b.eq .Licon_shutter
 cmp w1, #0x637
 b.eq .Licon_shutter
 cmp w1, #0x639
 b.eq .Licon_focus
 cmp w1, #0x63a
 b.eq .Licon_focus
 cmp w1, #0x645
 b.eq .Licon_recstart
 cmp w1, #0x646
 b.eq .Licon_recstart
 cmp w1, #0x647
 b.eq .Licon_recstop
 cmp w1, #0x648
 b.eq .Licon_recstop
 cmp w1, #0x642
 b.eq .Licon_s1hires
 cmp w1, #0x643
 b.eq .Licon_rawbit
 cmp w1, #0x644
 b.eq .Licon_burst
 cmp w1, #0x649
 b.eq .Licon_localsend
 cmp w1, #0xca4
 b r5_native_menu_icon_continue434

.Licon_filter:
 movz w0, #0x1e70
 b .Lret_bank0
.Licon_uhdr:
 movz w0, #0x1e71
 b .Lret_bank0
.Licon_mexp:
 movz w0, #0x1e72
 b .Lret_bank0
.Licon_rf:
 movz w0, #0x1e73
 b .Lret_bank0
.Licon_fstack:
 movz w0, #0x1e74
 b .Lret_bank0
.Licon_pxshift:
 movz w0, #0x1e75
 b .Lret_bank0
.Licon_spot:
 movz w0, #0x1e76
 b .Lret_bank0
.Licon_wfm:
 movz w0, #0x1e77
 b .Lret_bank0
.Licon_dcal:
 movz w0, #0x1e78
 b .Lret_bank0
.Licon_lenswb:
 movz w0, #0x1e79
 b .Lret_bank0
.Licon_shutter:
 movz w0, #0x1e7a
 b .Lret_bank0
.Licon_focus:
 movz w0, #0x1e7b
 b .Lret_bank0
.Licon_s1hires:
 movz w0, #0x1e7c
 b .Lret_bank0
.Licon_rawbit:
 movz w0, #0x1e7d
 b .Lret_bank0
.Licon_burst:
 movz w0, #0x1e7e
 b .Lret_bank0
.Licon_recstart:
 movz w0, #0x1e84
 b .Lret_bank0
.Licon_recstop:
 movz w0, #0x1e85
 b .Lret_bank0
.Licon_localsend:
 movz w0, #0x1e86
.Lret_bank0:
 movk w0, #0x0200, lsl #16
 ret
.size r5_filter_menu_icon_query434, .-r5_filter_menu_icon_query434
