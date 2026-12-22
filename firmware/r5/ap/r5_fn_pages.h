#ifndef R5_FN_PAGES_H
#define R5_FN_PAGES_H

#include <stddef.h>
#include <stdint.h>

/* ============================================================================
 * Ver. 4.16 3-Page (36-Slot) Swipe Fn Menu (r5_fn_pages):
 *  - Page 1 (idx 0, slots  1..12): Stock Sony NVRAM (100% untouched; always default on cold boot)
 *  - Page 2 (idx 1, slots 13..24): eMMC FN3CFG.BIN v2, pre-populated with all 12 custom features
 *  - Page 3 (idx 2, slots 25..36): eMMC FN3CFG.BIN v2, pre-populated with 12 verified native Fn slots
 *  - Flip via Touch Swipe Left/Right inside SCREEN_FN or Fn菜单设置, OR Trash/C4 (0x02030001)
 *  - Native "Fn 1/3..3/3" footer indicator on SCREEN_FN widget [25] (preserves Movie "REC")
 *  - Fully editable inside native 设置 -> 操作自定义 -> Fn 菜单设置 (Page 1 -> NVRAM, Page 2/3 -> eMMC)
 * ============================================================================ */

#define R5_FN_PAGE_COUNT 3u
#define R5_FN_SLOT_COUNT 12u
#define R5_FN_CFG_MAGIC  0x50334E46u /* "FN3P" */
#define R5_FN_CFG_VER    2u
#define R5_FN_CFG_SIZE   224u
#define R5_FN_SWIPE_MIN_DX 72
#define R5_FN_PAGE_BADGE_RES_BASE 0x02ff4860u /* +0..+2: "Fn 1/3", "Fn 2/3", "Fn 3/3" */

/* Touch gesture state machine (pure, host-testable) */
enum r5_fn_touch_kind {
    R5_FN_TOUCH_DOWN = 0,
    R5_FN_TOUCH_DRAG = 1,
    R5_FN_TOUCH_UP   = 2,
};

struct r5_fn_swipe_state {
    uint8_t active;
    uint8_t consumed;
    uint8_t pad[2];
    int32_t down_x;
    int32_t down_y;
};

/* Pure host-testable config codec & gesture state machine */
void r5_fn_default_pages(uint32_t still_p[2][R5_FN_SLOT_COUNT],
                         uint32_t movie_p[2][R5_FN_SLOT_COUNT]);
void r5_fn_encode_cfg(uint32_t page,
                      const uint32_t still_p[2][R5_FN_SLOT_COUNT],
                      const uint32_t movie_p[2][R5_FN_SLOT_COUNT],
                      uint8_t out[R5_FN_CFG_SIZE]);
int  r5_fn_decode_cfg(const uint8_t in[R5_FN_CFG_SIZE],
                      uint32_t *out_page,
                      uint32_t still_p[2][R5_FN_SLOT_COUNT],
                      uint32_t movie_p[2][R5_FN_SLOT_COUNT]);
int  r5_fn_swipe_step(struct r5_fn_swipe_state *st, int kind,
                      int32_t x, int32_t y, int active_screen,
                      int *out_delta, int *out_cancel_release);

/* Runtime / UI query helpers (lock-free, zero IO) */
unsigned r5_fn_active_page(void);
int      r5_fn_screen_active(void);
int      r5_fn_setting_active(void);
uint32_t r5_fn_ui_revision(void);
const char *r5_fn_menu_text(unsigned id);

/* UI thread tick (executes touch-queued page flips safely on UI thread) */
void r5_fn_ui_tick(void);

/* Worker thread lifecycle (eMMC FN3CFG.BIN load/save) */
void r5_fn_boot(void);
void r5_fn_service(void);

/* Native AP hook entry points */
uint32_t *r5_fn_still_slots(void);
uint32_t *r5_fn_movie_slots(void);
void *r5_fn_setting_commit(uint8_t *slot_desc, const uint32_t *new_mid_ptr);
void r5_fn_page_badge_produce(void *ctx, uint8_t *param, void *changed, const void *snap);

void r5_fn_screen_dtor(void *self);
void r5_fn_screen_del_dtor(void *self);
uint64_t r5_fn_screen_handle_event(void *self, void *ev_ptr, uint32_t raw_ev);
uint64_t r5_fn_screen_on_enter(void *self, void *arg);
uint64_t r5_fn_screen_on_exit(void *self, void *arg);

void r5_fn_setting_dtor(void *self);
void r5_fn_setting_del_dtor(void *self);
uint64_t r5_fn_setting_handle_event(void *self, void *ev_ptr, uint32_t raw_ev);
uint64_t r5_fn_setting_on_enter(void *self, void *arg);
uint64_t r5_fn_setting_on_exit(void *self, void *arg);

uint64_t r5_fn_touch_move_down(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t);
uint64_t r5_fn_touch_press(void *sys, uint32_t dev, uint32_t btn, const void *t);
uint64_t r5_fn_touch_move_drag(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t);
uint64_t r5_fn_touch_move_up(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t);
uint64_t r5_fn_touch_release(void *sys, uint32_t dev, uint32_t btn, const void *t);

#endif
