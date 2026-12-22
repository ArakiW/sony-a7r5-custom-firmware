/* Private menus always return valid native Fn/menu icons. Preserve selection,
 * text and every other MID. The displaced CMP sets the original NZCV before
 * the branch at 0x1bd63b8. */
.section .text.r5_filter_menu_icon_query434,"ax",@progbits
.p2align 2
.global r5_filter_menu_icon_query434
.type r5_filter_menu_icon_query434,@function
r5_filter_menu_icon_query434:
 cmp w1, #0x430
 b.eq 2f
 cmp w1, #0x443
 b.eq 2f
 cmp w1, #0x635
 b.eq 2f
 cmp w1, #0x638
 b.eq 2f
 cmp w1, #0x63b
 b.eq 2f
 cmp w1, #0x63c
 b.eq 2f
 cmp w1, #0x63d
 b.eq 2f
 cmp w1, #0x63e
 b.eq 2f
 cmp w1, #0x63f
 b.eq 2f
 cmp w1, #0x640
 b.eq 2f
 cmp w1, #0x641
 b.eq 2f
 cmp w1, #0x636
 b.eq 3f
 cmp w1, #0x637
 b.eq 3f
 cmp w1, #0x639
 b.eq 3f
 cmp w1, #0x63a
 b.ne 1f
3:
 movz w0, #0x48eb
 movk w0, #0x0200, lsl #16
 ret
2:
 movz w0, #0x2290
 movk w0, #0x0200, lsl #16
 ret
1:
 cmp w1, #0xca4
 b r5_native_menu_icon_continue434
.size r5_filter_menu_icon_query434, .-r5_filter_menu_icon_query434
