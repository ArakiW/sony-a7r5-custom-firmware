/* Ver. 4.18 3-Page (36-Slot) Swipe Fn Menu + Cold-Boot SD Import (FN3CFG.BIN v3).
 * Supports full 3-page x 12-slot configuration for both Still & Movie via Web Configurator
 * (FN3CFG.BIN on SD root) without mutating Sony NVRAM serializers.
 * Every slot value is strictly validated against Sony A7R5 4.00 0x4a20348 (71 Still) and
 * 0x4a20850 (63 Movie incl. unlocked 0x1e9 SelectLUT & 0x429 DisplayLUT) plus custom 0x430 & 0x635..0x645. */
#include "r5_fn_pages.h"

#ifndef R5_FN_HOST_TEST
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern int r5_native_fsys_open(const char *, uint32_t, uint64_t *);
extern int r5_native_fsys_read(uint64_t, void *, uint64_t, uint64_t *);
extern int r5_native_fsys_close(uint64_t);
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

/* Exact Sony A7R5 4.00 enabled Fn Slot Values from 0x4a20348 (Still, 71) & 0x4a20850 (Movie, 61). */
static const uint16_t k_still_allowed[71] = {
    0x008u, 0x021u, 0x0aeu, 0x0b4u, 0x0bcu, 0x0c7u, 0x0c8u, 0x0cau, 0x0f3u, 0x0f4u,
    0x0f5u, 0x0f6u, 0x12au, 0x132u, 0x13bu, 0x146u, 0x14cu, 0x155u, 0x156u, 0x16bu,
    0x16eu, 0x170u, 0x181u, 0x182u, 0x186u, 0x187u, 0x188u, 0x189u, 0x18au, 0x18cu,
    0x18du, 0x1b4u, 0x1b7u, 0x1c3u, 0x1ccu, 0x1cdu, 0x1d0u, 0x1d1u, 0x1d3u, 0x1e0u,
    0x1e1u, 0x1e5u, 0x1e6u, 0x1e8u, 0x1edu, 0x1eeu, 0x1efu, 0x1f0u, 0x1f4u, 0x1f7u,
    0x200u, 0x20cu, 0x20du, 0x210u, 0x211u, 0x215u, 0x217u, 0x220u, 0x221u, 0x222u,
    0x3e8u, 0x3f2u, 0x41bu, 0x41fu, 0x427u, 0x428u, 0x443u, 0x4f6u, 0x4fbu, 0x55fu,
    0x575u
};

static const uint16_t k_movie_allowed[63] = {
    0x022u, 0x04du, 0x0aeu, 0x0bau, 0x0bcu, 0x146u, 0x156u, 0x159u, 0x15bu, 0x16du,
    0x16eu, 0x170u, 0x181u, 0x182u, 0x186u, 0x187u, 0x188u, 0x189u, 0x197u, 0x1a0u,
    0x1b4u, 0x1beu, 0x1bfu, 0x1c0u, 0x1c3u, 0x1ccu, 0x1cdu, 0x1e0u, 0x1e1u, 0x1e5u,
    0x1e6u, 0x1e8u, 0x1e9u, 0x1edu, 0x1eeu, 0x1efu, 0x1f0u, 0x1fcu, 0x1fdu, 0x200u,
    0x20cu, 0x20du, 0x210u, 0x211u, 0x215u, 0x217u, 0x218u, 0x220u, 0x221u, 0x222u,
    0x3e8u, 0x3f2u, 0x41bu, 0x427u, 0x428u, 0x429u, 0x443u, 0x4ebu, 0x4ecu, 0x4efu,
    0x4f6u, 0x575u, 0x5aau
};

int r5_fn_slot_allowed(uint32_t slot, int is_movie) {
    if (slot == 0x430u || slot == 0x649u) return 1;
    if (is_movie) {
        if (slot == 0x645u || slot == 0x647u) return 1;
        if (slot >= 0x635u && slot <= 0x644u &&
            slot != 0x636u && slot != 0x637u && slot != 0x639u && slot != 0x63au) return 1;
    } else {
        if (slot == 0x64au) return 1;
        if (slot >= 0x635u && slot <= 0x644u && slot != 0x636u) return 1;
    }
    if (slot > 0xffffu) return 0;
    const uint16_t *tbl = is_movie ? k_movie_allowed : k_still_allowed;
    size_t lo = 0u, hi = is_movie ? (sizeof(k_movie_allowed) / sizeof(k_movie_allowed[0]))
                                  : (sizeof(k_still_allowed) / sizeof(k_still_allowed[0]));
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        uint32_t v = tbl[mid];
        if (v == slot) return 1;
        if (v < slot) lo = mid + 1u;
        else hi = mid;
    }
    return 0;
}

void r5_fn_default_pages(uint32_t still_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT],
                         uint32_t movie_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT]) {
    /* Page 1 (slots 1..12): Sony A7R5 factory-style defaults (active only if flags bit0=1). */
    static const uint32_t k_still_page1[R5_FN_SLOT_COUNT] = {
        0x4fbu, /* 拍摄模式 */
        0x1f0u, /* 对焦模式 */
        0x200u, /* 对焦区域 */
        0x20cu, /* AF中的被摄体识别 */
        0x20du, /* 识别目标 */
        0x1b4u, /* ISO */
        0x1ccu, /* 测光模式 */
        0x1d0u, /* 闪光模式 */
        0x1d1u, /* 闪光补偿 */
        0x1e0u, /* 白平衡模式 */
        0x1e5u, /* 动态范围优化 */
        0x1e6u, /* 创意外观 */
    };
    static const uint32_t k_movie_page1[R5_FN_SLOT_COUNT] = {
        0x1f0u, /* 对焦模式 */
        0x200u, /* 对焦区域 */
        0x20cu, /* AF中的被摄体识别 */
        0x20du, /* 识别目标 */
        0x1fcu, /* AF过渡速度 */
        0x1fdu, /* AF摄体转移敏度 */
        0x1b4u, /* ISO */
        0x1ccu, /* 测光模式 */
        0x1e0u, /* 白平衡模式 */
        0x1e6u, /* 创意外观 */
        0x16du, /* SteadyShot */
        0x159u, /* 录音音量 */
    };
    /* Page 2 (slots 13..24): Still vs Movie custom feature suites (Ver. 4.18) */
    static const uint32_t k_still_page2[R5_FN_SLOT_COUNT] = {
        0x635u, /* 自定义滤镜 */
        0x63bu, /* 机内 Ultra HDR */
        0x63eu, /* 多重曝光(实时叠图) */
        0x63cu, /* 旁轴亮线模式 */
        0x63fu, /* 智能景深合成 */
        0x640u, /* 多帧高像素合成 */
        0x643u, /* RAW 色深模式 (14/12-bit) */
        0x644u, /* 电子连拍加速 (Hi++) */
        0x63du, /* 像素测光/色温表 */
        0x430u, /* 波形图显示 (Fn slot 0x430 -> Menu MID 0x443) */
        0x641u, /* 屏幕校色 */
        0x638u, /* 副厂矫正 */
    };
    static const uint32_t k_movie_page2[R5_FN_SLOT_COUNT] = {
        0x635u, /* 自定义滤镜 */
        0x645u, /* 自定义开始录像音 */
        0x146u, /* 静音模式 */
        0x429u, /* 显示 LUT (Display LUT, MID 0x43c) */
        0x1e9u, /* 选择 LUT (Select LUT, MID 0x1f5) */
        0x1e8u, /* 图片配置文件 (PPLUT1-4) */
        0x430u, /* 波形图显示 */
        0x63du, /* 像素测光/色温表 */
        0x641u, /* 屏幕校色 */
        0x63cu, /* 旁轴亮线模式 */
        0x638u, /* 副厂矫正 */
        0x647u, /* 自定义停止录像音 */
    };
    /* Page 3 (slots 25..36): 12 Sony-verified Fn Slot Values */
    static const uint32_t k_still_page3[R5_FN_SLOT_COUNT] = {
        0x021u, /* 纵横比 */
        0x0aeu, /* APS-C S35 拍摄 */
        0x146u, /* 静音模式 */
        0x155u, /* 防闪烁拍摄 */
        0x13bu, /* 像素转换多重拍摄 */
        0x132u, /* 间隔拍摄 */
        0x188u, /* 网格线显示 */
        0x1eeu, /* 斑马线显示 */
        0x220u, /* 峰值显示 */
        0x1b7u, /* ISO AUTO 最小速度 */
        0x1e1u, /* AWB 优先级设置 */
        0x18cu, /* 实时取景显示 */
    };
    static const uint32_t k_movie_page3[R5_FN_SLOT_COUNT] = {
        0x022u, /* 文件格式 */
        0x0aeu, /* APS-C S35 拍摄 */
        0x0bau, /* 呼吸补偿 */
        0x156u, /* 可变快门 */
        0x159u, /* 录音音量 */
        0x15bu, /* 减少风噪声 */
        0x16eu, /* SteadyShot 调整 */
        0x188u, /* 网格线显示 */
        0x197u, /* 标记显示 */
        0x1eeu, /* 斑马线显示 */
        0x218u, /* 焦点图 */
        0x427u, /* Gamma 显示辅助 */
    };
    for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
        still_p[0][i] = k_still_page1[i];
        movie_p[0][i] = k_movie_page1[i];
        still_p[1][i] = k_still_page2[i];
        movie_p[1][i] = k_movie_page2[i];
        still_p[2][i] = k_still_page3[i];
        movie_p[2][i] = k_movie_page3[i];
    }
}

void r5_fn_encode_cfg(uint32_t page,
                      uint32_t flags,
                      const uint32_t still_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT],
                      const uint32_t movie_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT],
                      uint8_t out[R5_FN_CFG_SIZE]) {
    for (size_t i = 0; i < R5_FN_CFG_SIZE; i++) out[i] = 0u;
    put32_le(out + 0u,  R5_FN_CFG_MAGIC);
    put32_le(out + 4u,  R5_FN_CFG_VER);
    put32_le(out + 8u,  R5_FN_CFG_SIZE);
    put32_le(out + 16u, (page < R5_FN_PAGE_COUNT) ? page : 0u);
    put32_le(out + 20u, flags & R5_FN_CFG_FLAG_VALID_MASK);
    size_t off = 32u;
    for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            put32_le(out + off, still_p[p][i]);
            off += 4u;
        }
    }
    for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            put32_le(out + off, movie_p[p][i]);
            off += 4u;
        }
    }
    put32_le(out + 12u, crc32_ieee(out + 16u, R5_FN_CFG_SIZE - 16u));
}

int r5_fn_decode_cfg(const uint8_t *in,
                     size_t len,
                     uint32_t *out_page,
                     uint32_t *out_flags,
                     uint32_t still_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT],
                     uint32_t movie_p[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT]) {
    if (!in || !out_page || !out_flags || !still_p || !movie_p) return -1;
    if (len < 32u || get32_le(in + 0u) != R5_FN_CFG_MAGIC) return -1;

    uint32_t ver = get32_le(in + 4u);
    uint32_t sz  = get32_le(in + 8u);
    uint32_t tmp_s[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
    uint32_t tmp_m[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
    r5_fn_default_pages(tmp_s, tmp_m);

    if (ver == R5_FN_CFG_VER) {
        if (len != R5_FN_CFG_SIZE || sz != R5_FN_CFG_SIZE) return -1;
        if (get32_le(in + 12u) != crc32_ieee(in + 16u, R5_FN_CFG_SIZE - 16u)) return -1;
        uint32_t pg = get32_le(in + 16u);
        uint32_t fl = get32_le(in + 20u);
        if (pg >= R5_FN_PAGE_COUNT || (fl & ~R5_FN_CFG_FLAG_VALID_MASK) != 0u) return -1;
        size_t off = 32u;
        for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
            for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
                uint32_t v = get32_le(in + off);
                /* Seamless Ver. 4.41 upgrade: remap legacy Still 0x636 -> 0x64a (frees Sony MENU_ID_INVALID). */
                if (v == 0x636u) v = 0x64au;
                if (!r5_fn_slot_allowed(v, 0)) return -1;
                tmp_s[p][i] = v;
                off += 4u;
            }
        }
        for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
            for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
                uint32_t v = get32_le(in + off);
                /* Seamless Ver. 4.37 upgrade: remap old Movie shutter/focus slots to REC Start/Stop. */
                if (v == 0x636u) v = 0x645u;
                else if (v == 0x639u) v = 0x647u;
                if (!r5_fn_slot_allowed(v, 1)) return -1;
                tmp_m[p][i] = v;
                off += 4u;
            }
        }
        *out_page = pg;
        *out_flags = fl;
    } else if (ver == R5_FN_CFG_V2_VER) {
        /* Seamless backward migration of Ver. 4.15/4.16 eMMC FN3CFG.BIN (Pages 2 & 3 only). */
        if (len != R5_FN_CFG_V2_SIZE || sz != R5_FN_CFG_V2_SIZE) return -1;
        if (get32_le(in + 12u) != crc32_ieee(in + 16u, R5_FN_CFG_V2_SIZE - 16u)) return -1;
        uint32_t pg = get32_le(in + 16u);
        if (pg >= R5_FN_PAGE_COUNT) return -1;
        size_t off = 32u;
        for (unsigned p = 1u; p < R5_FN_PAGE_COUNT; p++) {
            for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
                uint32_t v = get32_le(in + off);
                if (v == 0x636u) v = 0x64au;
                if (!r5_fn_slot_allowed(v, 0)) return -1;
                tmp_s[p][i] = v;
                off += 4u;
            }
        }
        for (unsigned p = 1u; p < R5_FN_PAGE_COUNT; p++) {
            for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
                uint32_t v = get32_le(in + off);
                if (v == 0x636u) v = 0x645u;
                else if (v == 0x639u) v = 0x647u;
                if (!r5_fn_slot_allowed(v, 1)) return -1;
                tmp_m[p][i] = v;
                off += 4u;
            }
        }
        *out_page = pg;
        *out_flags = 0u;
    } else {
        return -1;
    }

    for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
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
static uint32_t g_fn_page;  /* 0, 1, 2 */
static uint32_t g_fn_flags; /* bit0: R5_FN_CFG_FLAG_PAGE1_OVERRIDE */
static uint32_t g_fn_still[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
static uint32_t g_fn_movie[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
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
    STORE(&g_fn_flags, 0u);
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
    if (p == 1u || p == 2u) return g_fn_still[p];
    if ((LOAD(&g_fn_flags) & R5_FN_CFG_FLAG_PAGE1_OVERRIDE) != 0u) return g_fn_still[0];
    return r5_fn_native_still_slots();
}

uint32_t *r5_fn_movie_slots(void) {
    fn_ensure_init();
    uint32_t p = LOAD(&g_fn_page);
    if (p == 1u || p == 2u) return g_fn_movie[p];
    if ((LOAD(&g_fn_flags) & R5_FN_CFG_FLAG_PAGE1_OVERRIDE) != 0u) return g_fn_movie[0];
    return r5_fn_native_movie_slots();
}

/* Fn菜单设置 commit funnel (0x21e4b24): Page 1 NVRAM unless PAGE1_OVERRIDE is active; else RAM+eMMC. */
void *r5_fn_setting_commit(uint8_t *slot_desc, const uint32_t *new_mid_ptr) {
    fn_ensure_init();
    uint32_t p = LOAD(&g_fn_page);
    if (!slot_desc || !new_mid_ptr || p >= R5_FN_PAGE_COUNT ||
        (p == 0u && (LOAD(&g_fn_flags) & R5_FN_CFG_FLAG_PAGE1_OVERRIDE) == 0u)) {
        return r5_fn_native_setting_commit(slot_desc, new_mid_ptr);
    }
    uint32_t apid = *(const uint32_t *)(slot_desc + 0x10u);
    uint32_t mid = *new_mid_ptr;
    if (apid >= 0x7adu && apid <= 0x7b8u) {
        g_fn_still[p][apid - 0x7adu] = mid;
        STORE(&g_fn_dirty, 1u);
        r5_session_wake();
        slot_desc[0x14u] = 1u; /* notify UI observers via 0x252d80c */
        slot_desc[0x15u] = 1u; /* skip native NVRAM shadow copy */
        return slot_desc;
    }
    if (apid >= 0x7b9u && apid <= 0x7c4u) {
        g_fn_movie[p][apid - 0x7b9u] = mid;
        STORE(&g_fn_dirty, 1u);
        r5_session_wake();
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
        r5_session_wake();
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

/* eMMC FN3CFG.BIN atomic persistence + cold-boot SD import (worker thread only). */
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
    if (rc || used > R5_FN_CFG_SIZE) return -1;
    *out_len = used;
    return 0;
}

static int fn_emmc_atomic_write(struct r5_lut_directory *d, const uint8_t buf[R5_FN_CFG_SIZE]) {
    (void)d->api.unlinkat(d->fd, FN_CFG_PENDING, 0);
    int fd = d->api.openat(d->fd, FN_CFG_PENDING, 0x80c1, 0600);
    if (fd < 0) return -1;
    size_t used = 0;
    int rc = 0;
    while (used < R5_FN_CFG_SIZE) {
        intptr_t w = d->api.write(fd, buf + used, R5_FN_CFG_SIZE - used);
        if (w <= 0 || (size_t)w > R5_FN_CFG_SIZE - used) { rc = -1; break; }
        used += (size_t)w;
    }
    if (!rc && d->api.sync(fd)) rc = -1;
    if (d->api.close(fd)) rc = -1;
    if (rc || !r5_session_current()) { (void)d->api.unlinkat(d->fd, FN_CFG_PENDING, 0); return -1; }
    if (d->api.renameat(d->fd, FN_CFG_PENDING, d->fd, FN_CFG_FILE)) return -1;
    if (d->api.sync(d->fd)) return -1;
    return 0;
}

static void fn_emmc_save(void) {
    struct fn_store s = {0};
    uint8_t buf[R5_FN_CFG_SIZE];
    if (fn_store_begin(&s)) return;
    r5_fn_encode_cfg(0u, LOAD(&g_fn_flags), g_fn_still, g_fn_movie, buf);
    (void)fn_emmc_atomic_write(&s.dir, buf);
    fn_store_end(&s);
}

static void fn_apply_parsed(uint32_t flags,
                            const uint32_t sp[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT],
                            const uint32_t mp[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT]) {
    for (unsigned p = 0; p < R5_FN_PAGE_COUNT; p++) {
        for (unsigned i = 0; i < R5_FN_SLOT_COUNT; i++) {
            g_fn_still[p][i] = sp[p][i];
            g_fn_movie[p][i] = mp[p][i];
        }
    }
    STORE(&g_fn_flags, flags & R5_FN_CFG_FLAG_VALID_MASK);
    /* Always start cold boot on Page 1 (idx 0) for predictable recovery. */
    STORE(&g_fn_page, 0u);
}

/* Cold-boot SD import + eMMC load (mirrors r5_dcal_boot & r5_lenswb_boot).
 * Root FN3CFG.BIN: valid 320B FN3P v3 overwrites eMMC; 0B resets to defaults;
 * absent/invalid preserves existing eMMC config. */
void r5_fn_boot(const uint32_t media_live[2], uint32_t required_mask, int cold) {
    fn_ensure_init();
    if (!r5_session_current()) return;
    if (!cold && LOAD(&g_fn_boot_done)) return;

    struct timespec64 { int64_t sec, ns; };
    int (*sleep_fn)(const struct timespec64 *, struct timespec64 *) =
        (void *)r5_stage411_dlsym(0, "nanosleep");
    const struct timespec64 delay = {0, 100000000};
    uint8_t buf[R5_FN_CFG_SIZE + 1u];
    uint32_t sp[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
    uint32_t mp[R5_FN_PAGE_COUNT][R5_FN_SLOT_COUNT];
    uint32_t pg = 0u, fl = 0u;
    int imported = 0;
    uint32_t tried_mask = 0u;

    /* 1. Scan SD slots for root FN3CFG.BIN (0-byte resets defaults, valid v3 overwrites). */
    for (unsigned wait_tick = 0u; wait_tick < 25u && !imported; wait_tick++) {
        if (!r5_session_current()) return;
        for (uint32_t slot = 0; slot < 2u && !imported; slot++) {
            if (tried_mask & (1u << slot)) continue;
            uint32_t m = LOAD(&media_live[slot]);
            if (!(m & 0x80000000u)) continue;
            tried_mask |= (1u << slot);
            if (!(m & 0x40000000u)) continue;
            char drive = (char)(m & 0xffu);
            if (drive < 'A' || drive > 'Z') continue;
            char path[16] = "A:/FN3CFG.BIN";
            path[0] = drive;
            uint64_t handle = 0;
            if (r5_native_fsys_open(path, 1u, &handle) != 0) continue;
            size_t used = 0;
            int read_ok = 0;
            for (unsigned calls = 0u; calls < 16u && used < R5_FN_CFG_SIZE + 1u; calls++) {
                uint64_t req = (uint64_t)((R5_FN_CFG_SIZE + 1u) - used);
                uint64_t got = 0;
                if (r5_native_fsys_read(handle, buf + used, req, &got) != 0 || got > req) break;
                used += (size_t)got;
                if (got == 0u) { read_ok = 1; break; }
            }
            if (r5_native_fsys_close(handle) != 0) read_ok = 0;
            if (!read_ok || used > R5_FN_CFG_SIZE) continue;
            if (used == 0u) {
                /* 0-byte FN3CFG.BIN resets eMMC cleanly back to factory Page 1 + default Pages 2/3. */
                r5_fn_default_pages(sp, mp);
                r5_fn_encode_cfg(0u, 0u, sp, mp, buf);
                used = R5_FN_CFG_SIZE;
            }
            if (r5_fn_decode_cfg(buf, used, &pg, &fl, sp, mp) == 0) {
                /* Always store canonical v3 bytes on eMMC. */
                r5_fn_encode_cfg(0u, fl, sp, mp, buf);
                imported = 1;
            }
        }
        if (imported || (required_mask & ~tried_mask) == 0u) break;
        if (!sleep_fn || wait_tick == 24u || sleep_fn(&delay, 0)) break;
    }

    /* 2. Publish imported config to eMMC or load existing eMMC FN3CFG.BIN. */
    struct fn_store s = {0};
    if (fn_store_begin(&s) == 0) {
        int loaded = 0;
        if (imported) {
            if (fn_emmc_atomic_write(&s.dir, buf) == 0) {
                fn_apply_parsed(fl, sp, mp);
                loaded = 1;
            }
        }
        if (!loaded) {
            size_t len = 0;
            if (fn_emmc_read(&s.dir, buf, &len) == 0 &&
                r5_fn_decode_cfg(buf, len, &pg, &fl, sp, mp) == 0) {
                fn_apply_parsed(fl, sp, mp);
            }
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
