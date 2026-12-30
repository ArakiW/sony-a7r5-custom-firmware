/* 4.48 Pro Tools Suite Runtime:
 *  - Phase 1 (MID 0x63c): Rangefinder Bright-Line Frame + Lossless JPEG DCT Crop (CROP/)
 *  - Phase 2 (MID 0x63d): Panasonic-style Spot Luminance IRE% + Gray-Card Kelvin/AB/GM HUD
 *  - Phase 3 (MID 0x63e): Canon-style 50% Semi-Transparent LiveView Ghost + 2-Shot MEXP Blend (MEXP/)
 * Pure freestanding C11, -mgeneral-regs-only (zero FP registers), zero external libraries. */
#include "r5_pro_tools.h"
#include "r5_lenswb_proto.h"

#ifndef R5_PRO_HOST_TEST
#include "r5_uhdr_runtime.h"
#include "r5_video_burst.h"
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern int r5_osal_alloc(uint32_t, void **, uint32_t, uint32_t);
extern int r5_osal_send(uint32_t, void *);
extern int r5_osal_free(uint32_t, void *);
extern void r5_osal_set_src(void *, uint32_t);
extern uint32_t r5_osal_msg_size(const void *);
extern int r5_native_fsys_open(const char *, uint32_t, uint64_t *);
extern int r5_native_fsys_read(uint64_t, void *, uint64_t, uint64_t *);
extern int r5_native_fsys_close(uint64_t);
extern int r5_native_fsys_mkdir(const char *);
extern int r5_native_fsys_remove(const char *);
extern int r5_native_fsys_rename(const char *, const char *);
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void r5_native_menu_insert(void *, const void *, const void *);
extern void r5_native_row_insert(void *, const void *, const void *);
extern void r5_ui_get_diag(uint32_t out[6]);
extern const volatile uint32_t r5_pro_native_081b_val;
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)

#define PRO_CFG_FILE    "PROTOOLS.BIN"
#define PRO_CFG_PENDING "PROTOOLS.NEW"
#define PRO_CFG_MAGIC   0x54503552u /* "R5PT" */
#define PRO_CFG_VER_V1  1u
#define PRO_CFG_VER     2u
#define PRO_CFG_SIZE    24u

#define CP_QUEUE_ID     0x90030001u
#define AP_SRC_ID       0x80020002u

/* Pure-integer Q8 log2(x) for x >= 1 (256 = 1.0 stop, max error < 0.008 stops, zero FP!) */
static int32_t ilog2_q8(uint32_t x) {
 static const uint8_t frac_lut[17] = {
  0, 22, 43, 64, 83, 102, 119, 136, 152, 168, 183, 197, 211, 224, 237, 249, 255
 };
 if (x <= 1u) return 0;
 uint32_t msb = 31u - (uint32_t)__builtin_clz(x);
 uint32_t rem = (msb >= 4u) ? ((x >> (msb - 4u)) & 0xfu) : ((x << (4u - msb)) & 0xfu);
 uint32_t sub = (msb >= 8u) ? ((x >> (msb - 8u)) & 0xfu) : 0u;
 uint32_t f0 = frac_lut[rem], f1 = frac_lut[rem + 1u];
 uint32_t frac = f0 + (((f1 - f0) * sub + 8u) >> 4);
 return (int32_t)((msb << 8) + frac);
}

static char *append_uint(char *p, uint32_t v) {
 char tmp[12];
 unsigned n = 0;
 do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v && n < 12u);
 while (n) *p++ = tmp[--n];
 return p;
}

/* Pure, host-testable Spot IRE + IMX455 Gray-Card Kelvin & A/B + G/M computation */
void r5_pro_compute_spot_hud(uint8_t mode, uint8_t ire, uint8_t flags, uint8_t phase,
                             const uint16_t c[4], const uint16_t wb[3],
                             struct r5_pro_spot_snap *out) {
 if (!out) return;
 if (ire > 100u) ire = 100u;
 out->mode = mode;
 out->valid = (flags & 1u) ? 1u : 0u;
 out->ire = ire;
 out->kelvin = 0u;
 out->ab_steps = 0;
 out->gm_steps = 0;

 char *p = out->hud;
 p = append_uint(p, ire);
 *p++ = '%';

 if (mode == 2u) {
  /* Map 4cmap 2x2 Bayer corners to (R, G, B) according to phase (0=RGGB default) */
  uint32_t r_raw, g_raw, b_raw;
  uint32_t ph = phase & 3u;
  if (ph == 0u) {        /* RGGB: c0=R, c1=Gr, c2=Gb, c3=B */
   r_raw = c[0]; g_raw = ((uint32_t)c[1] + c[2] + 1u) >> 1; b_raw = c[3];
  } else if (ph == 1u) { /* GRBG: c0=Gr, c1=R, c2=B, c3=Gb */
   r_raw = c[1]; g_raw = ((uint32_t)c[0] + c[3] + 1u) >> 1; b_raw = c[2];
  } else if (ph == 2u) { /* GBRG: c0=Gb, c1=B, c2=R, c3=Gr */
   r_raw = c[2]; g_raw = ((uint32_t)c[0] + c[3] + 1u) >> 1; b_raw = c[1];
  } else {               /* BGGR: c0=B, c1=Gb, c2=Gr, c3=R */
   r_raw = c[3]; g_raw = ((uint32_t)c[1] + c[2] + 1u) >> 1; b_raw = c[0];
  }
  /* msaout hardware RGB sums are already black-level subtracted by OPD hardware */
  *p++ = ' ';
  if ((flags & 2u) && r_raw >= 16u && g_raw >= 16u && b_raw >= 16u &&
      r_raw <= 4095u && g_raw <= 4095u && b_raw <= 4095u) {
   /* Scene illuminant Kelvin from IMX455 Planck linear mired model calibrated
    * against real A7R V CP WB gains (5500K: wbR/wbB ~ 1.71, 3200K: wbR/wbB ~ 0.48):
    * mired = 238 + 72 * log2(R_raw / B_raw) */
   int32_t log_rb_q8 = ilog2_q8(r_raw) - ilog2_q8(b_raw);
   int32_t mired = 238 + ((log_rb_q8 * 72) / 256);
   if (mired < 101) mired = 101;
   if (mired > 400) mired = 400;
   uint32_t k = (uint32_t)(1000000 / mired);
   k = ((k + 50u) / 100u) * 100u;
   if (k < 2500u) k = 2500u;
   if (k > 9900u) k = 9900u;
   out->kelvin = (uint16_t)k;
   p = append_uint(p, k);
   *p++ = 'K';

   /* Relative gray-card shift vs active CP WB gains (wb_blk Q12: 0x1000 = 1.0) */
   if (flags & 4u) {
    uint32_t wr = wb[0] ? wb[0] : 0x1000u;
    uint32_t wg = wb[1] ? wb[1] : 0x1000u;
    uint32_t wb_g = wb[2] ? wb[2] : 0x1000u;
    uint32_t rw = (r_raw * wr) >> 6;
    uint32_t gw = (g_raw * wg) >> 6;
    uint32_t bw = (b_raw * wb_g) >> 6;
    if (rw >= 2u && gw >= 2u && bw >= 2u) {
     int32_t lr = ilog2_q8(rw), lg = ilog2_q8(gw), lb = ilog2_q8(bw);
     int32_t dab_q8 = lr - lb;                  /* >0: spot is warm (A), <0: cool (B) */
     int32_t dgm_q8 = lg - ((lr + lb) / 2);     /* >0: spot is green (G), <0: magenta (M) */
     int32_t ab = (dab_q8 >= 0) ? ((dab_q8 + 7) / 14) : -((-dab_q8 + 7) / 14);
     int32_t gm = (dgm_q8 >= 0) ? ((dgm_q8 + 5) / 10) : -((-dgm_q8 + 5) / 10);
     if (ab > 7) ab = 7; else if (ab < -7) ab = -7;
     if (gm > 7) gm = 7; else if (gm < -7) gm = -7;
     out->ab_steps = (int8_t)ab;
     out->gm_steps = (int8_t)gm;
     *p++ = ' '; *p++ = '(';
     if (ab == 0 && gm == 0) {
      *p++ = 'O'; *p++ = 'K';
     } else {
      if (ab != 0) {
       *p++ = (ab > 0) ? 'A' : 'B';
       *p++ = (char)('0' + (ab > 0 ? ab : -ab));
       if (gm != 0) *p++ = ' ';
      }
      if (gm != 0) {
       *p++ = (gm > 0) ? 'G' : 'M';
       *p++ = (char)('0' + (gm > 0 ? gm : -gm));
      }
     }
     *p++ = ')';
    }
   }
  } else {
   *p++ = '-'; *p++ = '-'; *p++ = '-'; *p++ = 'K';
  }
 }
 *p = 0;
}

/* ---------------- Pure File-Copy & Atomic MEXP Commit Helpers (Host-Testable) ---------------- */
static void build_prefixed_name_pro(char *dst, const char *prefix, const char *fname, unsigned max_len) {
 unsigned i = 0;
 while (prefix && *prefix && i + 1u < max_len) dst[i++] = *prefix++;
 while (fname && *fname && i + 1u < max_len) dst[i++] = *fname++;
 dst[i] = 0;
}

static void build_path3_pro_any(char *dst, char drv, const char *a, const char *b, const char *c) {
 char *p = dst;
 *p++ = drv; *p++ = ':'; *p++ = '/';
 while (a && *a) *p++ = *a++;
 if (b && *b) { *p++ = '/'; while (*b) *p++ = *b++; }
 if (c && *c) { *p++ = '/'; while (*c) *p++ = *c++; }
 *p = 0;
}

int r5_pro_copy_file_io(const r5_uhdr_io *io, const char *src_path, const char *dst_path) {
 if (!io || !src_path || !dst_path) return -1;
 uint64_t fin = 0, fout = 0;
 uint32_t bsz = 524288u; /* 512 KiB burst buffer: 8x fewer SD syscalls on 48 MB Extra Fine JPGs */
 uint8_t *buf = (uint8_t *)io->alloc(io->ctx, bsz);
 if (!buf) { bsz = 65536u; buf = (uint8_t *)io->alloc(io->ctx, bsz); }
 if (!buf) return -1;
 int rc = -1;
 if (!io->open_ro(io->ctx, src_path, &fin)) {
  if (!io->open_wo(io->ctx, dst_path, &fout)) {
   rc = 0;
   for (;;) {
    uint64_t got = 0;
    if (io->read(io->ctx, fin, buf, bsz, &got)) { rc = -1; break; }
    if (!got) break;
    if (io->write(io->ctx, fout, buf, got)) { rc = -1; break; }
   }
   int flush_rc = (!rc && io->flush) ? io->flush(io->ctx, fout) : 0;
   int close_out_rc = io->close(io->ctx, fout);
   if (flush_rc != 0 || close_out_rc != 0) rc = -1;
  }
  (void)io->close(io->ctx, fin);
 }
 io->free(io->ctx, buf);
 return rc;
}

int r5_pro_mexp_commit_shot2(char drv, const char *dname, const char *jname,
                             const char *jpg_path, int has_arw,
                             const char *p_swp, const char *dst_path,
                             const r5_uhdr_io *io,
                             int (*rm_fn)(const char *),
                             int (*rn_fn)(const char *, const char *),
                             uint32_t *out_album_ok, int *out_bak_warn, int *out_kept_both) {
 if (out_album_ok) *out_album_ok = 0u;
 if (out_bak_warn) *out_bak_warn = 0;
 if (out_kept_both) *out_kept_both = 0;
 if (!io || !rm_fn || !rn_fn || !p_swp) return R5_UHDR_ERR_IO;

 int can_album = (dname && dname[0] && jname && jname[0] && jpg_path && jpg_path[0]);
 if (!can_album) {
  if (!dst_path) { (void)rm_fn(p_swp); return R5_UHDR_OK; }
  (void)rm_fn(dst_path);
  if (rn_fn(p_swp, jname ? jname : "MEXP.JPG") != 0) {
   (void)rm_fn(p_swp);
   return R5_UHDR_ERR_IO;
  }
  return R5_UHDR_OK;
 }

 /* Non-colliding per-photo backup name in DCIM so failed archives are NEVER clobbered by next MEXP! */
 char bak_name[32], p_tmpbak[64];
 build_prefixed_name_pro(bak_name, "_MB0_", jname, sizeof(bak_name));
 build_path3_pro_any(p_tmpbak, drv, "DCIM", dname, bak_name);
 int bak_rc = rn_fn(jpg_path, bak_name);
 if (bak_rc != 0) {
  build_prefixed_name_pro(bak_name, "_MB1_", jname, sizeof(bak_name));
  build_path3_pro_any(p_tmpbak, drv, "DCIM", dname, bak_name);
  bak_rc = rn_fn(jpg_path, bak_name);
 }
 if (bak_rc == 0) {
  if (rn_fn(p_swp, jname) == 0) {
   if (out_album_ok) *out_album_ok = 1u;
   if (has_arw) {
    /* RAW+JPG: drop temporary JPG backup IMMEDIATELY (<2ms in DCIM/); both lossless .ARWs stay intact. */
    (void)rm_fn(p_tmpbak);
    if (dst_path) (void)r5_pro_copy_file_io(io, jpg_path, dst_path);
   } else {
    /* Album playback is live; archive blended copy if caller did not pre-archive into MEXP/. */
    if (dst_path) (void)r5_pro_copy_file_io(io, jpg_path, dst_path);
    /* JPG-only: archive Shot #2 original in MEXP/ORIG_<jname>; keep DCIM/_MB0_<jname> if archive fails! */
    char fn_bak[32], p_bak[64];
    build_prefixed_name_pro(fn_bak, "ORIG_", jname, sizeof(fn_bak));
    build_path3_pro_any(p_bak, drv, "MEXP", fn_bak, 0);
    if (r5_pro_copy_file_io(io, p_tmpbak, p_bak) == 0) {
     (void)rm_fn(p_tmpbak);
    } else {
     if (out_bak_warn) *out_bak_warn = 1;
     return R5_UHDR_ERR_IO;
    }
   }
   return R5_UHDR_OK;
  }
  /* Swap failed: try restoring Shot #2 original from p_tmpbak -> jname */
  if (rn_fn(p_tmpbak, jname) == 0) {
   (void)rm_fn(p_swp);
  } else {
   /* Restore also failed: preserve BOTH p_tmpbak and p_swp for recovery! */
   if (out_kept_both) *out_kept_both = 1;
  }
  return R5_UHDR_ERR_IO;
 }

 /* Same-dir rename unavailable: fallback archive blended copy directly into MEXP/ (if not already saved) */
 int cp_rc = dst_path ? r5_pro_copy_file_io(io, p_swp, dst_path) : 0;
 (void)rm_fn(p_swp);
 return (cp_rc == 0) ? R5_UHDR_OK : R5_UHDR_ERR_IO;
}

#ifndef R5_PRO_HOST_TEST

static uint32_t p_get32(const uint8_t *p) {
 return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t p_get16(const uint8_t *p) {
 return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}
static void p_put32(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t p_crc32(const uint8_t *p, size_t n) {
 uint32_t c = ~0u;
 for (size_t i = 0; i < n; i++) {
  c ^= p[i];
  for (unsigned b = 0; b < 8; b++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
 }
 return ~c;
}
static uint32_t p_fnv1a(const uint8_t *p, uint32_t n, uint32_t skip_chk) {
 uint32_t h = 2166136261u;
 for (uint32_t i = 0; i < n; i++) {
  uint8_t b = (skip_chk && i >= 12u && i < 16u) ? 0u : p[i];
  h ^= b;
  h *= 16777619u;
 }
 return h;
}

/* ---------------- Persistent & Live State ---------------- */
static uint32_t g_rf_mode;      /* 0..12 */
static uint32_t g_spot_mode;    /* 0..2 */
static uint32_t g_mexp_mode;    /* 0..5 */
static uint32_t g_spot_phase;   /* 0=RGGB default (overridable via R5SPOT.CFG) */
static uint32_t g_cfg_dirty;
static uint32_t g_boot_done;
static uint32_t g_overlay_rev;  /* Bumped on any mode, spot reading, or ghost texture update */

static uint32_t g_rf_rev, g_rf_gui_rev;
static uint32_t g_spot_rev, g_spot_gui_rev;
static uint32_t g_mexp_rev, g_mexp_gui_rev;

/* Spot telemetry (lock-free seqlock between inbound thread and GUI thread) */
static uint32_t g_spot_seqlock;
static struct r5_pro_spot_snap g_spot_live;
static uint32_t g_spot_rx_cnt;
static uint32_t g_spot_diag_logged;
static uint32_t g_ui_diag_logged;
static uint32_t g_ui_diag_ticks;
static uint32_t g_vidb_diag_logged;
static uint32_t g_vidb_diag_ticks;
static uint32_t g_cp_wfm_diag;
static uint32_t g_cp_gate_epoch;
static uint32_t g_cp_gate_sent; /* 0 = unsent, else 0x80 | (wfm_on ? 1 : 0) | (spot_on ? 2 : 0) */
static uint16_t g_spot_raw_c[4];
static uint16_t g_spot_raw_wb[3];
static uint8_t  g_spot_raw_ire;
static uint8_t  g_spot_raw_flg;

/* Phase 3 Double Exposure Shot #1 state + heap RGBA4444 texture (seqlock) */
static uint32_t g_mexp_has_shot1;
static uint32_t g_mexp_ghost_visible; /* Cleared instantly on Shot #2 shutter release (0ms lag!) */
static uint32_t g_mexp_tex_seqlock;
static uint32_t g_mexp_tex_seq;
static uint16_t *g_mexp_tex_ptr; /* Allocated on heap (600 KiB) only when Shot #1 armed */
static char g_mexp_shot1_path[64];
static char g_mexp_shot1_drv;
static char g_mexp_shot1_jname[16];
static char g_mexp_last_done_drv;
static char g_mexp_last_done_jname[16];

static int str_eq_pro(const char *a, const char *b) {
 if (!a || !b) return 0;
 while (*a && *b && *a == *b) { a++; b++; }
 return *a == *b;
}

static void copy_str_s(char *dst, const char *src, unsigned max_len) {
 unsigned i = 0;
 while (i + 1u < max_len && src[i]) { dst[i] = src[i]; i++; }
 dst[i] = 0;
}
static void build_path3_s(char *dst, char drv, const char *a, const char *b, const char *c) {
 build_path3_pro_any(dst, drv, a, b, c);
}

static void mexp_clear_shot1_state(void) {
 STORE(&g_mexp_has_shot1, 0u);
 STORE(&g_mexp_ghost_visible, 0u);
 g_mexp_shot1_drv = 0;
 g_mexp_shot1_jname[0] = 0;
 __atomic_fetch_add(&g_mexp_tex_seq, 1u, __ATOMIC_RELEASE);
 __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
}

void r5_pro_on_exposure(void) {
 /* Hide Shot #1 live ghost & ME 1/2 pill immediately on Shot #2 shutter click (before SD flush finishes) */
 if (LOAD(&g_mexp_mode) != 0u && LOAD(&g_mexp_has_shot1) != 0u && LOAD(&g_mexp_ghost_visible) != 0u) {
  STORE(&g_mexp_ghost_visible, 0u);
  __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 }
}

/* ---------------- Native Menus (0x63c, 0x63d, 0x63e) ---------------- */
struct pro_pair { uint64_t key; const void *pointer; };
unsigned char r5_rf_menu_descriptor[0xc0]   __attribute__((aligned(8)));
unsigned char r5_spot_menu_descriptor[0xc0] __attribute__((aligned(8)));
unsigned char r5_mexp_menu_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char g_rf_rows[R5_RF_ROW_COUNT][0x80]     __attribute__((aligned(8)));
static unsigned char g_spot_rows[R5_SPOT_ROW_COUNT][0x80] __attribute__((aligned(8)));
static unsigned char g_mexp_rows[R5_MEXP_ROW_COUNT][0x80] __attribute__((aligned(8)));
static struct pro_pair g_menu_pairs[3];
static struct pro_pair g_rf_row_pairs[R5_RF_ROW_COUNT];
static struct pro_pair g_spot_row_pairs[R5_SPOT_ROW_COUNT];
static struct pro_pair g_mexp_row_pairs[R5_MEXP_ROW_COUNT];
static unsigned g_menus_init;

static void bcopy_u8(unsigned char *d, const unsigned char *s, unsigned n) { while (n--) *d++ = *s++; }
static void put32_d(unsigned char *d, unsigned off, uint32_t v) {
 for (unsigned i = 0; i < 4; i++) d[off + i] = (unsigned char)(v >> (8 * i));
}
static void putptr_d(unsigned char *d, unsigned off, const void *v) {
 uintptr_t x = (uintptr_t)v;
 for (unsigned i = 0; i < sizeof x; i++) d[off + i] = (unsigned char)(x >> (8 * i));
}
static unsigned ret_yes(void) { return 1u; }
static unsigned ret_no(void)  { return 0u; }

struct rf_mode_spec {
 uint16_t scale_milli;
 uint8_t  dark_mask;
 uint8_t  save_crop;
 uint8_t  downgrade_mode;
};
/* Ver. 4.38: 7-stop adjustable focal-length crop range (1.15x .. 2.5x, 46MP .. 10MP) */
static const struct rf_mode_spec k_rf_specs[R5_RF_ROW_COUNT] = {
 {    0u, 0u, 0u,  0u }, /*  0: 关闭 */
 { 1150u, 0u, 0u,  1u }, /*  1: 1.15x 亮线 (~46MP) */
 { 1150u, 0u, 1u,  1u }, /*  2: 1.15x 亮线+无损46MP */
 { 1250u, 0u, 0u,  3u }, /*  3: 1.25x 亮线 */
 { 1250u, 1u, 0u,  4u }, /*  4: 1.25x 暗边 */
 { 1250u, 0u, 1u,  3u }, /*  5: 1.25x 亮线+无损38MP */
 { 1250u, 1u, 1u,  4u }, /*  6: 1.25x 暗边+无损38MP */
 { 1350u, 0u, 0u,  7u }, /*  7: 1.35x 亮线 (~33MP) */
 { 1350u, 0u, 1u,  7u }, /*  8: 1.35x 亮线+无损33MP */
 { 1500u, 0u, 0u,  9u }, /*  9: 1.5x APS-C 亮线 */
 { 1500u, 1u, 0u, 10u }, /* 10: 1.5x APS-C 暗边 */
 { 1500u, 0u, 1u,  9u }, /* 11: 1.5x 亮线+无损26MP */
 { 1500u, 1u, 1u, 10u }, /* 12: 1.5x 暗边+无损26MP */
 { 1750u, 0u, 0u, 13u }, /* 13: 1.75x 亮线 (~20MP) */
 { 1750u, 0u, 1u, 13u }, /* 14: 1.75x 亮线+无损20MP */
 { 2000u, 0u, 0u, 15u }, /* 15: 2.0x 亮线 */
 { 2000u, 1u, 0u, 16u }, /* 16: 2.0x 暗边 */
 { 2000u, 0u, 1u, 15u }, /* 17: 2.0x 亮线+无损15MP */
 { 2000u, 1u, 1u, 16u }, /* 18: 2.0x 暗边+无损15MP */
 { 2500u, 0u, 0u, 19u }, /* 19: 2.5x 亮线 (~10MP) */
 { 2500u, 0u, 1u, 19u }, /* 20: 2.5x 亮线+无损10MP */
};
static const uint8_t k_rf_v1_migrate[13] = {
 0u, 9u, 10u, 11u, 12u, 3u, 4u, 5u, 6u, 15u, 16u, 17u, 18u
};

static unsigned rf_selected(void) { uint32_t m = LOAD(&g_rf_mode); return m < R5_RF_ROW_COUNT ? m : 0u; }
static int rf_row_is_crop(unsigned n) { return n < R5_RF_ROW_COUNT && k_rf_specs[n].save_crop != 0u; }
static int rf_commit(unsigned raw) {
 unsigned n = (raw - R5_RF_ROW_FIRST < R5_RF_ROW_COUNT) ? (raw - R5_RF_ROW_FIRST) : raw;
 if (n >= R5_RF_ROW_COUNT) return -1;
 if (rf_row_is_crop(n) && !r5_rf_crop_row_allowed()) return -1;
 STORE(&g_rf_mode, n);
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_rf_rev, 1u, __ATOMIC_RELEASE);
 __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 if (rf_row_is_crop(n)) {
  r5_uhdr_force_off();
  r5_pro_force_mexp_off();
  r5_stack_force_fstack_off();
  r5_stack_force_pxshift_off();
  r5_vidbst_force_burst_off();
 }
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}

static unsigned spot_selected(void) { uint32_t m = LOAD(&g_spot_mode); return m < R5_SPOT_ROW_COUNT ? m : 0u; }
static int spot_commit(unsigned raw) {
 unsigned n = (raw - R5_SPOT_ROW_FIRST < R5_SPOT_ROW_COUNT) ? (raw - R5_SPOT_ROW_FIRST) : raw;
 if (n >= R5_SPOT_ROW_COUNT) return -1;
 STORE(&g_spot_mode, n);
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_spot_rev, 1u, __ATOMIC_RELEASE);
 __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}

void r5_pro_force_mexp_off(void) {
 if (LOAD(&g_mexp_mode) != 0u) {
  STORE(&g_mexp_mode, 0u);
  mexp_clear_shot1_state();
  g_mexp_last_done_drv = 0;
  g_mexp_last_done_jname[0] = 0;
  STORE(&g_cfg_dirty, 1u);
  __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 }
}
void r5_pro_force_rf_crop_off(void) {
 uint32_t m = LOAD(&g_rf_mode);
 if (rf_row_is_crop(m)) {
  /* Downgrade "+无损裁切" to matching frame-only bright-line / dark-mask row */
  STORE(&g_rf_mode, (uint32_t)k_rf_specs[m].downgrade_mode);
  STORE(&g_cfg_dirty, 1u);
  __atomic_fetch_add(&g_rf_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 }
}

static unsigned mexp_selected(void) {
 if (r5_mexp_menu_blocked()) return 0u;
 uint32_t m = LOAD(&g_mexp_mode); return m < R5_MEXP_ROW_COUNT ? m : 0u;
}
static int mexp_commit(unsigned raw) {
 unsigned n = (raw - R5_MEXP_ROW_FIRST < R5_MEXP_ROW_COUNT) ? (raw - R5_MEXP_ROW_FIRST) : raw;
 if (n >= R5_MEXP_ROW_COUNT || r5_mexp_menu_blocked()) return -1;
 STORE(&g_mexp_mode, n);
 if (n == 0u) {
  mexp_clear_shot1_state();
  g_mexp_last_done_drv = 0;
  g_mexp_last_done_jname[0] = 0;
 }
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);
 __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 if (n != 0u) {
  r5_uhdr_force_off();
  r5_pro_force_rf_crop_off();
  r5_stack_force_fstack_off();
  r5_stack_force_pxshift_off();
  r5_vidbst_force_burst_off();
 }
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}

static void init_one_menu(unsigned char *d, unsigned char (*rows)[0x80], struct pro_pair *rpairs,
                          struct pro_pair *mpair, uint32_t mid, uint32_t row_first, uint32_t row_cnt,
                          uint32_t title_res, uint32_t name_res, uint32_t help_res, uint32_t icon_id,
                          const void *fn_sel, const void *fn_com, const void *fn_blk) {
 bcopy_u8(d, r5_native_menu_template, 0xc0);
 put32_d(d, 0, title_res);
 put32_d(d, 4, ~0u); put32_d(d, 8, ~0u);
 put32_d(d, 0x0c, help_res); put32_d(d, 0x10, ~0u);
 put32_d(d, 0x18, 0x20000001u); put32_d(d, 0x1c, 0x20000001u);
 put32_d(d, 0x20, 0x2edu); put32_d(d, 0x24, 0xd4u);
 put32_d(d, 0x54, row_cnt);
 putptr_d(d, 0x58, rows);
 put32_d(d, 0x60, icon_id);
 put32_d(d, 0x64, 0x39fcu);
 putptr_d(d, 0x70, (const void *)ret_yes);
 putptr_d(d, 0x78, fn_sel);
 putptr_d(d, 0x80, fn_com);
 putptr_d(d, 0x88, fn_com);
 putptr_d(d, 0x90, 0); putptr_d(d, 0x98, 0); putptr_d(d, 0xa0, 0);
 putptr_d(d, 0xa8, fn_blk);
 putptr_d(d, 0xb0, 0);
 for (unsigned n = 0; n < row_cnt; n++) {
  unsigned char *r = rows[n];
  bcopy_u8(r, r5_native_row_template, 0x80);
  put32_d(r, 0, row_first + n);
  put32_d(r, 4, row_first + n);
  put32_d(r, 8, name_res + n);
  put32_d(r, 0x0c, ~0u);
  put32_d(r, 0x10, help_res);
  put32_d(r, 0x14, ~0u);
  put32_d(r, 0x18, 0x4cfu);
  put32_d(r, 0x20, ~0u); put32_d(r, 0x24, ~0u); put32_d(r, 0x28, ~0u); put32_d(r, 0x2c, ~0u);
  put32_d(r, 0x34, n);
  put32_d(r, 0x38, 0x39fcu);
  r[0x6c] = 0x36; r[0x6d] = 0; r[0x6e] = 0x36; r[0x6f] = 0;
  r[0x74] = 0x86; r[0x75] = 0x10; r[0x76] = 0x12; r[0x77] = 0;
  r[0x78] = 0x4f; r[0x79] = 0; put32_d(r, 0x7c, 0);
  rpairs[n].key = row_first + n;
  rpairs[n].pointer = r;
 }
 mpair->key = mid;
 mpair->pointer = d;
}

static void pro_menus_init(void) {
 if (LOAD(&g_menus_init)) return;
 init_one_menu(r5_rf_menu_descriptor, g_rf_rows, g_rf_row_pairs, &g_menu_pairs[0],
               R5_RF_MENU_ID, R5_RF_ROW_FIRST, R5_RF_ROW_COUNT,
               R5_RF_TITLE_RESOURCE, R5_RF_NAME_RESOURCE, R5_RF_HELP_RESOURCE, 0x02001e73u,
               (const void *)rf_selected, (const void *)rf_commit, (const void *)ret_no);
 init_one_menu(r5_spot_menu_descriptor, g_spot_rows, g_spot_row_pairs, &g_menu_pairs[1],
               R5_SPOT_MENU_ID, R5_SPOT_ROW_FIRST, R5_SPOT_ROW_COUNT,
               R5_SPOT_TITLE_RESOURCE, R5_SPOT_NAME_RESOURCE, R5_SPOT_HELP_RESOURCE, 0x02001e76u,
               (const void *)spot_selected, (const void *)spot_commit, (const void *)ret_no);
 init_one_menu(r5_mexp_menu_descriptor, g_mexp_rows, g_mexp_row_pairs, &g_menu_pairs[2],
               R5_MEXP_MENU_ID, R5_MEXP_ROW_FIRST, R5_MEXP_ROW_COUNT,
               R5_MEXP_TITLE_RESOURCE, R5_MEXP_NAME_RESOURCE, R5_MEXP_HELP_RESOURCE, 0x02001e72u,
               (const void *)mexp_selected, (const void *)mexp_commit, (const void *)r5_mexp_menu_blocked);
 STORE(&g_menus_init, 1u);
}

void r5_pro_menu_register_extra(void *m) {
 pro_menus_init();
 r5_native_menu_insert(m, g_menu_pairs, g_menu_pairs + 3);
}
void r5_pro_rows_register_extra(void *m) {
 pro_menus_init();
 r5_native_row_insert(m, g_rf_row_pairs, g_rf_row_pairs + R5_RF_ROW_COUNT);
 r5_native_row_insert(m, g_spot_row_pairs, g_spot_row_pairs + R5_SPOT_ROW_COUNT);
 r5_native_row_insert(m, g_mexp_row_pairs, g_mexp_row_pairs + R5_MEXP_ROW_COUNT);
}
unsigned r5_pro_menu_row_available(unsigned id) {
 if (id - R5_RF_ROW_FIRST < R5_RF_ROW_COUNT) {
  unsigned n = id - R5_RF_ROW_FIRST;
  if (rf_row_is_crop(n)) return r5_rf_crop_row_allowed() ? 1u : 0u;
  return 1u;
 }
 if (id - R5_SPOT_ROW_FIRST < R5_SPOT_ROW_COUNT) return 1u;
 if (id - R5_MEXP_ROW_FIRST < R5_MEXP_ROW_COUNT) return !r5_mexp_menu_blocked();
 return 0u;
}
unsigned r5_pro_rf_gui_changed(void) {
 unsigned r = LOAD(&g_rf_rev); if (r == g_rf_gui_rev) return 0u; g_rf_gui_rev = r; return 1u;
}
unsigned r5_pro_spot_gui_changed(void) {
 unsigned r = LOAD(&g_spot_rev); if (r == g_spot_gui_rev) return 0u; g_spot_gui_rev = r; return 1u;
}
unsigned r5_pro_mexp_gui_changed(void) {
 unsigned r = LOAD(&g_mexp_rev); if (r == g_mexp_gui_rev) return 0u; g_mexp_gui_rev = r; return 1u;
}

const char *r5_pro_menu_text(unsigned id) {
 /* Phase 1: 旁轴亮线模式 (Ver. 4.38: 1.15x ~ 2.5x 7档可调焦距裁切范围) */
 if (id == R5_RF_TITLE_RESOURCE) return "旁轴亮线/焦距裁切";
 if (id >= R5_RF_NAME_RESOURCE && id < R5_RF_NAME_RESOURCE + R5_RF_ROW_COUNT) {
  switch (id - R5_RF_NAME_RESOURCE) {
   case 0:  return "关闭";
   case 1:  return "1.15x 亮线 (~46MP)";
   case 2:  return "1.15x 亮线+无损46MP";
   case 3:  return "1.25x 亮线 (~38MP)";
   case 4:  return "1.25x 暗边 (~38MP)";
   case 5:  return "1.25x 亮线+无损38MP";
   case 6:  return "1.25x 暗边+无损38MP";
   case 7:  return "1.35x 亮线 (~33MP)";
   case 8:  return "1.35x 亮线+无损33MP";
   case 9:  return "1.5x APS-C 亮线";
   case 10: return "1.5x APS-C 暗边";
   case 11: return "1.5x 亮线+无损26MP";
   case 12: return "1.5x 暗边+无损26MP";
   case 13: return "1.75x 亮线 (~20MP)";
   case 14: return "1.75x 亮线+无损20MP";
   case 15: return "2.0x 亮线 (~15MP)";
   case 16: return "2.0x 暗边 (~15MP)";
   case 17: return "2.0x 亮线+无损15MP";
   case 18: return "2.0x 暗边+无损15MP";
   case 19: return "2.5x 亮线 (~10MP)";
   default: return "2.5x 亮线+无损10MP";
  }
 }
 if (id == R5_RF_HELP_RESOURCE) {
  if (!r5_rf_crop_row_allowed()) return "1.15x~2.5x七档焦距亮线随时可用；无损裁切行需含JPG且关像素转换/对焦包围";
  return "全幅取景叠加1.15x~2.5x七档等效焦距亮线/暗边；选+无损裁切存CROP/";
 }

 /* Phase 2: 像素测光/色温表 */
 if (id == R5_SPOT_TITLE_RESOURCE) return "像素测光/色温表";
 if (id == R5_SPOT_NAME_RESOURCE + 0u) return "关闭";
 if (id == R5_SPOT_NAME_RESOURCE + 1u) return "纯亮度 IRE%";
 if (id == R5_SPOT_NAME_RESOURCE + 2u) return "灰卡色温联动";
 if (id == R5_SPOT_HELP_RESOURCE) return "取景中心十字实时测亮度IRE%与CP原始RGB灰卡色温/白平衡偏差";

 /* Phase 3: 多重曝光(实时叠图) */
 if (id == R5_MEXP_TITLE_RESOURCE) return "多重曝光(叠图)";
 if (id == R5_MEXP_NAME_RESOURCE + 0u) {
  if (r5_mexp_menu_blocked()) {
   unsigned sig = r5_constraint_state_sig();
   if ((sig & 0xf0u) != 0u) return "锁:需关像素转换";
   if (((sig >> 8) & 0xffu) == 10u) return "锁:需关对焦包围";
   return "锁:需含JPG格式";
  }
  return "关闭";
 }
 if (id == R5_MEXP_NAME_RESOURCE + 1u) return "平均合成 (Average·相册看)";
 if (id == R5_MEXP_NAME_RESOURCE + 2u) return "变亮合成 (Lighten·相册看)";
 if (id == R5_MEXP_NAME_RESOURCE + 3u) return "变暗合成 (Darken·相册看)";
 if (id == R5_MEXP_NAME_RESOURCE + 4u) return "滤色合成 (Screen·相册看)";
 if (id == R5_MEXP_NAME_RESOURCE + 5u) return "加法合成 (Additive·相册看)";
 if (id == R5_MEXP_HELP_RESOURCE) {
  if (r5_mexp_menu_blocked()) {
   if ((r5_constraint_state_sig() & 0xf0u) != 0u) return "[已锁定] 与像素转换互斥，请先关闭原厂像素转换";
   if (((r5_constraint_state_sig() >> 8) & 0xffu) == 10u) return "[已锁定] 与对焦包围互斥，请先切回普通驱动模式";
   return "[已锁定] 请先将原厂「文件格式」设为 JPG 或 RAW+JPG";
  }
  if (LOAD(&g_mexp_has_shot1)) return "第1张叠图已就绪，拍第2张合成相册直看(纯JPG备MEXP/ORIG_，RAW+JPG留原ARW)";
  return "[已就绪] 拍第1张叠图，第2张合成相册直看(纯JPG备MEXP/ORIG_，RAW+JPG留原ARW)";
 }
 return 0;
}

/* ---------------- Lock-Free Overlay Getters ---------------- */
/* 100% lock-free (ZERO Sony APID model_lock calls): safe on LiveView GUI draw thread! */
void r5_pro_get_rf_cfg(struct r5_pro_rf_cfg *out) {
 uint32_t m = LOAD(&g_rf_mode);
 out->mode = m;
 out->scale_milli = 0u; out->dark_mask = 0u; out->save_crop = 0u;
 if (m == 0u || m >= R5_RF_ROW_COUNT) return;
 out->scale_milli = (uint32_t)k_rf_specs[m].scale_milli;
 out->dark_mask   = k_rf_specs[m].dark_mask;
 out->save_crop   = k_rf_specs[m].save_crop;
}

void r5_pro_get_spot_snap(struct r5_pro_spot_snap *out) {
 uint32_t m = LOAD(&g_spot_mode);
 if (!m) {
  out->seq = 0u; out->mode = 0u; out->valid = 0u; out->hud[0] = 0;
  return;
 }
 for (unsigned a = 0; a < 4u; a++) {
  uint32_t s1 = LOAD(&g_spot_seqlock);
  if (s1 & 1u) continue;
  *out = g_spot_live;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (s1 == LOAD(&g_spot_seqlock)) {
   out->mode = (uint8_t)m;
   if (!out->valid) {
    out->hud[0] = '-'; out->hud[1] = '-'; out->hud[2] = '%'; out->hud[3] = 0;
   }
   return;
  }
 }
 out->seq = 0u; out->mode = (uint8_t)m; out->valid = 0u;
 out->hud[0] = '-'; out->hud[1] = '-'; out->hud[2] = '%'; out->hud[3] = 0;
}

void r5_pro_get_mexp_snap(struct r5_pro_mexp_snap *out) {
 out->mode = (uint8_t)LOAD(&g_mexp_mode);
 out->has_shot1 = (uint8_t)(out->mode ? LOAD(&g_mexp_ghost_visible) : 0u);
 out->seq = LOAD(&g_mexp_tex_seq);
 out->pad = 0u;
}

uint32_t r5_pro_overlay_revision(void) { return LOAD(&g_overlay_rev); }

int r5_pro_any_overlay_active(void) {
 return (LOAD(&g_rf_mode) != 0u) || (LOAD(&g_spot_mode) != 0u) ||
        (LOAD(&g_mexp_mode) != 0u && LOAD(&g_mexp_ghost_visible) != 0u);
}

int r5_pro_spot_enabled(void) {
 return LOAD(&g_spot_mode) != 0u;
}

int r5_pro_mexp_is_armed(void) {
 return (LOAD(&g_mexp_mode) != 0u && LOAD(&g_mexp_has_shot1) != 0u);
}

/* 100% lock-free (ZERO Sony APID model_lock calls): safe on OSAL inbound IPC thread! */
int r5_pro_any_sd_job_configured(void) {
 uint32_t m = LOAD(&g_rf_mode);
 return (LOAD(&g_mexp_mode) != 0u) || (m < R5_RF_ROW_COUNT && k_rf_specs[m].save_crop != 0u);
}

/* Worker-thread-only constraint check (may query Sony APID model getters safely off inbound thread). */
int r5_pro_any_sd_job_enabled(void) {
 if (!r5_pro_any_sd_job_configured()) return 0;
 return !r5_mexp_menu_blocked();
}

int r5_pro_mexp_copy_tex(uint16_t *dst_pixels, uint32_t *out_seq) {
 if (!dst_pixels || !LOAD(&g_mexp_mode) || !LOAD(&g_mexp_ghost_visible)) return 0;
 uint16_t *src = LOAD(&g_mexp_tex_ptr);
 if (!src) return 0;
 for (unsigned a = 0; a < 3u; a++) {
  uint32_t s1 = LOAD(&g_mexp_tex_seqlock);
  if ((s1 & 1u) || s1 == 0u) continue;
  for (uint32_t i = 0; i < R5_MEXP_TEX_PIXELS; i++) dst_pixels[i] = src[i];
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (s1 == LOAD(&g_mexp_tex_seqlock)) {
   if (out_seq) *out_seq = LOAD(&g_mexp_tex_seq);
   return 1;
  }
 }
 return 0;
}

/* ---------------- CP <-> AP 0xE7 Spot Meter IPC ---------------- */
static void send_spot_query_pkt(void) {
 void *msg = 0;
 if (r5_osal_alloc(CP_QUEUE_ID, &msg, LWB_QUERY_LEN, 0u) != 0 || !msg) return;
 r5_osal_set_src(msg, AP_SRC_ID);
 uint8_t *q = (uint8_t *)msg;
 for (uint32_t i = 0; i < LWB_QUERY_LEN; i++) q[i] = 0u;
 q[0] = LWB_IPC_TAG;
 q[1] = LWB_IPC_VER;
 q[2] = LWB_OP_QUERY_SPOT;
 q[3] = 0u;
 p_put32(q + 4u, LWB_MAGIC);
 p_put32(q + 8u, 0u);
 p_put32(q + 12u, p_fnv1a(q, LWB_QUERY_LEN, 1u));
 if (r5_osal_send(CP_QUEUE_ID, msg) != 0) {
  (void)r5_osal_free(CP_QUEUE_ID, msg);
 }
}

void r5_pro_spot_poll(void) {
 if (!LOAD(&g_spot_mode) || !r5_session_current()) return;
 send_spot_query_pkt();
}

static uint32_t spot_color_tier(const struct r5_pro_spot_snap *s) {
 if (!s->valid) return 0u;
 if (s->ire >= 99u) return 3u;
 if (s->ire >= 90u) return 2u;
 if (s->ire <= 2u)  return 1u;
 return 0u;
}

static void send_cp_pwr_gate(uint8_t mask) {
 void *msg = 0;
 if (r5_osal_alloc(CP_QUEUE_ID, &msg, 12u, 0u) != 0 || !msg) return;
 r5_osal_set_src(msg, AP_SRC_ID);
 uint8_t *q = (uint8_t *)msg;
 q[0] = 0xe8u;
 q[1] = 2u; /* WFM2_IPC_GATE_VER */
 q[2] = mask;
 q[3] = (uint8_t)(mask ^ 0x5au);
 p_put32(q + 4u, 0x4f4d4657u); /* "WFMO" */
 p_put32(q + 8u, 0x4f4d4657u ^ (uint32_t)mask);
 if (r5_osal_send(CP_QUEUE_ID, msg) != 0) {
  (void)r5_osal_free(CP_QUEUE_ID, msg);
 }
}

int r5_pro_inbound(const uint8_t *p, uint32_t source) {
 if (!p || source != CP_QUEUE_ID) return 0;
 uint32_t n = r5_osal_msg_size(p);
 if (n != LWB_SPOT_REPLY_LEN || p[0] != LWB_IPC_TAG || p[1] != LWB_IPC_VER ||
     p[2] != LWB_OP_SPOT_REPLY || p_get32(p + 4u) != LWB_MAGIC) return 0;
 if (p_get32(p + 12u) != p_fnv1a(p, n, 1u)) return 1;

 uint8_t flg = p[3];
 uint32_t pub = p_get32(p + 8u);
 uint8_t ire = p[16];
 uint16_t c[4], wb[3];
 for (unsigned i = 0; i < 4u; i++) c[i] = p_get16(p + 18u + i * 2u);
 for (unsigned i = 0; i < 3u; i++) wb[i] = p_get16(p + 26u + i * 2u);
 STORE(&g_cp_wfm_diag, p_get32(p + 32u));

 uint8_t mode = (uint8_t)LOAD(&g_spot_mode);
 uint8_t phase = (uint8_t)LOAD(&g_spot_phase);
 struct r5_pro_spot_snap tmp;
 tmp.seq = pub;
 tmp.pad = 0u;
 r5_pro_compute_spot_hud(mode ? mode : 2u, ire, flg, phase, c, wb, &tmp);

 /* Dirty check: only trigger a GPU present_draw when visible HUD text/color actually changes! */
 uint32_t prev_cnt = LOAD(&g_spot_rx_cnt);
 int changed = (prev_cnt == 0u) ||
               (g_spot_live.valid != tmp.valid) ||
               (g_spot_live.mode != tmp.mode) ||
               (spot_color_tier(&g_spot_live) != spot_color_tier(&tmp)) ||
               !str_eq_pro(g_spot_live.hud, tmp.hud);

 uint32_t sq = LOAD(&g_spot_seqlock);
 STORE(&g_spot_seqlock, sq + 1u);
 __atomic_thread_fence(__ATOMIC_ACQ_REL);
 g_spot_live = tmp;
 for (unsigned i = 0; i < 4u; i++) g_spot_raw_c[i] = c[i];
 for (unsigned i = 0; i < 3u; i++) g_spot_raw_wb[i] = wb[i];
 g_spot_raw_ire = ire;
 g_spot_raw_flg = flg;
 STORE(&g_spot_seqlock, sq + 2u);
 __atomic_fetch_add(&g_spot_rx_cnt, 1u, __ATOMIC_RELEASE);
 if (changed) {
  __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 }
 return 1;
}

/* ---------------- eMMC Atomic Config Persistence ---------------- */
#define RFLAGS (0x8000 | 0x20000 | 0x80000 | 0x800)
#define WFLAGS (RFLAGS | 1 | 0x40 | 0x80)

static int pro_cfg_io(int write_mode) {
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

 uint8_t buf[PRO_CFG_SIZE];
 if (!write_mode) {
  int fd = dir.api.openat(dir.fd, PRO_CFG_FILE, RFLAGS, 0);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t got = dir.api.read(fd, buf, PRO_CFG_SIZE);
   int c = dir.api.close(fd);
   if (!c && got == (intptr_t)PRO_CFG_SIZE &&
       p_get32(buf + 0) == PRO_CFG_MAGIC &&
       (p_get32(buf + 4) == PRO_CFG_VER || p_get32(buf + 4) == PRO_CFG_VER_V1) &&
       p_get32(buf + 20) == p_crc32(buf, 20u)) {
    uint32_t ver = p_get32(buf + 4);
    uint32_t rf = p_get32(buf + 8), sp = p_get32(buf + 12), me = p_get32(buf + 16);
    if (ver == PRO_CFG_VER_V1) rf = (rf < 13u) ? (uint32_t)k_rf_v1_migrate[rf] : 0u;
    if (rf < R5_RF_ROW_COUNT) STORE(&g_rf_mode, rf);
    if (sp < R5_SPOT_ROW_COUNT) STORE(&g_spot_mode, sp);
    if (me < R5_MEXP_ROW_COUNT) STORE(&g_mexp_mode, me);
    rc = 0;
   } else rc = -1;
  }
 } else {
  p_put32(buf + 0, PRO_CFG_MAGIC);
  p_put32(buf + 4, PRO_CFG_VER);
  p_put32(buf + 8, LOAD(&g_rf_mode));
  p_put32(buf + 12, LOAD(&g_spot_mode));
  p_put32(buf + 16, LOAD(&g_mexp_mode));
  p_put32(buf + 20, p_crc32(buf, 20u));
  (void)dir.api.unlinkat(dir.fd, PRO_CFG_PENDING, 0);
  int fd = dir.api.openat(dir.fd, PRO_CFG_PENDING, WFLAGS, 0600);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t w = dir.api.write(fd, buf, PRO_CFG_SIZE);
   int s = (w == (intptr_t)PRO_CFG_SIZE) ? dir.api.sync(fd) : -1;
   int c = dir.api.close(fd);
   rc = (!s && !c && !dir.api.renameat(dir.fd, PRO_CFG_PENDING, dir.fd, PRO_CFG_FILE) &&
         !dir.api.sync(dir.fd)) ? 0 : -1;
  }
 }
 (void)r5_lut_directory_release(&dir);
 return rc;
}

void r5_pro_boot(void) {
 if (!LOAD(&g_boot_done)) {
  (void)pro_cfg_io(0);
#if defined(R5_MODULAR_BUILD)
#if !R5_FEAT_RANGEFINDER
  STORE(&g_rf_mode, 0u);
#endif
#if !R5_FEAT_SPOT_METER
  STORE(&g_spot_mode, 0u);
#endif
#if !R5_FEAT_MULTI_EXPOSURE
  STORE(&g_mexp_mode, 0u);
#endif
#endif
  STORE(&g_boot_done, 1u);
  __atomic_fetch_add(&g_rf_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_spot_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
 }
}

void r5_pro_service(void) {
 if (!r5_session_current() || !LOAD(&g_boot_done)) return;
 if (LOAD(&g_cfg_dirty)) {
  STORE(&g_cfg_dirty, 0u);
  (void)pro_cfg_io(1);
 }
 /* Sync Waveform Display (0x443) + Spot Meter (0x63d) power gate to CP on boot/wake/toggle */
 uint32_t epoch = r5_session_epoch();
#if defined(R5_MODULAR_BUILD) && !R5_FEAT_WAVEFORM_V2
 uint8_t wfm_on = 0u;
#else
 uint8_t wfm_on = (__atomic_load_n(&r5_pro_native_081b_val, __ATOMIC_RELAXED) == 0u) ? 1u : 0u;
#endif
 uint8_t spot_on = (LOAD(&g_spot_mode) != 0u) ? 2u : 0u;
 uint32_t want = 0x80u | (uint32_t)(wfm_on | spot_on);
 if (g_cp_gate_epoch != epoch || g_cp_gate_sent != want) {
  g_cp_gate_epoch = epoch;
  g_cp_gate_sent = want;
  send_cp_pwr_gate((uint8_t)(wfm_on | spot_on));
 }
}

/* ---------------- Post-Capture SD Jobs (Phase 1 DCT Crop + Phase 3 MEXP) ---------------- */
static void log_spot_diag_once(char drv, r5_pro_log_fn log_fn) {
 if (log_fn && LOAD(&g_spot_mode) && !LOAD(&g_spot_diag_logged) && (g_spot_raw_flg & 2u) &&
     g_spot_raw_ire >= 5u && g_spot_raw_c[0] >= 16u && g_spot_raw_c[1] >= 16u && g_spot_raw_c[3] >= 16u) {
  uint32_t dv[8] = {
   g_spot_raw_ire, g_spot_raw_flg, g_spot_raw_c[0], g_spot_raw_c[1],
   g_spot_raw_c[2], g_spot_raw_c[3],
   ((uint32_t)g_spot_raw_wb[0] << 16) | g_spot_raw_wb[1],
   g_spot_raw_wb[2]
  };
  if (!log_fn((unsigned)drv, "SPOT_DIAG", 0, 0, dv, 8)) {
   STORE(&g_spot_diag_logged, 1u);
  }
 }
}

static void check_spot_cfg_and_diag(char drv, r5_pro_log_fn log_fn) {
 /* Optional 1-byte SD override <drv>:/R5SPOT.CFG ('0'=RGGB,'1'=GRBG,'2'=GBRG,'3'=BGGR) */
 char cfg_path[16]; build_path3_s(cfg_path, drv, "R5SPOT.CFG", 0, 0);
 uint64_t h = 0;
 if (!r5_native_fsys_open(cfg_path, 1u, &h)) {
  uint8_t b = 0; uint64_t got = 0;
  if (!r5_native_fsys_read(h, &b, 1u, &got) && got == 1u && b >= '0' && b <= '3') {
   STORE(&g_spot_phase, (uint32_t)(b - '0'));
  }
  (void)r5_native_fsys_close(h);
 }
 log_spot_diag_once(drv, log_fn);
}

void r5_pro_tick_diag(char drv, r5_pro_log_fn log_fn) {
 if (!log_fn || !drv) return;
 log_spot_diag_once(drv, log_fn);
 if (!LOAD(&g_vidb_diag_logged)) {
  uint32_t t = ++g_vidb_diag_ticks;
  if (t == 8u && LOAD(&g_spot_rx_cnt) == 0u && r5_session_current()) {
   send_spot_query_pkt();
  }
  if (t >= 14u) {
   uint32_t dv[8] = {
    r5_vidbst_og_enabled(), r5_vidbst_rawbit_mode(),
    r5_vidbst_burst_enabled(), r5_vidbst_dsq_mode(),
    __atomic_load_n(&r5_pro_native_081b_val, __ATOMIC_RELAXED),
    LOAD(&g_cp_wfm_diag),
    ((uint32_t)g_spot_raw_flg << 8) | g_spot_raw_ire,
    LOAD(&g_spot_rx_cnt)
   };
   if (!log_fn((unsigned)drv, "VIDB_WFM_DIAG", 0, 0, dv, 8)) {
    STORE(&g_vidb_diag_logged, 1u);
   }
  }
 }
 if (!LOAD(&g_ui_diag_logged) && r5_pro_any_overlay_active()) {
  if (++g_ui_diag_ticks >= 10u) {
   uint32_t ui[6];
   r5_ui_get_diag(ui);
   uint32_t modes = ((LOAD(&g_rf_mode) & 0xffu) << 16) |
                    ((LOAD(&g_spot_mode) & 0xffu) << 8) |
                    (LOAD(&g_mexp_mode) & 0xffu);
   uint32_t dv[8] = { modes, ui[0], ui[1], ui[2], ui[3], LOAD(&g_spot_rx_cnt), ui[4], ui[5] };
   if (!log_fn((unsigned)drv, "PRO_UI_DIAG", 0, 0, dv, 8)) {
    STORE(&g_ui_diag_logged, 1u);
   }
  }
 }
}

void r5_pro_media_ready(char drv, r5_pro_log_fn log_fn) {
 check_spot_cfg_and_diag(drv, log_fn);
}

struct pro_worker_wrap {
 void *(*entry)(void *);
 void *arg;
 int (*sched)(int, int, const void *);
};
static struct pro_worker_wrap g_pro_wwrap;

static void *pro_worker_trampoline(void *p) {
 struct pro_worker_wrap *w = (struct pro_worker_wrap *)p;
 void *(*fn)(void *) = w->entry;
 void *a = w->arg;
 int (*sc)(int, int, const void *) = w->sched;
 int prio = 0;
 if (sc) (void)sc(0, 0, &prio); /* Guarantee Core-2 worker stays strictly SCHED_OTHER */
 return fn(a);
}

static int pro_spawn_worker(void *(*entry)(void *), void *arg) {
 int (*attr_init)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_init");
 int (*attr_detach)(void *, int) = (void *)r5_stage411_dlsym(0, "pthread_attr_setdetachstate");
 int (*attr_stack)(void *, size_t) = (void *)r5_stage411_dlsym(0, "pthread_attr_setstacksize");
 int (*create)(uintptr_t *, const void *, void *(*)(void *), void *) = (void *)r5_stage411_dlsym(0, "pthread_create");
 int (*attr_destroy)(void *) = (void *)r5_stage411_dlsym(0, "pthread_attr_destroy");
 int (*sched_fn)(int, int, const void *) = (void *)r5_stage411_dlsym(0, "sched_setscheduler");
 if (!attr_init || !attr_detach || !attr_stack || !create || !attr_destroy) return -1;
 g_pro_wwrap.entry = entry;
 g_pro_wwrap.arg   = arg;
 g_pro_wwrap.sched = sched_fn;
 uintptr_t tr = (uintptr_t)pro_worker_trampoline;
 __asm__ volatile("" : "+r"(tr));
 uint64_t attr[8] = {0};
 uintptr_t tid = 0;
 int rc = -1;
 if (!attr_init(attr)) {
  if (!attr_detach(attr, 1) && !attr_stack(attr, 131072u)) {
   rc = create(&tid, attr, (void *(*)(void *))tr, &g_pro_wwrap);
  }
  (void)attr_destroy(attr);
 }
 return rc;
}

void r5_pro_on_new_jpg(char drv, const char *dname, const char *jname,
                       const char *jpg_path, int has_arw, const r5_uhdr_io *io, r5_pro_log_fn log_fn) {
 check_spot_cfg_and_diag(drv, log_fn);

 /* 1. Phase 1 Rangefinder Lossless DCT Crop (< 0.5s, 217 KiB RAM, preserves 61MP original!) */
 struct r5_pro_rf_cfg rf;
 r5_pro_get_rf_cfg(&rf);
 if (rf.save_crop && rf.scale_milli >= 1100u && r5_rf_crop_row_allowed()) {
  char cdir[16], tmp_path[48], dst_path[48];
  build_path3_s(cdir, drv, "CROP", 0, 0);
  (void)r5_native_fsys_mkdir(cdir);
  build_path3_s(tmp_path, drv, "CROP", "CROPTMP0.TMP", 0);
  build_path3_s(dst_path, drv, "CROP", jname, 0);
  uint32_t ow = 0, oh = 0, ob = 0;
  int rc = r5_uhdr_dct_crop(io, jpg_path, tmp_path, rf.scale_milli, &ow, &oh, &ob);
  if (rc == R5_UHDR_OK && ob > 8192u) {
   (void)r5_native_fsys_remove(dst_path);
   if (r5_native_fsys_rename(tmp_path, jname)) {
    (void)r5_native_fsys_remove(tmp_path);
    rc = R5_UHDR_ERR_IO;
   }
  } else {
   (void)r5_native_fsys_remove(tmp_path);
  }
  if (log_fn) {
   uint32_t lv[4] = { rf.scale_milli, ow, oh, ob };
   (void)log_fn((unsigned)drv, rc == R5_UHDR_OK ? "CROP_OK" : "CROP_ERR", jname, rc, lv, 4);
  }
 }

 /* 2. Phase 3 Full-Screen Semi-Transparent Double Exposure + In-Album Playback */
 uint32_t mmode = LOAD(&g_mexp_mode);
 if (mmode >= 1u && mmode <= 5u) {
  int armed = (LOAD(&g_mexp_has_shot1) != 0u);
  if (armed) {
   /* Dual-card dedup: ignore Slot 2's simultaneous twin copy of Shot #1 so it never self-blends! */
   if (g_mexp_shot1_jname[0] && jname &&
       drv != g_mexp_shot1_drv && str_eq_pro(jname, g_mexp_shot1_jname)) {
    if (log_fn) {
     uint32_t lv[2] = { mmode, 1u };
     (void)log_fn((unsigned)drv, "MEXP_SKIP_DUP", jname, 0, lv, 2);
    }
    return;
   }
   /* Check if Shot #1 still exists (user may have deleted it in playback); if gone, re-arm with this shot! */
   uint64_t probe_h = 0;
   if (io->open_ro(io->ctx, g_mexp_shot1_path, &probe_h) != 0) {
    mexp_clear_shot1_state();
    __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);
    if (log_fn) {
     uint32_t lv[1] = { mmode };
     (void)log_fn((unsigned)drv, "MEXP_SHOT1_GONE", jname, 0, lv, 1);
    }
    armed = 0;
   } else {
    io->close(io->ctx, probe_h);
   }
  }

  if (!armed) {
   /* Dual-card dedup: ignore Slot 2's simultaneous twin copy of the Shot #2 we just blended! */
   if (g_mexp_last_done_jname[0] && jname &&
       drv != g_mexp_last_done_drv && str_eq_pro(jname, g_mexp_last_done_jname)) {
    if (log_fn) {
     uint32_t lv[2] = { mmode, 2u };
     (void)log_fn((unsigned)drv, "MEXP_SKIP_DUP", jname, 0, lv, 2);
    }
    return;
   }
   /* Shot #1: decode full-screen 640x480 RGBA4444 (alpha=8 = ~53% translucent!) for live GPU overlay */
   uint16_t *tex = LOAD(&g_mexp_tex_ptr);
   if (!tex) {
    tex = (uint16_t *)io->alloc(io->ctx, (size_t)R5_MEXP_TEX_PIXELS * sizeof(uint16_t));
    if (tex) STORE(&g_mexp_tex_ptr, tex);
   }
   if (tex) {
    uint16_t *staging = (uint16_t *)io->alloc(io->ctx, (size_t)R5_MEXP_TEX_PIXELS * sizeof(uint16_t));
    if (staging) {
     int rc = r5_uhdr_jpg_preview_rgba4444(io, jpg_path, staging, R5_MEXP_TEX_W, R5_MEXP_TEX_H, 8u);
     if (rc == R5_UHDR_OK) {
      uint32_t sq = LOAD(&g_mexp_tex_seqlock);
      STORE(&g_mexp_tex_seqlock, sq + 1u);
      __atomic_thread_fence(__ATOMIC_ACQ_REL);
      for (uint32_t i = 0; i < R5_MEXP_TEX_PIXELS; i++) tex[i] = staging[i];
      STORE(&g_mexp_tex_seqlock, sq + 2u);
      copy_str_s(g_mexp_shot1_path, jpg_path, sizeof(g_mexp_shot1_path));
      g_mexp_shot1_drv = drv;
      copy_str_s(g_mexp_shot1_jname, jname ? jname : "", sizeof(g_mexp_shot1_jname));
      STORE(&g_mexp_has_shot1, 1u);
      STORE(&g_mexp_ghost_visible, 1u);
      __atomic_fetch_add(&g_mexp_tex_seq, 1u, __ATOMIC_RELEASE);
      __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);
      __atomic_fetch_add(&g_overlay_rev, 1u, __ATOMIC_RELEASE);
     }
     io->free(io->ctx, staging);
     if (log_fn) {
      uint32_t lv[2] = { mmode, LOAD(&g_mexp_tex_seq) };
      (void)log_fn((unsigned)drv, rc == R5_UHDR_OK ? "MEXP_SHOT1" : "MEXP_ERR1", jname, rc, lv, 2);
     }
    }
   }
  } else {
   /* Shot #2: write blended JPEG directly to DCIM/_MSWP.TMP and 1ms atomic same-dir swap into album FIRST!
    * Then archive 3.5 MB blended copy to MEXP/<jname> and move _MEXPBAK.TMP -> MEXP/ORIG_<jname> after playback is ready! */
   char shot1[64]; copy_str_s(shot1, g_mexp_shot1_path, sizeof(shot1));
   g_mexp_last_done_drv = drv;
   copy_str_s(g_mexp_last_done_jname, jname ? jname : "", sizeof(g_mexp_last_done_jname));
   mexp_clear_shot1_state();
   __atomic_fetch_add(&g_mexp_rev, 1u, __ATOMIC_RELEASE);

   char mdir[24], dst_path[64], p_wrk[64], p_swp[64];
   build_path3_s(mdir, drv, "MEXP", 0, 0);
   (void)r5_native_fsys_mkdir(mdir);
   build_path3_s(dst_path, drv, "MEXP", jname, 0);
   build_path3_s(p_wrk, drv, "MEXP", "_MEXPWRK.TMP", 0);
   (void)r5_native_fsys_remove(p_wrk);
   uint32_t ow = 0, oh = 0, ob = 0, album_ok = 0;
   int bak_warn = 0, kept_both = 0;
   uintptr_t sp_fn = (uintptr_t)pro_spawn_worker;
   __asm__ volatile("" : "+r"(sp_fn));
   /* Ver. 4.46: Blend strictly into MEXP/_MEXPWRK.TMP (ZERO open write handles in DCIM/ during 7s blend!) */
   int rc = r5_uhdr_mexp_blend_ex(io, shot1, jpg_path, p_wrk, mmode, &ow, &oh, &ob, (r5_mexp_spawn_fn)sp_fn);
   if (rc == R5_UHDR_OK && ob > 8192u && r5_session_current()) {
    (void)r5_native_fsys_remove(dst_path);
    if (r5_native_fsys_rename(p_wrk, (jname && jname[0]) ? jname : "MEXP.JPG") != 0) {
     (void)r5_native_fsys_remove(p_wrk);
     rc = R5_UHDR_ERR_IO;
    } else if (dname && dname[0] && jname && jname[0]) {
     /* MEXP/<jname> archive is already live; stage compact ~2.5MB copy into DCIM/_MSWP.TMP for <2ms swap! */
     build_path3_s(p_swp, drv, "DCIM", dname, "_MSWP.TMP");
     (void)r5_native_fsys_remove(p_swp);
     if (r5_pro_copy_file_io(io, dst_path, p_swp) == 0) {
      uintptr_t p_rm = (uintptr_t)r5_native_fsys_remove;
      uintptr_t p_rn = (uintptr_t)r5_native_fsys_rename;
      __asm__ volatile("" : "+r"(p_rm), "+r"(p_rn));
      rc = r5_pro_mexp_commit_shot2(drv, dname, jname, jpg_path, has_arw, p_swp, 0, io,
                                    (int (*)(const char *))p_rm,
                                    (int (*)(const char *, const char *))p_rn,
                                    &album_ok, &bak_warn, &kept_both);
     } else {
      (void)r5_native_fsys_remove(p_swp);
     }
    }
   } else {
    (void)r5_native_fsys_remove(p_wrk);
    if (rc == R5_UHDR_OK && !r5_session_current()) rc = R5_UHDR_CANCELED;
   }
   if (log_fn) {
    const char *mtag = (rc == R5_UHDR_OK) ? "MEXP_OK"
                     : (bak_warn ? "MEXP_WARN_BAK" : (kept_both ? "MEXP_ERR2_KEEP" : "MEXP_ERR2"));
    uint32_t bak_flags = (has_arw ? 1u : 0u)
                       | ((!has_arw && album_ok && !bak_warn) ? 2u : 0u)
                       | (bak_warn ? 4u : 0u)
                       | (kept_both ? 8u : 0u);
    uint32_t lv[6] = { mmode, ow, oh, ob, album_ok, bak_flags };
    (void)log_fn((unsigned)drv, mtag, jname, rc, lv, 6);
   }
  }
 }
}

#endif /* !R5_PRO_HOST_TEST */
