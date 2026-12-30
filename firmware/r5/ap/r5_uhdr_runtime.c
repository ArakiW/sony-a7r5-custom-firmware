/* In-camera ISO 21496-1 Ultra HDR native menu (0x63b), eMMC config persistence,
 * and dedicated low-priority background SD processor thread.
 * Heavy RAW+JPG processing runs strictly on its own SCHED_OTHER pthread so it
 * never blocks Custom Filter, LensWB, Custom Shutter Sound, or Custom Focus Sound. */
#include "r5_uhdr_runtime.h"
#include "r5_uhdr_engine.h"
#include "r5_pro_tools.h"
#include "r5_stack_runtime.h"
#include "r5_video_burst.h"
#include "r5_localsend.h"
#include <stddef.h>
#include <stdint.h>

#ifndef R5_UHDR_HOST_TEST
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"
#include "r5_shutter_ap.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern int r5_native_fsys_open(const char *, uint32_t, uint64_t *);
extern int r5_native_fsys_read(uint64_t, void *, uint64_t, uint64_t *);
extern int r5_native_fsys_write(uint64_t, const void *, uint64_t);
extern int r5_native_fsys_seek(uint64_t, int64_t, uint64_t *);
extern int r5_native_fsys_close(uint64_t);
extern int r5_native_fsys_find_first(const char *, void *);
extern int r5_native_fsys_find_next(void *);
extern int r5_native_fsys_remove(const char *);
extern int r5_native_fsys_mkdir(const char *);
extern int r5_native_fsys_rename(const char *, const char *);
extern uint32_t r5_osal_msg_size(const void *);
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void r5_native_menu_insert(void *, const void *, const void *);
extern void r5_native_row_insert(void *, const void *, const void *);
extern unsigned r5_native_drive_mode_get(void);   /* 10 = Focus Bracket */
extern unsigned r5_native_pxshift_mode_get(void); /* 0 = Off, 1 = 4-Shot, 2 = 16-Shot */
extern unsigned r5_native_file_format_get(void);  /* 0=RAW, 1=RAW+JPG, 2=RAW+HEIF, 3=JPG, 4=HEIF */
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define CAS(p, e, v) __atomic_compare_exchange_n((p), (e), (v), 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)

#define UHDR_CFG_FILE    "UHDR_CFG.BIN"
#define UHDR_CFG_PENDING "UHDR_CFG.NEW"
#define UHDR_CFG_MAGIC   0x52444855u /* "UHDR" */
#define UHDR_CFG_VERSION 1u
#define UHDR_CFG_VER_V2  2u
#define UHDR_CFG_SIZE    16u
#define UHDR_CFG_MAX_KEYS 256u
#define UHDR_CFG_V2_SIZE (16u + UHDR_CFG_MAX_KEYS * 4u + 4u) /* 1044 bytes */
#define UHDR_BADGE_CAP   512u

static uint32_t get32_le(const uint8_t *p) {
 return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put32_le(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t crc32_ieee(const uint8_t *p, size_t n) {
 uint32_t c = ~0u;
 for (size_t i = 0; i < n; i++) {
  c ^= p[i];
  for (unsigned b = 0; b < 8; b++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
 }
 return ~c;
}

/* Pure DCF name parsers (also host-testable) */
int r5_uhdr_parse_dcf_dir(const char *name, uint32_t *num_out) {
 if (!name) return 0;
 unsigned len = 0;
 while (len < 16 && name[len]) len++;
 if (len != 8u) return 0;
 if (name[0] < '1' || name[0] > '9' || name[1] < '0' || name[1] > '9' || name[2] < '0' || name[2] > '9')
  return 0;
 *num_out = (uint32_t)((name[0] - '0') * 100 + (name[1] - '0') * 10 + (name[2] - '0'));
 return 1;
}
int r5_uhdr_parse_dcf_jpg(const char *name, uint32_t *num_out) {
 if (!name) return 0;
 unsigned len = 0;
 while (len < 20 && name[len]) len++;
 if (len != 12u || name[8] != '.') return 0;
 if ((name[9] | 32) != 'j' || (name[10] | 32) != 'p' || (name[11] | 32) != 'g') return 0;
 for (unsigned i = 4; i < 8; i++) if (name[i] < '0' || name[i] > '9') return 0;
 *num_out = (uint32_t)((name[4] - '0') * 1000 + (name[5] - '0') * 100 +
                       (name[6] - '0') * 10 + (name[7] - '0'));
 return 1;
}
void r5_uhdr_encode_cfg(uint32_t mode, uint8_t out[UHDR_CFG_SIZE]) {
 put32_le(out + 0, UHDR_CFG_MAGIC);
 put32_le(out + 4, UHDR_CFG_VERSION);
 put32_le(out + 8, mode < R5_UHDR_ROW_COUNT ? mode : 0u);
 put32_le(out + 12, crc32_ieee(out, 12u));
}
int r5_uhdr_decode_cfg(const uint8_t in[UHDR_CFG_SIZE], uint32_t *mode_out) {
 if (get32_le(in + 0) != UHDR_CFG_MAGIC || get32_le(in + 4) != UHDR_CFG_VERSION) return -1;
 if (get32_le(in + 12) != crc32_ieee(in, 12u)) return -1;
 uint32_t m = get32_le(in + 8);
 if (m >= R5_UHDR_ROW_COUNT) return -1;
 *mode_out = m;
 return 0;
}

/* ---------------- Per-Slot Dual-Card Dedup (Zero Cross-Slot Eviction!) ---------------- */
void r5_uhdr_dedup_reset(struct r5_uhdr_dedup *d) {
 if (!d) return;
 for (unsigned s = 0; s < 2u; s++) {
  for (unsigned i = 0; i < R5_UHDR_DEDUP_CAP; i++) d->keys[s][i] = 0u;
  d->wr[s] = 0u;
 }
}
int r5_uhdr_dedup_seen_other(const struct r5_uhdr_dedup *d, unsigned slot, uint32_t shot_key) {
 if (!d || !shot_key || slot > 1u) return 0;
 unsigned other = slot ^ 1u;
 uint32_t n = d->wr[other];
 if (n > R5_UHDR_DEDUP_CAP) n = R5_UHDR_DEDUP_CAP;
 for (uint32_t i = 0; i < n; i++) {
  if (d->keys[other][i] == shot_key) return 1;
 }
 return 0;
}
void r5_uhdr_dedup_mark(struct r5_uhdr_dedup *d, unsigned slot, uint32_t shot_key) {
 if (!d || !shot_key || slot > 1u) return;
 uint32_t n = d->wr[slot];
 uint32_t scan = (n > R5_UHDR_DEDUP_CAP) ? R5_UHDR_DEDUP_CAP : n;
 for (uint32_t i = 0; i < scan; i++) {
  if (d->keys[slot][i] == shot_key) return;
 }
 d->keys[slot][n % R5_UHDR_DEDUP_CAP] = shot_key;
 d->wr[slot] = n + 1u;
}

static void uhdr_build_prefixed(char *dst, const char *pfx, const char *name, unsigned cap) {
 unsigned i = 0;
 while (pfx && *pfx && i + 1u < cap) dst[i++] = *pfx++;
 while (name && *name && i + 1u < cap) dst[i++] = *name++;
 dst[i] = 0;
}
static void uhdr_build_path3_any(char *dst, char drv, const char *a, const char *b, const char *c) {
 char *p = dst;
 *p++ = drv; *p++ = ':'; *p++ = '/';
 while (a && *a) *p++ = *a++;
 if (b && *b) { *p++ = '/'; while (*b) *p++ = *b++; }
 if (c && *c) { *p++ = '/'; while (*c) *p++ = *c++; }
 *p = 0;
}

/* Safe output commit: in-place mode renames original JPEG to a non-colliding backup first,
 * installs tmp_path -> jname, deletes backup ONLY after success, and restores on failure
 * (never deleting both original backup and tmp_path if restore also fails). */
int r5_uhdr_commit_output(int inplace, char drv, const char *dname, const char *jname,
                          const char *tmp_path, const char *dst_path,
                          int (*rm_fn)(const char *),
                          int (*rn_fn)(const char *, const char *),
                          int *out_rn_rc, int *out_restore_rc, int *out_kept_both) {
 if (out_rn_rc) *out_rn_rc = 0;
 if (out_restore_rc) *out_restore_rc = 0;
 if (out_kept_both) *out_kept_both = 0;
 if (!rm_fn || !rn_fn || !jname || !tmp_path || !dst_path) return R5_UHDR_ERR_IO;

 if (!inplace) {
  (void)rm_fn(dst_path);
  int rn = rn_fn(tmp_path, jname);
  if (out_rn_rc) *out_rn_rc = rn;
  if (rn != 0) {
   (void)rm_fn(tmp_path);
   return R5_UHDR_ERR_IO;
  }
  return R5_UHDR_OK;
 }

 /* In-place mode: move original dst_path to a per-photo backup name before touching dst_path */
 char bak_name[32], bak_path[64];
 uhdr_build_prefixed(bak_name, "_UB0_", jname, sizeof(bak_name));
 uhdr_build_path3_any(bak_path, drv, "DCIM", dname, bak_name);
 int bak_rc = rn_fn(dst_path, bak_name);
 if (bak_rc != 0) {
  uhdr_build_prefixed(bak_name, "_UB1_", jname, sizeof(bak_name));
  uhdr_build_path3_any(bak_path, drv, "DCIM", dname, bak_name);
  bak_rc = rn_fn(dst_path, bak_name);
 }
 if (bak_rc != 0) {
  /* Original dst_path is still intact; clean only temp file */
  if (out_rn_rc) *out_rn_rc = bak_rc;
  (void)rm_fn(tmp_path);
  return R5_UHDR_ERR_IO;
 }

 int rn = rn_fn(tmp_path, jname);
 if (out_rn_rc) *out_rn_rc = rn;
 if (rn == 0) {
  (void)rm_fn(bak_path);
  return R5_UHDR_OK;
 }

 /* Swap failed: try to restore original from bak_path -> jname */
 int rest = rn_fn(bak_path, jname);
 if (out_restore_rc) *out_restore_rc = rest;
 if (rest == 0) {
  /* Original successfully restored; safe to remove temp */
  (void)rm_fn(tmp_path);
 } else {
  /* Both rename and restore failed: preserve BOTH bak_path and tmp_path for recovery! */
  if (out_kept_both) *out_kept_both = 1;
 }
 return R5_UHDR_ERR_IO;
}

/* ---------------- Lock-free Playback UHDR Badge Index & v2 Persistence ---------------- */
static uint32_t g_badge_keys[UHDR_BADGE_CAP];
static uint32_t g_badge_wr;
static uint32_t g_badge_cnt;

void r5_uhdr_badge_reset(void) {
 STORE(&g_badge_cnt, 0u);
 STORE(&g_badge_wr, 0u);
}
void r5_uhdr_badge_add(uint32_t dnum, uint32_t fnum) {
 uint32_t key = ((dnum & 0xffffu) << 16) | (fnum & 0xffffu);
 uint32_t cnt = LOAD(&g_badge_cnt);
 if (cnt > UHDR_BADGE_CAP) cnt = UHDR_BADGE_CAP;
 for (uint32_t i = 0; i < cnt; i++) {
  if (LOAD(&g_badge_keys[i]) == key) return;
 }
 uint32_t wr = LOAD(&g_badge_wr);
 STORE(&g_badge_keys[wr % UHDR_BADGE_CAP], key);
 STORE(&g_badge_wr, wr + 1u);
 if (cnt < UHDR_BADGE_CAP) STORE(&g_badge_cnt, cnt + 1u);
}
int r5_uhdr_badge_lookup(uint32_t dnum, uint32_t fnum) {
 uint32_t exact = ((dnum & 0xffffu) << 16) | (fnum & 0xffffu);
 uint32_t wild = fnum & 0xffffu;
 uint32_t cnt = LOAD(&g_badge_cnt);
 if (cnt > UHDR_BADGE_CAP) cnt = UHDR_BADGE_CAP;
 for (uint32_t i = 0; i < cnt; i++) {
  uint32_t k = LOAD(&g_badge_keys[i]);
  if (k == exact || k == wild) return 1;
 }
 return 0;
}
uint32_t r5_uhdr_badge_export(uint32_t out[UHDR_CFG_MAX_KEYS]) {
 uint32_t cnt = LOAD(&g_badge_cnt);
 if (cnt > UHDR_BADGE_CAP) cnt = UHDR_BADGE_CAP;
 uint32_t n = 0;
 /* Export most recent exact (dir!=0) keys first */
 for (uint32_t i = cnt; i > 0 && n < UHDR_CFG_MAX_KEYS; i--) {
  uint32_t k = LOAD(&g_badge_keys[i - 1u]);
  if (k >> 16) out[n++] = k;
 }
 return n;
}
void r5_uhdr_encode_cfg_v2(uint32_t mode, const uint32_t *keys, uint32_t count,
                           uint8_t out[UHDR_CFG_V2_SIZE]) {
 if (count > UHDR_CFG_MAX_KEYS) count = UHDR_CFG_MAX_KEYS;
 for (uint32_t i = 0; i < UHDR_CFG_V2_SIZE; i++) out[i] = 0;
 put32_le(out + 0, UHDR_CFG_MAGIC);
 put32_le(out + 4, UHDR_CFG_VER_V2);
 put32_le(out + 8, mode < R5_UHDR_ROW_COUNT ? mode : 0u);
 put32_le(out + 12, count);
 for (uint32_t i = 0; i < count; i++) put32_le(out + 16u + i * 4u, keys[i]);
 put32_le(out + 16u + UHDR_CFG_MAX_KEYS * 4u, crc32_ieee(out, 16u + UHDR_CFG_MAX_KEYS * 4u));
}
int r5_uhdr_decode_cfg_v2(const uint8_t in[UHDR_CFG_V2_SIZE], uint32_t *mode_out,
                          uint32_t *keys_out, uint32_t *count_out) {
 if (get32_le(in + 0) != UHDR_CFG_MAGIC || get32_le(in + 4) != UHDR_CFG_VER_V2) return -1;
 uint32_t crc_off = 16u + UHDR_CFG_MAX_KEYS * 4u;
 if (get32_le(in + crc_off) != crc32_ieee(in, crc_off)) return -1;
 uint32_t m = get32_le(in + 8);
 uint32_t cnt = get32_le(in + 12);
 if (m >= R5_UHDR_ROW_COUNT || cnt > UHDR_CFG_MAX_KEYS) return -1;
 *mode_out = m;
 if (keys_out && count_out) {
  for (uint32_t i = 0; i < cnt; i++) keys_out[i] = get32_le(in + 16u + i * 4u);
  *count_out = cnt;
 }
 return 0;
}

/* Playback StillContentInfo parsers: [ci+0xfb] = "101MSDCF" or "101", [ci+0x104] = "DSC00863..." */
int r5_uhdr_parse_dcf_prefix_dir(const char *s, uint32_t *num_out) {
 if (!s) return 0;
 if (s[0] < '1' || s[0] > '9' || s[1] < '0' || s[1] > '9' || s[2] < '0' || s[2] > '9') return 0;
 *num_out = (uint32_t)((s[0] - '0') * 100 + (s[1] - '0') * 10 + (s[2] - '0'));
 return 1;
}
int r5_uhdr_parse_dcf_stem(const char *s, uint32_t *num_out) {
 if (!s) return 0;
 for (unsigned i = 0; i < 8u; i++) if (!s[i]) return 0;
 for (unsigned i = 4u; i < 8u; i++) if (s[i] < '0' || s[i] > '9') return 0;
 *num_out = (uint32_t)((s[4] - '0') * 1000 + (s[5] - '0') * 100 +
                       (s[6] - '0') * 10 + (s[7] - '0'));
 return 1;
}
uint32_t r5_uhdr_playback_badge_id(const uint8_t *model) {
 if (!model) return 0u;
 uint32_t tag = get32_le(model + 0x23c0u);
 if (tag > 1u) return 0u;
 const uint8_t *ci = tag ? (model + 0x23e0u) : model;
#ifndef R5_UHDR_HOST_TEST
 r5_localsend_on_playback_view((const char *)(ci + 0xfbu),
                               (const char *)(ci + 0x104u),
                               get32_le(ci) != 0u ? 1u : 0u);
#endif
 /* Preserve Sony native HLG still icon untouched */
 if (ci[0x51] != 0u) return 0u;
 /* Only tag valid still images that have a JPEG present */
 if (get32_le(ci) != 0u || ci[0xf2] == 0u) return 0u;
 uint32_t dnum = 0, fnum = 0;
 if (!r5_uhdr_parse_dcf_prefix_dir((const char *)(ci + 0xfbu), &dnum)) return 0u;
 if (!r5_uhdr_parse_dcf_stem((const char *)(ci + 0x104u), &fnum)) return 0u;
 return r5_uhdr_badge_lookup(dnum, fnum) ? R5_UHDR_BADGE_ICON_ID : 0u;
}

#ifndef R5_UHDR_HOST_TEST

static uint64_t get64_le(const uint8_t *p) {
 uint64_t x = 0;
 for (unsigned i = 0; i < 8; i++) x |= (uint64_t)p[i] << (i * 8);
 return x;
}
static uint32_t g_mode;
static uint32_t g_cfg_dirty;
static uint32_t g_boot_done;
static uint32_t g_thread_started;
static uint32_t g_revision;
static uint32_t g_gui_revision;
static uint32_t g_state;       /* 0=idle, 1=busy, 2=last_ok, 3=last_err */
static uint32_t g_done_count;
static uint32_t g_media[2];
static uint32_t g_media_gen[2];
static uint32_t g_exp_seq;
static uint32_t g_uhdr_wake_seq;

void r5_uhdr_wake(void) { r5_futex_wake_word(&g_uhdr_wake_seq); }

/* ---------------- Native Menu (0x63b) ---------------- */
struct uhdr_pair { uint64_t key; const void *pointer; };
unsigned char r5_uhdr_menu_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char g_rows[R5_UHDR_ROW_COUNT][0x80] __attribute__((aligned(8)));
static struct uhdr_pair g_menu_pair, g_row_pairs[R5_UHDR_ROW_COUNT];
static unsigned g_menu_init;

static void bcopy_u8(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static void put32_d(unsigned char *d, unsigned off, uint32_t v) {
 for (unsigned i = 0; i < 4; i++) d[off + i] = (unsigned char)(v >> (8 * i));
}
static void putptr_d(unsigned char *d, unsigned off, const void *v) {
 uintptr_t x = (uintptr_t)v;
 for (unsigned i = 0; i < sizeof x; i++) d[off + i] = (unsigned char)(x >> (8 * i));
}
static unsigned ret_yes(void) { return 1; }

/* ---------------- Ver. 4.53 Unified Strong-Constraint Layer ---------------- */
static int fmt_has_jpg(unsigned fmt) { return fmt == 1u || fmt == 3u; }
static int pxshift_active_native(unsigned px) { return px == 1u || px == 2u; }

unsigned r5_constraint_state_sig(void) {
 unsigned drv = r5_native_drive_mode_get() & 0xffu;
 unsigned px  = r5_native_pxshift_mode_get() & 0xfu;
 unsigned fmt = r5_native_file_format_get() & 0xfu;
 return (drv << 8) | (px << 4) | fmt;
}
int r5_pxshift_menu_blocked(void) {
 return !pxshift_active_native(r5_native_pxshift_mode_get());
}
int r5_fstack_menu_blocked(void) {
 unsigned px = r5_native_pxshift_mode_get();
 unsigned drv = r5_native_drive_mode_get();
 unsigned fmt = r5_native_file_format_get();
 return !(px == 0u && drv == 10u && fmt_has_jpg(fmt));
}
int r5_uhdr_menu_blocked(void) {
 unsigned px = r5_native_pxshift_mode_get();
 unsigned drv = r5_native_drive_mode_get();
 unsigned fmt = r5_native_file_format_get();
 return !(px == 0u && drv != 10u && fmt == 1u);
}
int r5_mexp_menu_blocked(void) {
 unsigned px = r5_native_pxshift_mode_get();
 unsigned drv = r5_native_drive_mode_get();
 unsigned fmt = r5_native_file_format_get();
 return !(px == 0u && drv != 10u && fmt_has_jpg(fmt));
}
int r5_rf_crop_row_allowed(void) {
 return !r5_mexp_menu_blocked();
}

void r5_uhdr_force_off(void) {
 if (LOAD(&g_mode) != 0u) {
  STORE(&g_mode, 0u);
  STORE(&g_cfg_dirty, 1u);
  __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
 }
}

unsigned r5_uhdr_menu_selected(void) {
 if (r5_uhdr_menu_blocked()) return 0u;
 uint32_t m = LOAD(&g_mode);
 return m < R5_UHDR_ROW_COUNT ? m : 0u;
}
int r5_uhdr_menu_commit(unsigned raw) {
 unsigned n = (raw - R5_UHDR_ROW_FIRST < R5_UHDR_ROW_COUNT) ? (raw - R5_UHDR_ROW_FIRST) : raw;
 if (n >= R5_UHDR_ROW_COUNT || r5_uhdr_menu_blocked()) return -1;
 STORE(&g_mode, n);
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
 if (n != 0u) {
  r5_pro_force_mexp_off();
  r5_pro_force_rf_crop_off();
  r5_stack_force_fstack_off();
  r5_stack_force_pxshift_off();
  r5_vidbst_force_burst_off();
 }
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}
unsigned r5_uhdr_menu_row_available(unsigned id) {
 return (id - R5_UHDR_ROW_FIRST) < R5_UHDR_ROW_COUNT && !r5_uhdr_menu_blocked();
}
unsigned r5_uhdr_menu_gui_changed(void) {
 unsigned rev = LOAD(&g_revision);
 if (rev == g_gui_revision) return 0u;
 g_gui_revision = rev;
 return 1u;
}

static void menu_init(void) {
 if (LOAD(&g_menu_init)) return;
 unsigned char *d = r5_uhdr_menu_descriptor;
 bcopy_u8(d, r5_native_menu_template, 0xc0);
 put32_d(d, 0, R5_UHDR_TITLE_RESOURCE);
 put32_d(d, 4, ~0u);
 put32_d(d, 8, ~0u);
 put32_d(d, 0x0c, R5_UHDR_HELP_RESOURCE);
 put32_d(d, 0x10, ~0u);
 put32_d(d, 0x18, 0x20000001u);
 put32_d(d, 0x1c, 0x20000001u);
 put32_d(d, 0x20, 0x2edu);
 put32_d(d, 0x24, 0xd4u);
 put32_d(d, 0x54, R5_UHDR_ROW_COUNT);
 putptr_d(d, 0x58, g_rows);
 put32_d(d, 0x60, 0x02001e71u);
 put32_d(d, 0x64, 0x39fcu);
 putptr_d(d, 0x70, (const void *)ret_yes);
 putptr_d(d, 0x78, (const void *)r5_uhdr_menu_selected);
 putptr_d(d, 0x80, (const void *)r5_uhdr_menu_commit);
 putptr_d(d, 0x88, (const void *)r5_uhdr_menu_commit);
 putptr_d(d, 0x90, 0);
 putptr_d(d, 0x98, 0);
 putptr_d(d, 0xa0, 0);
 putptr_d(d, 0xa8, (const void *)r5_uhdr_menu_blocked);
 putptr_d(d, 0xb0, 0);
 for (unsigned n = 0; n < R5_UHDR_ROW_COUNT; n++) {
  unsigned char *r = g_rows[n];
  bcopy_u8(r, r5_native_row_template, 0x80);
  put32_d(r, 0, R5_UHDR_ROW_FIRST + n);
  put32_d(r, 4, R5_UHDR_ROW_FIRST + n);
  put32_d(r, 8, R5_UHDR_NAME_RESOURCE + n);
  put32_d(r, 0x0c, ~0u);
  put32_d(r, 0x10, R5_UHDR_HELP_RESOURCE);
  put32_d(r, 0x14, ~0u);
  put32_d(r, 0x18, 0x4cfu);
  put32_d(r, 0x20, ~0u); put32_d(r, 0x24, ~0u); put32_d(r, 0x28, ~0u); put32_d(r, 0x2c, ~0u);
  put32_d(r, 0x34, n);
  put32_d(r, 0x38, 0x39fcu);
  r[0x6c] = 0x36; r[0x6d] = 0; r[0x6e] = 0x36; r[0x6f] = 0;
  r[0x74] = 0x86; r[0x75] = 0x10; r[0x76] = 0x12; r[0x77] = 0;
  r[0x78] = 0x4f; r[0x79] = 0; put32_d(r, 0x7c, 0);
  g_row_pairs[n].key = R5_UHDR_ROW_FIRST + n;
  g_row_pairs[n].pointer = r;
 }
 g_menu_pair.key = R5_UHDR_MENU_ID;
 g_menu_pair.pointer = d;
 STORE(&g_menu_init, 1u);
}

void r5_uhdr_menu_register_extra(void *m) {
 menu_init();
 r5_native_menu_insert(m, &g_menu_pair, &g_menu_pair + 1);
}
void r5_uhdr_rows_register_extra(void *m) {
 menu_init();
 r5_native_row_insert(m, g_row_pairs, g_row_pairs + R5_UHDR_ROW_COUNT);
}

const char *r5_uhdr_menu_text(unsigned id) {
 if (id == R5_UHDR_TITLE_RESOURCE) return "机内 Ultra HDR";
 if (id == R5_UHDR_NAME_RESOURCE + 0u) {
  if (r5_uhdr_menu_blocked()) {
   if (r5_native_pxshift_mode_get() != 0u) return "锁:需关像素转换";
   if (r5_native_drive_mode_get() == 10u)  return "锁:需关对焦包围";
   return "锁:需设RAW+JPG";
  }
  return "关闭";
 }
 if (id == R5_UHDR_NAME_RESOURCE + 1u) return "夜景纯净HDR(15MP)";
 if (id == R5_UHDR_NAME_RESOURCE + 2u) return "快速高光+2档(61MP)";
 if (id == R5_UHDR_NAME_RESOURCE + 3u) return "快速高光+1.5档(61MP)";
 if (id == R5_UHDR_NAME_RESOURCE + 4u) return "快速高光+3档(61MP)";
 if (id == R5_UHDR_NAME_RESOURCE + 5u) return "原位覆盖+2档(61MP)";
 if (id == R5_UHDR_HELP_RESOURCE) {
  if (r5_uhdr_menu_blocked()) {
   if (r5_native_pxshift_mode_get() != 0u) return "[已锁定] 与像素转换互斥，请先关闭原厂像素转换";
   if (r5_native_drive_mode_get() == 10u)  return "[已锁定] 与对焦包围互斥，请先切回普通驱动模式";
   return "[已锁定] 请先将原厂「文件格式」设为 RAW+JPG";
  }
  if (!LOAD(&g_mode)) return "[已就绪] 需RAW+JPG；开启后自动关闭其他机内合成";
  uint32_t st = LOAD(&g_state);
  if (st == 1u) return "后台正在生成Ultra HDR，请正常拍摄";
  if (st == 3u) return "上一张处理跳过/失败，详见SD卡R5HDR.LOG";
  if (LOAD(&g_done_count) > 0u) return "已开启并生成成功；详见SD卡UHDR目录与R5HDR.LOG";
  return "[已开启] 拍RAW+JPG停手2.5秒后自动生成(已互斥其他合成)";
 }
 return 0;
}

/* ---------------- eMMC Config Persistence (Main Worker Thread Only) ---------------- */
#define RFLAGS (0x8000 | 0x20000 | 0x80000 | 0x800)
#define WFLAGS (RFLAGS | 1 | 0x40 | 0x80)

static int uhdr_cfg_io(int write_mode, uint32_t *mode_inout) {
 struct r5_lut_directory_api api;
 struct r5_lut_directory dir;
 void *(*alloc_fn)(size_t) = (void *)r5_stage411_dlsym(0, "malloc");
 void (*free_fn)(void *) = (void *)r5_stage411_dlsym(0, "free");
 if (!alloc_fn || !free_fn || r5_native_lut_directory_api_init(&api)) return -1;
 void *scratch = alloc_fn(65537u);
 if (!scratch) return -1;
 for (size_t i = 0; i < sizeof(dir); i++) ((uint8_t *)&dir)[i] = 0;
 int rc = r5_lut_directory_acquire(&dir, &api, scratch, 65537u);
 free_fn(scratch);
 if (rc) { if (dir.phase == 2) (void)r5_lut_directory_release(&dir); return -1; }

 uint8_t buf[UHDR_CFG_V2_SIZE];
 if (!write_mode) {
  int fd = dir.api.openat(dir.fd, UHDR_CFG_FILE, RFLAGS, 0);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t got = dir.api.read(fd, buf, UHDR_CFG_V2_SIZE);
   int c = dir.api.close(fd);
   if (!c && got == (intptr_t)UHDR_CFG_V2_SIZE) {
    uint32_t keys[UHDR_CFG_MAX_KEYS], kcnt = 0;
    rc = r5_uhdr_decode_cfg_v2(buf, mode_inout, keys, &kcnt);
    if (!rc) {
     for (uint32_t i = kcnt; i > 0; i--) {
      r5_uhdr_badge_add(keys[i - 1u] >> 16, keys[i - 1u] & 0xffffu);
     }
    }
   } else if (!c && got == (intptr_t)UHDR_CFG_SIZE) {
    rc = r5_uhdr_decode_cfg(buf, mode_inout);
   } else {
    rc = -1;
   }
  }
 } else {
  uint32_t keys[UHDR_CFG_MAX_KEYS];
  uint32_t kcnt = r5_uhdr_badge_export(keys);
  r5_uhdr_encode_cfg_v2(*mode_inout, keys, kcnt, buf);
  (void)dir.api.unlinkat(dir.fd, UHDR_CFG_PENDING, 0);
  int fd = dir.api.openat(dir.fd, UHDR_CFG_PENDING, WFLAGS, 0600);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t w = dir.api.write(fd, buf, UHDR_CFG_V2_SIZE);
   int s = (w == (intptr_t)UHDR_CFG_V2_SIZE) ? dir.api.sync(fd) : -1;
   int c = dir.api.close(fd);
   rc = (!s && !c && !dir.api.renameat(dir.fd, UHDR_CFG_PENDING, dir.fd, UHDR_CFG_FILE) &&
         !dir.api.sync(dir.fd)) ? 0 : -1;
  }
 }
 (void)r5_lut_directory_release(&dir);
 return rc;
}

void r5_uhdr_service(void) {
 if (!r5_session_current() || !LOAD(&g_boot_done)) return;
 if (LOAD(&g_cfg_dirty)) {
  STORE(&g_cfg_dirty, 0u);
  uint32_t m = LOAD(&g_mode);
  (void)uhdr_cfg_io(1, &m);
 }
}

/* ---------------- Non-blocking Event Callbacks ---------------- */
void r5_uhdr_media(uint32_t slot, uint32_t status, uint32_t drive) {
 if (slot >= 2u) return;
 if (status == 0x31u && (LOAD(&g_media[slot]) & 0x100u)) return;
 uint32_t v = (!status && drive >= 'A' && drive <= 'Z') ? (0x100u | drive) : 0u;
 if (LOAD(&g_media[slot]) != v) {
  STORE(&g_media[slot], v);
  __atomic_fetch_add(&g_media_gen[slot], 1u, __ATOMIC_RELEASE);
  r5_uhdr_wake();
 }
}

void r5_uhdr_inbound(const uint8_t *p, uint32_t source) {
 if (!p || !r5_session_current()) return;
 /* Ver. 4.47: STRICT LOCK-FREE ONLY on OSAL inbound IPC thread!
  * NEVER call Sony APID model-locking getters (0x2e7d208) here -> avoids AB-BA deadlock! */
 if (!LOAD(&g_mode) && !r5_pro_any_sd_job_configured() &&
     !r5_stack_any_enabled() && !r5_localsend_auto_enabled()) return;
 r5ss_exposure e;
 if (r5ss_parse_exposure(p, r5_osal_msg_size(p), source, &e)) {
  __atomic_fetch_add(&g_exp_seq, 1u, __ATOMIC_RELEASE);
  r5_pro_on_exposure();
  r5_uhdr_wake();
 }
}

/* ---------------- Dedicated Background Worker Pthread ---------------- */
struct timespec_u { int64_t sec, ns; };
typedef int (*clock_fn)(int, struct timespec_u *);
typedef int (*sleep_fn)(const struct timespec_u *, struct timespec_u *);
typedef int (*flush_fn)(uint64_t);
typedef int (*stat_fn)(const char *, void *);

struct uhdr_ctx {
 void *(*alloc_fn)(size_t);
 void (*free_fn)(void *);
 flush_fn flush;
 clock_fn clk;
 sleep_fn slp;
 uint32_t start_epoch;
 uint32_t exp_seq_snap;
 int require_uhdr;
};

static uint64_t now_ms_u(clock_fn clk);

static int cb_open_ro(void *c, const char *p, uint64_t *h) { (void)c; return r5_native_fsys_open(p, 1u, h); }
static int cb_open_wo(void *c, const char *p, uint64_t *h) { (void)c; return r5_native_fsys_open(p, 0x0eu, h); }
static int cb_read(void *c, uint64_t h, void *b, uint64_t n, uint64_t *g) { (void)c; return r5_native_fsys_read(h, b, n, g); }
static int cb_write(void *c, uint64_t h, const void *b, uint64_t n) { (void)c; return r5_native_fsys_write(h, b, n); }
static int cb_seek(void *c, uint64_t h, int64_t off) { (void)c; uint64_t np = 0; return r5_native_fsys_seek(h, off, &np); }
static int cb_flush(void *c, uint64_t h) { struct uhdr_ctx *u = c; return u->flush ? u->flush(h) : 0; }
static int cb_close(void *c, uint64_t h) { (void)c; return r5_native_fsys_close(h); }
static void *cb_alloc(void *c, size_t n) { struct uhdr_ctx *u = c; return u->alloc_fn(n); }
static void cb_free(void *c, void *p) { struct uhdr_ctx *u = c; u->free_fn(p); }
static int cb_alive(void *c) {
 struct uhdr_ctx *u = c;
 if (!r5_session_current() || r5_session_epoch() != u->start_epoch ||
     (u->require_uhdr && LOAD(&g_mode) == 0u)) return 0;
 /* Ver. 4.38 Capture-Priority Auto-Pause: whenever new shutter exposures arrive during
  * heavy UHDR/MEXP/FSTACK work, pause cleanly in 150ms sleeps until shutter is quiet
  * for 1500ms so Sony's capture buffer & libfsys SD bus NEVER starve or stall. */
 uint32_t cur = LOAD(&g_exp_seq);
 if (cur != u->exp_seq_snap && u->clk && u->slp) {
  uint64_t qstart = now_ms_u(u->clk);
  u->exp_seq_snap = cur;
  const struct timespec_u yslp = { 0, 150000000 }; /* 150 ms yield */
  for (;;) {
   (void)u->slp(&yslp, 0);
   if (!r5_session_current() || r5_session_epoch() != u->start_epoch ||
       (u->require_uhdr && LOAD(&g_mode) == 0u)) return 0;
   uint32_t nseq = LOAD(&g_exp_seq);
   uint64_t tnow = now_ms_u(u->clk);
   if (nseq != u->exp_seq_snap) {
    u->exp_seq_snap = nseq;
    qstart = tnow;
   } else if (tnow >= qstart && (tnow - qstart) >= 2500u) {
    break;
   }
  }
 }
 return 1;
}

static flush_fn g_worker_flush;
static stat_fn  g_worker_stat;

static uint32_t g_hdr_log_drives;
static char *hex32(char *p, uint32_t x) {
 static const char d[] = "0123456789abcdef";
 for (int i = 7; i >= 0; i--) *p++ = d[(x >> (i * 4)) & 15u];
 return p;
}
static int stat_size(stat_fn st_fn, const char *path, uint64_t *sz_out);
static int hdr_log(unsigned drv, flush_fn flush, const char *tag, const char *name,
                   int rc, const uint32_t *v, unsigned n) {
 if (drv < 'A' || drv > 'Z' || !tag || n > 8u) return -1;
 char path[] = "A:/R5HDR.LOG"; path[0] = (char)drv;
 char buf[256], *p = buf;
 for (unsigned i = 0; i < 24 && tag[i]; i++) *p++ = tag[i];
 *p++ = ' '; p = hex32(p, (uint32_t)rc);
 for (unsigned i = 0; i < n; i++) { *p++ = ' '; p = hex32(p, v[i]); }
 if (name) {
  *p++ = ' '; *p++ = '[';
  for (unsigned i = 0; i < 64 && name[i]; i++) *p++ = name[i];
  *p++ = ']';
 }
 *p++ = '\n';
 uint64_t h = 0;
 uint32_t bit = 1u << (drv - 'A');
 /* Ver. 4.23: Append across boots so USB MSC reconnect never wipes shooting telemetry;
  * rotate/truncate only if file grew past 64 KiB on first open of this boot. */
 uint32_t mode = 0x16u;
 if (!(g_hdr_log_drives & bit) && g_worker_stat) {
  uint64_t cur_sz = 0;
  if (!stat_size(g_worker_stat, path, &cur_sz) && cur_sz >= 65536u) {
   mode = 0x0eu;
  }
 }
 if (r5_native_fsys_open(path, mode, &h)) {
  if (mode == 0x0eu || r5_native_fsys_open(path, 0x0eu, &h)) return -1;
 }
 g_hdr_log_drives |= bit;
 (void)r5_native_fsys_write(h, buf, (uint64_t)(p - buf));
 if (flush) (void)flush(h);
 (void)r5_native_fsys_close(h);
 return 0;
}
static int pro_log_cb(unsigned drv, const char *tag, const char *name,
                      int rc, const uint32_t *v, unsigned n) {
 return hdr_log(drv, g_worker_flush, tag, name, rc, v, n);
}

static uint64_t now_ms_u(clock_fn clk) {
 struct timespec_u t;
 if (!clk || clk(1, &t) || t.sec < 0) return 0;
 return (uint64_t)t.sec * 1000u + (uint64_t)t.ns / 1000000u;
}
static int stat_size(stat_fn st_fn, const char *path, uint64_t *sz_out) {
 uint8_t st[64];
 for (unsigned i = 0; i < 64; i++) st[i] = 0;
 if (!st_fn || st_fn(path, st)) return -1;
 *sz_out = get64_le(st);
 return 0;
}

static void copy_str(char *dst, const char *src, unsigned max_len) {
 unsigned i = 0;
 while (i + 1u < max_len && src[i]) { dst[i] = src[i]; i++; }
 dst[i] = 0;
}
static void build_path3(char *dst, char drv, const char *a, const char *b, const char *c) {
 char *p = dst;
 *p++ = drv; *p++ = ':'; *p++ = '/';
 while (a && *a) *p++ = *a++;
 if (b && *b) { *p++ = '/'; while (*b) *p++ = *b++; }
 if (c && *c) { *p++ = '/'; while (*c) *p++ = *c++; }
 *p = 0;
}

/* Find newest DCF directory (NNN?????) under <drv>:/DCIM */
static int find_newest_dcf_dir(char drv, void *finfo, char out_name[12], uint32_t *out_num) {
 char pat[16]; build_path3(pat, drv, "DCIM", "*", 0);
 uint8_t *info = (uint8_t *)finfo;
 for (unsigned i = 0; i < 4096u; i++) info[i] = 0;
 int st = r5_native_fsys_find_first(pat, info);
 uint32_t best = 0; int found = 0;
 for (unsigned guard = 0; guard < 1000u && st == 0; guard++) {
  if (info[0x26] & 0x10u) { /* directory */
   uintptr_t lo = (uintptr_t)info, hi = lo + 4096u;
   uintptr_t np = (uintptr_t)get64_le(info);
   if (np >= lo && np < hi) {
    const char *nm = (const char *)np;
    uint32_t num = 0;
    if (r5_uhdr_parse_dcf_dir(nm, &num) && (!found || num > best)) {
     best = num; found = 1; copy_str(out_name, nm, 12);
    }
   }
  }
  st = r5_native_fsys_find_next(info);
 }
 if (found) *out_num = best;
 return found ? 0 : -1;
}

static int parse_dcf_arw(const char *nm, uint32_t *num_out) {
 if (!nm) return 0;
 unsigned len = 0; while (nm[len] && len < 16u) len++;
 if (len != 12u || nm[8] != '.') return 0;
 char e0 = nm[9], e1 = nm[10], e2 = nm[11];
 if (!((e0 == 'A' || e0 == 'a') && (e1 == 'R' || e1 == 'r') && (e2 == 'W' || e2 == 'w'))) return 0;
 uint32_t v = 0;
 for (unsigned i = 4; i < 8; i++) {
  if (nm[i] < '0' || nm[i] > '9') return 0;
  v = v * 10u + (uint32_t)(nm[i] - '0');
 }
 if (v == 0u || v > 9999u) return 0;
 if (num_out) *num_out = v;
 return 1;
}

/* Find max JPG/ARW file number (for high-water mark) OR next candidate > (hwm_dir, hwm_file) */
static int scan_dcf_files(char drv, const char *dir_name, uint32_t dir_num,
                          void *finfo, uint32_t hwm_dir, uint32_t hwm_file,
                          int find_max_only, int want_arw, char out_name[16], uint32_t *out_num) {
 char pat[32]; build_path3(pat, drv, "DCIM", dir_name, "*");
 uint8_t *info = (uint8_t *)finfo;
 for (unsigned i = 0; i < 4096u; i++) info[i] = 0;
 int st = r5_native_fsys_find_first(pat, info);
 uint32_t picked = 0; int found = 0;
 for (unsigned guard = 0; guard < 10000u && st == 0; guard++) {
  if (!(info[0x26] & 0x10u)) {
   uintptr_t lo = (uintptr_t)info, hi = lo + 4096u;
   uintptr_t np = (uintptr_t)get64_le(info);
   if (np >= lo && np < hi) {
    const char *nm = (const char *)np;
    uint32_t fnum = 0;
    int match = want_arw ? parse_dcf_arw(nm, &fnum) : r5_uhdr_parse_dcf_jpg(nm, &fnum);
    if (match) {
     if (find_max_only) {
      if (!found || fnum > picked) { picked = fnum; found = 1; copy_str(out_name, nm, 16); }
     } else {
      int is_newer = (dir_num > hwm_dir) || (dir_num == hwm_dir && fnum > hwm_file);
      if (is_newer && (!found || fnum < picked)) {
       picked = fnum; found = 1; copy_str(out_name, nm, 16);
      }
     }
    }
   }
  }
  st = r5_native_fsys_find_next(info);
 }
 if (found) *out_num = picked;
 return found ? 0 : -1;
}

/* Scan <drv>:/UHDR for existing Ultra HDR JPGs to populate playback badge index */
static void scan_uhdr_dir_badges(char drv, void *finfo) {
 char pat[16]; build_path3(pat, drv, "UHDR", "*", 0);
 uint8_t *info = (uint8_t *)finfo;
 for (unsigned i = 0; i < 4096u; i++) info[i] = 0;
 int st = r5_native_fsys_find_first(pat, info);
 for (unsigned guard = 0; guard < 1000u && st == 0; guard++) {
  if (!(info[0x26] & 0x10u)) {
   uintptr_t lo = (uintptr_t)info, hi = lo + 4096u;
   uintptr_t np = (uintptr_t)get64_le(info);
   if (np >= lo && np < hi) {
    const char *nm = (const char *)np;
    uint32_t fnum = 0;
    if (r5_uhdr_parse_dcf_jpg(nm, &fnum)) r5_uhdr_badge_add(0u, fnum);
   }
  }
  st = r5_native_fsys_find_next(info);
 }
}

static void *r5_uhdr_thread_main(void *arg) {
 (void)arg;
 int (*sched)(int, int, const void *) = (void *)r5_stage411_dlsym(0, "sched_setscheduler");
 clock_fn clk = (void *)r5_stage411_dlsym(0, "clock_gettime");
 sleep_fn slp = (void *)r5_stage411_dlsym(0, "nanosleep");
 flush_fn fls = (void *)r5_stage411_dlsym(0, "Fsys_Flush");
 stat_fn  stf = (void *)r5_stage411_dlsym(0, "Fsys_Stat");
 void *(*alloc_fn)(size_t) = (void *)r5_stage411_dlsym(0, "malloc");
 void (*free_fn)(void *)   = (void *)r5_stage411_dlsym(0, "free");
 int prio = 0;
 if (sched) (void)sched(0, 0, &prio);
 if (!clk || !slp || !stf || !alloc_fn || !free_fn) return 0;
 g_worker_flush = fls;
 g_worker_stat  = stf;

 void *finfo = alloc_fn(4096u);
 if (!finfo) return 0;

 uint32_t last_epoch = ~0u;
 uint32_t seen_media_gen[2] = { ~0u, ~0u };
 uint32_t hwm_valid[2] = { 0, 0 };
 uint32_t hwm_dir[2] = { 0, 0 }, hwm_file[2] = { 0, 0 };
 uint32_t hwm_arw_dir[2] = { 0, 0 }, hwm_arw_file[2] = { 0, 0 };
 uint32_t arw_wait_key[2] = { 0, 0 };
 uint64_t arw_wait_t0[2]  = { 0, 0 };
 static struct r5_uhdr_dedup g_uhdr_dedup;
 r5_uhdr_dedup_reset(&g_uhdr_dedup);
 uint32_t last_exp_seq = LOAD(&g_exp_seq);
 uint64_t last_exp_ms = 0;
 uint64_t last_stack_poll_ms = 0;
 uint64_t session_start_ms = now_ms_u(clk);
 uint64_t last_media_probe_ms = session_start_ms;
 uint32_t ever_seen_slots = 0;
 uint32_t recovered_slots = 0;
 int pending = 0;
 uint32_t boot_logged_mask = 0;

 const struct timespec_u stab_slp = { 0, 350000000 }; /* 350 ms file-size stability gate */

 for (;;) {
  uint32_t wseq = LOAD(&g_uhdr_wake_seq);
  if (!r5_session_current()) {
   pending = 0;
   r5_futex_wait_word(&g_uhdr_wake_seq, wseq, 1000u, (int (*)(const void *, void *))slp);
   continue;
  }
  uint32_t epoch = r5_session_epoch();
  if (epoch != last_epoch) {
   last_epoch = epoch;
   session_start_ms = now_ms_u(clk);
   last_media_probe_ms = session_start_ms;
   hwm_valid[0] = hwm_valid[1] = 0;
   arw_wait_key[0] = arw_wait_key[1] = 0;
   r5_uhdr_dedup_reset(&g_uhdr_dedup);
   last_exp_seq = LOAD(&g_exp_seq);
   pending = 0;
   r5_stack_reset_session();
  }

  /* Poll CP live Spot Luminance + msaout WB telemetry whenever Spot Meter is enabled (5 Hz) */
  r5_pro_spot_poll();

  /* Auto-recover SD media after Auto Power Off sleep/wake or USB MSC unplug, without endlessly
   * probing an empty second slot on single-card setups (stops after 12s if slot was never seen). */
  {
   uint64_t pnow = now_ms_u(clk);
   uint32_t m0 = LOAD(&g_media[0]), m1 = LOAD(&g_media[1]);
   if (m0 & 0x100u) ever_seen_slots |= 1u;
   if (m1 & 0x100u) ever_seen_slots |= 2u;
   int early_win = (pnow < session_start_ms + 12000u);
   uint32_t probe_mask = 0u;
   if (!(m0 & 0x100u) && (early_win || (ever_seen_slots & 1u))) probe_mask |= 1u;
   if (!(m1 & 0x100u) && (early_win || (ever_seen_slots & 2u))) probe_mask |= 2u;
   int need_fast = (!(m0 & 0x100u) && !(m1 & 0x100u)) ||
                   (!(m0 & 0x100u) && (ever_seen_slots & 1u)) ||
                   (!(m1 & 0x100u) && (ever_seen_slots & 2u));
   uint64_t probe_iv = need_fast ? 2000u : 10000u;
   if (probe_mask && pnow >= last_media_probe_ms + probe_iv) {
    last_media_probe_ms = pnow;
    for (unsigned s = 0; s < 2u; s++) {
     if (!(probe_mask & (1u << s)) || (LOAD(&g_media[s]) & 0x100u)) continue;
     char pdrv = (s == 0u) ? 'A' : 'B';
     char pdname[12] = {0};
     uint32_t pdnum = 0;
     if (!find_newest_dcf_dir(pdrv, finfo, pdname, &pdnum)) {
      STORE(&g_media[s], 0x100u | (uint32_t)pdrv);
      ever_seen_slots |= (1u << s);
      recovered_slots |= (1u << s);
      hwm_valid[s] = 0;
     }
    }
   }
  }

  /* Baseline high-water mark for any ready/changed card slot so old photos are never reprocessed */
  for (unsigned s = 0; s < 2u; s++) {
   uint32_t mg = LOAD(&g_media_gen[s]);
   uint32_t mv = LOAD(&g_media[s]);
   if (mg != seen_media_gen[s]) { seen_media_gen[s] = mg; hwm_valid[s] = 0; r5_stack_reset_session(); }
   if ((mv & 0x100u) && !hwm_valid[s]) {
    char drv = (char)(mv & 255u);
    char dname[12] = {0}, fname[16] = {0};
    uint32_t dnum = 0, fnum = 0, anum = 0;
    if (!find_newest_dcf_dir(drv, finfo, dname, &dnum)) {
     if (!scan_dcf_files(drv, dname, dnum, finfo, 0, 0, 1, 0, fname, &fnum)) {
      hwm_dir[s] = dnum; hwm_file[s] = fnum;
     } else {
      hwm_dir[s] = dnum; hwm_file[s] = 0;
     }
     if (!scan_dcf_files(drv, dname, dnum, finfo, 0, 0, 1, 1, fname, &anum)) {
      hwm_arw_dir[s] = dnum; hwm_arw_file[s] = anum;
     } else {
      hwm_arw_dir[s] = dnum; hwm_arw_file[s] = 0;
     }
    } else {
     hwm_dir[s] = 0; hwm_file[s] = 0;
     hwm_arw_dir[s] = 0; hwm_arw_file[s] = 0;
    }
    scan_uhdr_dir_badges(drv, finfo);
    r5_pro_media_ready(drv, pro_log_cb);
    hwm_valid[s] = 1;
    uint32_t dbit = (drv >= 'A' && drv <= 'Z') ? (1u << (drv - 'A')) : 0u;
    int was_rec = (recovered_slots & (1u << s)) != 0u;
    recovered_slots &= ~(1u << s);
    if (dbit && !(boot_logged_mask & dbit)) {
     uint32_t bv[6] = {
      LOAD(&g_mode), hwm_dir[s], hwm_file[s], LOAD(&g_badge_cnt),
      r5_stack_fstack_mode(), r5_stack_pxshift_mode()
     };
     if (!hdr_log((unsigned)drv, fls, "BUILD_R5UHDR_447", 0, 0, bv, 6)) {
      boot_logged_mask |= dbit;
     }
    } else if (dbit) {
     uint32_t wv[6] = {
      epoch, hwm_file[s], hwm_arw_file[s],
      r5_stack_fstack_mode(), r5_stack_pxshift_mode(), r5_constraint_state_sig()
     };
     (void)hdr_log((unsigned)drv, fls, "WAKE_READY", 0, was_rec, wv, 6);
    }
   }
  }

  /* One-shot VIDB/WFM + Pro UI/Spot diagnostic log to first ready SD card (unconditional!) */
  for (unsigned s = 0; s < 2u; s++) {
   uint32_t mv = LOAD(&g_media[s]);
   if ((mv & 0x100u) && hwm_valid[s]) {
    r5_pro_tick_diag((char)(mv & 255u), pro_log_cb);
    break;
   }
  }

  /* Observe shutter exposures */
  uint32_t cur_exp = LOAD(&g_exp_seq);
  if (cur_exp != last_exp_seq) {
   last_exp_seq = cur_exp;
   last_exp_ms = now_ms_u(clk);
   pending = 1;
  }

  uint32_t mode = !r5_uhdr_menu_blocked() ? LOAD(&g_mode) : 0u;
  int want_pro = r5_pro_any_sd_job_enabled();
  int want_fs  = (r5_stack_fstack_mode() != 0u) && !r5_fstack_menu_blocked();
  int want_ps  = (r5_stack_pxshift_mode() != 0u) && !r5_pxshift_menu_blocked();
  int want_ls  = r5_localsend_auto_enabled();

  /* Only build dynamic IO vtable and tick Focus Stack on the EXACT slot that owns the active burst! */
  uint64_t now = now_ms_u(clk);
  if (want_fs && r5_stack_collecting_active((uint32_t)now)) {
   char fs_drv = r5_stack_fstack_active_drv();
   for (unsigned s = 0; s < 2u && fs_drv; s++) {
    uint32_t mv = LOAD(&g_media[s]);
    if ((mv & 0x100u) && hwm_valid[s] && (char)(mv & 255u) == fs_drv) {
     struct uhdr_ctx uctx = { alloc_fn, free_fn, fls, clk, slp, epoch, last_exp_seq, 0 };
     uintptr_t p0=(uintptr_t)cb_open_ro, p1=(uintptr_t)cb_open_wo, p2=(uintptr_t)cb_read,
               p3=(uintptr_t)cb_write, p4=(uintptr_t)cb_seek, p5=(uintptr_t)cb_flush,
               p6=(uintptr_t)cb_close, p7=(uintptr_t)cb_alloc, p8=(uintptr_t)cb_free,
               p9=(uintptr_t)cb_alive;
     __asm__ volatile("" : "+r"(p0),"+r"(p1),"+r"(p2),"+r"(p3),"+r"(p4));
     __asm__ volatile("" : "+r"(p5),"+r"(p6),"+r"(p7),"+r"(p8),"+r"(p9));
     r5_uhdr_io io;
     io.ctx = &uctx;
     io.open_ro = (void *)p0; io.open_wo = (void *)p1; io.read = (void *)p2;
     io.write = (void *)p3; io.seek = (void *)p4; io.flush = (void *)p5;
     io.close = (void *)p6; io.alloc = (void *)p7; io.free = (void *)p8;
     io.alive = (void *)p9;
     r5_stack_idle_tick(fs_drv, &io, (uint32_t)now, pro_log_cb);
     break;
    }
   }
  }

  if (!mode && !want_pro && !want_fs && !want_ps && !want_ls) {
   pending = 0;
   uint32_t wait_ms = r5_pro_spot_enabled() ? 200u : 1000u;
   r5_futex_wait_word(&g_uhdr_wake_seq, wseq, wait_ms, (int (*)(const void *, void *))slp);
   continue;
  }

  /* Keep polling ONLY while actively collecting a multi-shot FS/PS stack (auto-expires 12s/25s).
   * Never scan SD cards on a timer while idle — new shots always wake immediately via g_exp_seq! */
  if ((want_ps || want_fs) && !pending && r5_stack_collecting_active((uint32_t)now)) {
   if (now >= last_stack_poll_ms + 800u) {
    pending = 1;
    last_stack_poll_ms = now;
   }
  }

  int is_rawjpg = (r5_native_file_format_get() == 1u);
  uint64_t quiet_ms;
  if (want_pro) {
   /* Ver. 4.46: Shot #2 stages/swaps in DCIM/ — wait >= 3.2s to clear 2s Auto Review + 78MB ARW + DATABASE.BIN!
    * Shot #1 / RF Crop: wait 2.5s on RAW+JPG (clear ARW+DB), 1.0s on JPG-only. */
   quiet_ms = r5_pro_mexp_is_armed() ? 3200u : (is_rawjpg ? 2500u : 1000u);
  } else if (want_fs || want_ps) {
   quiet_ms = is_rawjpg ? 1600u : 800u;
  } else {
   quiet_ms = 3000u; /* UHDR (incl. Mode 5 in-place): safely clear 2s Auto Review + ARW + DB */
  }
  if (!pending || (now >= last_exp_ms && now - last_exp_ms < quiet_ms)) {
   uint32_t wait_ms = pending ? 300u : (r5_pro_spot_enabled() ? 200u : 1000u);
   r5_futex_wait_word(&g_uhdr_wake_seq, wseq, wait_ms, (int (*)(const void *, void *))slp);
   continue;
  }

  /* Quiet after last exposure: run Pixel Shift (ARW-first!), Pro SD jobs, Focus Stack, & Ultra HDR */
  int did_any = 0;
  for (unsigned s = 0; s < 2u; s++) {
   if (!r5_session_current() || LOAD(&g_exp_seq) != last_exp_seq) break;
   mode = !r5_uhdr_menu_blocked() ? LOAD(&g_mode) : 0u;
   want_pro = r5_pro_any_sd_job_enabled();
   want_fs  = (r5_stack_fstack_mode() != 0u) && !r5_fstack_menu_blocked();
   want_ps  = (r5_stack_pxshift_mode() != 0u) && !r5_pxshift_menu_blocked();
   want_ls  = r5_localsend_auto_enabled();
   if (!mode && !want_pro && !want_fs && !want_ps && !want_ls) break;
   uint32_t mv = LOAD(&g_media[s]);
   if (!(mv & 0x100u) || !hwm_valid[s]) continue;
   char drv = (char)(mv & 255u);
   char dname[12] = {0}, jname[16] = {0}, aname_s[16] = {0};
   uint32_t dnum = 0, fnum = 0, anum = 0;
   if (find_newest_dcf_dir(drv, finfo, dname, &dnum)) continue;

   /* Build dynamic IO vtable (ADRP+ADD, zero ABS64 rodata relocations) */
   struct uhdr_ctx uctx = { alloc_fn, free_fn, fls, clk, slp, epoch, last_exp_seq, 0 };
   uintptr_t p0=(uintptr_t)cb_open_ro, p1=(uintptr_t)cb_open_wo, p2=(uintptr_t)cb_read,
             p3=(uintptr_t)cb_write, p4=(uintptr_t)cb_seek, p5=(uintptr_t)cb_flush,
             p6=(uintptr_t)cb_close, p7=(uintptr_t)cb_alloc, p8=(uintptr_t)cb_free,
             p9=(uintptr_t)cb_alive;
   __asm__ volatile("" : "+r"(p0),"+r"(p1),"+r"(p2),"+r"(p3),"+r"(p4));
   __asm__ volatile("" : "+r"(p5),"+r"(p6),"+r"(p7),"+r"(p8),"+r"(p9));
   r5_uhdr_io io;
   io.ctx = &uctx;
   io.open_ro = (void *)p0; io.open_wo = (void *)p1; io.read = (void *)p2;
   io.write = (void *)p3; io.seek = (void *)p4; io.flush = (void *)p5;
   io.close = (void *)p6; io.alloc = (void *)p7; io.free = (void *)p8;
   io.alive = (void *)p9;

   /* A. Pixel Shift ARW-first scan (supports RAW-only AND RAW+JPG bursts!) */
   if (want_ps) {
    if (dnum < hwm_arw_dir[s]) { hwm_arw_dir[s] = dnum; hwm_arw_file[s] = 0; }
    if (!scan_dcf_files(drv, dname, dnum, finfo, hwm_arw_dir[s], hwm_arw_file[s], 0, 1, aname_s, &anum)) {
     char apath[48], pjname[16], pjpath[48];
     build_path3(apath, drv, "DCIM", dname, aname_s);
     copy_str(pjname, aname_s, 16); pjname[9] = 'J'; pjname[10] = 'P'; pjname[11] = 'G';
     build_path3(pjpath, drv, "DCIM", dname, pjname);
     uint64_t a1 = 0, a2 = 0, pj_sz = 0;
     if (!stat_size(stf, apath, &a1) && a1 >= 65536u) {
      (void)slp(&stab_slp, 0);
      if (!r5_session_current() || LOAD(&g_exp_seq) != last_exp_seq) break;
      if (!stat_size(stf, apath, &a2) && a1 == a2) {
       const char *pj_opt = (!stat_size(stf, pjpath, &pj_sz) && pj_sz >= 4096u) ? pjpath : 0;
       int claimed = r5_stack_on_new_arw(drv, dname, aname_s, apath, pj_opt, &io,
                                         (uint32_t)now_ms_u(clk), pro_log_cb);
       hwm_arw_dir[s] = dnum; hwm_arw_file[s] = anum;
       if (claimed && pj_opt) {
        /* Skip running Ultra HDR on individual Pixel Shift burst frames */
        if (dnum > hwm_dir[s] || (dnum == hwm_dir[s] && anum > hwm_file[s])) {
         hwm_dir[s] = dnum; hwm_file[s] = anum;
        }
       }
       did_any = 1;
       break;
      }
      did_any = 1;
      break;
     }
    }
   }

   if (!mode && !want_pro && !want_fs && !want_ls) continue;

   /* B. Standard JPG scan (Pro Tools, Focus Stacking, Ultra HDR) */
   if (dnum < hwm_dir[s]) { hwm_dir[s] = dnum; hwm_file[s] = 0; }
   if (scan_dcf_files(drv, dname, dnum, finfo, hwm_dir[s], hwm_file[s], 0, 0, jname, &fnum)) continue;

   /* Cross-slot dual-card dedup: per-slot 256-entry ring prevents cross-slot eviction! */
   uint32_t shot_key = ((dnum & 0xffffu) << 16) | (fnum & 0xffffu);
   if (shot_key != 0u && r5_uhdr_dedup_seen_other(&g_uhdr_dedup, s, shot_key)) {
    hwm_dir[s] = dnum; hwm_file[s] = fnum;
    arw_wait_key[s] = 0;
    uint32_t dv[4] = { s, dnum, fnum, g_uhdr_dedup.wr[s ^ 1u] };
    (void)hdr_log((unsigned)drv, fls, "DEDUP_SKIP", jname, 0, dv, 4);
    did_any = 1;
    continue;
   }

   /* Found candidate new JPG: check paired ARW (same 8-char stem) */
   char aname[16]; copy_str(aname, jname, 16);
   aname[9] = 'A'; aname[10] = 'R'; aname[11] = 'W';
   char jpg_path[48], arw_path[48];
   build_path3(jpg_path, drv, "DCIM", dname, jname);
   build_path3(arw_path, drv, "DCIM", dname, aname);

   uint64_t jsz1 = 0, asz1 = 0, jsz2 = 0, asz2 = 0;
   if (stat_size(stf, jpg_path, &jsz1) || jsz1 < 4096u) continue;
   int has_arw = (!stat_size(stf, arw_path, &asz1) && asz1 >= 65536u);
   if (!has_arw && r5_native_file_format_get() == 1u) {
    /* Ver. 4.46: Wait for paired .ARW for UHDR (15s) AND for MEXP/Crop/FocusStack (6s) whenever
     * this slot stores ARWs (or is the sole mounted card), preventing DCIM/ races while Sony
     * finishes writing a 78-125MB .ARW + DATABASE.BIN (0ms penalty on Split JPG-only Slot 2!). */
    int slot_expects_arw = (mode != 0u) || (hwm_arw_file[s] > 0u) ||
                           !(LOAD(&g_media[s ^ 1u]) & 0x100u);
    if (slot_expects_arw) {
     uint64_t max_arw_wait = mode ? 15000u : 6000u;
     uint64_t wnow = now_ms_u(clk);
     if (arw_wait_key[s] != shot_key) {
      arw_wait_key[s] = shot_key;
      arw_wait_t0[s] = wnow;
      did_any = 1;
      break;
     }
     if (wnow >= arw_wait_t0[s] && (wnow - arw_wait_t0[s]) < max_arw_wait) {
      did_any = 1;
      break;
     }
    }
   }
   arw_wait_key[s] = 0;
   if (!want_pro && !want_fs && !want_ls && !has_arw) {
    /* JPG-only shot (or 15s ARW timeout) with no Pro/FocusStack job enabled: advance HWM cleanly */
    hwm_dir[s] = dnum; hwm_file[s] = fnum;
    r5_uhdr_dedup_mark(&g_uhdr_dedup, s, shot_key);
    hdr_log((unsigned)drv, fls, "UHDR_SKIP_NO_ARW", jname, 0, &dnum, 1);
    did_any = 1;
    continue;
   }
   /* Stability gate: wait 350ms and verify BOTH .JPG and paired .ARW (whenever present on this slot)
    * have completely finished writing & no new shot arrived before touching DCIM/. */
   (void)slp(&stab_slp, 0);
   if (!r5_session_current() || LOAD(&g_exp_seq) != last_exp_seq) break;
   if (stat_size(stf, jpg_path, &jsz2) || jsz1 != jsz2) {
    did_any = 1;
    break;
   }
   if (has_arw) {
    if (stat_size(stf, arw_path, &asz2) || asz1 != asz2) {
     did_any = 1;
     break;
    }
   }

   /* Run fast Pro SD jobs (Phase 1 Lossless DCT Crop / Phase 3 Live Ghost & MEXP Blend) first */
   if (want_pro) {
    r5_pro_on_new_jpg(drv, dname, jname, jpg_path, has_arw, &io, pro_log_cb);
   }
   /* Feed Focus Stacking auto-collector (absorbs focus-bracketing bursts cleanly) */
   int fs_absorbed = 0;
   if (want_fs) {
    fs_absorbed = r5_stack_on_new_jpg(drv, dname, jname, jpg_path, &io,
                                      (uint32_t)now_ms_u(clk), pro_log_cb);
   }
   if (!mode || !has_arw || fs_absorbed) {
    hwm_dir[s] = dnum; hwm_file[s] = fnum;
    r5_uhdr_dedup_mark(&g_uhdr_dedup, s, shot_key);
    if (want_ls && !fs_absorbed) r5_localsend_notify_new_file(drv, jpg_path, jname, jsz2);
    if (mode && !has_arw && !fs_absorbed) hdr_log((unsigned)drv, fls, "UHDR_SKIP_NO_ARW", jname, 0, &dnum, 1);
    did_any = 1;
    break;
   }

   /* Prepare Ultra HDR output paths */
   uctx.require_uhdr = 1;
   char tmp_path[48], scr_path[48], dst_path[48];
   int hdr15 = (mode == 1u);
   int inplace = (mode == 5u);
   uint32_t cap_milli = (mode == 3u) ? 1500u : (mode == 4u) ? 3000u : 2000u;
   scr_path[0] = 0;
   if (inplace) {
    build_path3(tmp_path, drv, "DCIM", dname, "UHDRTMP0.TMP");
    copy_str(dst_path, jpg_path, sizeof(dst_path));
   } else {
    char udir[16]; build_path3(udir, drv, "UHDR", 0, 0);
    (void)r5_native_fsys_mkdir(udir);
    build_path3(tmp_path, drv, "UHDR", "UHDRTMP0.TMP", 0);
    build_path3(scr_path, drv, "UHDR", "UHDRTMP1.TMP", 0);
    build_path3(dst_path, drv, "UHDR", jname, 0);
   }

   STORE(&g_state, 1u);
   __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
   {
    uint32_t sv[4] = { mode, (uint32_t)(asz1 >> 10), (uint32_t)(jsz1 >> 10), (uint32_t)(unsigned char)drv };
    (void)hdr_log((unsigned)drv, fls, "UHDR_START", jname, 0, sv, 4);
   }

   r5_uhdr_stats stats;
   uint64_t t0 = now_ms_u(clk);
   int rc = hdr15
    ? r5_uhdr_process_hdr15(&io, arw_path, jpg_path, scr_path, tmp_path, &stats)
    : r5_uhdr_process(&io, arw_path, jpg_path, tmp_path, cap_milli, &stats);
   if (hdr15 && scr_path[0]) (void)r5_native_fsys_remove(scr_path);
   uint32_t elapsed = (uint32_t)(now_ms_u(clk) - t0);
   int rn_rc = 0, restore_rc = 0, kept_both = 0;

   int size_ok = hdr15 ? (stats.out_bytes >= 32768u && stats.gm_bytes > 512u) : (stats.out_bytes > jsz1);
   if (rc == R5_UHDR_OK && r5_session_current()) {
    if (size_ok) {
     uintptr_t p_rm = (uintptr_t)r5_native_fsys_remove;
     uintptr_t p_rn = (uintptr_t)r5_native_fsys_rename;
     __asm__ volatile("" : "+r"(p_rm), "+r"(p_rn));
     rc = r5_uhdr_commit_output(inplace, drv, dname, jname, tmp_path, dst_path,
                                (int (*)(const char *))p_rm,
                                (int (*)(const char *, const char *))p_rn,
                                &rn_rc, &restore_rc, &kept_both);
    } else {
     (void)r5_native_fsys_remove(tmp_path);
     rc = R5_UHDR_ERR_FORMAT;
    }
   } else {
    (void)r5_native_fsys_remove(tmp_path);
    if (rc == R5_UHDR_OK) rc = R5_UHDR_CANCELED;
   }

   if (rc == R5_UHDR_OK) {
    hwm_dir[s] = dnum; hwm_file[s] = fnum;
    r5_uhdr_dedup_mark(&g_uhdr_dedup, s, shot_key);
    r5_uhdr_badge_add(dnum, fnum);
    if (want_ls) r5_localsend_notify_new_file(drv, dst_path, jname, stats.out_bytes);
    STORE(&g_cfg_dirty, 1u);
    __atomic_fetch_add(&g_done_count, 1u, __ATOMIC_RELEASE);
    STORE(&g_state, 2u);
    uint32_t lv[6] = { mode, (uint32_t)stats.corr_milli, stats.headroom_milli,
                       stats.gm_bytes, stats.raw_comp, elapsed };
    (void)hdr_log((unsigned)drv, fls, "UHDR_OK", jname, 0, lv, 6);
   } else if (rc == R5_UHDR_CANCELED) {
    STORE(&g_state, 0u);
    uint32_t lv[2] = { mode, elapsed };
    (void)hdr_log((unsigned)drv, fls, "UHDR_CANCEL", jname, rc, lv, 2);
    /* Do NOT advance HWM on cancel so it retries after wake */
   } else {
    hwm_dir[s] = dnum; hwm_file[s] = fnum;
    r5_uhdr_dedup_mark(&g_uhdr_dedup, s, shot_key);
    if (rc == R5_UHDR_ALREADY_HDR) {
     r5_uhdr_badge_add(dnum, fnum);
     STORE(&g_cfg_dirty, 1u);
    }
    STORE(&g_state, rc == R5_UHDR_ALREADY_HDR ? 2u : 3u);
    uint32_t lv[6] = { mode, (uint32_t)stats.corr_milli, stats.raw_comp,
                       (uint32_t)rn_rc, (uint32_t)restore_rc, elapsed };
    const char *etag = kept_both ? "UHDR_ERR_KEEP"
                     : (rn_rc ? "UHDR_ERR_REN" : (rc > 0 ? "UHDR_SKIP" : "UHDR_ERR"));
    (void)hdr_log((unsigned)drv, fls, etag, jname, rc, lv, 6);
   }
   __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
   did_any = 1;
   break; /* Re-check exposures before next file in a burst */
  }
  {
   uint64_t end_now = now_ms_u(clk);
   uint64_t flush_win = want_ps ? 20000u : 8000u;
   int wait_sd_flush = (end_now >= last_exp_ms) && ((end_now - last_exp_ms) < flush_win);
   if (!did_any && !wait_sd_flush && LOAD(&g_exp_seq) == last_exp_seq &&
       !r5_stack_collecting_active((uint32_t)end_now)) {
    pending = 0;
   }
  }
  {
   uint32_t wait_ms = pending ? 500u : (r5_pro_spot_enabled() ? 200u : 1000u);
   r5_futex_wait_word(&g_uhdr_wake_seq, wseq, wait_ms, (int (*)(const void *, void *))slp);
  }
 }
 return 0;
}

void r5_uhdr_boot(void) {
 if (!LOAD(&g_boot_done)) {
  uint32_t m = 0;
  if (!uhdr_cfg_io(0, &m)) STORE(&g_mode, m);
#if defined(R5_MODULAR_BUILD) && !R5_FEAT_ULTRA_HDR
  STORE(&g_mode, 0u);
#endif
  STORE(&g_boot_done, 1u);
  __atomic_fetch_add(&g_revision, 1u, __ATOMIC_RELEASE);
 }
 uint32_t zero = 0;
 if (!CAS(&g_thread_started, &zero, 1u)) return;

 int (*attr_init)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_init");
 int (*attr_detach)(void *, int) = (void *)r5_stage411_dlsym(0, "pthread_attr_setdetachstate");
 int (*attr_stack)(void *, size_t) = (void *)r5_stage411_dlsym(0, "pthread_attr_setstacksize");
 int (*create)(uintptr_t *, const void *, void *(*)(void *), void *) = (void *)r5_stage411_dlsym(0, "pthread_create");
 int (*attr_destroy)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_destroy");
 if (!attr_init || !attr_detach || !attr_stack || !create || !attr_destroy) return;

 uint64_t attr[8] = {0};
 uintptr_t tid = 0;
 if (!attr_init(attr)) {
  if (!attr_detach(attr, 1) && !attr_stack(attr, 262144u)) {
   (void)create(&tid, attr, r5_uhdr_thread_main, 0);
  }
  (void)attr_destroy(attr);
 }
}

#endif /* !R5_UHDR_HOST_TEST */
