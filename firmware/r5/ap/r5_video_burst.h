/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.18 Video & Burst Control Runtime (AP menus 0x642..0x645 + op-0x147 De-Squeeze +
 * AP->CP 0xE7 VIDB IPC + AP->MPR Open Gate sync + eMMC VIDBST.BIN persistence).
 *
 * Open Gate 3:2 (3840x2560) and Anamorphic De-Squeeze op-0x147 preview geometry adapted from:
 *   Copyright (C) 2026 Arcane Lantern <https://github.com/ArcaneLantern> (GPL-3.0-only + NOTICE)
 *   and contributor lynchseattle (A7R V 4.00 Open Gate & De-Squeeze port).
 * See build_support/LICENSE.ArcaneLantern, NOTICE.ArcaneLantern & THIRD_PARTY_NOTICES.md.
 */
#ifndef R5_VIDEO_BURST_H
#define R5_VIDEO_BURST_H

#include <stddef.h>
#include <stdint.h>
#include "r5_vidbst_proto.h"

/* ============================================================================
 * Ver. 4.18 Private Menu IDs (strictly non-overlapping rows & resource blocks):
 *  - MID 0x642: 3:2 全画幅 Open Gate  (Setup -> Display Option, gid=0x3a, slot 13)
 *      Rows: 0x1750..0x1751 (2 rows), Res: 0x02ff4870..0x02ff4874, Icon: 0x02001e7c
 *  - MID 0x643: RAW 色深模式          (Shooting -> Drive Mode,  gid=0x05, slot 12)
 *      Rows: 0x1758..0x175a (3 rows), Res: 0x02ff4880..0x02ff4885, Icon: 0x02001e7d
 *  - MID 0x644: 电子连拍加速          (Shooting -> Drive Mode,  gid=0x05, slot 13)
 *      Rows: 0x1760..0x1761 (2 rows), Res: 0x02ff4890..0x02ff4894, Icon: 0x02001e7e
 *  - MID 0x645: 反挤压显示            (Setup -> Display Option, gid=0x3a, slot 14)
 *      Rows: 0x1768..0x1770 (9 rows), Res: 0x02ff48a0..0x02ff48ab, Icon: 0x02001e7f
 * ============================================================================ */

#define R5_OG_MENU_ID           0x642u
#define R5_OG_ROW_FIRST         0x1750u
#define R5_OG_ROW_COUNT         VIDB_OG_COUNT       /* 2 */
#define R5_OG_TITLE_RESOURCE    0x02ff4870u
#define R5_OG_NAME_RESOURCE     0x02ff4871u         /* +0..+1 */
#define R5_OG_HELP_RESOURCE     0x02ff4874u
#define R5_OG_ICON_ID           0x02001e7cu

#define R5_RAWBIT_MENU_ID       0x643u
#define R5_RAWBIT_ROW_FIRST     0x1758u
#define R5_RAWBIT_ROW_COUNT     VIDB_RAWBIT_COUNT   /* 3 */
#define R5_RAWBIT_TITLE_RESOURCE 0x02ff4880u
#define R5_RAWBIT_NAME_RESOURCE  0x02ff4881u        /* +0..+2 */
#define R5_RAWBIT_HELP_RESOURCE  0x02ff4885u
#define R5_RAWBIT_ICON_ID       0x02001e7du

#define R5_BURST_MENU_ID        0x644u
#define R5_BURST_ROW_FIRST      0x1760u
#define R5_BURST_ROW_COUNT      VIDB_BURST_COUNT    /* 2 */
#define R5_BURST_TITLE_RESOURCE 0x02ff4890u
#define R5_BURST_NAME_RESOURCE  0x02ff4891u         /* +0..+1 */
#define R5_BURST_HELP_RESOURCE  0x02ff4894u
#define R5_BURST_ICON_ID        0x02001e7eu

#define R5_DSQ_MENU_ID          0x645u
#define R5_DSQ_ROW_FIRST        0x1768u
#define R5_DSQ_ROW_COUNT        VIDB_DSQ_COUNT      /* 9 */
#define R5_DSQ_TITLE_RESOURCE   0x02ff48a0u
#define R5_DSQ_NAME_RESOURCE    0x02ff48a1u         /* +0..+8 */
#define R5_DSQ_HELP_RESOURCE    0x02ff48abu
#define R5_DSQ_ICON_ID          0x02001e7fu

extern unsigned char r5_og_menu_descriptor[0xc0];
extern unsigned char r5_rawbit_menu_descriptor[0xc0];
extern unsigned char r5_burst_menu_descriptor[0xc0];
extern unsigned char r5_dsq_menu_descriptor[0xc0];

/* Pure host-testable file codec & op-0x147 De-Squeeze packet rewrite */
void r5_vidbst_encode_file(uint8_t og_en, uint8_t rawbit, uint8_t burst, uint8_t dsq,
                           uint8_t out[VIDB_FILE_SIZE]);
int  r5_vidbst_decode_file(const uint8_t *in, size_t len, struct r5_vidbst_file *out);
int  r5_dsq_rewrite_packet(uint8_t *buf, uint32_t dsq_mode, uint32_t og_enable);

/* Menu integration hooks (UI thread, zero IO) */
void r5_vidbst_menu_register_extra(void *m);
void r5_vidbst_rows_register_extra(void *m);
unsigned r5_vidbst_menu_row_available(unsigned id);
unsigned r5_vidbst_row_parent(unsigned id);
const char *r5_vidbst_menu_text(unsigned id);
unsigned r5_vidbst_og_gui_changed(void);
unsigned r5_vidbst_rawbit_gui_changed(void);
unsigned r5_vidbst_burst_gui_changed(void);
unsigned r5_vidbst_dsq_gui_changed(void);

/* Still-synthesis strong-constraint mutex hook */
int  r5_vidbst_burst_blocked(void);
void r5_vidbst_force_burst_off(void);

/* Live state getters (lock-free) */
uint32_t r5_vidbst_og_enabled(void);
uint32_t r5_vidbst_rawbit_mode(void);
uint32_t r5_vidbst_burst_enabled(void);
uint32_t r5_vidbst_dsq_mode(void);

/* Worker lifecycle (boot + periodic service) */
void r5_vidbst_boot(int cold);
void r5_vidbst_service(void);

/* Native op-0x147 LCD options-table hook (called from r5_dsq_opt_hook.S) */
void r5_dsq_hook_c(uint8_t *buf);

#endif
