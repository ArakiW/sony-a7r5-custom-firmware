#ifndef R5_PRO_TOOLS_H
#define R5_PRO_TOOLS_H

#include <stdint.h>
#include <stddef.h>
#include "r5_uhdr_engine.h"

/* ============================================================================
 * 4.48 / Ver. 4.38 Pro Tools Suite (3 Native Menus + LiveView Overlays + Background Jobs):
 *  - MID 0x63c: 旁轴亮线模式 (Rangefinder Bright-Line + 7-Stop Focal Crop 1.15x..2.5x)
 *      Menu: 拍摄 -> 图像质量/录制 (slot 24, directly below APS-C/Super 35mm) + Fn!
 *      Rows: 0x1820..0x1834 (21 rows), Res: 0x02ff4a00..0x02ff4a1f
 *  - MID 0x63d: 像素测光/色温表 (Panasonic Spot IRE% + Gray-Card Kelvin/AB/GM)
 *      Menu: 曝光/颜色 -> 斑马线显示 (slot 2, directly below 斑马线级别)
 *      Rows: 0x1700..0x1702 (3 rows), Res: 0x02ff47c0..0x02ff47c5
 *  - MID 0x63e: 多重曝光(实时叠图) (Full-Screen 640x480 LiveView Ghost + 5-Mode Blend + DCIM Album View)
 *      Menu: 曝光/颜色 -> 颜色/色调 (slot 4, below 自定义滤镜 & Ultra HDR) + Fn!
 *      Rows: 0x1710..0x1715 (6 rows), Res: 0x02ff47e0..0x02ff47ef
 * ============================================================================ */

#define R5_RF_MENU_ID          0x63cu
#define R5_RF_ROW_FIRST        0x1820u
#define R5_RF_ROW_COUNT        21u
#define R5_RF_TITLE_RESOURCE   0x02ff4a00u
#define R5_RF_NAME_RESOURCE    0x02ff4a01u /* +0..+20 */
#define R5_RF_HELP_RESOURCE    0x02ff4a1fu

#define R5_SPOT_MENU_ID        0x63du
#define R5_SPOT_ROW_FIRST      0x1700u
#define R5_SPOT_ROW_COUNT      3u
#define R5_SPOT_TITLE_RESOURCE 0x02ff47c0u
#define R5_SPOT_NAME_RESOURCE  0x02ff47c1u /* +0..+2 */
#define R5_SPOT_HELP_RESOURCE  0x02ff47c5u

#define R5_MEXP_MENU_ID        0x63eu
#define R5_MEXP_ROW_FIRST      0x1710u
#define R5_MEXP_ROW_COUNT      6u
#define R5_MEXP_TITLE_RESOURCE 0x02ff47e0u
#define R5_MEXP_NAME_RESOURCE  0x02ff47e1u /* +0..+5 */
#define R5_MEXP_HELP_RESOURCE  0x02ff47efu

/* Phase 3 Full-Screen LiveView ~53% translucent RGBA4444 texture (640x480 landscape / 480x640 portrait, 16px aligned) */
#define R5_MEXP_TEX_W          640u
#define R5_MEXP_TEX_H          480u
#define R5_MEXP_TEX_PIXELS     (R5_MEXP_TEX_W * R5_MEXP_TEX_H)

extern unsigned char r5_rf_menu_descriptor[0xc0];
extern unsigned char r5_spot_menu_descriptor[0xc0];
extern unsigned char r5_mexp_menu_descriptor[0xc0];

/* Menu registration & UI query hooks (UI thread, zero IO) */
void r5_pro_menu_register_extra(void *m);
void r5_pro_rows_register_extra(void *m);
unsigned r5_pro_menu_row_available(unsigned id);
const char *r5_pro_menu_text(unsigned id);
unsigned r5_pro_rf_gui_changed(void);
unsigned r5_pro_spot_gui_changed(void);
unsigned r5_pro_mexp_gui_changed(void);

/* Lifecycle, IPC, & eMMC config persistence */
void r5_pro_boot(void);
void r5_pro_service(void);
int r5_pro_inbound(const uint8_t *p, uint32_t source);
void r5_pro_spot_poll(void);
int r5_pro_any_sd_job_configured(void);
int r5_pro_any_sd_job_enabled(void);

/* LiveView overlay state snapshots (lock-free, GUI thread safe) */
struct r5_pro_rf_cfg {
 uint32_t mode;        /* 0..20 */
 uint32_t scale_milli; /* 0, 1150, 1250, 1350, 1500, 1750, 2000, 2500 */
 uint8_t  dark_mask;   /* 0 = bright-line, 1 = semi-transparent dark outer border */
 uint8_t  save_crop;   /* 0 = frame only, 1 = lossless DCT crop to CROP/ */
};

struct r5_pro_spot_snap {
 uint32_t seq;
 uint8_t  mode;        /* 0=off, 1=IRE only, 2=IRE + Gray-Card Kelvin/AB/GM */
 uint8_t  valid;
 uint8_t  ire;         /* 0..100 */
 uint8_t  pad;
 uint16_t kelvin;      /* 2500..9900 (0 if unknown) */
 int8_t   ab_steps;    /* -7..+7 (+ = A warm, - = B cool) */
 int8_t   gm_steps;    /* -7..+7 (+ = G green, - = M magenta) */
 char     hud[28];     /* Formatted ASCII: "68%" or "68% 4900K (A1 G2)" */
};

struct r5_pro_mexp_snap {
 uint32_t seq;
 uint8_t  mode;        /* 0=off, 1=Avg, 2=Lighten, 3=Darken, 4=Screen, 5=Add */
 uint8_t  has_shot1;   /* 1 when 640x480 RGBA4444 ghost is ready */
 uint16_t pad;
};

void r5_pro_get_rf_cfg(struct r5_pro_rf_cfg *out);
void r5_pro_get_spot_snap(struct r5_pro_spot_snap *out);
void r5_pro_get_mexp_snap(struct r5_pro_mexp_snap *out);
uint32_t r5_pro_overlay_revision(void);
int r5_pro_any_overlay_active(void);
int r5_pro_spot_enabled(void);
int r5_pro_mexp_is_armed(void);
void r5_pro_on_exposure(void);

/* Copy Phase 3 Shot #1 640x480 RGBA4444 pixels safely for GPU upload (returns 1 if copied) */
int r5_pro_mexp_copy_tex(uint16_t *dst_pixels, uint32_t *out_seq);

/* Post-capture background SD processor (called from r5_uhdr_runtime worker thread) */
typedef int (*r5_pro_log_fn)(unsigned drv, const char *tag, const char *name,
                             int rc, const uint32_t *v, unsigned n);
void r5_pro_media_ready(char drv, r5_pro_log_fn log_fn);
void r5_pro_tick_diag(char drv, r5_pro_log_fn log_fn);
void r5_pro_on_new_jpg(char drv, const char *dname, const char *jname,
                       const char *jpg_path, int has_arw, const r5_uhdr_io *io, r5_pro_log_fn log_fn);

/* Pure testable math & file-safety helpers */
void r5_pro_compute_spot_hud(uint8_t mode, uint8_t ire, uint8_t flags, uint8_t phase,
                             const uint16_t c[4], const uint16_t wb[3],
                             struct r5_pro_spot_snap *out);
int r5_pro_copy_file_io(const r5_uhdr_io *io, const char *src_path, const char *dst_path);
int r5_pro_mexp_commit_shot2(char drv, const char *dname, const char *jname,
                             const char *jpg_path, int has_arw,
                             const char *p_swp, const char *dst_path,
                             const r5_uhdr_io *io,
                             int (*rm_fn)(const char *),
                             int (*rn_fn)(const char *, const char *),
                             uint32_t *out_album_ok, int *out_bak_warn, int *out_kept_both);

#endif
