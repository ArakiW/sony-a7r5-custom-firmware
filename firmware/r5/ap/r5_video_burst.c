/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.25 Burst & RAW Bit-Depth Control Runtime:
 *  - MID 0x643: Selectable RAW Bit-Depth (Auto / Force 14-bit / Force 12-bit)
 *  - MID 0x644: Electronic Hi+ Burst Boost (Mechanical/EFCS hard-locked <= 10 fps)
 *  - Cold-boot mkdirat("/usr/data/lut", "AAA", 0755) for native Sony .cube User1-16 imports
 *  - AP -> CP 0xE7 VIDB 24-byte IPC sync & atomic eMMC VIDBST.BIN persistence
 *  - All Open Gate / 2.35:1 / De-Squeeze menus & runtime hooks removed (100% stock video pipeline).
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
extern void r5_native_fl23_load(void *, const uint32_t *);
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)

#define VIDB_STORE_FILE    "VIDBST.BIN"
#define VIDB_STORE_PENDING "VIDBST.NEW"

static uint32_t v_get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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
                           uint8_t s1hires, uint8_t out[VIDB_FILE_SIZE]) {
    for (size_t i = 0; i < VIDB_FILE_SIZE; i++) out[i] = 0u;
    v_put32(out + 0u, VIDB_MAGIC);
    v_put32(out + 4u, VIDB_VERSION);
    out[12] = (og_en < VIDB_OG_COUNT) ? og_en : 0u;
    out[13] = (rawbit < VIDB_RAWBIT_COUNT) ? rawbit : 0u;
    out[14] = (burst < VIDB_BURST_COUNT) ? burst : 0u;
    out[15] = (dsq < VIDB_DSQ_COUNT) ? dsq : 0u;
    out[16] = (s1hires < VIDB_S1_COUNT) ? s1hires : 0u;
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
    if (in[16] >= VIDB_S1_COUNT) return -1;
    out->magic = VIDB_MAGIC;
    out->version = VIDB_VERSION;
    out->crc32 = v_get32(in + 8u);
    out->og_enable = in[12];
    out->raw_bit_mode = in[13];
    out->elec_burst_boost = in[14];
    out->dsq_mode = in[15];
    out->s1_hires_lv = in[16];
    for (unsigned i = 0; i < 15u; i++) out->reserved[i] = in[17u + i];
    return 0;
}

/* Pure host-testable FL2/FL3 boot auto-heal: stock A7R V 4.00 BACKUP.BIN ships
 * with 0x00 (ST) in Creative Look slots 16 (FL2) and 17 (FL3). Healing 0 -> 10 (FL2)
 * and 0 -> 11 (FL3) in RAM activates both looks with zero nflasha2 write or USB cable,
 * while preserving any user-customized or r5-slots-flashed non-zero base look. */
void r5_fl23_heal_slots(uint32_t dst[18], const uint32_t src[18]) {
    for (unsigned i = 0; i < 18u; i++) dst[i] = src[i];
    if (dst[16] == 0u) dst[16] = 10u; /* FL2 Look-Type (0x0A -> CP wire 0x13) */
    if (dst[17] == 0u) dst[17] = 11u; /* FL3 Look-Type (0x0B -> CP wire 0x14) */
}

#ifndef R5_VIDBST_HOST_TEST

void r5_fl23_load_hook(void *desc, const uint32_t *src) {
    if (!src) {
        r5_native_fl23_load(desc, src);
        return;
    }
    uint32_t tmp[18];
    r5_fl23_heal_slots(tmp, src);
    r5_native_fl23_load(desc, tmp);
}

/* ---------------- Resident AP State ---------------- */
static uint32_t g_s1hires_lv;
static uint32_t g_rawbit_mode;
static uint32_t g_burst_boost;

static uint32_t g_cfg_dirty;
static uint32_t g_sync_dirty;
static uint32_t g_sync_seq;
static uint32_t g_boot_done;

static uint32_t g_s1hires_rev, g_s1hires_gui_rev;
static uint32_t g_rawbit_rev, g_rawbit_gui_rev;
static uint32_t g_burst_rev, g_burst_gui_rev;

/* ---------------- Live State Getters ---------------- */
uint32_t r5_vidbst_og_enabled(void)      { return 0u; }
uint32_t r5_vidbst_s1hires_enabled(void) { return LOAD(&g_s1hires_lv) ? 1u : 0u; }
uint32_t r5_vidbst_rawbit_mode(void)     { uint32_t v = LOAD(&g_rawbit_mode); return v < VIDB_RAWBIT_COUNT ? v : 0u; }
uint32_t r5_vidbst_burst_enabled(void)   { return LOAD(&g_burst_boost) ? 1u : 0u; }
uint32_t r5_vidbst_dsq_mode(void)        { return 0u; }

/* ---------------- Native Menus (0x642, 0x643 & 0x644) ---------------- */
struct vidb_pair { uint64_t key; const void *pointer; };
unsigned char r5_s1hires_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5_rawbit_menu_descriptor[0xc0]  __attribute__((aligned(8)));
unsigned char r5_burst_menu_descriptor[0xc0]   __attribute__((aligned(8)));

static unsigned char g_s1hires_rows[R5_S1HIRES_ROW_COUNT][0x80] __attribute__((aligned(8)));
static unsigned char g_rawbit_rows[R5_RAWBIT_ROW_COUNT][0x80]   __attribute__((aligned(8)));
static unsigned char g_burst_rows[R5_BURST_ROW_COUNT][0x80]     __attribute__((aligned(8)));

static struct vidb_pair g_menu_pairs[3];
static struct vidb_pair g_s1hires_row_pairs[R5_S1HIRES_ROW_COUNT];
static struct vidb_pair g_rawbit_row_pairs[R5_RAWBIT_ROW_COUNT];
static struct vidb_pair g_burst_row_pairs[R5_BURST_ROW_COUNT];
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

static unsigned s1hires_selected(void) {
    return LOAD(&g_s1hires_lv) ? 1u : 0u;
}
static int s1hires_commit(unsigned raw) {
    unsigned n = (raw - R5_S1HIRES_ROW_FIRST < R5_S1HIRES_ROW_COUNT) ? (raw - R5_S1HIRES_ROW_FIRST) : raw;
    if (n >= R5_S1HIRES_ROW_COUNT) return -1;
    STORE(&g_s1hires_lv, n ? 1u : 0u);
    STORE(&g_cfg_dirty, 1u);
    STORE(&g_sync_dirty, 1u);
    __atomic_fetch_add(&g_s1hires_rev, 1u, __ATOMIC_RELEASE);
    r5_session_wake();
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
    r5_session_wake();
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
    r5_session_wake();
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
    init_one_vidb_menu(r5_rawbit_menu_descriptor, g_rawbit_rows, g_rawbit_row_pairs, &g_menu_pairs[0],
                       R5_RAWBIT_MENU_ID, R5_RAWBIT_ROW_FIRST, R5_RAWBIT_ROW_COUNT,
                       R5_RAWBIT_TITLE_RESOURCE, R5_RAWBIT_NAME_RESOURCE, R5_RAWBIT_HELP_RESOURCE, R5_RAWBIT_ICON_ID,
                       rawbit_selected, rawbit_commit, ret_not_blocked);
    init_one_vidb_menu(r5_burst_menu_descriptor, g_burst_rows, g_burst_row_pairs, &g_menu_pairs[1],
                       R5_BURST_MENU_ID, R5_BURST_ROW_FIRST, R5_BURST_ROW_COUNT,
                       R5_BURST_TITLE_RESOURCE, R5_BURST_NAME_RESOURCE, R5_BURST_HELP_RESOURCE, R5_BURST_ICON_ID,
                       burst_selected, burst_commit, r5_vidbst_burst_blocked);
    init_one_vidb_menu(r5_s1hires_menu_descriptor, g_s1hires_rows, g_s1hires_row_pairs, &g_menu_pairs[2],
                       R5_S1HIRES_MENU_ID, R5_S1HIRES_ROW_FIRST, R5_S1HIRES_ROW_COUNT,
                       R5_S1HIRES_TITLE_RESOURCE, R5_S1HIRES_NAME_RESOURCE, R5_S1HIRES_HELP_RESOURCE, R5_S1HIRES_ICON_ID,
                       s1hires_selected, s1hires_commit, ret_not_blocked);
    STORE(&g_menus_init, 1u);
}

void r5_vidbst_menu_register_extra(void *m) {
    vidb_menus_init();
    r5_native_menu_insert(m, g_menu_pairs, g_menu_pairs + 3);
}

void r5_vidbst_rows_register_extra(void *m) {
    vidb_menus_init();
    r5_native_row_insert(m, g_s1hires_row_pairs, g_s1hires_row_pairs + R5_S1HIRES_ROW_COUNT);
    r5_native_row_insert(m, g_rawbit_row_pairs, g_rawbit_row_pairs + R5_RAWBIT_ROW_COUNT);
    r5_native_row_insert(m, g_burst_row_pairs, g_burst_row_pairs + R5_BURST_ROW_COUNT);
}

unsigned r5_vidbst_menu_row_available(unsigned id) {
    if (id - R5_S1HIRES_ROW_FIRST < R5_S1HIRES_ROW_COUNT) return 1u;
    if (id - R5_RAWBIT_ROW_FIRST < R5_RAWBIT_ROW_COUNT) return 1u;
    if (id - R5_BURST_ROW_FIRST < R5_BURST_ROW_COUNT) return !r5_vidbst_burst_blocked();
    return 0u;
}

unsigned r5_vidbst_row_parent(unsigned id) {
    if (id - R5_S1HIRES_ROW_FIRST < R5_S1HIRES_ROW_COUNT) return R5_S1HIRES_MENU_ID;
    if (id - R5_RAWBIT_ROW_FIRST < R5_RAWBIT_ROW_COUNT) return R5_RAWBIT_MENU_ID;
    if (id - R5_BURST_ROW_FIRST < R5_BURST_ROW_COUNT) return R5_BURST_MENU_ID;
    return 0u;
}

unsigned r5_vidbst_s1hires_gui_changed(void) {
    uint32_t r = LOAD(&g_s1hires_rev);
    if (r == g_s1hires_gui_rev) return 0u;
    g_s1hires_gui_rev = r; return 1u;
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

const char *r5_vidbst_menu_text(unsigned id) {
    /* 0x642: Half-Shutter High-Res LiveView Lock */
    if (id == R5_S1HIRES_TITLE_RESOURCE) return "半按高清取景";
    if (id == R5_S1HIRES_NAME_RESOURCE + 0u) return "关 (原厂追焦优先)";
    if (id == R5_S1HIRES_NAME_RESOURCE + 1u) return "开 (锁定高清60fps)";
    if (id == R5_S1HIRES_HELP_RESOURCE)
        return "半按快门对焦时锁定3×3高清60fps取景，彻底消除变糊与锯齿；极限追焦时可关闭恢复120/240Hz采样";

    /* 0x643: RAW Bit-Depth */
    if (id == R5_RAWBIT_TITLE_RESOURCE) return "RAW 色深模式";
    if (id == R5_RAWBIT_NAME_RESOURCE + 0u) return "原厂自动";
    if (id == R5_RAWBIT_NAME_RESOURCE + 1u) return "强制 14-bit";
    if (id == R5_RAWBIT_NAME_RESOURCE + 2u) return "强制 12-bit (提速/1/25600)";
    if (id == R5_RAWBIT_HELP_RESOURCE)
        return "手动指定RAW ADC位深；强制12-bit可降果冻、电子连拍提速，并自动解锁电子快门至1/25600(14-bit封顶1/16000)";

    /* 0x644: Electronic Burst Boost */
    if (id == R5_BURST_TITLE_RESOURCE) return "电子连拍加速";
    if (id == R5_BURST_NAME_RESOURCE + 0u) {
        if (r5_vidbst_burst_blocked()) {
            if (r5_native_pxshift_mode_get() != 0u) return "锁:需关像素转换";
            return "锁:需关对焦包围";
        }
        return "关 (原厂限速)";
    }
    if (id == R5_BURST_NAME_RESOURCE + 1u) return "开 (电子Hi+解限)";
    if (id == R5_BURST_HELP_RESOURCE) {
        if (r5_vidbst_burst_blocked())
            return "请先关闭像素转换多重拍摄及对焦包围后再开启电子连拍加速";
        return "解除电子快门Hi+限速(APS-C 26MP约14-20fps/全幅12b提速)；机械及前帘快门硬锁≤10fps；与堆栈合成互斥";
    }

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
    r5_vidbst_encode_file(0u,
                          (uint8_t)LOAD(&g_rawbit_mode),
                          (uint8_t)LOAD(&g_burst_boost),
                          0u,
                          (uint8_t)LOAD(&g_s1hires_lv),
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
    pkt[3] = (uint8_t)(VIDB_F_RAW_BIT | VIDB_F_BURST_BOOST | VIDB_F_S1_HIRES);
    v_put32(pkt + 4u, VIDB_MAGIC);
    v_put32(pkt + 8u, ++g_sync_seq);
    pkt[16] = (uint8_t)r5_vidbst_rawbit_mode();
    pkt[17] = (uint8_t)r5_vidbst_burst_enabled();
    pkt[18] = (uint8_t)r5_vidbst_s1hires_enabled();
    pkt[19] = 0u;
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
                STORE(&g_s1hires_lv, parsed.s1_hires_lv);
                STORE(&g_rawbit_mode, parsed.raw_bit_mode);
                STORE(&g_burst_boost, parsed.elec_burst_boost);
#if defined(R5_MODULAR_BUILD)
#if !R5_FEAT_S1_HIRES
                STORE(&g_s1hires_lv, 0u);
#endif
#if !R5_FEAT_ESHUTTER_BURST
                STORE(&g_rawbit_mode, 0u);
                STORE(&g_burst_boost, 0u);
#endif
#endif
                if (parsed.og_enable != 0u || parsed.dsq_mode != 0u) {
                    /* Auto-clear obsolete 4.18..4.24 OG/DSQ bits in eMMC VIDBST.BIN */
                    STORE(&g_cfg_dirty, 1u);
                }
            } else {
                STORE(&g_s1hires_lv, 0u);
                STORE(&g_rawbit_mode, 0u);
                STORE(&g_burst_boost, 0u);
            }
            vidb_store_end(&s);
            STORE(&g_boot_done, 1u);
            __atomic_fetch_add(&g_s1hires_rev, 1u, __ATOMIC_RELEASE);
            __atomic_fetch_add(&g_rawbit_rev, 1u, __ATOMIC_RELEASE);
            __atomic_fetch_add(&g_burst_rev, 1u, __ATOMIC_RELEASE);
        }
    }
    /* Re-push CP RAW bit-depth, Burst & S1 Hi-Res LV state on both cold boot and warm wake. */
    STORE(&g_sync_dirty, 1u);
}

void r5_vidbst_service(void) {
    if (!LOAD(&g_boot_done) || !r5_session_current()) return;

    if (__atomic_exchange_n(&g_cfg_dirty, 0u, __ATOMIC_ACQ_REL)) {
        save_cfg_emmc();
    }

    if (__atomic_exchange_n(&g_sync_dirty, 0u, __ATOMIC_ACQ_REL)) {
        send_vidb_cp();
    }
}

#endif /* !R5_VIDBST_HOST_TEST */
