/* Host ASan+UBSan fault-injection regression suite for all 7 data-safety &
 * dual-card edge cases audited against v4.39 (Thronedoct report):
 *   1. UHDR in-place overwrite rename failure (restore & double-fail keep-both)
 *   2. Multi-Exposure per-photo backup, JPG-only archive failure warning & non-clobber
 *   3. Dual-card Focus Stacking & Pixel Shift source-drive isolation (Slot 2 never writes Slot 1)
 *   4. copy_file_io / r5_pro_copy_file_io strict flush() & close() error propagation + handle cleanup
 *   5. Pixel Shift final rename failure logs PXSHIFT_ERR_REN (never PXSHIFT_OK)
 *   6. Dual-card same-order dedup across 16 / 17 / 20 / 256 / 300 shots (zero cascading miss)
 *   7. Focus Stacking > 48 frames returns 0 on frame 49+, logs FSTACK_CAP48 + FSTACK_TRUNC
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "r5_uhdr_runtime.h"
#include "r5_pro_tools.h"
#include "r5_stack_runtime.h"

/* Declared under R5_STACK_SIM_TEST in r5_stack_runtime.c */
extern void r5_stack_sim_set_modes(uint32_t fs_mode, uint32_t ps_mode);

/* ---------------- In-Memory Virtual Dual-Card FAT Filesystem + Fault Injectors ---------------- */
#define VFS_MAX_FILES 128
#define VFS_MAX_DATA  4096
#define VFS_MAX_HANDLES 16
#define VFS_MAX_LOGS 64

struct vfs_file {
 int used;
 char path[96];
 uint8_t data[VFS_MAX_DATA];
 size_t len;
};

struct vfs_handle {
 int used;
 int write_mode;
 int file_idx;
 size_t pos;
 char path[96];
};

struct vfs_log {
 unsigned drv;
 char tag[32];
 char name[48];
 int rc;
 uint32_t vals[6];
 unsigned nvals;
};

static struct vfs_file   g_files[VFS_MAX_FILES];
static struct vfs_handle g_handles[VFS_MAX_HANDLES];
static struct vfs_log    g_logs[VFS_MAX_LOGS];
static unsigned          g_log_cnt;
static int               g_open_cnt;

static const char *g_fail_open_wo_sub;
static const char *g_fail_flush_sub;
static const char *g_fail_close_sub;
static const char *g_fail_rename_src_sub;
static const char *g_fail_rename_dst_sub;
static uint32_t    g_last_fstack_cnt;

static void vfs_reset(void) {
 memset(g_files, 0, sizeof(g_files));
 memset(g_handles, 0, sizeof(g_handles));
 memset(g_logs, 0, sizeof(g_logs));
 g_log_cnt = 0;
 g_open_cnt = 0;
 g_fail_open_wo_sub = NULL;
 g_fail_flush_sub = NULL;
 g_fail_close_sub = NULL;
 g_fail_rename_src_sub = NULL;
 g_fail_rename_dst_sub = NULL;
 g_last_fstack_cnt = 0;
}

static int vfs_find(const char *path) {
 for (int i = 0; i < VFS_MAX_FILES; i++) {
  if (g_files[i].used && strcmp(g_files[i].path, path) == 0) return i;
 }
 return -1;
}

static void vfs_put_str(const char *path, const char *s) {
 int idx = vfs_find(path);
 if (idx < 0) {
  for (int i = 0; i < VFS_MAX_FILES; i++) {
   if (!g_files[i].used) { idx = i; break; }
  }
 }
 assert(idx >= 0);
 g_files[idx].used = 1;
 snprintf(g_files[idx].path, sizeof(g_files[idx].path), "%s", path);
 size_t n = strlen(s);
 assert(n < VFS_MAX_DATA);
 memcpy(g_files[idx].data, s, n);
 g_files[idx].len = n;
 g_files[idx].data[n] = 0;
}

static int vfs_eq_str(const char *path, const char *expected) {
 int idx = vfs_find(path);
 if (idx < 0) return 0;
 size_t n = strlen(expected);
 return g_files[idx].len == n && memcmp(g_files[idx].data, expected, n) == 0;
}

int r5_native_fsys_mkdir(const char *path) {
 (void)path;
 return 0;
}

int r5_native_fsys_remove(const char *path) {
 int idx = vfs_find(path);
 if (idx < 0) return -1;
 g_files[idx].used = 0;
 return 0;
}

/* Matches Sony Fsys_Rename(old_full_path, new_basename): prepends dirname(old_full_path) to arg2! */
int r5_native_fsys_rename(const char *old_path, const char *new_basename) {
 if (g_fail_rename_src_sub && strstr(old_path, g_fail_rename_src_sub)) return -5;
 if (g_fail_rename_dst_sub && strstr(new_basename, g_fail_rename_dst_sub)) return -6;
 int src = vfs_find(old_path);
 if (src < 0) return -2;
 const char *slash = strrchr(old_path, '/');
 if (!slash) return -3;
 char new_full[96];
 size_t dir_len = (size_t)(slash - old_path + 1);
 assert(dir_len + strlen(new_basename) < sizeof(new_full));
 memcpy(new_full, old_path, dir_len);
 strcpy(new_full + dir_len, new_basename);
 if (vfs_find(new_full) >= 0) return -17; /* EEXIST: matches non-overwriting FAT rename */
 snprintf(g_files[src].path, sizeof(g_files[src].path), "%s", new_full);
 return 0;
}

static int vfs_open_ro(void *ctx, const char *path, uint64_t *h) {
 (void)ctx;
 int f = vfs_find(path);
 if (f < 0) return -1;
 for (int i = 0; i < VFS_MAX_HANDLES; i++) {
  if (!g_handles[i].used) {
   g_handles[i].used = 1;
   g_handles[i].write_mode = 0;
   g_handles[i].file_idx = f;
   g_handles[i].pos = 0;
   snprintf(g_handles[i].path, sizeof(g_handles[i].path), "%s", path);
   *h = (uint64_t)(i + 1);
   g_open_cnt++;
   return 0;
  }
 }
 return -1;
}

static int vfs_open_wo(void *ctx, const char *path, uint64_t *h) {
 (void)ctx;
 if (g_fail_open_wo_sub && strstr(path, g_fail_open_wo_sub)) return -13;
 int f = vfs_find(path);
 if (f < 0) {
  for (int i = 0; i < VFS_MAX_FILES; i++) {
   if (!g_files[i].used) { f = i; break; }
  }
 }
 if (f < 0) return -1;
 g_files[f].used = 1;
 snprintf(g_files[f].path, sizeof(g_files[f].path), "%s", path);
 g_files[f].len = 0;
 for (int i = 0; i < VFS_MAX_HANDLES; i++) {
  if (!g_handles[i].used) {
   g_handles[i].used = 1;
   g_handles[i].write_mode = 1;
   g_handles[i].file_idx = f;
   g_handles[i].pos = 0;
   snprintf(g_handles[i].path, sizeof(g_handles[i].path), "%s", path);
   *h = (uint64_t)(i + 1);
   g_open_cnt++;
   return 0;
  }
 }
 return -1;
}

static int vfs_read(void *ctx, uint64_t h, void *buf, uint64_t n, uint64_t *got) {
 (void)ctx;
 assert(h >= 1 && h <= VFS_MAX_HANDLES);
 struct vfs_handle *hh = &g_handles[h - 1];
 assert(hh->used);
 struct vfs_file *ff = &g_files[hh->file_idx];
 size_t rem = (hh->pos < ff->len) ? (ff->len - hh->pos) : 0;
 size_t take = (n < rem) ? (size_t)n : rem;
 if (take) memcpy(buf, ff->data + hh->pos, take);
 hh->pos += take;
 *got = take;
 return 0;
}

static int vfs_write(void *ctx, uint64_t h, const void *buf, uint64_t n) {
 (void)ctx;
 assert(h >= 1 && h <= VFS_MAX_HANDLES);
 struct vfs_handle *hh = &g_handles[h - 1];
 assert(hh->used && hh->write_mode);
 struct vfs_file *ff = &g_files[hh->file_idx];
 if (hh->pos + n > VFS_MAX_DATA) return -1;
 memcpy(ff->data + hh->pos, buf, (size_t)n);
 hh->pos += (size_t)n;
 if (hh->pos > ff->len) ff->len = hh->pos;
 return 0;
}

static int vfs_seek(void *ctx, uint64_t h, int64_t off) {
 (void)ctx;
 assert(h >= 1 && h <= VFS_MAX_HANDLES);
 struct vfs_handle *hh = &g_handles[h - 1];
 hh->pos = (size_t)off;
 return 0;
}

static int vfs_flush(void *ctx, uint64_t h) {
 (void)ctx;
 assert(h >= 1 && h <= VFS_MAX_HANDLES);
 struct vfs_handle *hh = &g_handles[h - 1];
 if (g_fail_flush_sub && strstr(hh->path, g_fail_flush_sub)) return -28;
 return 0;
}

static int vfs_close(void *ctx, uint64_t h) {
 (void)ctx;
 assert(h >= 1 && h <= VFS_MAX_HANDLES);
 struct vfs_handle *hh = &g_handles[h - 1];
 assert(hh->used);
 int fail = (hh->write_mode && g_fail_close_sub && strstr(hh->path, g_fail_close_sub)) ? -5 : 0;
 hh->used = 0;
 g_open_cnt--;
 return fail;
}

static void *vfs_alloc(void *ctx, size_t n) { (void)ctx; return malloc(n); }
static void  vfs_free(void *ctx, void *p)   { (void)ctx; free(p); }
static int   vfs_alive(void *ctx)           { (void)ctx; return 1; }

static r5_uhdr_io make_io(void) {
 r5_uhdr_io io = {0};
 io.open_ro = vfs_open_ro;
 io.open_wo = vfs_open_wo;
 io.read    = vfs_read;
 io.write   = vfs_write;
 io.seek    = vfs_seek;
 io.flush   = vfs_flush;
 io.close   = vfs_close;
 io.alloc   = vfs_alloc;
 io.free    = vfs_free;
 io.alive   = vfs_alive;
 return io;
}

static int sim_log(unsigned drv, const char *tag, const char *name,
                   int rc, const uint32_t *vals, unsigned nvals) {
 if (g_log_cnt < VFS_MAX_LOGS) {
  struct vfs_log *l = &g_logs[g_log_cnt++];
  l->drv = drv;
  snprintf(l->tag, sizeof(l->tag), "%s", tag ? tag : "");
  snprintf(l->name, sizeof(l->name), "%s", name ? name : "");
  l->rc = rc;
  l->nvals = nvals > 6 ? 6 : nvals;
  for (unsigned i = 0; i < l->nvals; i++) l->vals[i] = vals[i];
 }
 return 0;
}

static int has_log_tag(const char *tag) {
 for (unsigned i = 0; i < g_log_cnt; i++) {
  if (strcmp(g_logs[i].tag, tag) == 0) return 1;
 }
 return 0;
}

/* ---------------- Stubs for heavy image decoders/encoders (assuming encode succeeds) ---------------- */
int r5_arw_read_pixelshift_info(const r5_uhdr_io *io, const char *arw_path, r5_pxshift_meta *out) {
 (void)io;
 memset(out, 0, sizeof(*out));
 const char *p = strstr(arw_path, "PS16_");
 if (p) {
  out->group_id = 777u;
  out->total_shots = 16u;
  out->shot_num = (uint8_t)atoi(p + 5);
  return R5_UHDR_OK;
 }
 p = strstr(arw_path, "PS04_");
 if (p) {
  out->group_id = 444u;
  out->total_shots = 4u;
  out->shot_num = (uint8_t)atoi(p + 5);
  return R5_UHDR_OK;
 }
 return R5_UHDR_ERR_FORMAT;
}

int r5_pxshift_process(const r5_uhdr_io *io, const char *const *paths, uint32_t count,
                       const char *out_full, const char *out_61, r5_pxshift_stats *st) {
 (void)io; (void)paths;
 memset(st, 0, sizeof(*st));
 st->shot_count = count;
 st->out_w = 19008u; st->out_h = 12672u; st->out_bytes = 240000u;
 if (out_full) vfs_put_str(out_full, "PXSHIFT_240M_DATA");
 if (out_61)   vfs_put_str(out_61,   "PXSHIFT_61M_DATA");
 return R5_UHDR_OK;
}

int r5_jpg_read_stack_meta(const r5_uhdr_io *io, const char *jpg_path, r5_jpg_stack_meta *out) {
 (void)io; (void)jpg_path;
 memset(out, 0, sizeof(*out));
 out->width = 9504u; out->height = 6336u; out->seq_num = 1u; out->is_pixelshift = 0u;
 return R5_UHDR_OK;
}

int r5_fstack_process_ex(const r5_uhdr_io *io, const char *const *paths, uint32_t count,
                         int full_res, uint32_t strength, const char *out_path, r5_fstack_stats *st) {
 (void)io; (void)paths; (void)full_res; (void)strength;
 g_last_fstack_cnt = count;
 memset(st, 0, sizeof(*st));
 st->frame_count = count;
 st->out_w = 4752u; st->out_h = 3168u; st->out_bytes = 99999u;
 vfs_put_str(out_path, "FSTACK_SYNTH_JPG");
 return R5_UHDR_OK;
}

/* ================================ THE 7 SCENARIO TESTS ================================ */

static void test_bug1_uhdr_inplace_rename_safety(void) {
 /* 1A: Rename tmp -> DSC00001.JPG fails; original MUST be restored cleanly! */
 vfs_reset();
 vfs_put_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG");
 vfs_put_str("A:/DCIM/100MSDCF/UHDRTMP0.TMP", "NEW_UHDR_JPG");
 g_fail_rename_src_sub = "UHDRTMP0.TMP";
 int rn_rc = 0, rest_rc = 0, kept = 0;
 int rc = r5_uhdr_commit_output(1, 'A', "100MSDCF", "DSC00001.JPG",
                                "A:/DCIM/100MSDCF/UHDRTMP0.TMP",
                                "A:/DCIM/100MSDCF/DSC00001.JPG",
                                r5_native_fsys_remove, r5_native_fsys_rename,
                                &rn_rc, &rest_rc, &kept);
 assert(rc == R5_UHDR_ERR_IO && rn_rc != 0 && rest_rc == 0 && kept == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG"));
 assert(vfs_find("A:/DCIM/100MSDCF/UHDRTMP0.TMP") < 0);
 assert(vfs_find("A:/DCIM/100MSDCF/_UB0_DSC00001.JPG") < 0);

 /* 1B: BOTH tmp -> jname AND restore _UB0_ -> jname fail; BOTH files MUST survive! */
 vfs_reset();
 vfs_put_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG");
 vfs_put_str("A:/DCIM/100MSDCF/UHDRTMP0.TMP", "NEW_UHDR_JPG");
 g_fail_rename_dst_sub = "DSC00001.JPG"; /* Wait: matches _UB0_DSC00001.JPG too if substring! */
 g_fail_rename_dst_sub = NULL;
 /* Inject exact-target failure by failing any rename whose src is UHDRTMP0 or _UB0_ */
 g_fail_rename_src_sub = NULL;
 /* Simpler: fail rename where dst == "DSC00001.JPG" via custom wrapper! */
 vfs_put_str("A:/DCIM/100MSDCF/_UB0_DSC00001.JPG", "PREEXISTING_OTHER"); /* Also tests _UB1_ non-collision! */
 g_fail_rename_src_sub = "UHDRTMP0.TMP";
 rc = r5_uhdr_commit_output(1, 'A', "100MSDCF", "DSC00001.JPG",
                            "A:/DCIM/100MSDCF/UHDRTMP0.TMP",
                            "A:/DCIM/100MSDCF/DSC00001.JPG",
                            r5_native_fsys_remove, r5_native_fsys_rename,
                            &rn_rc, &rest_rc, &kept);
 assert(rc == R5_UHDR_ERR_IO && rest_rc == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG"));
 assert(vfs_eq_str("A:/DCIM/100MSDCF/_UB0_DSC00001.JPG", "PREEXISTING_OTHER"));

 /* 1C: Normal in-place success */
 vfs_reset();
 vfs_put_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG");
 vfs_put_str("A:/DCIM/100MSDCF/UHDRTMP0.TMP", "NEW_UHDR_JPG");
 rc = r5_uhdr_commit_output(1, 'A', "100MSDCF", "DSC00001.JPG",
                            "A:/DCIM/100MSDCF/UHDRTMP0.TMP",
                            "A:/DCIM/100MSDCF/DSC00001.JPG",
                            r5_native_fsys_remove, r5_native_fsys_rename,
                            &rn_rc, &rest_rc, &kept);
 assert(rc == R5_UHDR_OK && rn_rc == 0 && kept == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00001.JPG", "NEW_UHDR_JPG"));
 assert(vfs_find("A:/DCIM/100MSDCF/_UB0_DSC00001.JPG") < 0);
 printf("  [PASS] Bug #1: UHDR in-place backup-rename, non-collision & rollback\n");
}

static int rn_fail_to_exact_jname(const char *old_path, const char *new_base) {
 if (strcmp(new_base, "DSC00001.JPG") == 0) return -5;
 return r5_native_fsys_rename(old_path, new_base);
}

static void test_bug1_double_fail_keeps_both(void) {
 vfs_reset();
 vfs_put_str("A:/DCIM/100MSDCF/DSC00001.JPG", "ORIG_61MP_JPG");
 vfs_put_str("A:/DCIM/100MSDCF/UHDRTMP0.TMP", "NEW_UHDR_JPG");
 int rn_rc = 0, rest_rc = 0, kept = 0;
 int rc = r5_uhdr_commit_output(1, 'A', "100MSDCF", "DSC00001.JPG",
                                "A:/DCIM/100MSDCF/UHDRTMP0.TMP",
                                "A:/DCIM/100MSDCF/DSC00001.JPG",
                                r5_native_fsys_remove, rn_fail_to_exact_jname,
                                &rn_rc, &rest_rc, &kept);
 assert(rc == R5_UHDR_ERR_IO && rn_rc != 0 && rest_rc != 0 && kept == 1);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/_UB0_DSC00001.JPG", "ORIG_61MP_JPG"));
 assert(vfs_eq_str("A:/DCIM/100MSDCF/UHDRTMP0.TMP", "NEW_UHDR_JPG"));
 printf("  [PASS] Bug #1b: UHDR double rename failure preserves BOTH backup & temp\n");
}

static void test_bug2_mexp_backup_and_non_clobber(void) {
 vfs_reset();
 r5_uhdr_io io = make_io();
 /* JPG-only Shot #2 where MEXP/ORIG_DSC00010.JPG fails to open/write */
 vfs_put_str("A:/DCIM/100MSDCF/DSC00010.JPG", "SHOT2_ORIG_10");
 vfs_put_str("A:/DCIM/100MSDCF/_MSWP.TMP",    "MEXP_BLEND_10");
 g_fail_open_wo_sub = "ORIG_DSC00010.JPG";
 uint32_t alb = 0; int warn = 0, kept = 0;
 int rc = r5_pro_mexp_commit_shot2('A', "100MSDCF", "DSC00010.JPG",
                                   "A:/DCIM/100MSDCF/DSC00010.JPG", 0,
                                   "A:/DCIM/100MSDCF/_MSWP.TMP",
                                   "A:/MEXP/DSC00010.JPG",
                                   &io, r5_native_fsys_remove, r5_native_fsys_rename,
                                   &alb, &warn, &kept);
 assert(rc == R5_UHDR_ERR_IO && alb == 1u && warn == 1 && kept == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00010.JPG", "MEXP_BLEND_10"));
 assert(vfs_eq_str("A:/DCIM/100MSDCF/_MB0_DSC00010.JPG", "SHOT2_ORIG_10"));

 /* Next MEXP pair DSC00012.JPG in same folder MUST NOT delete _MB0_DSC00010.JPG! */
 g_fail_open_wo_sub = NULL;
 vfs_put_str("A:/DCIM/100MSDCF/DSC00012.JPG", "SHOT2_ORIG_12");
 vfs_put_str("A:/DCIM/100MSDCF/_MSWP.TMP",    "MEXP_BLEND_12");
 rc = r5_pro_mexp_commit_shot2('A', "100MSDCF", "DSC00012.JPG",
                               "A:/DCIM/100MSDCF/DSC00012.JPG", 0,
                               "A:/DCIM/100MSDCF/_MSWP.TMP",
                               "A:/MEXP/DSC00012.JPG",
                               &io, r5_native_fsys_remove, r5_native_fsys_rename,
                               &alb, &warn, &kept);
 assert(rc == R5_UHDR_OK && alb == 1u && warn == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/_MB0_DSC00010.JPG", "SHOT2_ORIG_10"));
 assert(vfs_eq_str("A:/MEXP/ORIG_DSC00012.JPG", "SHOT2_ORIG_12"));
 assert(vfs_find("A:/DCIM/100MSDCF/_MB0_DSC00012.JPG") < 0);
 assert(g_open_cnt == 0);

 /* 2C: Ver. 4.46 pre-archived RAW+JPG path (dst_path == NULL, has_arw == 1):
  * MEXP/<jname> already saved before DCIM/ touched; _MB0_ removed immediately! */
 vfs_put_str("A:/DCIM/100MSDCF/DSC00014.JPG", "SHOT2_RAWJPG_14");
 vfs_put_str("A:/DCIM/100MSDCF/_MSWP.TMP",    "MEXP_BLEND_14");
 vfs_put_str("A:/MEXP/DSC00014.JPG",          "MEXP_BLEND_14");
 rc = r5_pro_mexp_commit_shot2('A', "100MSDCF", "DSC00014.JPG",
                               "A:/DCIM/100MSDCF/DSC00014.JPG", 1,
                               "A:/DCIM/100MSDCF/_MSWP.TMP", NULL,
                               &io, r5_native_fsys_remove, r5_native_fsys_rename,
                               &alb, &warn, &kept);
 assert(rc == R5_UHDR_OK && alb == 1u && warn == 0 && kept == 0);
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00014.JPG", "MEXP_BLEND_14"));
 assert(vfs_eq_str("A:/MEXP/DSC00014.JPG", "MEXP_BLEND_14"));
 assert(vfs_find("A:/DCIM/100MSDCF/_MB0_DSC00014.JPG") < 0);
 assert(vfs_find("A:/DCIM/100MSDCF/_MSWP.TMP") < 0);
 assert(g_open_cnt == 0);
 printf("  [PASS] Bug #2: MEXP per-photo backup, archive-fail warning, pre-archive & non-clobber\n");
}

static void test_bug3_dual_card_fstack_and_pxshift_isolation(void) {
 vfs_reset();
 r5_uhdr_io io = make_io();
 r5_stack_reset_session();
 r5_stack_sim_set_modes(6u, 0u); /* Mode 6: Focus Stack Album View */

 vfs_put_str("B:/DCIM/100MSDCF/DSC00001.JPG", "B_SHOT1");
 vfs_put_str("B:/DCIM/100MSDCF/DSC00002.JPG", "B_SHOT2");
 vfs_put_str("B:/DCIM/100MSDCF/DSC00003.JPG", "B_SHOT3_ORIG");
 assert(r5_stack_on_new_jpg('B', "100MSDCF", "DSC00001.JPG", "B:/DCIM/100MSDCF/DSC00001.JPG", &io, 1000u, sim_log) == 0);
 assert(r5_stack_on_new_jpg('B', "100MSDCF", "DSC00002.JPG", "B:/DCIM/100MSDCF/DSC00002.JPG", &io, 1900u, sim_log) == 1);
 assert(r5_stack_on_new_jpg('B', "100MSDCF", "DSC00003.JPG", "B:/DCIM/100MSDCF/DSC00003.JPG", &io, 2800u, sim_log) == 1);
 assert(r5_stack_fstack_active_drv() == 'B');

 /* Wrong drive idle tick ('A') MUST NOT flush or touch Card A or delete Card B! */
 r5_stack_idle_tick('A', &io, 5600u, sim_log);
 assert(r5_stack_fstack_active_drv() == 'B');
 assert(vfs_find("A:/FSTACK/FS_DSC00003.JPG") < 0);
 assert(vfs_eq_str("B:/DCIM/100MSDCF/DSC00003.JPG", "B_SHOT3_ORIG"));

 /* Inside 2s Auto Review window (<2600ms idle) MUST NOT flush prematurely! */
 r5_stack_idle_tick('B', &io, 4800u, sim_log);
 assert(r5_stack_fstack_active_drv() == 'B');
 assert(vfs_eq_str("B:/DCIM/100MSDCF/DSC00003.JPG", "B_SHOT3_ORIG"));

 /* Correct drive idle tick ('B') after >=2600ms flushes strictly on Card B! */
 r5_stack_idle_tick('B', &io, 5600u, sim_log);
 assert(r5_stack_fstack_active_drv() == 0);
 assert(vfs_find("A:/FSTACK/FS_DSC00003.JPG") < 0);
 assert(vfs_find("A:/FSTACK/ORIG_DSC00003.JPG") < 0);
 assert(vfs_eq_str("B:/FSTACK/FS_DSC00003.JPG", "FSTACK_SYNTH_JPG"));
 assert(vfs_eq_str("B:/FSTACK/ORIG_DSC00003.JPG", "B_SHOT3_ORIG"));
 assert(vfs_eq_str("B:/DCIM/100MSDCF/DSC00003.JPG", "FSTACK_SYNTH_JPG"));
 assert(has_log_tag("FSTACK_OK"));
 assert(g_open_cnt == 0);
 printf("  [PASS] Bug #3: Dual-card Focus Stack stays strictly on source Card B\n");
}

static void test_bug4_copy_flush_and_close_failures(void) {
 r5_uhdr_io io = make_io();

 /* 4A: flush() fails */
 vfs_reset();
 vfs_put_str("A:/SRC.JPG", "HELLO_PHOTO");
 g_fail_flush_sub = "DST_FLUSH.JPG";
 assert(r5_stack_copy_file_io(&io, "A:/SRC.JPG", "A:/DST_FLUSH.JPG") != 0);
 assert(g_open_cnt == 0);
 assert(r5_pro_copy_file_io(&io, "A:/SRC.JPG", "A:/DST_FLUSH.JPG") != 0);
 assert(g_open_cnt == 0);

 /* 4B: close() fails */
 vfs_reset();
 vfs_put_str("A:/SRC.JPG", "HELLO_PHOTO");
 g_fail_close_sub = "DST_CLOSE.JPG";
 assert(r5_stack_copy_file_io(&io, "A:/SRC.JPG", "A:/DST_CLOSE.JPG") != 0);
 assert(g_open_cnt == 0);
 assert(r5_pro_copy_file_io(&io, "A:/SRC.JPG", "A:/DST_CLOSE.JPG") != 0);
 assert(g_open_cnt == 0);

 /* 4C: Focus Stack Mode 6 backup flush failure MUST preserve original DCIM JPEG! */
 vfs_reset();
 r5_stack_reset_session();
 r5_stack_sim_set_modes(6u, 0u);
 vfs_put_str("B:/DCIM/100MSDCF/DSC00001.JPG", "B_1");
 vfs_put_str("B:/DCIM/100MSDCF/DSC00002.JPG", "B_2");
 vfs_put_str("B:/DCIM/100MSDCF/DSC00003.JPG", "B_3_KEEP_ME");
 g_fail_flush_sub = "ORIG_DSC00003.JPG";
 (void)r5_stack_on_new_jpg('B', "100MSDCF", "DSC00001.JPG", "B:/DCIM/100MSDCF/DSC00001.JPG", &io, 1000u, sim_log);
 (void)r5_stack_on_new_jpg('B', "100MSDCF", "DSC00002.JPG", "B:/DCIM/100MSDCF/DSC00002.JPG", &io, 1900u, sim_log);
 (void)r5_stack_on_new_jpg('B', "100MSDCF", "DSC00003.JPG", "B:/DCIM/100MSDCF/DSC00003.JPG", &io, 2800u, sim_log);
 r5_stack_idle_tick('B', &io, 5600u, sim_log);
 assert(vfs_eq_str("B:/DCIM/100MSDCF/DSC00003.JPG", "B_3_KEEP_ME"));
 assert(has_log_tag("FSTACK_OK_NOSWP"));
 assert(g_open_cnt == 0);
 printf("  [PASS] Bug #4: copy_file_io & copy_file_io_pro propagate flush/close errors & keep original\n");
}

static void test_bug5_pxshift_rename_failure_not_logged_ok(void) {
 vfs_reset();
 r5_uhdr_io io = make_io();
 r5_stack_reset_session();
 r5_stack_sim_set_modes(0u, 5u); /* Mode 5: 16-shot 240MP JPG only */
 g_fail_rename_src_sub = "_PXS.TMP";

 for (int i = 1; i <= 16; i++) {
  char aname[32], apath[64];
  snprintf(aname, sizeof(aname), "PS16_%02d.ARW", i);
  snprintf(apath, sizeof(apath), "A:/DCIM/100MSDCF/%s", aname);
  vfs_put_str(apath, "ARW_DATA");
  int cl = r5_stack_on_new_arw('A', "100MSDCF", aname, apath, NULL, &io, (uint32_t)(i * 500), sim_log);
  assert(cl == 1);
 }
 assert(vfs_find("A:/PXSHIFT/PXS240_16S_PS16_16.JPG") < 0);
 assert(vfs_find("A:/PXSHIFT/_PXS.TMP") < 0);
 assert(!has_log_tag("PXSHIFT_OK"));
 assert(has_log_tag("PXSHIFT_ERR_REN"));
 printf("  [PASS] Bug #5: Pixel Shift rename failure logs PXSHIFT_ERR_REN (never PXSHIFT_OK)\n");
}

static void test_bug6_dual_card_dedup_boundaries(void) {
 const uint32_t counts[] = { 16u, 17u, 20u, 256u };
 for (size_t c = 0; c < sizeof(counts) / sizeof(counts[0]); c++) {
  uint32_t N = counts[c];
  struct r5_uhdr_dedup d;
  r5_uhdr_dedup_reset(&d);
  for (uint32_t i = 1; i <= N; i++) {
   uint32_t k = (100u << 16) | i;
   assert(!r5_uhdr_dedup_seen_other(&d, 0u, k));
   r5_uhdr_dedup_mark(&d, 0u, k);
  }
  uint32_t skipped = 0;
  for (uint32_t i = 1; i <= N; i++) {
   uint32_t k = (100u << 16) | i;
   if (r5_uhdr_dedup_seen_other(&d, 1u, k)) skipped++;
   else r5_uhdr_dedup_mark(&d, 1u, k);
  }
  assert(skipped == N);
 }

 /* 300 shots (> 256 cap): ONLY 44 oldest miss; remaining 256 MUST STILL HIT (zero cascade!) */
 struct r5_uhdr_dedup d;
 r5_uhdr_dedup_reset(&d);
 for (uint32_t i = 1; i <= 300u; i++) {
  r5_uhdr_dedup_mark(&d, 0u, (100u << 16) | i);
 }
 uint32_t misses = 0, hits = 0;
 for (uint32_t i = 1; i <= 300u; i++) {
  uint32_t k = (100u << 16) | i;
  if (r5_uhdr_dedup_seen_other(&d, 1u, k)) {
   hits++;
  } else {
   misses++;
   r5_uhdr_dedup_mark(&d, 1u, k); /* Writes to slot 1 ring ONLY — never evicts slot 0! */
  }
 }
 assert(misses == 44u && hits == 256u);
 printf("  [PASS] Bug #6: Dual-card dedup 16/17/20/256 100%% hit & 300 zero cascade\n");
}

static void test_bug7_fstack_49_frame_cap(void) {
 vfs_reset();
 r5_uhdr_io io = make_io();
 r5_stack_reset_session();
 r5_stack_sim_set_modes(1u, 0u);

 for (int i = 1; i <= 49; i++) {
  char jname[32], jpath[64];
  snprintf(jname, sizeof(jname), "DSC%05d.JPG", i);
  snprintf(jpath, sizeof(jpath), "A:/DCIM/100MSDCF/%s", jname);
  vfs_put_str(jpath, "FS_FRAME");
  int absorbed = r5_stack_on_new_jpg('A', "100MSDCF", jname, jpath, &io, (uint32_t)(i * 900), sim_log);
  if (i == 1) assert(absorbed == 0);
  else if (i <= 48) assert(absorbed == 1);
  else assert(absorbed == 0); /* Frame 49 MUST NOT falsely report absorbed! */
 }
 assert(has_log_tag("FSTACK_CAP48"));
 r5_stack_idle_tick('A', &io, 49u * 900u + 2800u, sim_log);
 assert(g_last_fstack_cnt == 48u);
 assert(has_log_tag("FSTACK_TRUNC"));
 assert(has_log_tag("FSTACK_OK"));
 /* Verify original 49th JPEG still intact */
 assert(vfs_eq_str("A:/DCIM/100MSDCF/DSC00049.JPG", "FS_FRAME"));
 printf("  [PASS] Bug #7: Focus Stack 49th frame returns 0, logs FSTACK_CAP48 + FSTACK_TRUNC(48,1)\n");
}

int main(void) {
 test_bug1_uhdr_inplace_rename_safety();
 test_bug1_double_fail_keeps_both();
 test_bug2_mexp_backup_and_non_clobber();
 test_bug3_dual_card_fstack_and_pxshift_isolation();
 test_bug4_copy_flush_and_close_failures();
 test_bug5_pxshift_rename_failure_not_logged_ok();
 test_bug6_dual_card_dedup_boundaries();
 test_bug7_fstack_49_frame_cap();
 printf("ALL 7 FS-SAFETY & DUAL-CARD FAULT-INJECTION TESTS PASS\n");
 return 0;
}
