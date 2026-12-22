/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.18 De-Squeeze Display op-0x147 LCD options-table preview hook trampoline.
 * Replaces `bl 0x352135c` at appFw.so VA 0x352318c. Preserves serializer ABI (x0..x4, x30),
 * calls r5_dsq_hook_c(x1), and tail-branches to stock serializer transmit (0x352135c).
 *
 * Adapted from Arcane Lantern dsq_menu_a7r5.c (PRV-3) and contributor lynchseattle.
 */
.section .text.r5_dsq_opt_hook,"ax",@progbits
.p2align 2
.global r5_dsq_opt_hook
.type r5_dsq_opt_hook,@function
r5_dsq_opt_hook:
 stp x0, x1, [sp, #-0x30]!
 stp x2, x3, [sp, #0x10]
 stp x4, x30, [sp, #0x20]
 mov x0, x1
 bl  r5_dsq_hook_c
 ldp x4, x30, [sp, #0x20]
 ldp x2, x3, [sp, #0x10]
 ldp x0, x1, [sp], #0x30
 b   r5_dsq_native_transmit
.size r5_dsq_opt_hook, .-r5_dsq_opt_hook
