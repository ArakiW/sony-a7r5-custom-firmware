.syntax unified
.arch armv7-a
.thumb
.section .text.r5ss_guard_dispatch,"ax",%progbits
.global r5ss_cp_guard_consume
.global r5ss_cp_guard_cleanup
.global r5ss_cp_guard_pin
.global r5ss_cp_guard_prereq
.global r5ss_cp_guard_original
.thumb_func
r5ss_cp_guard_consume:
 ldr r3,=r5_cp_stage413_consume
 ldr r2,=r5ss_cp_extended_consume
 b 1f
.thumb_func
r5ss_cp_guard_pin:
 ldr r3,=0x19904d
 ldr r2,=r5ss_cp_focus_pin_hook
 b 1f
.thumb_func
r5ss_cp_guard_prereq:
 ldr r3,=0x655b17
 ldr r2,=r5ss_cp_prereq_hook
 b 1f
.thumb_func
r5ss_cp_guard_cleanup:
 ldr r2,=0x10a66e0
 ldrb r2,[r2,#2]
 subs r2,#17
 cmp r2,#1
 bhi .Lguard_original
 ldr r2,=r5ss_cp_completion_hook
 adr r3,.Lguard_original
 adds r3,#1
1:
 push {r0-r4,lr}
 bl r5ss_cp_sound_page_error
 cmp r0,#0
 pop {r0-r4,lr}
 it eq
 moveq r3,r2
.Ldispatch:
 bx r3
.balign 4
.thumb_func
r5ss_cp_guard_original:
.Lguard_original:
 push {r4-r7,lr}
 add r7,sp,#12
 .hword 0xbf00,0xbf00
 .ltorg
