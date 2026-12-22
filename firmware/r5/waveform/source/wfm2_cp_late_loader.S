/* 4.18 early-boot WFM2 + DCAL + Burst + VFX MLUT + Dynamic Open Gate CP loader, linked at
 * 0x01aa3900 (inside unused tail [0x01aa3900, 0x01aa4000) of the 4 KiB ASPECT page, stored at
 * ASPECT_SOURCE+0x900 = 0x01199900). Strictly outside CP early-boot stack [0x00109d5c, 0x00109f20)
 * and outside r5_sound_page.S CRC [0x01aa3000, +0x868).
 *
 * Called from 0x00108f98 BEFORE 0x005e3f04 BSS clear and BEFORE 0x005efac8 kernel MMU init:
 * 1) Maps 0x01af9000..0x01b00000 (28 KiB in static gap [0x01af8000, 0x01b00000), preserving 4 KiB
 *    guard page above stack top 0x01af8000) RW via early-boot 0x00108768,
 * 2) Verifies FNV-1a over contiguous 12 KiB RX payload from CP_SOURCE (0x011c8000) / NOR (0xd12c0000),
 * 3) Copies 8 KiB RX1 (WFM2+DCAL+Burst+MLUT) -> 0x01af9000, zeroes 4 KiB RW1 -> 0x01afb000,
 *    copies 4 KiB RX2 (Open Gate CP + delta tables) -> 0x01afc000, zeroes 12 KiB RW2 -> 0x01afd000,
 * 4) Cleans D-cache over both RX regions (0x01af9000..0x01afb000 and 0x01afc000..0x01afd000),
 * 5) Remaps 0x01af9000 (8 KiB) RX and 0x01afc000 (4 KiB) RX via 0x00108768, syncs I-cache via 0x001081c4. */
.syntax unified
.arch armv7-a
.arm
.section .text.wfm2_cp_early_loader,"ax",%progbits
.balign 4
.global wfm2_cp_early_loader
wfm2_cp_early_loader:
    push    {r4-r8, lr}
    /* 1. Map 0x01af9000..0x01b00000 (28 KiB = 0x7000) RW via early-boot 0x00108768 */
    ldr     r0, =wfm2_rx
    mov     r1, #0x7000
    mov     r2, r0
    mov     r3, #12
    ldr     r12, =wfm2_native_map
    blx     r12
    /* 2. Select RAM (0x011c8000, intact before 0x005e3f04 BSS clear) or NOR via 0x03e42000 */
    ldr     r6, =wfm2_source
    ldr     r0, =0x03e42000
    ldrb    r8, [r0]
    cmp     r8, #0
    ldrne   r6, =wfm2_source_nor
    /* 3. Verify FNV-1a over 12 KiB (0x3000) contiguous RX payload (8 KiB RX1 + 4 KiB RX2) */
    mov     r0, r6
    mov     r1, #0x3000
    ldr     r2, =0x811c9dc5
    ldr     r3, =0x01000193
1:
    ldrb    r12, [r0], #1
    eor     r2, r2, r12
    mul     r2, r3, r2
    subs    r1, r1, #1
    bne     1b
    ldr     r3, =wfm2_payload_fnv
    cmp     r2, r3
    bne     .Linvalid
    /* 4a. Copy 8 KiB RX1 to 0x01af9000..0x01afb000 */
    ldr     r5, =wfm2_rx
    mov     r7, #0x2000
2:
    ldr     r3, [r6], #4
    str     r3, [r5], #4
    subs    r7, r7, #4
    bne     2b
    /* 4b. Zero 4 KiB RW1 at 0x01afb000..0x01afc000 */
    mov     r7, #0x1000
    mov     r3, #0
3:
    str     r3, [r5], #4
    subs    r7, r7, #4
    bne     3b
    /* 4c. Copy 4 KiB RX2 (Open Gate CP) from r6 (+0x2000) to 0x01afc000..0x01afd000 */
    mov     r7, #0x1000
5:
    ldr     r3, [r6], #4
    str     r3, [r5], #4
    subs    r7, r7, #4
    bne     5b
    /* 4d. Zero 12 KiB RW2 (Open Gate shadow tables) at 0x01afd000..0x01b00000 */
    mov     r7, #0x3000
    mov     r3, #0
6:
    str     r3, [r5], #4
    subs    r7, r7, #4
    bne     6b
    /* 5. Clean D-cache to PoC over RX1 (0x01af9000, 8 KiB) and RX2 (0x01afc000, 4 KiB) */
    ldr     r0, =wfm2_rx
    mov     r1, #0x2000
4:
    mcr     p15, 0, r0, c7, c10, 1
    add     r0, r0, #32
    subs    r1, r1, #32
    bne     4b
    ldr     r0, =wfm2_og_rx
    mov     r1, #0x1000
7:
    mcr     p15, 0, r0, c7, c10, 1
    add     r0, r0, #32
    subs    r1, r1, #32
    bne     7b
    dsb     sy
    /* 6. Remap RX1 (0x01af9000, 8 KiB) and RX2 (0x01afc000, 4 KiB) RX via 0x00108768 */
    ldr     r0, =wfm2_rx
    mov     r1, #0x2000
    mov     r2, r0
    mov     r3, #15
    ldr     r12, =wfm2_native_map
    blx     r12
    ldr     r0, =wfm2_og_rx
    mov     r1, #0x1000
    mov     r2, r0
    mov     r3, #15
    ldr     r12, =wfm2_native_map
    blx     r12
    dsb     sy
    /* 7. Sync I-cache + branch predictor via 0x001081c4 */
    ldr     r12, =wfm2_native_icache_sync
    blx     r12
    pop     {r4-r8, pc}
.Linvalid:
    wfi
    b       .Linvalid
.ltorg
