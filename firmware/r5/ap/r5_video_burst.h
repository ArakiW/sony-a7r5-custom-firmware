/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.25 Video & Burst Control Runtime (AP menus 0x643/0x644 +
 * AP->CP 0xE7 VIDB IPC + eMMC VIDBST.BIN persistence + /usr/data/lut/AAA bootstrap).
 * All Open Gate / 2.35:1 / De-Squeeze menus & hooks removed for 100% stock video pipeline.
 */
#ifndef R5_VIDEO_BURST_H
#define R5_VIDEO_BURST_H

#include <stddef.h>
#include <stdint.h>
#include "r5_vidbst_proto.h"

/* ============================================================================
 * Ver. 4.27 Active Burst, Bit-Depth & S1 Hi-Res LV Menu IDs (strictly non-overlapping):
 *  - MID 0x642: 半按高清取景          (Setup -> Finder/Monitor, gid=0x38, slot 14)
 *      Rows: 0x1750..0x1751 (2 rows), Res: 0x02ff4870..0x02ff4874, Icon: 0x02001e7c
 *  - MID 0x643: RAW 色深模式          (Shooting -> Drive Mode,  gid=0x05, slot 12)
 *      Rows: 0x1758..0x175a (3 rows), Res: 0x02ff4880..0x02ff4885, Icon: 0x02001e7d
 *  - MID 0x644: 电子连拍加速          (Shooting -> Drive Mode,  gid=0x05, slot 13)
 *      Rows: 0x1760..0x1761 (2 rows), Res: 0x02ff4890..0x02ff4894, Icon: 0x02001e7e
 * ============================================================================ */

#define R5_S1HIRES_MENU_ID        0x642u
#define R5_S1HIRES_ROW_FIRST      0x1750u
#define R5_S1HIRES_ROW_COUNT      VIDB_S1_COUNT      /* 2 */
#define R5_S1HIRES_TITLE_RESOURCE 0x02ff4870u
#define R5_S1HIRES_NAME_RESOURCE  0x02ff4871u        /* +0..+1 */
#define R5_S1HIRES_HELP_RESOURCE  0x02ff4874u
#define R5_S1HIRES_ICON_ID        0x02001e7cu

#define R5_RAWBIT_MENU_ID        0x643u
#define R5_RAWBIT_ROW_FIRST      0x1758u
#define R5_RAWBIT_ROW_COUNT      VIDB_RAWBIT_COUNT   /* 3 */
#define R5_RAWBIT_TITLE_RESOURCE 0x02ff4880u
#define R5_RAWBIT_NAME_RESOURCE  0x02ff4881u         /* +0..+2 */
#define R5_RAWBIT_HELP_RESOURCE  0x02ff4885u
#define R5_RAWBIT_ICON_ID        0x02001e7du

#define R5_BURST_MENU_ID         0x644u
#define R5_BURST_ROW_FIRST       0x1760u
#define R5_BURST_ROW_COUNT       VIDB_BURST_COUNT    /* 2 */
#define R5_BURST_TITLE_RESOURCE  0x02ff4890u
#define R5_BURST_NAME_RESOURCE   0x02ff4891u         /* +0..+1 */
#define R5_BURST_HELP_RESOURCE   0x02ff4894u
#define R5_BURST_ICON_ID         0x02001e7eu

extern unsigned char r5_s1hires_menu_descriptor[0xc0];
extern unsigned char r5_rawbit_menu_descriptor[0xc0];
extern unsigned char r5_burst_menu_descriptor[0xc0];

/* Pure host-testable VIDBST.BIN file codec */
void r5_vidbst_encode_file(uint8_t og_en, uint8_t rawbit, uint8_t burst, uint8_t dsq,
                           uint8_t s1hires, uint8_t out[VIDB_FILE_SIZE]);
int  r5_vidbst_decode_file(const uint8_t *in, size_t len, struct r5_vidbst_file *out);

/* Menu integration hooks (UI thread, zero IO) */
void r5_vidbst_menu_register_extra(void *m);
void r5_vidbst_rows_register_extra(void *m);
unsigned r5_vidbst_menu_row_available(unsigned id);
unsigned r5_vidbst_row_parent(unsigned id);
const char *r5_vidbst_menu_text(unsigned id);
unsigned r5_vidbst_s1hires_gui_changed(void);
unsigned r5_vidbst_rawbit_gui_changed(void);
unsigned r5_vidbst_burst_gui_changed(void);

/* Still-synthesis strong-constraint mutex hook */
int  r5_vidbst_burst_blocked(void);
void r5_vidbst_force_burst_off(void);

/* Live state getters (lock-free; og_enabled & dsq_mode return 0 for clean telemetry compat) */
uint32_t r5_vidbst_og_enabled(void);
uint32_t r5_vidbst_s1hires_enabled(void);
uint32_t r5_vidbst_rawbit_mode(void);
uint32_t r5_vidbst_burst_enabled(void);
uint32_t r5_vidbst_dsq_mode(void);

/* Worker lifecycle (boot + periodic service) */
void r5_vidbst_boot(int cold);
void r5_vidbst_service(void);

/* Ver. 4.38 Zero-Cable FL2/FL3 Auto-Heal (heals stock BACKUP.BIN 0->10/11 on load) */
void r5_fl23_heal_slots(uint32_t dst[18], const uint32_t src[18]);
void r5_fl23_load_hook(void *desc, const uint32_t *src);

#endif
