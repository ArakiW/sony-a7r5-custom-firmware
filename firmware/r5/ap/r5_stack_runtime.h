#ifndef R5_STACK_RUNTIME_H
#define R5_STACK_RUNTIME_H

#include <stdint.h>
#include "r5_uhdr_engine.h"
#include "r5_stack_engine.h"

/* ============================================================================
 * Ver. 4.50 / 4.38 Standalone Stacking Suite (Placed inside 拍摄 -> 驱动模式, gid=0x05):
 *  - MID 0x63f: 智能景深合成 (Auto Focus Stacking: 15MP/61MP × 柔和/标准/锐利 + Album View)
 *      Rows: 0x1720..0x1726 (7 rows), Res: 0x02ff4800..0x02ff480f
 *  - MID 0x640: 多帧高像素合成 (Auto 4/8/12/16-Shot Pixel Shift Streaming Synthesis)
 *      Rows: 0x1730..0x1736 (7 rows), Res: 0x02ff4820..0x02ff482f
 * ============================================================================ */

#define R5_FSTACK_MENU_ID          0x63fu
#define R5_FSTACK_ROW_FIRST        0x1720u
#define R5_FSTACK_ROW_COUNT        7u
#define R5_FSTACK_TITLE_RESOURCE   0x02ff4800u
#define R5_FSTACK_NAME_RESOURCE    0x02ff4801u /* +0..+6 */
#define R5_FSTACK_HELP_RESOURCE    0x02ff480fu

#define R5_PXSHIFT_MENU_ID         0x640u
#define R5_PXSHIFT_ROW_FIRST       0x1730u
#define R5_PXSHIFT_ROW_COUNT       7u
#define R5_PXSHIFT_TITLE_RESOURCE  0x02ff4820u
#define R5_PXSHIFT_NAME_RESOURCE   0x02ff4821u /* +0..+6 */
#define R5_PXSHIFT_HELP_RESOURCE   0x02ff482fu

extern unsigned char r5_fstack_menu_descriptor[0xc0];
extern unsigned char r5_pxshift_menu_descriptor[0xc0];

/* Menu registration & UI query hooks (UI thread, zero IO) */
void r5_stack_menu_register_extra(void *m);
void r5_stack_rows_register_extra(void *m);
unsigned r5_stack_menu_row_available(unsigned id);
const char *r5_stack_menu_text(unsigned id);
unsigned r5_stack_fstack_gui_changed(void);
unsigned r5_stack_pxshift_gui_changed(void);

/* Lifecycle & eMMC config persistence */
void r5_stack_boot(void);
void r5_stack_service(void);
uint32_t r5_stack_fstack_mode(void);
uint32_t r5_stack_pxshift_mode(void);
int r5_stack_any_enabled(void);
int r5_stack_collecting_active(uint32_t now_ms);
char r5_stack_fstack_active_drv(void);
int r5_stack_copy_file_io(const r5_uhdr_io *io, const char *src_path, const char *dst_path);

typedef int (*r5_stack_log_fn)(unsigned drv, const char *tag, const char *name,
                               int rc, const uint32_t *vals, unsigned nvals);

/* Background worker hooks (called on SCHED_OTHER thread in r5_uhdr_runtime.c) */
/* Returns 1 if arw_path belongs to a Pixel Shift group (caller should skip UHDR). */
int r5_stack_on_new_arw(char drv, const char *dname, const char *aname,
                        const char *arw_path, const char *paired_jpg_path,
                        const r5_uhdr_io *io, uint32_t now_ms, r5_stack_log_fn log_fn);

/* Returns 1 if jpg_path was absorbed into an active Focus Stack burst (caller skips UHDR). */
int r5_stack_on_new_jpg(char drv, const char *dname, const char *jname,
                        const char *jpg_path, const r5_uhdr_io *io,
                        uint32_t now_ms, r5_stack_log_fn log_fn);

/* Called periodically (~200ms) while worker is idle to flush settled Focus Stack bursts. */
void r5_stack_idle_tick(char drv, const r5_uhdr_io *io, uint32_t now_ms,
                        r5_stack_log_fn log_fn);

/* Reset transient burst trackers on media unmount/remount */
void r5_stack_reset_session(void);

/* Host-testable config encode/decode helpers */
void r5_stack_encode_cfg(uint32_t fs_mode, uint32_t ps_mode, uint8_t out[16]);
int  r5_stack_decode_cfg(const uint8_t in[16], uint32_t *fs_mode, uint32_t *ps_mode);

#endif
