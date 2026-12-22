/* Ver. 4.16 3-Page (36-Slot) Swipe Fn Menu for Sony ILCE-7RM5 (4.00).
 * Page 1 (slots 1..12) stays 100% in native Sony NVRAM; Pages 2 & 3 (slots 13..36)
 * persist atomically in eMMC FN3CFG.BIN v2 without touching NVRAM serializers.
 * All Page 2/3 entries store Sony Fn Slot Values (verified against 0x4a20348/0x4a20850
 * and 1:1 mapped via 0x3e44de0 -> 0x502a980). */
#include "r5_fn_pages.h"

#ifndef R5_FN_HOST_TEST
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern uint32_t *r5_fn_native_still_slots(void);
extern uint32_t *r5_fn_native_movie_slots(void);
extern void *r5_fn_native_setting_commit(uint8_t *, const uint32_t *);
extern void r5_fn_native_screen_dtor(void *);
extern void r5_fn_native_screen_del_dtor(void *);
extern uint64_t r5_fn_native_screen_handle_event(void *, void *, uint32_t);
extern uint64_t r5_fn_native_screen_on_enter(void *, void *);
extern uint64_t r5_fn_native_screen_on_exit(void *, void *);
extern void r5_fn_native_setting_dtor(void *);
extern void r5_fn_native_setting_del_dtor(void *);
extern uint64_t r5_fn_native_setting_handle_event(void *, void *, uint32_t);
extern uint64_t r5_fn_native_setting_on_enter(void *, void *);
extern uint64_t r5_fn_native_setting_on_exit(void *, void *);
extern void r5_fn_native_refresh_tiles(void *);
extern void r5_fn_native_refresh_focus(void *);
extern void r5_fn_native_set_tile_disabled(void *, uint32_t, uint32_t);
extern void r5_fn_native_apid_lock(void *);
extern void r5_fn_native_apid_unlock(void *);
extern void r5_fn_native_notify_apid(uint32_t);
extern uint32_t r5_fn_native_map_ev_hi(uint32_t);
extern uint32_t r5_fn_native_map_ev_lo(uint32_t);
extern uint64_t r5_fn_native_post_mouse_move(void *, uint32_t, int32_t, int32_t, const void *);
extern uint64_t r5_fn_native_post_mouse_press(void *, uint32_t, uint32_t, const void *);
extern uint64_t r5_fn_native_post_mouse_release(void *, uint32_t, uint32_t, const void *);
extern void r5_fn_native_rec_badge_produce(void *, uint8_t *, void *, const void *);
extern void r5_ui_native_request_present_draw(void);
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)

#define FN_CFG_FILE    "FN3CFG.BIN"
#define FN_CFG_PENDING "FN3CFG.NEW"
#define FN_EV_DELETE   0x02030001u /* Trash/C4 physical button */
#define FN_SETTING_TITLE_RES 0x0200a4f1u /* "Fn 菜单设置" */

static uint32_t get32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t crc32_ieee(const uint8_t *p, size_t n) {
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (unsigned b = 0; b < 8u; b++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
    }
    return ~c;
}

void r5_fn_default_pages(uint32_t still_p[2][R5_FN_SLOT_COUNT],
                         uint32_t movie_p[2][R5_FN_SLOT_COUNT]) {
    /* Page 2 (slots 13..24): all 12 custom firmware features (Fn Slot Values!) */
    static const uint32_t k_page2[R5_FN_SLOT_COUNT] = {
        0x635u, /* 自定义滤镜 */
        0x63bu, /* 机内 Ultra HDR */
        0x63eu, /* 多重曝光(实时叠图) */
        0x63cu, /* 旁轴亮线模式 */
        0x63fu, /* 智能景深合成 */
        0x640u, /* 多帧高像素合成 */
        0x63du, /* 像素测光/色温表 */
        0x430u, /* 波形图显示 (Fn slot 0x430 -> Menu MID 0x443) */
        0x641u, /* 屏幕校色 */
        0x638u, /* 副厂矫正 */
        0x636u, /* 自定义快门音 */
        0x639u, /* 自定义对焦音 */
    };
    /* Page 3 (slots 25..36): 12 Sony-verified Fn Slot Values (0x4a20348 Still / 0x4a20850 Movie,
     * every entry 1:1 mapped via 0x3e44de0 -> 0x502a980 with valid icon/rows/get). */
    static const uint32_t k_still_page3[R5_FN_SLOT_COUNT] = {
        0x021u, /* 纵横比 (MID 0x021) */
        0x0aeu, /* APS-C S35 拍摄 (MID 0x0af) */
        0x146u, /* 静音模式 (MID 0x147) */
        0x155u, /* 防闪烁拍摄 (MID 0x158) */
        0x13bu, /* 像素转换多重拍摄 (MID 0x13c) */
        0x132u, /* 间隔拍摄 (MID 0x133) */
        0x188u, /* 网格线显示 (MID 0x193) */
        0x1eeu, /* 斑马线显示 (MID 0x1fa) */
        0x220u, /* 峰值显示 (MID 0x22c) */
        0x1b7u, /* ISO AUTO 最小速度 (MID 0x1c3) */
        0x1e1u, /* AWB 优先级设置 (MID 0x1ed) */
        0x18cu, /* 实时取景显示 (MID 0x197) */
    };
    static const uint32_t k_movie_page3[R5_FN_SLOT_COUNT] = {
        0x022u, /* 文件格式 (MID 0x022) */
        0x0aeu, /* APS-C S35 拍摄 (MID 0x0af) */
        0x0bau, /* 呼吸补偿 (MID 0x0bb) */
        0x156u, /* 可变快门 (MID 0x159) */
        0x159u, /* 录音音量 (MID 0x15c) */
        0x15bu, /* 减少风噪声 (MID 0x15e) */
        0x16eu, /* SteadyShot 调整 (MID 0x171) */
        0x188u, /* 网格线显示 (MID 0x193) */
        0x197u, /* 标记显示 (MID 0x1a2) */
        0x1eeu, /* 斑马线显示 (MID 0x1fa) */
        0x218u, /* 焦点图 (MID 0x224) */
        0x427u, /* Gamma 显示辅助 (MID 0x43a) */
    };
    for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
        still_p[0][i] = k_page2[i];
        movie_p[0][i] = k_page2[i];
        still_p[1][i] = k_still_page3[i];
        movie_p[1][i] = k_movie_page3[i];
    }
}

void r5_fn_encode_cfg(uint32_t page,
                      const uint32_t still_p[2][R5_FN_SLOT_COUNT],
                      const uint32_t movie_p[2][R5_FN_SLOT_COUNT],
                      uint8_t out[R5_FN_CFG_SIZE]) {
    for (size_t i = 0; i < R5_FN_CFG_SIZE; i++) out[i] = 0u;
    put32_le(out + 0u,  R5_FN_CFG_MAGIC);
    put32_le(out + 4u,  R5_FN_CFG_VER);
    put32_le(out + 8u,  R5_FN_CFG_SIZE);
    put32_le(out + 16u, (page < R5_FN_PAGE_COUNT) ? page : 0u);
    size_t off = 32u;
    for (unsigned p = 0; p < 2u; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            put32_le(out + off, still_p[p][i]);
            off += 4u;
        }
    }
    for (unsigned p = 0; p < 2u; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            put32_le(out + off, movie_p[p][i]);
            off += 4u;
        }
    }
    put32_le(out + 12u, crc32_ieee(out + 16u, R5_FN_CFG_SIZE - 16u));
}

static int valid_mid(uint32_t m) {
    /* Reject obviously corrupt values while allowing all stock & private MIDs (incl. 0x575 empty). */
    return m != 0u && m <= 0x02000000u;
}

int r5_fn_decode_cfg(const uint8_t in[R5_FN_CFG_SIZE],
                     uint32_t *out_page,
                     uint32_t still_p[2][R5_FN_SLOT_COUNT],
                     uint32_t movie_p[2][R5_FN_SLOT_COUNT]) {
    if (!in || !out_page || !still_p || !movie_p) return -1;
    if (get32_le(in + 0u) != R5_FN_CFG_MAGIC) return -1;
    if (get32_le(in + 4u) != R5_FN_CFG_VER) return -1;
    if (get32_le(in + 8u) != R5_FN_CFG_SIZE) return -1;
    if (get32_le(in + 12u) != crc32_ieee(in + 16u, R5_FN_CFG_SIZE - 16u)) return -1;
    uint32_t pg = get32_le(in + 16u);
    if (pg >= R5_FN_PAGE_COUNT) return -1;

    uint32_t tmp_s[2][R5_FN_SLOT_COUNT];
    uint32_t tmp_m[2][R5_FN_SLOT_COUNT];
    size_t off = 32u;
    for (unsigned p = 0; p < 2u; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            uint32_t v = get32_le(in + off);
            if (!valid_mid(v)) return -1;
            tmp_s[p][i] = v;
            off += 4u;
        }
    }
    for (unsigned p = 0; p < 2u; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            uint32_t v = get32_le(in + off);
            if (!valid_mid(v)) return -1;
            tmp_m[p][i] = v;
            off += 4u;
        }
    }
    *out_page = pg;
    for (unsigned p = 0; p < 2u; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            still_p[p][i] = tmp_s[p][i];
            movie_p[p][i] = tmp_m[p][i];
        }
    }
    return 0;
}

int r5_fn_swipe_step(struct r5_fn_swipe_state *st, int kind,
                     int32_t x, int32_t y, int active_screen,
                     int *out_delta, int *out_cancel_release) {
    if (out_delta) *out_delta = 0;
    if (out_cancel_release) *out_cancel_release = 0;
    if (!st) return 0;

    if (!active_screen) {
        st->active = 0u;
        st->consumed = 0u;
        return 0;
    }

    if (kind == R5_FN_TOUCH_DOWN) {
        st->active = 1u;
        st->consumed = 0u;
        st->down_x = x;
        st->down_y = y;
        return 0;
    }

    if (!st->active) return 0;

    if (st->consumed) {
        if (out_cancel_release) *out_cancel_release = 1;
        if (kind == R5_FN_TOUCH_UP) {
            st->active = 0u;
        }
        return 1;
    }

    int32_t dx = x - st->down_x;
    int32_t dy = y - st->down_y;
    int32_t adx = (dx < 0) ? -dx : dx;
    int32_t ady = (dy < 0) ? -dy : dy;

    if (adx >= R5_FN_SWIPE_MIN_DX && adx >= 2 * ady) {
        st->consumed = 1u;
        if (out_delta) *out_delta = (dx < 0) ? 1 : -1;
        if (out_cancel_release) *out_cancel_release = 1;
        if (kind == R5_FN_TOUCH_UP) {
            st->active = 0u;
        }
        return 1;
    }

    if (kind == R5_FN_TOUCH_UP) {
        st->active = 0u;
    }
    return 0;
}

#ifndef R5_FN_HOST_TEST

static uint32_t g_fn_inited;
static uint32_t g_fn_page; /* 0, 1, 2 */
static uint32_t g_fn_still[2][R5_FN_SLOT_COUNT];
static uint32_t g_fn_movie[2][R5_FN_SLOT_COUNT];
static uint32_t g_fn_dirty;
static uint32_t g_fn_boot_done;
static uint32_t g_fn_ui_rev;
static uint32_t g_fn_swipe_epoch;   /* incremented on UI thread to reset touch thread state */
static uint32_t g_fn_touch_epoch;   /* touch-thread-only mirror of g_fn_swipe_epoch */
static int32_t  g_fn_pending_flip;  /* -1, 0, +1 queued by touch digitizer */
static void    *g_fn_screen;
static void    *g_fn_setting_screen;
static struct r5_fn_swipe_state g_fn_swipe; /* touch-thread-only */

static void fn_ensure_init(void) {
    if (LOAD(&g_fn_inited)) return;
    r5_fn_default_pages(g_fn_still, g_fn_movie);
    STORE(&g_fn_inited, 1u);
}

static void fn_reset_swipe(void) {
    __atomic_fetch_add(&g_fn_swipe_epoch, 1u, __ATOMIC_RELEASE);
    STORE(&g_fn_pending_flip, 0);
}

static void fn_touch_sync_epoch(void) {
    uint32_t ep = LOAD(&g_fn_swipe_epoch);
    if (ep != g_fn_touch_epoch) {
        g_fn_touch_epoch = ep;
        g_fn_swipe.active = 0u;
        g_fn_swipe.consumed = 0u;
    }
}

unsigned r5_fn_active_page(void) {
    uint32_t p = LOAD(&g_fn_page);
    return (p < R5_FN_PAGE_COUNT) ? p : 0u;
}

int r5_fn_screen_active(void) {
    return LOAD(&g_fn_screen) != 0;
}

int r5_fn_setting_active(void) {
    return LOAD(&g_fn_setting_screen) != 0;
}

uint32_t r5_fn_ui_revision(void) {
    return LOAD(&g_fn_ui_rev);
}

const char *r5_fn_menu_text(unsigned id) {
    if (id >= R5_FN_PAGE_BADGE_RES_BASE && id < R5_FN_PAGE_BADGE_RES_BASE + R5_FN_PAGE_COUNT) {
        unsigned p = id - R5_FN_PAGE_BADGE_RES_BASE;
        if (p == 0u) return "Fn 1/3";
        if (p == 1u) return "Fn 2/3";
        return "Fn 3/3";
    }
    if (id == FN_SETTING_TITLE_RES && LOAD(&g_fn_setting_screen) != 0) {
        unsigned p = r5_fn_active_page();
        if (p == 0u) return "Fn 菜单设置 [1/3]";
        if (p == 1u) return "Fn 菜单设置 [2/3]";
        return "Fn 菜单设置 [3/3]";
    }
    return 0;
}

/* Native SCREEN_FN footer widget [25] producer hook (0x1da5e90 -> 0x23dd818).
 * Displays crisp native-font "Fn 1/3" / "Fn 2/3" / "Fn 3/3" in the empty bottom-left
 * footer slot (Landscape 8,434,138x40 / Portrait 336,98,138x38), while preserving
 * Sony's red Movie "REC" indicator (0x0200a001) whenever recording is active. */
void r5_fn_page_badge_produce(void *ctx, uint8_t *param, void *changed, const void *snap) {
    r5_fn_native_rec_badge_produce(ctx, param, changed, snap);
    if (!param) return;
    uint32_t cur_res = *(const uint32_t *)(const void *)(param + 0x30u);
    if (cur_res == 0x0200a001u) return;
    uint32_t pg = r5_fn_active_page();
    *(uint32_t *)(void *)(param + 0x30u) = R5_FN_PAGE_BADGE_RES_BASE + pg;
    *(uint32_t *)(void *)(param + 0x48u) = 0x0207a014u;
    param[0x2cu] = 1u;
}

static void fn_flip_page_ui(int delta) {
    fn_ensure_init();
    uint32_t cur = r5_fn_active_page();
    uint32_t next = (delta < 0)
        ? ((cur + R5_FN_PAGE_COUNT - 1u) % R5_FN_PAGE_COUNT)
        : ((cur + 1u) % R5_FN_PAGE_COUNT);
    STORE(&g_fn_page, next);
    __atomic_fetch_add(&g_fn_ui_rev, 1u, __ATOMIC_RELEASE);

    void *scr = LOAD(&g_fn_screen);
    if (scr != 0) {
        /* Re-enable all 12 Fn tile widgets (0x0d..0x18) before refresh_tiles so slots that were
         * empty (0x575) on the previous page become selectable again on the new page. */
        for (uint32_t wid = 0x0du; wid <= 0x18u; wid++) {
            r5_fn_native_set_tile_disabled((uint8_t *)scr + 0x1a0u, wid, 0u);
        }
        r5_fn_native_refresh_tiles(scr);
        r5_fn_native_refresh_focus(scr);
        {
            uint64_t lock_tok[4] = {0, 0, 0, 0};
            r5_fn_native_apid_lock(lock_tok);
            r5_fn_native_notify_apid(0x7adu);
            r5_fn_native_notify_apid(0x7b9u);
            r5_fn_native_apid_unlock(lock_tok);
        }
        r5_ui_native_request_present_draw();
        return;
    }

    if (LOAD(&g_fn_setting_screen) != 0) {
        uint64_t lock_tok[4] = {0, 0, 0, 0};
        r5_fn_native_apid_lock(lock_tok);
        for (uint32_t i = 0u; i < R5_FN_SLOT_COUNT; i++) {
            r5_fn_native_notify_apid(0x7adu + i);
            r5_fn_native_notify_apid(0x7b9u + i);
        }
        r5_fn_native_apid_unlock(lock_tok);
        r5_ui_native_request_present_draw();
    }
}

void r5_fn_ui_tick(void) {
    int32_t delta = __atomic_exchange_n(&g_fn_pending_flip, 0, __ATOMIC_ACQ_REL);
    if (delta != 0 && (LOAD(&g_fn_screen) != 0 || LOAD(&g_fn_setting_screen) != 0)) {
        fn_flip_page_ui(delta);
    }
}

/* Slot array banking (called ONLY from UI reader BL sites, NEVER NVRAM serializers). */
uint32_t *r5_fn_still_slots(void) {
    fn_ensure_init();
    uint32_t p = LOAD(&g_fn_page);
    if (p == 1u || p == 2u) return g_fn_still[p - 1u];
    return r5_fn_native_still_slots();
}

uint32_t *r5_fn_movie_slots(void) {
    fn_ensure_init();
    uint32_t p = LOAD(&g_fn_page);
    if (p == 1u || p == 2u) return g_fn_movie[p - 1u];
    return r5_fn_native_movie_slots();
}

/* Fn菜单设置 commit funnel (0x21e4b24): Page 1 -> Sony NVRAM; Page 2/3 -> RAM + eMMC. */
void *r5_fn_setting_commit(uint8_t *slot_desc, const uint32_t *new_mid_ptr) {
    fn_ensure_init();
    uint32_t p = LOAD(&g_fn_page);
    if (p == 0u || !slot_desc || !new_mid_ptr) {
        return r5_fn_native_setting_commit(slot_desc, new_mid_ptr);
    }
    uint32_t apid = *(const uint32_t *)(slot_desc + 0x10u);
    uint32_t mid = *new_mid_ptr;
    if (apid >= 0x7adu && apid <= 0x7b8u) {
        g_fn_still[p - 1u][apid - 0x7adu] = mid;
        STORE(&g_fn_dirty, 1u);
        slot_desc[0x14u] = 1u; /* notify UI observers via 0x252d80c */
        slot_desc[0x15u] = 1u; /* skip native NVRAM shadow copy */
        return slot_desc;
    }
    if (apid >= 0x7b9u && apid <= 0x7c4u) {
        g_fn_movie[p - 1u][apid - 0x7b9u] = mid;
        STORE(&g_fn_dirty, 1u);
        slot_desc[0x14u] = 1u;
        slot_desc[0x15u] = 1u;
        return slot_desc;
    }
    return r5_fn_native_setting_commit(slot_desc, new_mid_ptr);
}

static uint32_t map_event_id(uint32_t raw_ev) {
    uint32_t top = raw_ev & 0xff000000u;
    if (top == 0x01000000u || top == 0x04000000u) {
        return r5_fn_native_map_ev_hi(raw_ev) | r5_fn_native_map_ev_lo(raw_ev);
    }
    return raw_ev;
}

/* SCREEN_FN lifecycle & Trash/C4 physical page-flip hooks */
void r5_fn_screen_dtor(void *self) {
    if (LOAD(&g_fn_screen) == self) {
        STORE(&g_fn_screen, (void *)0);
        fn_reset_swipe();
        __atomic_fetch_add(&g_fn_ui_rev, 1u, __ATOMIC_RELEASE);
    }
    r5_fn_native_screen_dtor(self);
}

void r5_fn_screen_del_dtor(void *self) {
    if (LOAD(&g_fn_screen) == self) {
        STORE(&g_fn_screen, (void *)0);
        fn_reset_swipe();
        __atomic_fetch_add(&g_fn_ui_rev, 1u, __ATOMIC_RELEASE);
    }
    r5_fn_native_screen_del_dtor(self);
}

uint64_t r5_fn_screen_on_enter(void *self, void *arg) {
    fn_ensure_init();
    fn_reset_swipe();
    STORE(&g_fn_screen, self);
    __atomic_fetch_add(&g_fn_ui_rev, 1u, __ATOMIC_RELEASE);
    return r5_fn_native_screen_on_enter(self, arg);
}

uint64_t r5_fn_screen_on_exit(void *self, void *arg) {
    if (LOAD(&g_fn_screen) == self) {
        STORE(&g_fn_screen, (void *)0);
        fn_reset_swipe();
        __atomic_fetch_add(&g_fn_ui_rev, 1u, __ATOMIC_RELEASE);
    }
    return r5_fn_native_screen_on_exit(self, arg);
}

uint64_t r5_fn_screen_handle_event(void *self, void *ev_ptr, uint32_t raw_ev) {
    if (map_event_id(raw_ev) == FN_EV_DELETE) {
        STORE(&g_fn_screen, self);
        fn_flip_page_ui(1);
        return 1u;
    }
    return r5_fn_native_screen_handle_event(self, ev_ptr, raw_ev);
}

/* SETTING_FN_MENU (Fn菜单设置) lifecycle & Trash/C4 page-flip hooks */
void r5_fn_setting_dtor(void *self) {
    if (LOAD(&g_fn_setting_screen) == self) {
        STORE(&g_fn_setting_screen, (void *)0);
        fn_reset_swipe();
    }
    r5_fn_native_setting_dtor(self);
}

void r5_fn_setting_del_dtor(void *self) {
    if (LOAD(&g_fn_setting_screen) == self) {
        STORE(&g_fn_setting_screen, (void *)0);
        fn_reset_swipe();
    }
    r5_fn_native_setting_del_dtor(self);
}

uint64_t r5_fn_setting_on_enter(void *self, void *arg) {
    fn_ensure_init();
    fn_reset_swipe();
    STORE(&g_fn_setting_screen, self);
    return r5_fn_native_setting_on_enter(self, arg);
}

uint64_t r5_fn_setting_on_exit(void *self, void *arg) {
    if (LOAD(&g_fn_setting_screen) == self) {
        STORE(&g_fn_setting_screen, (void *)0);
        fn_reset_swipe();
    }
    return r5_fn_native_setting_on_exit(self, arg);
}

uint64_t r5_fn_setting_handle_event(void *self, void *ev_ptr, uint32_t raw_ev) {
    if (map_event_id(raw_ev) == FN_EV_DELETE) {
        STORE(&g_fn_setting_screen, self);
        fn_flip_page_ui(1);
        return 1u;
    }
    return r5_fn_native_setting_handle_event(self, ev_ptr, raw_ev);
}

/* Touch digitizer router hooks (transparent pass-through outside SCREEN_FN / SETTING_FN_MENU). */
static int fn_any_active(void) {
    return LOAD(&g_fn_screen) != 0 || LOAD(&g_fn_setting_screen) != 0;
}

uint64_t r5_fn_touch_move_down(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t) {
    fn_touch_sync_epoch();
    int active = fn_any_active();
    (void)r5_fn_swipe_step(&g_fn_swipe, R5_FN_TOUCH_DOWN, x, y, active, 0, 0);
    return r5_fn_native_post_mouse_move(sys, dev, x, y, t);
}

uint64_t r5_fn_touch_press(void *sys, uint32_t dev, uint32_t btn, const void *t) {
    return r5_fn_native_post_mouse_press(sys, dev, btn, t);
}

uint64_t r5_fn_touch_move_drag(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t) {
    fn_touch_sync_epoch();
    int delta = 0, cancel = 0;
    (void)r5_fn_swipe_step(&g_fn_swipe, R5_FN_TOUCH_DRAG, x, y, fn_any_active(), &delta, &cancel);
    if (delta != 0) STORE(&g_fn_pending_flip, delta);
    if (cancel) return r5_fn_native_post_mouse_move(sys, dev, -1, -1, t);
    return r5_fn_native_post_mouse_move(sys, dev, x, y, t);
}

uint64_t r5_fn_touch_move_up(void *sys, uint32_t dev, int32_t x, int32_t y, const void *t) {
    fn_touch_sync_epoch();
    int delta = 0, cancel = 0;
    (void)r5_fn_swipe_step(&g_fn_swipe, R5_FN_TOUCH_UP, x, y, fn_any_active(), &delta, &cancel);
    if (delta != 0) STORE(&g_fn_pending_flip, delta);
    if (cancel) return r5_fn_native_post_mouse_move(sys, dev, -1, -1, t);
    return r5_fn_native_post_mouse_move(sys, dev, x, y, t);
}

uint64_t r5_fn_touch_release(void *sys, uint32_t dev, uint32_t btn, const void *t) {
    fn_touch_sync_epoch();
    g_fn_swipe.active = 0u;
    g_fn_swipe.consumed = 0u;
    return r5_fn_native_post_mouse_release(sys, dev, btn, t);
}

/* eMMC FN3CFG.BIN atomic persistence (worker thread only, zero UI thread IO). */
struct fn_store {
    struct r5_lut_directory dir;
    void (*free_fn)(void *);
};

static int fn_store_begin(struct fn_store *s) {
    struct r5_lut_directory_api api;
    void *(*alloc_fn)(size_t) = (void *)r5_stage411_dlsym(0, "malloc");
    s->free_fn = (void *)r5_stage411_dlsym(0, "free");
    if (!alloc_fn || !s->free_fn || r5_native_lut_directory_api_init(&api)) return -1;
    void *scratch = alloc_fn(65537u);
    if (!scratch) return -1;
    int rc = r5_lut_directory_acquire(&s->dir, &api, scratch, 65537u);
    s->free_fn(scratch);
    return rc ? -1 : 0;
}

static void fn_store_end(struct fn_store *s) {
    if (s->dir.phase == 2) (void)r5_lut_directory_release(&s->dir);
}

static int fn_emmc_read(struct r5_lut_directory *d, uint8_t buf[R5_FN_CFG_SIZE + 1u], size_t *out_len) {
    int fd = d->api.openat(d->fd, FN_CFG_FILE, 0x8000, 0);
    if (fd < 0) return -1;
    size_t used = 0;
    int rc = 0;
    for (unsigned calls = 0; calls < 32u && used < R5_FN_CFG_SIZE + 1u; calls++) {
        intptr_t got = d->api.read(fd, buf + used, (R5_FN_CFG_SIZE + 1u) - used);
        if (got < 0) { rc = -1; break; }
        if (got == 0) break;
        used += (size_t)got;
    }
    if (d->api.close(fd)) rc = -1;
    if (rc || used != R5_FN_CFG_SIZE) return -1;
    *out_len = used;
    return 0;
}

static void fn_emmc_save(void) {
    struct fn_store s = {0};
    uint8_t buf[R5_FN_CFG_SIZE];
    if (fn_store_begin(&s)) return;
    /* Persist Page 2/3 assignments only; cold boot always opens stock Page 1 (0). */
    r5_fn_encode_cfg(0u, g_fn_still, g_fn_movie, buf);
    (void)s.dir.api.unlinkat(s.dir.fd, FN_CFG_PENDING, 0);
    int fd = s.dir.api.openat(s.dir.fd, FN_CFG_PENDING, 0x80c1, 0600);
    if (fd >= 0) {
        size_t used = 0;
        int rc = 0;
        while (used < R5_FN_CFG_SIZE) {
            intptr_t w = s.dir.api.write(fd, buf + used, R5_FN_CFG_SIZE - used);
            if (w <= 0 || (size_t)w > R5_FN_CFG_SIZE - used) { rc = -1; break; }
            used += (size_t)w;
        }
        if (!rc && s.dir.api.sync(fd)) rc = -1;
        if (s.dir.api.close(fd)) rc = -1;
        if (!rc && r5_session_current()) {
            if (!s.dir.api.renameat(s.dir.fd, FN_CFG_PENDING, s.dir.fd, FN_CFG_FILE)) {
                (void)s.dir.api.sync(s.dir.fd);
            }
        } else {
            (void)s.dir.api.unlinkat(s.dir.fd, FN_CFG_PENDING, 0);
        }
    }
    fn_store_end(&s);
}

void r5_fn_boot(void) {
    fn_ensure_init();
    if (LOAD(&g_fn_boot_done) || !r5_session_current()) return;
    struct fn_store s = {0};
    if (fn_store_begin(&s) == 0) {
        uint8_t buf[R5_FN_CFG_SIZE + 1u];
        size_t len = 0;
        uint32_t pg = 0u;
        uint32_t sp[2][R5_FN_SLOT_COUNT], mp[2][R5_FN_SLOT_COUNT];
        if (fn_emmc_read(&s.dir, buf, &len) == 0 && r5_fn_decode_cfg(buf, &pg, sp, mp) == 0) {
            for (unsigned p = 0; p < 2u; p++) {
                for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
                    g_fn_still[p][i] = sp[p][i];
                    g_fn_movie[p][i] = mp[p][i];
                }
            }
            /* Always start cold boot on stock Page 1 (idx 0) for guaranteed recovery. */
            (void)pg;
            STORE(&g_fn_page, 0u);
        }
        fn_store_end(&s);
        STORE(&g_fn_boot_done, 1u);
    }
}

void r5_fn_service(void) {
    if (!LOAD(&g_fn_boot_done) || !r5_session_current()) return;
    if (__atomic_exchange_n(&g_fn_dirty, 0u, __ATOMIC_ACQ_REL)) {
        fn_emmc_save();
    }
}

#endif /* !R5_FN_HOST_TEST */
