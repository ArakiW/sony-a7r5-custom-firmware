/* Ver. 4.50 Standalone Stacking Suite Runtime:
 *  - MID 0x63f: 智能景深合成 (Focus Stacking, inside 拍摄 -> 驱动模式)
 *  - MID 0x640: 2.4亿高像素合成 (4/16-Shot Pixel Shift, inside 拍摄 -> 驱动模式)
 * Pure freestanding C11, -mgeneral-regs-only, zero external libraries. */
#include "r5_stack_runtime.h"

#ifndef R5_STACK_HOST_TEST
#include "r5_uhdr_runtime.h"
#include "r5_video_burst.h"
#include "r5_lut_directory.h"
#include "r5_native_lut_directory.h"
#include "r5_runtime_session.h"

extern void *r5_stage411_dlsym(void *, const char *);
extern int r5_native_fsys_mkdir(const char *);
extern int r5_native_fsys_remove(const char *);
extern int r5_native_fsys_rename(const char *, const char *);
extern const unsigned char r5_native_menu_template[0xc0];
extern const unsigned char r5_native_row_template[0x80];
extern void r5_native_menu_insert(void *, const void *, const void *);
extern void r5_native_row_insert(void *, const void *, const void *);
#elif defined(R5_STACK_SIM_TEST)
extern int r5_native_fsys_mkdir(const char *);
extern int r5_native_fsys_remove(const char *);
extern int r5_native_fsys_rename(const char *, const char *);
#endif

#define LOAD(p)      __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define STORE(p, v)  __atomic_store_n((p), (v), __ATOMIC_RELEASE)

#define STACK_CFG_FILE    "STACKCFG.BIN"
#define STACK_CFG_PENDING "STACKCFG.NEW"
#define STACK_CFG_MAGIC   0x54533552u /* "R5ST" */
#define STACK_CFG_VER_V1  1u
#define STACK_CFG_VER     2u
#define STACK_CFG_SIZE    16u

static uint32_t s_get32(const uint8_t *p) {
 return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void s_put32(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t s_crc32(const uint8_t *p, size_t n) {
 uint32_t c = ~0u;
 for (size_t i = 0; i < n; i++) {
  c ^= p[i];
  for (unsigned b = 0; b < 8; b++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
 }
 return ~c;
}

void r5_stack_encode_cfg(uint32_t fs_mode, uint32_t ps_mode, uint8_t out[16]) {
 s_put32(out + 0, STACK_CFG_MAGIC);
 s_put32(out + 4, (STACK_CFG_VER & 0xffffu) | ((fs_mode < R5_FSTACK_ROW_COUNT ? fs_mode : 0u) << 16) |
                  ((ps_mode < R5_PXSHIFT_ROW_COUNT ? ps_mode : 0u) << 24));
 s_put32(out + 8, 0u);
 s_put32(out + 12, s_crc32(out, 12u));
}

int r5_stack_decode_cfg(const uint8_t in[16], uint32_t *fs_mode, uint32_t *ps_mode) {
 if (!in || s_get32(in + 0) != STACK_CFG_MAGIC) return -1;
 if (s_get32(in + 12) != s_crc32(in, 12u)) return -1;
 uint32_t packed = s_get32(in + 4);
 uint32_t ver = packed & 0xffffu;
 if (ver != STACK_CFG_VER && ver != STACK_CFG_VER_V1) return -1;
 uint32_t fm = (packed >> 16) & 0xffu;
 uint32_t pm = (packed >> 24) & 0xffu;
 if (ver == STACK_CFG_VER_V1) {
  static const uint8_t k_fs_v1_map[4] = { 0u, 1u, 4u, 6u };
  if (fm >= 4u) return -1;
  fm = (uint32_t)k_fs_v1_map[fm];
 }
 if (fm >= R5_FSTACK_ROW_COUNT || pm >= R5_PXSHIFT_ROW_COUNT) return -1;
 if (fs_mode) *fs_mode = fm;
 if (ps_mode) *ps_mode = pm;
 return 0;
}

/* ---------------- Safe File Copy Helper (Strict read/write/flush/close checks) ---------------- */
int r5_stack_copy_file_io(const r5_uhdr_io *io, const char *src_path, const char *dst_path) {
 if (!io || !src_path || !dst_path) return -1;
 uint64_t fin = 0, fout = 0;
 uint8_t *buf = (uint8_t *)io->alloc(io->ctx, 65536u);
 if (!buf) return -1;
 int rc = -1;
 if (!io->open_ro(io->ctx, src_path, &fin)) {
  if (!io->open_wo(io->ctx, dst_path, &fout)) {
   rc = 0;
   for (;;) {
    uint64_t got = 0;
    if (io->read(io->ctx, fin, buf, 65536u, &got)) { rc = -1; break; }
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

static void copy_str_s(char *dst, const char *src, unsigned max_len) {
 unsigned i = 0;
 while (i + 1u < max_len && src && src[i]) { dst[i] = src[i]; i++; }
 dst[i] = 0;
}
static int str_eq_s(const char *a, const char *b) {
 while (*a && *b && *a == *b) { a++; b++; }
 return *a == *b;
}
static void build_path3_s(char *dst, char drv, const char *a, const char *b, const char *c) {
 char *p = dst;
 *p++ = drv; *p++ = ':'; *p++ = '/';
 while (a && *a) *p++ = *a++;
 if (b && *b) { *p++ = '/'; while (*b) *p++ = *b++; }
 if (c && *c) { *p++ = '/'; while (*c) *p++ = *c++; }
 *p = 0;
}
static void build_prefixed_name(char *dst, const char *prefix, const char *fname, const char *ext) {
 char *p = dst;
 while (*prefix) *p++ = *prefix++;
 unsigned i = 0;
 while (fname[i] && fname[i] != '.' && i < 16u) *p++ = fname[i++];
 while (*ext) *p++ = *ext++;
 *p = 0;
}
static void build_prefixed_full(char *dst, const char *prefix, const char *fname, unsigned cap) {
 unsigned i = 0;
 while (prefix && *prefix && i + 1u < cap) dst[i++] = *prefix++;
 while (fname && *fname && i + 1u < cap) dst[i++] = *fname++;
 dst[i] = 0;
}

static uint32_t g_fs_mode;
static uint32_t g_ps_mode;

#ifndef R5_STACK_HOST_TEST

static uint32_t g_cfg_dirty;
static uint32_t g_boot_done;
static uint32_t g_fs_rev, g_fs_gui_rev;
static uint32_t g_ps_rev, g_ps_gui_rev;

/* ---------------- Native Menus (0x63f, 0x640) ---------------- */
struct stack_pair { uint64_t key; const void *pointer; };
unsigned char r5_fstack_menu_descriptor[0xc0]  __attribute__((aligned(8)));
unsigned char r5_pxshift_menu_descriptor[0xc0] __attribute__((aligned(8)));
static unsigned char g_fs_rows[R5_FSTACK_ROW_COUNT][0x80]  __attribute__((aligned(8)));
static unsigned char g_ps_rows[R5_PXSHIFT_ROW_COUNT][0x80] __attribute__((aligned(8)));
static struct stack_pair g_menu_pairs[2];
static struct stack_pair g_fs_row_pairs[R5_FSTACK_ROW_COUNT];
static struct stack_pair g_ps_row_pairs[R5_PXSHIFT_ROW_COUNT];
static unsigned g_menus_init;

static void put32_m(unsigned char *b, unsigned o, uint32_t v) {
 b[o] = (unsigned char)v; b[o+1] = (unsigned char)(v >> 8);
 b[o+2] = (unsigned char)(v >> 16); b[o+3] = (unsigned char)(v >> 24);
}
static void putptr_m(unsigned char *b, unsigned o, const void *p) {
 uintptr_t v = (uintptr_t)p;
 for (unsigned i = 0; i < 8; i++) b[o + i] = (unsigned char)(v >> (i * 8));
}
static void bcopy_m(unsigned char *d, const unsigned char *s, unsigned n) {
 for (unsigned i = 0; i < n; i++) d[i] = s[i];
}

void r5_stack_force_fstack_off(void) {
 if (LOAD(&g_fs_mode) != 0u) {
  STORE(&g_fs_mode, 0u);
  STORE(&g_cfg_dirty, 1u);
  __atomic_fetch_add(&g_fs_rev, 1u, __ATOMIC_RELEASE);
 }
}
void r5_stack_force_pxshift_off(void) {
 if (LOAD(&g_ps_mode) != 0u) {
  STORE(&g_ps_mode, 0u);
  STORE(&g_cfg_dirty, 1u);
  __atomic_fetch_add(&g_ps_rev, 1u, __ATOMIC_RELEASE);
 }
}

unsigned r5_stack_fstack_selected(void) {
 if (r5_fstack_menu_blocked()) return 0u;
 uint32_t m = LOAD(&g_fs_mode); return m < R5_FSTACK_ROW_COUNT ? m : 0u;
}
int r5_stack_fstack_commit(unsigned raw) {
 unsigned n = (raw - R5_FSTACK_ROW_FIRST < R5_FSTACK_ROW_COUNT) ? (raw - R5_FSTACK_ROW_FIRST) : raw;
 if (n >= R5_FSTACK_ROW_COUNT || r5_fstack_menu_blocked()) return -1;
 STORE(&g_fs_mode, n);
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_fs_rev, 1u, __ATOMIC_RELEASE);
 if (n != 0u) {
  r5_uhdr_force_off();
  r5_pro_force_mexp_off();
  r5_pro_force_rf_crop_off();
  r5_stack_force_pxshift_off();
  r5_vidbst_force_burst_off();
 }
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}
unsigned r5_stack_fstack_gui_changed(void) {
 uint32_t r = LOAD(&g_fs_rev);
 if (r == g_fs_gui_rev) return 0u;
 g_fs_gui_rev = r; return 1u;
}

unsigned r5_stack_pxshift_selected(void) {
 if (r5_pxshift_menu_blocked()) return 0u;
 uint32_t m = LOAD(&g_ps_mode); return m < R5_PXSHIFT_ROW_COUNT ? m : 0u;
}
int r5_stack_pxshift_commit(unsigned raw) {
 unsigned n = (raw - R5_PXSHIFT_ROW_FIRST < R5_PXSHIFT_ROW_COUNT) ? (raw - R5_PXSHIFT_ROW_FIRST) : raw;
 if (n >= R5_PXSHIFT_ROW_COUNT || r5_pxshift_menu_blocked()) return -1;
 STORE(&g_ps_mode, n);
 STORE(&g_cfg_dirty, 1u);
 __atomic_fetch_add(&g_ps_rev, 1u, __ATOMIC_RELEASE);
 if (n != 0u) {
  r5_uhdr_force_off();
  r5_pro_force_mexp_off();
  r5_pro_force_rf_crop_off();
  r5_stack_force_fstack_off();
  r5_vidbst_force_burst_off();
 }
 r5_session_wake();
 r5_uhdr_wake();
 return 0;
}
unsigned r5_stack_pxshift_gui_changed(void) {
 uint32_t r = LOAD(&g_ps_rev);
 if (r == g_ps_gui_rev) return 0u;
 g_ps_gui_rev = r; return 1u;
}

static unsigned ret_yes(void) { return 1u; }

static void init_one_stack_menu(unsigned char *d, unsigned char (*rows)[0x80], struct stack_pair *rpairs,
                                uint32_t mid, uint32_t rfirst, uint32_t rcount,
                                uint32_t title_res, uint32_t name_res, uint32_t help_res, uint32_t icon_id,
                                unsigned (*get_fn)(void), int (*set_fn)(unsigned), int (*blk_fn)(void),
                                struct stack_pair *mpair) {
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
  put32_m(r, 0x20, ~0u); put32_m(r, 0x24, ~0u); put32_m(r, 0x28, ~0u); put32_m(r, 0x2c, ~0u);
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

static void stack_menus_init(void) {
 if (LOAD(&g_menus_init)) return;
 init_one_stack_menu(r5_fstack_menu_descriptor, g_fs_rows, g_fs_row_pairs,
                     R5_FSTACK_MENU_ID, R5_FSTACK_ROW_FIRST, R5_FSTACK_ROW_COUNT,
                     R5_FSTACK_TITLE_RESOURCE, R5_FSTACK_NAME_RESOURCE, R5_FSTACK_HELP_RESOURCE, 0x02001e74u,
                     r5_stack_fstack_selected, r5_stack_fstack_commit, r5_fstack_menu_blocked,
                     &g_menu_pairs[0]);
 init_one_stack_menu(r5_pxshift_menu_descriptor, g_ps_rows, g_ps_row_pairs,
                     R5_PXSHIFT_MENU_ID, R5_PXSHIFT_ROW_FIRST, R5_PXSHIFT_ROW_COUNT,
                     R5_PXSHIFT_TITLE_RESOURCE, R5_PXSHIFT_NAME_RESOURCE, R5_PXSHIFT_HELP_RESOURCE, 0x02001e75u,
                     r5_stack_pxshift_selected, r5_stack_pxshift_commit, r5_pxshift_menu_blocked,
                     &g_menu_pairs[1]);
 STORE(&g_menus_init, 1u);
}

void r5_stack_menu_register_extra(void *m) {
 stack_menus_init();
 r5_native_menu_insert(m, g_menu_pairs, g_menu_pairs + 2);
}
void r5_stack_rows_register_extra(void *m) {
 stack_menus_init();
 r5_native_row_insert(m, g_fs_row_pairs, g_fs_row_pairs + R5_FSTACK_ROW_COUNT);
 r5_native_row_insert(m, g_ps_row_pairs, g_ps_row_pairs + R5_PXSHIFT_ROW_COUNT);
}
unsigned r5_stack_menu_row_available(unsigned id) {
 if (id - R5_FSTACK_ROW_FIRST < R5_FSTACK_ROW_COUNT) return !r5_fstack_menu_blocked();
 if (id - R5_PXSHIFT_ROW_FIRST < R5_PXSHIFT_ROW_COUNT) return !r5_pxshift_menu_blocked();
 return 0u;
}

const char *r5_stack_menu_text(unsigned id) {
 if (id == R5_FSTACK_TITLE_RESOURCE) return "智能景深合成";
 if (id == R5_FSTACK_NAME_RESOURCE + 0u) {
  if (r5_fstack_menu_blocked()) {
   unsigned sig = r5_constraint_state_sig();
   if ((sig & 0xf0u) != 0u) return "锁:需关像素转换";
   if (((sig >> 8) & 0xffu) != 10u) return "锁:需开对焦包围";
   return "锁:需含JPG格式";
  }
  return "关闭";
 }
 if (id == R5_FSTACK_NAME_RESOURCE + 1u) return "15MP极速·标准景深(FSTACK)";
 if (id == R5_FSTACK_NAME_RESOURCE + 2u) return "15MP极速·柔和景深(防光晕)";
 if (id == R5_FSTACK_NAME_RESOURCE + 3u) return "15MP极速·锐利微距(FSTACK)";
 if (id == R5_FSTACK_NAME_RESOURCE + 4u) return "61MP高清·标准景深(FSTACK)";
 if (id == R5_FSTACK_NAME_RESOURCE + 5u) return "61MP高清·锐利微距(FSTACK)";
 if (id == R5_FSTACK_NAME_RESOURCE + 6u) return "15MP极速·标准(相册直看)";
 if (id == R5_FSTACK_HELP_RESOURCE) {
  if (r5_fstack_menu_blocked()) {
   unsigned sig = r5_constraint_state_sig();
   if ((sig & 0xf0u) != 0u) return "[已锁定] 与像素转换互斥，请先关闭原厂像素转换";
   if (((sig >> 8) & 0xffu) != 10u) return "[已锁定] 请先将上方「驱动模式」设为「对焦包围」且格式含JPG";
   return "[已锁定] 当前格式不含JPG，请将「文件格式」设为JPG或RAW+JPG";
  }
  return "[已就绪] 柔和/标准/锐利三档可调；对焦包围单组上限48张，停手2.6秒合成";
 }

 if (id == R5_PXSHIFT_TITLE_RESOURCE) return "多帧高像素合成";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 0u) {
  if (r5_pxshift_menu_blocked()) return "锁:需开像素转换";
  return "关闭";
 }
 if (id == R5_PXSHIFT_NAME_RESOURCE + 1u) return "4张·61MP色彩超采(相册看)";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 2u) return "8张·1.2亿+61MP(相册看)";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 3u) return "12张·1.8亿+61MP(相册看)";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 4u) return "16张·2.4亿+61MP(相册看)";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 5u) return "16张·仅2.4亿高清JPG";
 if (id == R5_PXSHIFT_NAME_RESOURCE + 6u) return "16张·61MP双超采(相册看)";
 if (id == R5_PXSHIFT_HELP_RESOURCE) {
  if (r5_pxshift_menu_blocked())
   return "[已锁定] 请先开启上方「像素转换多重拍摄」(4张或16张)";
  if (((r5_constraint_state_sig() >> 4) & 0xfu) == 2u)
   return "[16张已就绪] 4张61MP色彩超采/8张1.2亿/12张1.8亿/16张2.4亿(RAW+JPG可相册看)";
  return "[4张已就绪] 4张真全彩61MP色彩超采(零猜色/无摩尔纹,RAW+JPG可相册直看)";
 }
 return 0;
}

/* ---------------- eMMC Persistence ---------------- */
#define STK_RFLAGS (0x8000 | 0x20000 | 0x80000 | 0x800)
#define STK_WFLAGS (STK_RFLAGS | 1 | 0x40 | 0x80)

static int stack_cfg_io(int write_mode) {
 struct r5_lut_directory dir;
 struct r5_lut_directory_api api;
 void *(*alloc_fn)(size_t) = (void *)r5_stage411_dlsym(0, "malloc");
 void (*free_fn)(void *) = (void *)r5_stage411_dlsym(0, "free");
 if (!alloc_fn || !free_fn || r5_native_lut_directory_api_init(&api)) return -1;
 void *scratch = alloc_fn(65537u);
 if (!scratch) return -1;
 for (size_t i = 0; i < sizeof(dir); i++) ((uint8_t *)&dir)[i] = 0;
 int rc = r5_lut_directory_acquire(&dir, &api, scratch, 65537u);
 free_fn(scratch);
 if (rc) { if (dir.phase == 2) (void)r5_lut_directory_release(&dir); return -1; }

 uint8_t buf[STACK_CFG_SIZE];
 if (!write_mode) {
  int fd = dir.api.openat(dir.fd, STACK_CFG_FILE, STK_RFLAGS, 0);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t got = dir.api.read(fd, buf, STACK_CFG_SIZE);
   int c = dir.api.close(fd);
   uint32_t fm = 0, pm = 0;
   if (!c && got == (intptr_t)STACK_CFG_SIZE && !r5_stack_decode_cfg(buf, &fm, &pm)) {
    STORE(&g_fs_mode, fm);
    STORE(&g_ps_mode, pm);
    rc = 0;
   } else rc = -1;
  }
 } else {
  r5_stack_encode_cfg(LOAD(&g_fs_mode), LOAD(&g_ps_mode), buf);
  (void)dir.api.unlinkat(dir.fd, STACK_CFG_PENDING, 0);
  int fd = dir.api.openat(dir.fd, STACK_CFG_PENDING, STK_WFLAGS, 0600);
  if (fd < 0) { rc = -1; }
  else {
   intptr_t wr = dir.api.write(fd, buf, STACK_CFG_SIZE);
   int fs = (wr == (intptr_t)STACK_CFG_SIZE) ? dir.api.sync(fd) : -1;
   int cl = dir.api.close(fd);
   rc = (!fs && !cl && !dir.api.renameat(dir.fd, STACK_CFG_PENDING, dir.fd, STACK_CFG_FILE) &&
         !dir.api.sync(dir.fd)) ? 0 : -1;
   if (rc) (void)dir.api.unlinkat(dir.fd, STACK_CFG_PENDING, 0);
  }
 }
 (void)r5_lut_directory_release(&dir);
 return rc;
}

void r5_stack_boot(void) {
 if (LOAD(&g_boot_done)) return;
 if (!stack_cfg_io(0)) {
  __atomic_fetch_add(&g_fs_rev, 1u, __ATOMIC_RELEASE);
  __atomic_fetch_add(&g_ps_rev, 1u, __ATOMIC_RELEASE);
 }
#if defined(R5_MODULAR_BUILD)
#if !R5_FEAT_FOCUS_STACK
 STORE(&g_fs_mode, 0u);
#endif
#if !R5_FEAT_PIXEL_SHIFT
 STORE(&g_ps_mode, 0u);
#endif
#endif
 STORE(&g_boot_done, 1u);
}

void r5_stack_service(void) {
 if (!LOAD(&g_boot_done)) r5_stack_boot();
 uint32_t one = 1u;
 if (__atomic_compare_exchange_n(&g_cfg_dirty, &one, 0u, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
  (void)stack_cfg_io(1);
 }
}

uint32_t r5_stack_fstack_mode(void) { return LOAD(&g_fs_mode); }
uint32_t r5_stack_pxshift_mode(void) { return LOAD(&g_ps_mode); }
int r5_stack_any_enabled(void) { return LOAD(&g_fs_mode) != 0u || LOAD(&g_ps_mode) != 0u; }

#endif /* !R5_STACK_HOST_TEST (menu/eMMC block) */

#if !defined(R5_STACK_HOST_TEST) || defined(R5_STACK_SIM_TEST)
#ifdef R5_STACK_SIM_TEST
void r5_stack_sim_set_modes(uint32_t fs_mode, uint32_t ps_mode) {
 STORE(&g_fs_mode, fs_mode);
 STORE(&g_ps_mode, ps_mode);
}
#endif

/* Safe atomic same-dir swap for Album-View modes (Pixel Shift & Focus Stack):
 *  1) Backup original into <folder>/ORIG_<name> (strict flush+close)
 *  2) Copy synthesized JPEG into DCIM/<dir>/<swp_name> (strict flush+close)
 *  3) Rename original -> non-colliding _XB0_<jname> (never unlink original first!)
 *  4) Rename swp -> <jname>; remove _XB0_ ONLY on success, restore on failure. */
static int safe_album_swap(char drv, const char *dname, const char *orig_path,
                           const char *orig_jname, const char *src_synth,
                           const char *bak_path, const char *swp_name,
                           const char *bak_pfx0, const char *bak_pfx1,
                           const r5_uhdr_io *io) {
 if (!drv || !dname || !dname[0] || !orig_path || !orig_jname || !orig_jname[0] ||
     !src_synth || !bak_path || !swp_name || !io) return -1;
 /* Guard against cross-card mixup: orig_path MUST live on drv! */
 if (orig_path[0] != drv || orig_path[1] != ':') return -2;

 char p_swp[64], bk_name[32], p_bk[64];
 build_path3_s(p_swp, drv, "DCIM", dname, swp_name);
 (void)r5_native_fsys_remove(p_swp);

 if (r5_stack_copy_file_io(io, orig_path, bak_path) != 0) {
  return -3; /* Backup failed (incl. flush/close); keep original untouched */
 }
 if (r5_stack_copy_file_io(io, src_synth, p_swp) != 0) {
  (void)r5_native_fsys_remove(p_swp);
  return -4;
 }

 build_prefixed_full(bk_name, bak_pfx0, orig_jname, sizeof(bk_name));
 build_path3_s(p_bk, drv, "DCIM", dname, bk_name);
 if (r5_native_fsys_rename(orig_path, bk_name) != 0) {
  build_prefixed_full(bk_name, bak_pfx1, orig_jname, sizeof(bk_name));
  build_path3_s(p_bk, drv, "DCIM", dname, bk_name);
  if (r5_native_fsys_rename(orig_path, bk_name) != 0) {
   (void)r5_native_fsys_remove(p_swp);
   return -5; /* Original still intact */
  }
 }

 if (r5_native_fsys_rename(p_swp, orig_jname) == 0) {
  (void)r5_native_fsys_remove(p_bk);
  return 0;
 }
 /* Swap failed: try restoring original from p_bk -> orig_jname */
 if (r5_native_fsys_rename(p_bk, orig_jname) == 0) {
  (void)r5_native_fsys_remove(p_swp);
 }
 /* If restore also failed, keep both p_bk and p_swp (plus bak_path) recoverable! */
 return -6;
}

/* ---------------- Pixel Shift Auto-Collector (4-Shot / 16-Shot) ---------------- */
static uint32_t g_ps_group_id;
static uint8_t  g_ps_total;
static char     g_ps_drv;
static uint32_t g_ps_mask;
static uint32_t g_ps_last_ms;
static char     g_ps_paths[R5_PXSHIFT_MAX_FRAMES][64];
static char     g_ps_last_dir[16];
static char     g_ps_last_aname[16];
static char     g_ps_last_jpg[64];
static char     g_ps_last_jname[16];

/* ---------------- Focus Stacking Auto-Collector (Up to 48 Shots) ---------------- */
static uint32_t g_fs_cnt;
static uint32_t g_fs_dropped;
static uint32_t g_fs_w, g_fs_h;
static uint32_t g_fs_last_ms;
static uint32_t g_fs_any_seq;
static char     g_fs_drv;
static char     g_fs_dir[16];
static char     g_fs_last_jname[16];
static char     g_fs_paths[R5_FSTACK_MAX_FRAMES][64];

int r5_stack_collecting_active(uint32_t now_ms) {
 if (g_ps_mask != 0u && g_ps_total != 0u && (now_ms - g_ps_last_ms) < 25000u) return 1;
 if (g_fs_cnt != 0u && (now_ms - g_fs_last_ms) < 12000u) return 1;
 return 0;
}

char r5_stack_fstack_active_drv(void) {
 return (g_fs_cnt > 0u) ? g_fs_drv : 0;
}

void r5_stack_reset_session(void) {
 g_ps_group_id = 0; g_ps_total = 0; g_ps_drv = 0; g_ps_mask = 0; g_ps_last_ms = 0;
 g_ps_last_dir[0] = 0; g_ps_last_aname[0] = 0; g_ps_last_jpg[0] = 0; g_ps_last_jname[0] = 0;
 g_fs_cnt = 0; g_fs_dropped = 0; g_fs_w = 0; g_fs_h = 0; g_fs_last_ms = 0; g_fs_any_seq = 0;
 g_fs_drv = 0; g_fs_dir[0] = 0; g_fs_last_jname[0] = 0;
}

int r5_stack_on_new_arw(char drv, const char *dname, const char *aname,
                        const char *arw_path, const char *paired_jpg_path,
                        const r5_uhdr_io *io, uint32_t now_ms, r5_stack_log_fn log_fn) {
 uint32_t mode = LOAD(&g_ps_mode);
 if (!mode || !io || !arw_path) return 0;

 r5_pxshift_meta pm;
 if (r5_arw_read_pixelshift_info(io, arw_path, &pm) != R5_UHDR_OK) return 0;
 if (pm.group_id == 0u || (pm.total_shots != 4u && pm.total_shots != 16u) ||
     pm.shot_num == 0u || pm.shot_num > pm.total_shots) {
  return 0;
 }

 /* Dual-card guard: if this exact Pixel Shift group is already being collected on another slot,
  * claim it (skip UHDR) without mixing paths across drives! */
 if (pm.group_id == g_ps_group_id && g_ps_drv != 0 && drv != g_ps_drv) {
  if (log_fn) {
   uint32_t dv[4] = { mode, pm.group_id, (uint32_t)(unsigned char)g_ps_drv, (uint32_t)(unsigned char)drv };
   (void)log_fn((unsigned)drv, "PXSHIFT_SKIP_DUP", aname, 0, dv, 4);
  }
  return 1;
 }

 if (pm.group_id != g_ps_group_id || pm.total_shots != g_ps_total) {
  g_ps_group_id = pm.group_id;
  g_ps_total    = pm.total_shots;
  g_ps_drv      = drv;
  g_ps_mask     = 0u;
  g_ps_last_jpg[0] = 0;
  g_ps_last_jname[0] = 0;
  if (log_fn) {
   uint32_t cv[3] = { mode, pm.total_shots, pm.group_id };
   (void)log_fn((unsigned)drv, "PXSHIFT_COLLECT", aname, 0, cv, 3);
  }
 }
 uint32_t idx = (uint32_t)(pm.shot_num - 1u);
 copy_str_s(g_ps_paths[idx], arw_path, sizeof(g_ps_paths[idx]));
 g_ps_mask |= (1u << idx);
 g_ps_last_ms = now_ms;
 copy_str_s(g_ps_last_dir, dname, sizeof(g_ps_last_dir));
 copy_str_s(g_ps_last_aname, aname, sizeof(g_ps_last_aname));
 if (paired_jpg_path && paired_jpg_path[0] && paired_jpg_path[0] == drv) {
  copy_str_s(g_ps_last_jpg, paired_jpg_path, sizeof(g_ps_last_jpg));
  build_prefixed_name(g_ps_last_jname, "", aname, ".JPG");
 }

 uint32_t want_mask = (1u << pm.total_shots) - 1u;
 if (g_ps_mask != want_mask) return 1; /* Still collecting remaining frames */

 /* All 4 or 16 frames collected! Select 4/8/12/16-shot synthesis mode and run! */
 char use_drv = g_ps_drv ? g_ps_drv : drv;
 char pdir[24]; build_path3_s(pdir, use_drv, "PXSHIFT", 0, 0);
 (void)r5_native_fsys_mkdir(pdir);

 uint32_t use_shots = 4u;
 const char *pfx_full = "PXS61_4S_";
 const char *pfx_61   = "P61_16S_";
 int want_full = 1, want_61 = 0, do_album = 1;
 if (pm.total_shots == 4u || mode == 1u) {
  use_shots = 4u; pfx_full = "PXS61_4S_"; want_full = 1; want_61 = 0; do_album = 1;
 } else if (mode == 2u) {
  use_shots = 8u; pfx_full = "PXS120_8S_"; pfx_61 = "P61_8S_"; want_full = 1; want_61 = 1; do_album = 1;
 } else if (mode == 3u) {
  use_shots = 12u; pfx_full = "PXS180_12S_"; pfx_61 = "P61_12S_"; want_full = 1; want_61 = 1; do_album = 1;
 } else if (mode == 4u) {
  use_shots = 16u; pfx_full = "PXS240_16S_"; pfx_61 = "P61_16S_"; want_full = 1; want_61 = 1; do_album = 1;
 } else if (mode == 5u) {
  use_shots = 16u; pfx_full = "PXS240_16S_"; want_full = 1; want_61 = 0; do_album = 0;
 } else { /* mode == 6u: 16-shot dual color+spatial supersampled 61MP */
  use_shots = 16u; pfx_61 = "PXS61_16S_"; want_full = 0; want_61 = 1; do_album = 1;
 }

 char fn_full[32], fn_61[32], tmp_full[64], fin_full[64], tmp_61[64], fin_61[64];
 build_prefixed_name(fn_full, pfx_full, g_ps_last_aname, ".JPG");
 build_prefixed_name(fn_61,   pfx_61,   g_ps_last_aname, ".JPG");
 build_path3_s(fin_full, use_drv, "PXSHIFT", fn_full, 0);
 build_path3_s(fin_61,   use_drv, "PXSHIFT", fn_61, 0);
 build_path3_s(tmp_full, use_drv, "PXSHIFT", "_PXS.TMP", 0);
 build_path3_s(tmp_61,   use_drv, "PXSHIFT", "_P61.TMP", 0);
 (void)r5_native_fsys_remove(tmp_full);
 (void)r5_native_fsys_remove(tmp_61);

 const char *arg_full = want_full ? tmp_full : 0;
 const char *arg_61   = want_61   ? tmp_61   : 0;

 /* Map Sony 16-shot groups: [0..3]=g1(0,+0.5), [4..7]=g0(0,0), [8..11]=g3(+0.5,+0.5), [12..15]=g2(+0.5,0) */
 const char *ptrs[R5_PXSHIFT_MAX_FRAMES];
 if (use_shots == 4u && pm.total_shots == 16u) {
  for (uint32_t i = 0; i < 4u; i++) ptrs[i] = g_ps_paths[4u + i];
 } else if (use_shots == 8u) {
  for (uint32_t i = 0; i < 4u; i++) { ptrs[i] = g_ps_paths[4u + i]; ptrs[4u + i] = g_ps_paths[8u + i]; }
 } else if (use_shots == 12u) {
  for (uint32_t i = 0; i < 4u; i++) {
   ptrs[i] = g_ps_paths[4u + i]; ptrs[4u + i] = g_ps_paths[i]; ptrs[8u + i] = g_ps_paths[8u + i];
  }
 } else {
  for (uint32_t i = 0; i < use_shots; i++) ptrs[i] = g_ps_paths[i];
 }

 if (log_fn) {
  uint32_t sv[5] = { mode, use_shots, pm.compression, pm.group_id, (uint32_t)(unsigned char)use_drv };
  (void)log_fn((unsigned)use_drv, "PXSHIFT_START", g_ps_last_aname, 0, sv, 5);
 }

 r5_pxshift_stats st;
 int rc = r5_pxshift_process(io, ptrs, use_shots, arg_full, arg_61, &st);
 (void)now_ms;

 /* Sony Fsys_Rename(old_full_path, new_basename) requires a same-directory basename as arg2! */
 if (rc == R5_UHDR_OK) {
  int rn_full = 0, rn_61 = 0;
  if (arg_full) {
   (void)r5_native_fsys_remove(fin_full);
   rn_full = r5_native_fsys_rename(tmp_full, fn_full);
   if (rn_full != 0) (void)r5_native_fsys_remove(tmp_full);
  }
  if (arg_61) {
   (void)r5_native_fsys_remove(fin_61);
   rn_61 = r5_native_fsys_rename(tmp_61, fn_61);
   if (rn_61 != 0) (void)r5_native_fsys_remove(tmp_61);
  }
  int src61_ok = arg_61 ? (rn_61 == 0) : (rn_full == 0);
  int swap_rc = 0;
  /* Album-view swap: ONLY when required output saved AND paired JPG lives on same drive */
  if (do_album && src61_ok && g_ps_last_jpg[0] && g_ps_last_dir[0] && g_ps_last_jname[0]) {
   const char *src61 = arg_61 ? fin_61 : fin_full;
   char fn_bak[32], p_bak[64];
   build_prefixed_name(fn_bak, "ORIG_", g_ps_last_aname, ".JPG");
   build_path3_s(p_bak, use_drv, "PXSHIFT", fn_bak, 0);
   swap_rc = safe_album_swap(use_drv, g_ps_last_dir, g_ps_last_jpg, g_ps_last_jname,
                             src61, p_bak, "_PSWP.TMP", "_PB0_", "_PB1_", io);
  }
  int ren_failed = (arg_full && rn_full != 0) || (arg_61 && rn_61 != 0);
  if (log_fn) {
   if (ren_failed) {
    const char *bad_name = (arg_full && rn_full != 0) ? fn_full : fn_61;
    uint32_t rv[5] = { mode, use_shots, (uint32_t)rn_full, (uint32_t)rn_61, (uint32_t)swap_rc };
    (void)log_fn((unsigned)use_drv, "PXSHIFT_ERR_REN", bad_name, R5_UHDR_ERR_IO, rv, 5);
   } else {
    uint32_t ov[7] = { mode, st.shot_count, st.out_w, st.out_h,
                       st.out_bytes ? st.out_bytes : st.preview_bytes, st.motion_permille,
                       (uint32_t)(unsigned char)use_drv };
    (void)log_fn((unsigned)use_drv, swap_rc ? "PXSHIFT_OK_NOSWP" : "PXSHIFT_OK",
                 arg_full ? fn_full : fn_61, swap_rc, ov, 7);
   }
  }
 } else {
  (void)r5_native_fsys_remove(tmp_full);
  (void)r5_native_fsys_remove(tmp_61);
  if (log_fn) {
   uint32_t ev[4] = { mode, use_shots, st.out_w, st.out_h };
   (void)log_fn((unsigned)use_drv, (rc == R5_UHDR_CANCELED) ? "PXSHIFT_CANCEL" : "PXSHIFT_ERR",
                g_ps_last_aname, rc, ev, 4);
  }
 }

 g_ps_group_id = 0; g_ps_total = 0; g_ps_drv = 0; g_ps_mask = 0; g_ps_last_jpg[0] = 0; g_ps_last_jname[0] = 0;
 return 1;
}

static void flush_fstack_burst(char expected_drv, const r5_uhdr_io *io, r5_stack_log_fn log_fn) {
 uint32_t mode = LOAD(&g_fs_mode);
 uint32_t cnt = g_fs_cnt;
 uint32_t dropped = g_fs_dropped;
 uint32_t any_seq = g_fs_any_seq;
 char use_drv = g_fs_drv;
 g_fs_cnt = 0; g_fs_dropped = 0; g_fs_any_seq = 0; g_fs_drv = 0;

 if (!mode || !io) return;
 if (cnt < 3u && !(cnt == 2u && any_seq)) return; /* Single normal shot -> ignore silently */
 if (!use_drv || (expected_drv && use_drv != expected_drv)) {
  if (log_fn) {
   uint32_t mv[3] = { mode, (uint32_t)(unsigned char)use_drv, (uint32_t)(unsigned char)expected_drv };
   (void)log_fn((unsigned)(use_drv ? use_drv : expected_drv), "FSTACK_DRV_MISMATCH",
                g_fs_last_jname, R5_UHDR_ERR_IO, mv, 3);
  }
  return;
 }

 char fdir[24]; build_path3_s(fdir, use_drv, "FSTACK", 0, 0);
 (void)r5_native_fsys_mkdir(fdir);

 char fn_out[32], tmp_out[64], fin_out[64];
 build_prefixed_name(fn_out, "FS_", g_fs_last_jname, ".JPG");
 build_path3_s(tmp_out, use_drv, "FSTACK", "_FS.TMP", 0);
 build_path3_s(fin_out, use_drv, "FSTACK", fn_out, 0);
 (void)r5_native_fsys_remove(tmp_out);

 const char *ptrs[R5_FSTACK_MAX_FRAMES];
 for (uint32_t i = 0; i < cnt; i++) ptrs[i] = g_fs_paths[i];

 if (log_fn) {
  uint32_t sv[5] = { mode, cnt, (g_fs_w << 16) | (g_fs_h & 0xffffu), dropped, (uint32_t)(unsigned char)use_drv };
  (void)log_fn((unsigned)use_drv, "FSTACK_START", g_fs_last_jname, 0, sv, 5);
 }

 r5_fstack_stats st;
 int full_res = (mode == 4u || mode == 5u) ? 1 : 0;
 uint32_t strength = (mode == 2u) ? 0u : ((mode == 3u || mode == 5u) ? 2u : 1u);
 int rc = r5_fstack_process_ex(io, ptrs, cnt, full_res, strength, tmp_out, &st);
 if (rc == R5_UHDR_OK) {
  (void)r5_native_fsys_remove(fin_out);
  int rn_rc = r5_native_fsys_rename(tmp_out, fn_out);
  if (rn_rc == 0) {
   int swap_rc = 0;
   /* Mode 6 (相册直看): backup last shot to FSTACK/ORIG_xxx.JPG and atomic same-dir swap on use_drv! */
   if (mode == 6u && g_fs_dir[0] && g_fs_last_jname[0]) {
    const char *last_slot = g_fs_paths[cnt - 1u];
    char fn_bak[32], p_bak[64];
    build_prefixed_name(fn_bak, "ORIG_", g_fs_last_jname, ".JPG");
    build_path3_s(p_bak, use_drv, "FSTACK", fn_bak, 0);
    swap_rc = safe_album_swap(use_drv, g_fs_dir, last_slot, g_fs_last_jname,
                              fin_out, p_bak, "_FSWP.TMP", "_FB0_", "_FB1_", io);
   }
   if (log_fn) {
    if (dropped > 0u) {
     uint32_t tv[3] = { mode, cnt, dropped };
     (void)log_fn((unsigned)use_drv, "FSTACK_TRUNC", fn_out, 0, tv, 3);
    }
    uint32_t ov[7] = { mode, st.frame_count, st.out_w, st.out_h, st.out_bytes,
                       (uint32_t)st.max_scale_ppm, (uint32_t)(unsigned char)use_drv };
    (void)log_fn((unsigned)use_drv, swap_rc ? "FSTACK_OK_NOSWP" : "FSTACK_OK", fn_out, swap_rc, ov, 7);
   }
  } else {
   (void)r5_native_fsys_remove(tmp_out);
   if (log_fn) {
    uint32_t rv[3] = { mode, cnt, (uint32_t)rn_rc };
    (void)log_fn((unsigned)use_drv, "FSTACK_ERR_REN", fn_out, R5_UHDR_ERR_IO, rv, 3);
   }
  }
 } else {
  (void)r5_native_fsys_remove(tmp_out);
  if (log_fn) {
   uint32_t ev[2] = { mode, cnt };
   (void)log_fn((unsigned)use_drv, (rc == R5_UHDR_CANCELED) ? "FSTACK_CANCEL" : "FSTACK_ERR",
                g_fs_last_jname, rc, ev, 2);
  }
 }
}

int r5_stack_on_new_jpg(char drv, const char *dname, const char *jname,
                        const char *jpg_path, const r5_uhdr_io *io,
                        uint32_t now_ms, r5_stack_log_fn log_fn) {
 uint32_t mode = LOAD(&g_fs_mode);
 if (!mode || !io || !jpg_path || !dname || !jname) return 0;

 r5_jpg_stack_meta jm;
 if (r5_jpg_read_stack_meta(io, jpg_path, &jm) != R5_UHDR_OK) return 0;
 if (jm.is_pixelshift) return 0; /* Handled by Pixel Shift */

 /* If source drive, folder, or dimensions changed (or > 10s gap), flush prior burst on ITS OWN g_fs_drv! */
 if (g_fs_cnt > 0u &&
     (drv != g_fs_drv || !str_eq_s(dname, g_fs_dir) || jm.width != g_fs_w || jm.height != g_fs_h ||
      (now_ms - g_fs_last_ms) > 10000u)) {
  flush_fstack_burst(g_fs_drv, io, log_fn);
 }

 if (g_fs_cnt == 0u) {
  g_fs_drv = drv;
  g_fs_dropped = 0u;
  copy_str_s(g_fs_dir, dname, sizeof(g_fs_dir));
  g_fs_w = jm.width;
  g_fs_h = jm.height;
  g_fs_any_seq = 0u;
 }
 if (g_fs_cnt < R5_FSTACK_MAX_FRAMES) {
  copy_str_s(g_fs_paths[g_fs_cnt], jpg_path, sizeof(g_fs_paths[g_fs_cnt]));
  g_fs_cnt++;
  copy_str_s(g_fs_last_jname, jname, sizeof(g_fs_last_jname));
  g_fs_last_ms = now_ms;
  if (jm.seq_num > 0u) g_fs_any_seq = 1u;
  return (g_fs_cnt >= 2u) ? 1 : 0;
 }
 /* Exceeded 48-frame memory cap: record overflow, defer flush until burst finishes,
  * and return 0 (NOT absorbed into stack!) rather than silently reporting absorbed. */
 g_fs_dropped++;
 g_fs_last_ms = now_ms;
 if (g_fs_dropped == 1u && log_fn) {
  uint32_t cv[3] = { mode, g_fs_cnt, g_fs_dropped };
  (void)log_fn((unsigned)g_fs_drv, "FSTACK_CAP48", jname, 0, cv, 3);
 }
 return 0;
}

void r5_stack_idle_tick(char drv, const r5_uhdr_io *io, uint32_t now_ms,
                        r5_stack_log_fn log_fn) {
 if (g_fs_cnt > 0u && g_fs_drv != 0 && drv == g_fs_drv && (now_ms - g_fs_last_ms) >= 2600u) {
  flush_fstack_burst(g_fs_drv, io, log_fn);
 }
}

#endif /* !R5_STACK_HOST_TEST || R5_STACK_SIM_TEST */
