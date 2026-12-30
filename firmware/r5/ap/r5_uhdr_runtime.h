#ifndef R5_UHDR_RUNTIME_H
#define R5_UHDR_RUNTIME_H
#include <stdint.h>

/* Private Menu ID 0x63b: 机内 Ultra HDR (under 曝光/颜色 -> 颜色/色调, right below 自定义滤镜).
 * Rows 0x16e0..0x16e5 (6 rows), resources 0x02ff4780..0x02ff4788. */
#define R5_UHDR_MENU_ID        0x63bu
#define R5_UHDR_ROW_FIRST      0x16e0u
#define R5_UHDR_ROW_COUNT      6u
#define R5_UHDR_TITLE_RESOURCE 0x02ff4780u
#define R5_UHDR_NAME_RESOURCE  0x02ff4781u /* +0..+5 */
#define R5_UHDR_HELP_RESOURCE  0x02ff4788u
#define R5_UHDR_BADGE_ICON_ID  0x02001e9fu /* 54x34 playback UHDR badge sprite */

extern unsigned char r5_uhdr_menu_descriptor[0xc0];

/* Menu integration hooks (UI thread, zero IO). */
void r5_uhdr_menu_register_extra(void *m);
void r5_uhdr_rows_register_extra(void *m);
unsigned r5_uhdr_menu_row_available(unsigned id);
const char *r5_uhdr_menu_text(unsigned id);
unsigned r5_uhdr_menu_gui_changed(void);
unsigned r5_uhdr_menu_selected(void);
int r5_uhdr_menu_commit(unsigned raw);

/* Runtime lifecycle hooks (non-blocking). */
void r5_uhdr_media(uint32_t slot, uint32_t status, uint32_t drive);
void r5_uhdr_inbound(const uint8_t *p, uint32_t source);
void r5_uhdr_boot(void);
void r5_uhdr_service(void);
void r5_uhdr_wake(void);

/* Playback badge hook (UI thread, lock-free O(N<=512) memory scan, zero IO). */
uint32_t r5_uhdr_playback_badge_id(const uint8_t *model);

/* Ver. 4.53 Unified Strong-Constraint & Mutual-Exclusion Layer (UI-safe, zero IO):
 *  - Native Sony read-only state getters (Drive Mode / Pixel Shift / File Format)
 *  - Four-way synthesis mutual exclusion (UHDR / MEXP / FocusStack / PixelShift + RF crop) */
unsigned r5_constraint_state_sig(void);
int r5_uhdr_menu_blocked(void);
int r5_mexp_menu_blocked(void);
int r5_rf_crop_row_allowed(void);
int r5_fstack_menu_blocked(void);
int r5_pxshift_menu_blocked(void);

void r5_uhdr_force_off(void);
void r5_pro_force_mexp_off(void);
void r5_pro_force_rf_crop_off(void);
void r5_stack_force_fstack_off(void);
void r5_stack_force_pxshift_off(void);

/* Host-testable dual-card dedup & atomic in-place commit helpers */
#define R5_UHDR_DEDUP_CAP 256u
struct r5_uhdr_dedup {
 uint32_t keys[2][R5_UHDR_DEDUP_CAP];
 uint32_t wr[2];
};
void r5_uhdr_dedup_reset(struct r5_uhdr_dedup *d);
int  r5_uhdr_dedup_seen_other(const struct r5_uhdr_dedup *d, unsigned slot, uint32_t shot_key);
void r5_uhdr_dedup_mark(struct r5_uhdr_dedup *d, unsigned slot, uint32_t shot_key);

int r5_uhdr_commit_output(int inplace, char drv, const char *dname, const char *jname,
                          const char *tmp_path, const char *dst_path,
                          int (*rm_fn)(const char *),
                          int (*rn_fn)(const char *, const char *),
                          int *out_rn_rc, int *out_restore_rc, int *out_kept_both);

#endif
