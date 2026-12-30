#ifndef R5_DCAL_H
#define R5_DCAL_H

#include <stddef.h>
#include <stdint.h>
#include "r5_dcal_proto.h"

/* Private Menu ID 0x641: 屏幕校色 (Settings -> Finder/Monitor, gid=0x38, slot 13).
 * Uses 0x641 (not 0x639 which is 自定义对焦音) and row/res block 0x1740 / 0x02ff4840. */
#define R5_DCAL_MENU_ID        0x641u
#define R5_DCAL_ROW_FIRST      0x1740u
#define R5_DCAL_ROW_COUNT      2u
#define R5_DCAL_TITLE_RESOURCE 0x02ff4840u
#define R5_DCAL_NAME_RESOURCE  0x02ff4841u /* +0=关, +1=开 */
#define R5_DCAL_HELP_RESOURCE  0x02ff4843u

extern unsigned char r5_dcal_menu_descriptor[0xc0];

/* Pure parser / encoder (host-testable without camera IO). */
int r5_dcal_parse(const uint8_t *bytes, size_t len, struct r5_dcal_profile *out_lcd, uint32_t *out_master);
void r5_dcal_encode_empty(uint8_t out[DCAL_FILE_SIZE]);

/* Menu integration hooks (UI thread, zero IO). */
void r5_dcal_menu_register_extra(void *m);
void r5_dcal_rows_register_extra(void *m);
unsigned r5_dcal_menu_row_available(unsigned id);
const char *r5_dcal_menu_text(unsigned id);
unsigned r5_dcal_menu_gui_changed(void);
unsigned r5_dcal_menu_selected(void);
void r5_dcal_menu_stage(unsigned raw);
int r5_dcal_menu_commit(unsigned alias);
int r5_dcal_menu_blocked(void);

/* Runtime / boot hooks (worker thread). */
int r5_dcal_boot_done(void);
void r5_dcal_boot(const uint32_t media_live[2], uint32_t required_mask, int cold);
void r5_dcal_service(void);

#endif
