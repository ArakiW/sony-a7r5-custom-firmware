/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.18 Video & Burst Control Runtime:
 *  - MID 0x642: 3:2 Full-Frame Open Gate (3840x2560 24/25/30p) dynamic switch
 *  - MID 0x643: Selectable RAW Bit-Depth (Auto / Force 14-bit / Force 12-bit)
 *  - MID 0x644: Electronic Hi+ Burst Boost (Mechanical/EFCS hard-locked <= 10 fps)
 *  - MID 0x645: Unified Anamorphic De-Squeeze Display (9 states, 16:9 & 3:2 Open Gate)
 *  - Cold-boot mkdirat("/usr/data/lut", "AAA", 0755) for native Sony .cube User1-16 imports
 *  - AP -> CP 0xE7 VIDB 24-byte IPC sync + AP -> MPR 0x470000 Open Gate flag sync
 *
 * Open Gate 3:2 & De-Squeeze op-0x147 preview geometry adapted from:
 *   Copyright (C) 2026 Arcane Lantern <https://github.com/ArcaneLantern> (GPL-3.0-only + NOTICE)
 *   and contributor lynchseattle.
 */
#include "r5_video_burst.h"

#ifndef R5_VIDBST_HOST_TEST
#include "r5_uhdr_runtime.h"
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"
#include "r5_native_transport.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void r5_native_menu_insert(void *, const void *, const void *);
extern void r5_native_row_insert(void *, const void *, const void *);
extern unsigned r5_native_drive_mode_get(void);
extern unsigned r5_native_pxshift_mode_get(void);
extern uint32_t *r5_dsq_native_sysmode(void);
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)

#define VIDB_STORE_FILE    "VIDBST.BIN"
#define VIDB_STORE_PENDING "VIDBST.NEW"

/* MPR dynamic Open Gate & Native 2.35:1 discovery header (placed at mpr_base + 0x4601f0 by mpr_patch.py) */
#define MPR_OG_MAGIC          0x3233474fu /* "OG32" -> 3:2 3840x2560 */
#define MPR_W235_MAGIC        0x35333257u /* "W235" -> 2.35:1 3840x1632 */
#define MPR_SYM_VIDEO_COMB_VA 0x002d1658u
#define MPR_OG_HDR_VA         0x004601f0u
#define MPR_OG_STUB_VA        0x00460200u
#define MPR_OG_FLAG_VA        0x00470000u

static uint16_t v_get16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t v_get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void v_put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void v_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t fnv1a_skip(const uint8_t *p, size_t n, size_t skip_off) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = (i >= skip_off && i < skip_off + 4u) ? 0u : p[i];
        h ^= b;
        h *= 16777619u;
    }
    return h;
}

/* ---------------- Pure Host-Testable VIDBST.BIN Codec ---------------- */

void r5_vidbst_encode_file(uint8_t og_en, uint8_t rawbit, uint8_t burst, uint8_t dsq,
                           uint8_t out[VIDB_FILE_SIZE]) {
    for (size_t i = 0; i < VIDB_FILE_SIZE; i++) out[i] = 0u;
    v_put32(out + 0u, VIDB_MAGIC);
    v_put32(out + 4u, VIDB_VERSION);
    out[12] = (og_en < VIDB_OG_COUNT) ? og_en : 0u;
    out[13] = (rawbit < VIDB_RAWBIT_COUNT) ? rawbit : 0u;
    out[14] = (burst < VIDB_BURST_COUNT) ? burst : 0u;
    out[15] = (dsq < VIDB_DSQ_COUNT) ? dsq : 0u;
    v_put32(out + 8u, fnv1a_skip(out, VIDB_FILE_SIZE, 8u));
}

int r5_vidbst_decode_file(const uint8_t *in, size_t len, struct r5_vidbst_file *out) {
    if (!in || !out || len != VIDB_FILE_SIZE) return -1;
    if (v_get32(in + 0u) != VIDB_MAGIC) return -1;
    if (v_get32(in + 4u) != VIDB_VERSION) return -1;
    if (v_get32(in + 8u) != fnv1a_skip(in, VIDB_FILE_SIZE, 8u)) return -1;
    if (in[12] >= VIDB_OG_COUNT) return -1;
    if (in[13] >= VIDB_RAWBIT_COUNT) return -1;
    if (in[14] >= VIDB_BURST_COUNT) return -1;
    if (in[15] >= VIDB_DSQ_COUNT) return -1;
    out->magic = VIDB_MAGIC;
    out->version = VIDB_VERSION;
    out->crc32 = v_get32(in + 8u);
    out->og_enable = in[12];
    out->raw_bit_mode = in[13];
    out->elec_burst_boost = in[14];
    out->dsq_mode = in[15];
    for (unsigned i = 0; i < 16u; i++) out->reserved[i] = in[16u + i];
    return 0;
}

/* ---------------- Pure Host-Testable op-0x147 De-Squeeze Preview Rewrite ----------------
 * Adapted from Arcane Lantern dsq_menu_a7r5.c (PRV-3, dsqmenu_v7_a7r5_v3 / _v3og):
 *   0: Off / 3:2 fill (stock: untouched; Open Gate ON: explicit full-panel 0,0,640,480)
 *   1..4: letterbox (2:1, 2.25:1, 2.4:1, 2.55:1) -> narrow dst HEIGHT centered, round UP even
 *   5..8: vertical anamorphic (1.33V, 1.5V, 1.6V, 1.7V) -> narrow dst WIDTH centered, round DOWN even
 *         (when Open Gate ON, expand base to 0,0,640,480 before narrowing width)
 * Returns 1 if the LCD-16:9 row was rewritten, 0 if packet left stock. */
static const uint16_t k_dsq_p[VIDB_DSQ_COUNT] = { 0u, 16u, 64u,  80u, 320u, 3u, 2u, 5u, 10u };
static const uint16_t k_dsq_q[VIDB_DSQ_COUNT] = { 0u, 18u, 81u, 108u, 459u, 4u, 3u, 8u, 17u };
static const uint8_t  k_dsq_v[VIDB_DSQ_COUNT] = { 0u,  0u,  0u,   0u,   0u, 1u, 1u, 1u,  1u };

int r5_dsq_rewrite_packet(uint8_t *buf, uint32_t sel, uint32_t og) {
    uint32_t is_og32 = (og == VIDB_OG_ON) ? 1u : 0u;
    uint32_t is_w235 = (og == VIDB_OG_W235) ? 1u : 0u;
    if (!buf || sel >= VIDB_DSQ_COUNT) return 0;
    if (sel == 0u && !is_og32 && !is_w235) return 0;
    if (v_get16(buf + 2u) != 0x0147u) return 0;

    uint8_t *found = 0;
    for (uint32_t off = 8u; off < 584u; off += 32u) {
        uint8_t *row = buf + off;
        if (row[0] != 1u || row[1] != 1u || row[3] != 1u) continue; /* LCD-only, auto, 16:9 */
        uint16_t sx = v_get16(row + 4u),  sy = v_get16(row + 6u);
        uint16_t sw = v_get16(row + 8u),  sh = v_get16(row + 10u);
        if (sx != 0u || sy != 0u || sw != 640u || sh != 480u) continue;
        uint16_t dx = v_get16(row + 12u), dy = v_get16(row + 14u);
        uint16_t dw = v_get16(row + 16u), dh = v_get16(row + 18u);
        if (dx != 0u || dw != 640u || !((dy == 38u && dh == 404u) || (dy == 60u && dh == 360u)))
            continue;
        if (found) return 0; /* >1 match: refuse and leave stock */
        found = row;
    }
    if (!found) return 0;

    uint32_t x0 = v_get16(found + 12u);
    uint32_t y0 = v_get16(found + 14u);
    uint32_t w0 = v_get16(found + 16u);
    uint32_t h0 = v_get16(found + 18u);
    if (is_og32 && (sel == 0u || k_dsq_v[sel])) {
        x0 = 0u; y0 = 0u; w0 = 640u; h0 = 480u;
    } else if (is_w235 && (sel == 0u || k_dsq_v[sel])) {
        /* 40:17 (3840x1632) vs 16:9 height ratio = (17/40)/(9/16) = 34/45:
         * 404 -> 306 (y=87) on 3:2 rear LCD; 360 -> 272 (y=104) on 4:3 panel. */
        uint32_t hw = ((h0 * 34u / 45u) + 1u) & ~1u;
        y0 = y0 + (h0 - hw) / 2u;
        h0 = hw;
    }
    uint32_t p = k_dsq_p[sel], q = k_dsq_q[sel];
    if (sel == 0u) {
        v_put16(found + 12u, (uint16_t)x0);
        v_put16(found + 14u, (uint16_t)y0);
        v_put16(found + 16u, (uint16_t)w0);
        v_put16(found + 18u, (uint16_t)h0);
    } else if (k_dsq_v[sel]) {
        uint32_t w = (w0 * p / q) & ~1u;
        if (w == 0u || w > w0) return 0;
        v_put16(found + 12u, (uint16_t)(x0 + (w0 - w) / 2u));
        v_put16(found + 14u, (uint16_t)y0);
        v_put16(found + 16u, (uint16_t)w);
        v_put16(found + 18u, (uint16_t)h0);
    } else {
        uint32_t h = ((h0 * p / q) + 1u) & ~1u;
        if (h == 0u || h > h0) return 0;
        v_put16(found + 14u, (uint16_t)(y0 + (h0 - h) / 2u));
        v_put16(found + 18u, (uint16_t)h);
    }
    found[1] = 0u; /* automatic -> explicit */
    return 1;
}

#ifndef R5_VIDBST_HOST_TEST

/* ---------------- Resident AP State ---------------- */
static uint32_t g_og_enable;
static uint32_t g_rawbit_mode;
static uint32_t g_burst_boost;
static uint32_t g_dsq_mode;

static uint32_t g_cfg_dirty;
static uint32_t g_sync_dirty;
static uint32_t g_mpr_dirty;
static uint32_t g_sync_seq;
static uint32_t g_boot_done;
static uint32_t g_mpr_retry_ticks;
static volatile uint32_t *g_mpr_og_flag_ptr;

static uint32_t g_og_rev, g_og_gui_rev;
static uint32_t g_rawbit_rev, g_rawbit_gui_rev;
static uint32_t g_burst_rev, g_burst_gui_rev;
static uint32_t g_dsq_rev, g_dsq_gui_rev;

/* ---------------- Live State Getters ---------------- */
uint32_t r5_vidbst_og_enabled(void)    { uint32_t v = LOAD(&g_og_enable); return v < VIDB_OG_COUNT ? v : 0u; }
uint32_t r5_vidbst_rawbit_mode(void)   { uint32_t v = LOAD(&g_rawbit_mode); return v < VIDB_RAWBIT_COUNT ? v : 0u; }
uint32_t r5_vidbst_burst_enabled(void) { return LOAD(&g_burst_boost) ? 1u : 0u; }
uint32_t r5_vidbst_dsq_mode(void)      { uint32_t v = LOAD(&g_dsq_mode); return v < VIDB_DSQ_COUNT ? v : 0u; }

/* ---------------- Native op-0x147 De-Squeeze Entry (from r5_dsq_opt_hook.S) ----------------
 * Ver. 4.24: On A7R V Rear LCD, stock AP op-0x147 sends (0,38,640,404) which causes CP 0x001f11f0
 * to take the explicit branch (0x001f122a) and bypass FIT_FN/RATIO_FN. Rewriting the LCD row here
 * (3:2 OG -> 0,0,640,480; 2.35:1 -> 0,87,640,306; DSQ 1..8 -> exact letterbox/pillarbox, found[1]=0)
 * fixes Rear LCD preview with zero double-squeeze, while EVF keeps using CP FIT_FN + RATIO_FN. */
void r5_dsq_hook_c(uint8_t *buf) {
    uint32_t sel = LOAD(&g_dsq_mode);
    uint32_t og = r5_vidbst_og_enabled();
    if (sel >= VIDB_DSQ_COUNT || (sel == 0u && og == VIDB_OG_OFF)) return;
    uint32_t *m = r5_dsq_native_sysmode();
    if (!m || *m != 3u) return; /* Movie mode only */
    (void)r5_dsq_rewrite_packet(buf, sel, og);
}

/* ---------------- AP -> MPR Runtime Open Gate / 2.35:1 Flag Sync ---------------- */
static int mpr_sync_og(uint32_t og) {
    volatile uint32_t *flag_ptr = (volatile uint32_t *)LOAD(&g_mpr_og_flag_ptr);
    if (!flag_ptr) {
        void *sym = r5_stage411_dlsym(0, "_ZN3mpr16g_videoParamCombE");
        if (!sym || (uintptr_t)sym <= MPR_SYM_VIDEO_COMB_VA) return -1;
        uintptr_t base = (uintptr_t)sym - MPR_SYM_VIDEO_COMB_VA;
        if ((base & 0xfffu) != 0u) return -1;
        const volatile uint32_t *hdr = (const volatile uint32_t *)(base + MPR_OG_HDR_VA);
        if (hdr[0] != MPR_OG_MAGIC || hdr[1] != MPR_OG_FLAG_VA ||
            hdr[2] != MPR_SYM_VIDEO_COMB_VA || hdr[3] != MPR_OG_STUB_VA) {
            return -1;
        }
        flag_ptr = (volatile uint32_t *)(base + MPR_OG_FLAG_VA);
        STORE(&g_mpr_og_flag_ptr, flag_ptr);
    }
    uint32_t magic = (og == VIDB_OG_ON) ? MPR_OG_MAGIC
                   : ((og == VIDB_OG_W235) ? MPR_W235_MAGIC : 0u);
    __atomic_store_n(flag_ptr, magic, __ATOMIC_RELEASE);
    return 0;
}

/* ---------------- Native Menus (0x642..0x645) ---------------- */
struct vidb_pair { uint64_t key; const void *pointer; };
unsigned char r5_og_menu_descriptor[0xc0]     __attribute__((aligned(8)));
unsigned char r5_rawbit_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5_burst_menu_descriptor[0xc0]  __attribute__((aligned(8)));
unsigned char r5_dsq_menu_descriptor[0xc0]    __attribute__((aligned(8)));

static unsigned char g_og_rows[R5_OG_ROW_COUNT][0x80]         __attribute__((aligned(8)));
static unsigned char g_rawbit_rows[R5_RAWBIT_ROW_COUNT][0x80] __attribute__((aligned(8)));
static unsigned char g_burst_rows[R5_BURST_ROW_COUNT][0x80]   __attribute__((aligned(8)));
static unsigned char g_dsq_rows[R5_DSQ_ROW_COUNT][0x80]       __attribute__((aligned(8)));

static struct vidb_pair g_menu_pairs[4];
static struct vidb_pair g_og_row_pairs[R5_OG_ROW_COUNT];
static struct vidb_pair g_rawbit_row_pairs[R5_RAWBIT_ROW_COUNT];
static struct vidb_pair g_burst_row_pairs[R5_BURST_ROW_COUNT];
static struct vidb_pair g_dsq_row_pairs[R5_DSQ_ROW_COUNT];
static unsigned g_menus_init;

static void bcopy_m(unsigned char *d, const unsigned char *s, unsigned n) {
    for (unsigned i = 0; i < n; i++) d[i] = s[i];
}
static void put32_m(unsigned char *d, unsigned off, uint32_t v) {
    for (unsigned i = 0; i < 4u; i++) d[off + i] = (unsigned char)(v >> (8u * i));
}
static void putptr_m(unsigned char *d, unsigned off, const void *v) {
    uintptr_t x = (uintptr_t)v;
    for (unsigned i = 0; i < sizeof x; i++) d[off + i] = (unsigned char)(x >> (8u * i));
}
static unsigned ret_yes(void) { return 1u; }
static int ret_not_blocked(void) { return 0; }

int r5_vidbst_burst_blocked(void) {
    unsigned px = r5_native_pxshift_mode_get();
    unsigned drv = r5_native_drive_mode_get();
    return (px != 0u || drv == 10u) ? 1 : 0;
}

void r5_vidbst_force_burst_off(void) {
    if (LOAD(&g_burst_boost) != 0u) {
        STORE(&g_burst_boost, 0u);
        STORE(&g_cfg_dirty, 1u);
        STORE(&g_sync_dirty, 1u);
        __atomic_fetch_add(&g_burst_rev, 1u, __ATOMIC_RELEASE);
    }
}

static unsigned og_selected(void) {
    return r5_vidbst_og_enabled();
}
static int og_commit(unsigned raw) {
    unsigned n = (raw - R5_OG_ROW_FIRST < R5_OG_ROW_COUNT) ? (raw - R5_OG_ROW_FIRST) : raw;
    if (n >= R5_OG_ROW_COUNT) return -1;
    STORE(&g_og_enable, n);
    STORE(&g_cfg_dirty, 1u);
    STORE(&g_sync_dirty, 1u);
    STORE(&g_mpr_dirty, 1u);
    (void)mpr_sync_og(n);
    __atomic_fetch_add(&g_og_rev, 1u, __ATOMIC_RELEASE);
    return 0;
}

static unsigned rawbit_selected(void) {
    uint32_t v = LOAD(&g_rawbit_mode);
    return v < R5_RAWBIT_ROW_COUNT ? v : 0u;
}
static int rawbit_commit(unsigned raw) {
    unsigned n = (raw - R5_RAWBIT_ROW_FIRST < R5_RAWBIT_ROW_COUNT) ? (raw - R5_RAWBIT_ROW_FIRST) : raw;
    if (n >= R5_RAWBIT_ROW_COUNT) return -1;
    STORE(&g_rawbit_mode, n);
    STORE(&g_cfg_dirty, 1u);
    STORE(&g_sync_dirty, 1u);
    __atomic_fetch_add(&g_rawbit_rev, 1u, __ATOMIC_RELEASE);
    return 0;
}

static unsigned burst_selected(void) {
    if (r5_vidbst_burst_blocked()) return 0u;
    return LOAD(&g_burst_boost) ? 1u : 0u;
}
static int burst_commit(unsigned raw) {
    unsigned n = (raw - R5_BURST_ROW_FIRST < R5_BURST_ROW_COUNT) ? (raw - R5_BURST_ROW_FIRST) : raw;
    if (n >= R5_BURST_ROW_COUNT || r5_vidbst_burst_blocked()) return -1;
    STORE(&g_burst_boost, n ? 1u : 0u);
    STORE(&g_cfg_dirty, 1u);
    STORE(&g_sync_dirty, 1u);
    __atomic_fetch_add(&g_burst_rev, 1u, __ATOMIC_RELEASE);
    if (n != 0u) {
        r5_uhdr_force_off();
        r5_pro_force_mexp_off();
        r5_pro_force_rf_crop_off();
        r5_stack_force_fstack_off();
        r5_stack_force_pxshift_off();
    }
    return 0;
}

static unsigned dsq_selected(void) {
    uint32_t v = LOAD(&g_dsq_mode);
    return v < R5_DSQ_ROW_COUNT ? v : 0u;
}
static int dsq_commit(unsigned raw) {
    unsigned n = (raw - R5_DSQ_ROW_FIRST < R5_DSQ_ROW_COUNT) ? (raw - R5_DSQ_ROW_FIRST) : raw;
    if (n >= R5_DSQ_ROW_COUNT) return -1;
    STORE(&g_dsq_mode, n);
    STORE(&g_cfg_dirty, 1u);
    STORE(&g_sync_dirty, 1u);
    __atomic_fetch_add(&g_dsq_rev, 1u, __ATOMIC_RELEASE);
    return 0;
}

static void init_one_vidb_menu(unsigned char *d, unsigned char (*rows)[0x80], struct vidb_pair *rpairs,
                               struct vidb_pair *mpair, uint32_t mid, uint32_t rfirst, uint32_t rcount,
                               uint32_t title_res, uint32_t name_res, uint32_t help_res, uint32_t icon_id,
                               unsigned (*get_fn)(void), int (*set_fn)(unsigned), int (*blk_fn)(void)) {
    bcopy_m(d, r5_native_menu_template, 0xc0);
    put32_m(d, 0, title_res);
    put32_m(d, 4, ~0u); put32_m(d, 8, ~0u);
    put32_m(d, 0x0c, help_res); put32_m(d, 0x10, ~0u);
    put32_m(d, 0x18, 0x20000001u); put32_m(d, 0x1c, 0x20000001u);
    put32_m(d, 0x20, 0x2edu); put32_m(d, 0x24, 0xd4u);
    put32_m(d, 0x54, rcount);
    putptr_m(d, 0x58, rows);
    put32_m(d, 0x60, icon_id);
    put32_m(d, 0x64, 0x39fcu);
    putptr_m(d, 0x70, (const void *)ret_yes);
    putptr_m(d, 0x78, (const void *)get_fn);
    putptr_m(d, 0x80, (const void *)set_fn);
    putptr_m(d, 0x88, (const void *)set_fn);
    putptr_m(d, 0x90, 0); putptr_m(d, 0x98, 0); putptr_m(d, 0xa0, 0);
    putptr_m(d, 0xa8, (const void *)blk_fn);
    putptr_m(d, 0xb0, 0);
    for (unsigned n = 0; n < rcount; n++) {
        unsigned char *r = rows[n];
        bcopy_m(r, r5_native_row_template, 0x80);
        put32_m(r, 0, rfirst + n);
        put32_m(r, 4, rfirst + n);
        put32_m(r, 8, name_res + n);
        put32_m(r, 0x0c, ~0u);
        put32_m(r, 0x10, help_res);
        put32_m(r, 0x14, ~0u);
        put32_m(r, 0x18, 0x4cfu);
        put32_m(r, 0x20, ~0u); put32_m(r, 0x24, ~0u);
        put32_m(r, 0x28, ~0u); put32_m(r, 0x2c, ~0u);
        put32_m(r, 0x34, n);
        put32_m(r, 0x38, 0x39fcu);
        r[0x6c] = 0x36; r[0x6d] = 0; r[0x6e] = 0x36; r[0x6f] = 0;
        r[0x74] = 0x86; r[0x75] = 0x10; r[0x76] = 0x12; r[0x77] = 0;
        r[0x78] = 0x4f; r[0x79] = 0; put32_m(r, 0x7c, 0);
        rpairs[n].key = rfirst + n;
        rpairs[n].pointer = r;
    }
    mpair->key = mid;
    mpair->pointer = d;
}

static void vidb_menus_init(void) {
    if (LOAD(&g_menus_init)) return;
    init_one_vidb_menu(r5_og_menu_descriptor, g_og_rows, g_og_row_pairs, &g_menu_pairs[0],
                       R5_OG_MENU_ID, R5_OG_ROW_FIRST, R5_OG_ROW_COUNT,
                       R5_OG_TITLE_RESOURCE, R5_OG_NAME_RESOURCE, R5_OG_HELP_RESOURCE, R5_OG_ICON_ID,
                       og_selected, og_commit, ret_not_blocked);
    init_one_vidb_menu(r5_rawbit_menu_descriptor, g_rawbit_rows, g_rawbit_row_pairs, &g_menu_pairs[1],
                       R5_RAWBIT_MENU_ID, R5_RAWBIT_ROW_FIRST, R5_RAWBIT_ROW_COUNT,
                       R5_RAWBIT_TITLE_RESOURCE, R5_RAWBIT_NAME_RESOURCE, R5_RAWBIT_HELP_RESOURCE, R5_RAWBIT_ICON_ID,
                       rawbit_selected, rawbit_commit, ret_not_blocked);
    init_one_vidb_menu(r5_burst_menu_descriptor, g_burst_rows, g_burst_row_pairs, &g_menu_pairs[2],
                       R5_BURST_MENU_ID, R5_BURST_ROW_FIRST, R5_BURST_ROW_COUNT,
                       R5_BURST_TITLE_RESOURCE, R5_BURST_NAME_RESOURCE, R5_BURST_HELP_RESOURCE, R5_BURST_ICON_ID,
                       burst_selected, burst_commit, r5_vidbst_burst_blocked);
    init_one_vidb_menu(r5_dsq_menu_descriptor, g_dsq_rows, g_dsq_row_pairs, &g_menu_pairs[3],
                       R5_DSQ_MENU_ID, R5_DSQ_ROW_FIRST, R5_DSQ_ROW_COUNT,
                       R5_DSQ_TITLE_RESOURCE, R5_DSQ_NAME_RESOURCE, R5_DSQ_HELP_RESOURCE, R5_DSQ_ICON_ID,
                       dsq_selected, dsq_commit, ret_not_blocked);
    STORE(&g_menus_init, 1u);
}

void r5_vidbst_menu_register_extra(void *m) {
    vidb_menus_init();
    r5_native_menu_insert(m, g_menu_pairs, g_menu_pairs + 4);
}

void r5_vidbst_rows_register_extra(void *m) {
    vidb_menus_init();
    r5_native_row_insert(m, g_og_row_pairs, g_og_row_pairs + R5_OG_ROW_COUNT);
    r5_native_row_insert(m, g_rawbit_row_pairs, g_rawbit_row_pairs + R5_RAWBIT_ROW_COUNT);
    r5_native_row_insert(m, g_burst_row_pairs, g_burst_row_pairs + R5_BURST_ROW_COUNT);
    r5_native_row_insert(m, g_dsq_row_pairs, g_dsq_row_pairs + R5_DSQ_ROW_COUNT);
}

unsigned r5_vidbst_menu_row_available(unsigned id) {
    if (id - R5_OG_ROW_FIRST < R5_OG_ROW_COUNT) return 1u;
    if (id - R5_RAWBIT_ROW_FIRST < R5_RAWBIT_ROW_COUNT) return 1u;
    if (id - R5_BURST_ROW_FIRST < R5_BURST_ROW_COUNT) return !r5_vidbst_burst_blocked();
    if (id - R5_DSQ_ROW_FIRST < R5_DSQ_ROW_COUNT) return 1u;
    return 0u;
}

unsigned r5_vidbst_row_parent(unsigned id) {
    if (id - R5_OG_ROW_FIRST < R5_OG_ROW_COUNT) return R5_OG_MENU_ID;
    if (id - R5_RAWBIT_ROW_FIRST < R5_RAWBIT_ROW_COUNT) return R5_RAWBIT_MENU_ID;
    if (id - R5_BURST_ROW_FIRST < R5_BURST_ROW_COUNT) return R5_BURST_MENU_ID;
    if (id - R5_DSQ_ROW_FIRST < R5_DSQ_ROW_COUNT) return R5_DSQ_MENU_ID;
    return 0u;
}

unsigned r5_vidbst_og_gui_changed(void) {
    uint32_t r = LOAD(&g_og_rev);
    if (r == g_og_gui_rev) return 0u;
    g_og_gui_rev = r; return 1u;
}
unsigned r5_vidbst_rawbit_gui_changed(void) {
    uint32_t r = LOAD(&g_rawbit_rev);
    if (r == g_rawbit_gui_rev) return 0u;
    g_rawbit_gui_rev = r; return 1u;
}
unsigned r5_vidbst_burst_gui_changed(void) {
    uint32_t r = LOAD(&g_burst_rev);
    if (r == g_burst_gui_rev) return 0u;
    g_burst_gui_rev = r; return 1u;
}
unsigned r5_vidbst_dsq_gui_changed(void) {
    uint32_t r = LOAD(&g_dsq_rev);
    if (r == g_dsq_gui_rev) return 0u;
    g_dsq_gui_rev = r; return 1u;
}

const char *r5_vidbst_menu_text(unsigned id) {
    /* 0x642: Native Video Aspect (Stock 16:9 / 3:2 Open Gate / 2.35:1 Native Widescreen) */
    if (id == R5_OG_TITLE_RESOURCE) return "视频原生画幅";
    if (id == R5_OG_NAME_RESOURCE + 0u) return "关 (原厂16:9)";
    if (id == R5_OG_NAME_RESOURCE + 1u) return "3:2 片门全开 (3840x2560)";
    if (id == R5_OG_NAME_RESOURCE + 2u) return "2.35:1 宽银幕 (3840x1632)";
    if (id == R5_OG_HELP_RESOURCE)
        return "原生切换4K视频画幅(非遮罩)：3:2片门全开(仅全幅24/25/30p)或2.35:1宽银幕(24-60p全幅/S35)；关代理，切回放刷新预览";

    /* 0x643: RAW Bit-Depth */
    if (id == R5_RAWBIT_TITLE_RESOURCE) return "RAW 色深模式";
    if (id == R5_RAWBIT_NAME_RESOURCE + 0u) return "原厂自动";
    if (id == R5_RAWBIT_NAME_RESOURCE + 1u) return "强制 14-bit";
    if (id == R5_RAWBIT_NAME_RESOURCE + 2u) return "强制 12-bit (提速降果冻)";
    if (id == R5_RAWBIT_HELP_RESOURCE)
        return "手动指定RAW ADC采样位深；12-bit可降果冻并配合电子连拍提速（建议先实拍1张确认无损压缩兼容）";

    /* 0x644: Electronic Burst Boost */
    if (id == R5_BURST_TITLE_RESOURCE) return "电子连拍加速";
    if (id == R5_BURST_NAME_RESOURCE + 0u) return "关 (原厂限速)";
    if (id == R5_BURST_NAME_RESOURCE + 1u) return "开 (电子Hi+解限)";
    if (id == R5_BURST_HELP_RESOURCE) {
        if (r5_vidbst_burst_blocked())
            return "请先关闭像素转换多重拍摄及对焦包围后再开启电子连拍加速";
        return "解除电子快门Hi+限速(APS-C 26MP约14-20fps/全幅12b提速)；机械及前帘快门硬锁≤10fps；与堆栈合成互斥";
    }

    /* 0x645: Anamorphic De-Squeeze Display (switch avoids PIE ABS64 pointer tables) */
    if (id == R5_DSQ_TITLE_RESOURCE) return "反挤压显示";
    switch (id - R5_DSQ_NAME_RESOURCE) {
    case 0u: return "关 / 3:2 满屏";
    case 1u: return "2:1 (1.33x)";
    case 2u: return "2.25:1 (1.5x)";
    case 3u: return "2.4:1 (1.6x)";
    case 4u: return "2.55:1 (1.7x)";
    case 5u: return "1.33V (竖拍)";
    case 6u: return "1.5V (竖拍)";
    case 7u: return "1.6V (竖拍)";
    case 8u: return "1.7V (竖拍)";
    default: break;
    }
    if (id == R5_DSQ_HELP_RESOURCE)
        return "视频档位LCD与EVF实时变形反挤压监看(自动适配16:9/3:2片门全开/2.35:1)；退出菜单即生效";

    return 0;
}

/* ---------------- eMMC Atomic Persistence + /usr/data/lut/AAA Bootstrap ---------------- */
struct vidb_store {
    struct r5_lut_directory dir;
    void (*free_fn)(void *);
};

static int vidb_store_begin(struct vidb_store *s) {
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

static void vidb_store_end(struct vidb_store *s) {
    if (s->dir.phase == 2) (void)r5_lut_directory_release(&s->dir);
}

static int vidb_emmc_read(struct r5_lut_directory *d, uint8_t buf[VIDB_FILE_SIZE + 1u], size_t *out_len) {
    int fd = d->api.openat(d->fd, VIDB_STORE_FILE, 0x8000, 0);
    if (fd < 0) return -1;
    size_t used = 0;
    int rc = 0;
    for (unsigned calls = 0; calls < 16u && used < VIDB_FILE_SIZE + 1u; calls++) {
        intptr_t got = d->api.read(fd, buf + used, (VIDB_FILE_SIZE + 1u) - used);
        if (got < 0) { rc = -1; break; }
        if (got == 0) break;
        used += (size_t)got;
    }
    if (d->api.close(fd)) rc = -1;
    if (rc || used != VIDB_FILE_SIZE) return -1;
    *out_len = used;
    return 0;
}

static int vidb_emmc_atomic_write(struct r5_lut_directory *d, const uint8_t buf[VIDB_FILE_SIZE]) {
    (void)d->api.unlinkat(d->fd, VIDB_STORE_PENDING, 0);
    int fd = d->api.openat(d->fd, VIDB_STORE_PENDING, 0x80c1, 0600);
    if (fd < 0) return -1;
    size_t used = 0;
    int rc = 0;
    while (used < VIDB_FILE_SIZE) {
        intptr_t w = d->api.write(fd, buf + used, VIDB_FILE_SIZE - used);
        if (w <= 0 || (size_t)w > VIDB_FILE_SIZE - used) { rc = -1; break; }
        used += (size_t)w;
    }
    if (!rc && d->api.sync(fd)) rc = -1;
    if (d->api.close(fd)) rc = -1;
    if (rc || !r5_session_current()) { (void)d->api.unlinkat(d->fd, VIDB_STORE_PENDING, 0); return -1; }
    if (d->api.renameat(d->fd, VIDB_STORE_PENDING, d->fd, VIDB_STORE_FILE)) return -1;
    if (d->api.sync(d->fd)) return -1;
    return 0;
}

static void save_cfg_emmc(void) {
    struct vidb_store s = {0};
    uint8_t buf[VIDB_FILE_SIZE];
    if (vidb_store_begin(&s)) return;
    r5_vidbst_encode_file((uint8_t)LOAD(&g_og_enable),
                          (uint8_t)LOAD(&g_rawbit_mode),
                          (uint8_t)LOAD(&g_burst_boost),
                          (uint8_t)LOAD(&g_dsq_mode),
                          buf);
    (void)vidb_emmc_atomic_write(&s.dir, buf);
    vidb_store_end(&s);
}

static void send_vidb_cp(void) {
    uint8_t pkt[VIDB_SET_CFG_LEN];
    for (size_t i = 0; i < VIDB_SET_CFG_LEN; i++) pkt[i] = 0u;
    pkt[0] = VIDB_IPC_TAG;
    pkt[1] = VIDB_IPC_VER;
    pkt[2] = VIDB_OP_SET_CFG;
    pkt[3] = VIDB_F_ALL;
    v_put32(pkt + 4u, VIDB_MAGIC);
    v_put32(pkt + 8u, ++g_sync_seq);
    pkt[16] = (uint8_t)r5_vidbst_rawbit_mode();
    pkt[17] = (uint8_t)r5_vidbst_burst_enabled();
    pkt[18] = (uint8_t)r5_vidbst_og_enabled();
    pkt[19] = (uint8_t)r5_vidbst_dsq_mode();
    v_put32(pkt + 12u, fnv1a_skip(pkt, VIDB_SET_CFG_LEN, 12u));
    if (r5_native_ap_send(0, pkt, VIDB_SET_CFG_LEN) != 0) {
        STORE(&g_sync_dirty, 1u);
    }
}

void r5_vidbst_boot(int cold) {
    if (!r5_session_current()) return;
    if (cold || !LOAD(&g_boot_done)) {
        struct vidb_store s = {0};
        if (vidb_store_begin(&s) == 0) {
            /* Ensure /usr/data/lut/AAA exists on /dev/nflasha30 for native Sony .cube User1-16 imports. */
            int (*mk_at)(int, const char *, unsigned) = (void *)r5_stage411_dlsym(0, "mkdirat");
            if (mk_at) (void)mk_at(s.dir.fd, "AAA", 0755u);

            uint8_t buf[VIDB_FILE_SIZE + 1u];
            size_t got_len = 0;
            struct r5_vidbst_file parsed;
            if (vidb_emmc_read(&s.dir, buf, &got_len) == 0 &&
                r5_vidbst_decode_file(buf, got_len, &parsed) == 0) {
                STORE(&g_og_enable, parsed.og_enable);
                STORE(&g_rawbit_mode, parsed.raw_bit_mode);
                STORE(&g_burst_boost, parsed.elec_burst_boost);
                STORE(&g_dsq_mode, parsed.dsq_mode);
            } else {
                STORE(&g_og_enable, 0u);
                STORE(&g_rawbit_mode, 0u);
                STORE(&g_burst_boost, 0u);
                STORE(&g_dsq_mode, 0u);
            }
            vidb_store_end(&s);
            STORE(&g_boot_done, 1u);
            __atomic_fetch_add(&g_og_rev, 1u, __ATOMIC_RELEASE);
            __atomic_fetch_add(&g_rawbit_rev, 1u, __ATOMIC_RELEASE);
            __atomic_fetch_add(&g_burst_rev, 1u, __ATOMIC_RELEASE);
            __atomic_fetch_add(&g_dsq_rev, 1u, __ATOMIC_RELEASE);
        }
    }
    /* Re-push CP & MPR state on both cold boot and warm wake. */
    STORE(&g_mpr_retry_ticks, 0u);
    STORE(&g_sync_dirty, 1u);
    STORE(&g_mpr_dirty, 1u);
    if (mpr_sync_og(r5_vidbst_og_enabled()) == 0) {
        STORE(&g_mpr_dirty, 0u);
    }
}

void r5_vidbst_service(void) {
    if (!LOAD(&g_boot_done) || !r5_session_current()) return;

    if (__atomic_exchange_n(&g_cfg_dirty, 0u, __ATOMIC_ACQ_REL)) {
        save_cfg_emmc();
    }

    if (__atomic_exchange_n(&g_mpr_dirty, 0u, __ATOMIC_ACQ_REL)) {
        if (mpr_sync_og(r5_vidbst_og_enabled()) != 0) {
            uint32_t tries = LOAD(&g_mpr_retry_ticks);
            if (tries < 100u) {
                STORE(&g_mpr_retry_ticks, tries + 1u);
                STORE(&g_mpr_dirty, 1u);
            }
        }
    }

    if (__atomic_exchange_n(&g_sync_dirty, 0u, __ATOMIC_ACQ_REL)) {
        send_vidb_cp();
    }
}

#endif /* !R5_VIDBST_HOST_TEST */
