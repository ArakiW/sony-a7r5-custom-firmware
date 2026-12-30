#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "r5_sound_snapshot_wire.h"
#include "r5_sound_completion.h"
#include "r5_sound_gain.h"
#include "r5_shutter_backend.h"
#include "r5_shutter_bridge_native.h"
#include "r5_shutter_ap.h"
#include "r5_sound_menu437.h"
#include "r5sound_catalog.h"
#include "r5sound_runtime.h"

/* ---------------- Mock CP + Native Camera Environment ---------------- */
static struct r5ss_completion g_comp17, g_comp18;
static struct r5ss_gain_binding g_bind17, g_bind18;
static uint32_t g_path_mask = 2u;
static uint32_t g_registry_ready = 1u;
static uint32_t g_actor_busy = 0u;
static uint32_t g_mmio_busy = 0u;
static uint8_t  g_cur_active = 0u, g_cur_kind = 0u;
static uint32_t g_cur_word4 = 0u;
static uint32_t g_preempt_flag = 0u;
static uint8_t  g_preempt_active = 0u, g_preempt_kind = 0u;
static uint32_t g_state_override = 0u, g_active_flag_override = 0u;
static uint8_t  g_prestarted_kind = 0u;
static int      g_set_table_calls = 0;
static uint32_t g_ap_pending_async = 0u;
static uint32_t g_session_epoch = 1u;
static uint32_t g_session_alive = 1u;
static uint32_t g_silent_raw = 1u; /* 1 = audible (silent OFF) */
static uint32_t g_signals_raw = 0u; /* 0 = All ON */
static uint32_t g_shutter_vol = 5u;
static uint32_t g_focus_vol = 5u;
static uint32_t g_focus_sel = 0u;
static uint32_t g_shutter_sel = 0u;
static uint32_t g_recstart_sel = 0u, g_recstart_vol = 5u;
static uint32_t g_recstop_sel = 0u, g_recstop_vol = 5u;
static uint32_t g_catalog_cnt = 3u;
static uint32_t g_rev = 0u;
static int g_stop18_calls = 0;
static int g_stop17_calls = 0;
static int g_start17_calls = 0;
static int g_pin_orig_calls = 0;
static int g_prereq_orig_calls = 0;
static uint8_t g_pin_orig_last_kind = 0;
static uint8_t g_prereq_orig_last_kind = 0;
static uint32_t g_stop18_override = 0u;
static uint32_t g_busy_on_next_set_table = 0u;

/* Simulated 20-slot CP SYSND registry */
struct sim_reg_entry {
 int valid;
 uint32_t d[10];
};
static struct sim_reg_entry g_reg[21];

/* Simulated 6-unit DMM pool 0x70817 */
struct sim_dmm_unit {
 int used;
 int stale;
 uint32_t side;
 int32_t handle;
 uint64_t phys;
 uint8_t mem[R5SS_NATIVE_CAPACITY];
};
static struct sim_dmm_unit g_dmm[6];
static uint32_t g_dmm_gen = 1u;
static int g_dmm_peak = 0;
static int g_dmm_active_ap = 0;
static int g_dmm_active_cp = 0;
static int g_active_maps = 0;

static void reset_sim(void){
 memset(&g_comp17, 0, sizeof g_comp17);
 memset(&g_comp18, 0, sizeof g_comp18);
 memset(&g_bind17, 0, sizeof g_bind17);
 memset(&g_bind18, 0, sizeof g_bind18);
 memset(g_reg, 0, sizeof g_reg);
 memset(g_dmm, 0, sizeof g_dmm);
 g_path_mask = 7u; g_registry_ready = 1u;
 g_actor_busy = 0u; g_mmio_busy = 0u;
 g_cur_active = 0u; g_cur_kind = 0u; g_cur_word4 = 0u;
 g_preempt_flag = 0u; g_preempt_active = 0u; g_preempt_kind = 0u;
 g_state_override = 0u; g_active_flag_override = 0u; g_prestarted_kind = 0u;
 g_set_table_calls = 0;
 g_ap_pending_async = 0u; g_session_epoch = 1u; g_session_alive = 1u;
 g_silent_raw = 1u; g_signals_raw = 0u;
 g_shutter_vol = 5u; g_focus_vol = 5u;
 g_stop18_calls = g_stop17_calls = g_start17_calls = g_pin_orig_calls = g_prereq_orig_calls = 0;
 g_pin_orig_last_kind = 0; g_prereq_orig_last_kind = 0;
 g_stop18_override = 0u; g_busy_on_next_set_table = 0u;
 g_dmm_gen = 1u; g_dmm_peak = 0; g_dmm_active_ap = 0; g_dmm_active_cp = 0; g_active_maps = 0;
 static const uint32_t stock_shutter[6] = {1,2,3,7,8,9};
 for (int i = 0; i < 6; i++) {
  uint32_t k = stock_shutter[i];
  g_reg[k].valid = 1;
  g_reg[k].d[0] = 0x20002000u + k * 0x100u; g_reg[k].d[2] = 0x800u;
  g_reg[k].d[3] = 0x00010600u | k; g_reg[k].d[8] = g_reg[k].d[0];
 }
 /* Stock Sony FocusLock kind 4 is always pre-registered */
 g_reg[4].valid = 1;
 g_reg[4].d[0] = 0x20001000u; g_reg[4].d[1] = 0; g_reg[4].d[2] = 0xE80u;
 g_reg[4].d[3] = 0x00010304u; g_reg[4].d[8] = 0x20001000u;
}

/* ---------------- CP Host Fixture Callbacks ---------------- */
struct r5ss_completion *r5ss_cp_completion_state(void){ return &g_comp17; }
struct r5ss_completion *r5ss_cp_focus_completion_state(void){ return &g_comp18; }
struct r5ss_gain_binding *r5ss_gain_test_state(void){ return &g_bind17; }
struct r5ss_gain_binding *r5ss_gain_test_focus_state(void){ return &g_bind18; }
uint32_t r5ss_gain_test_path(void){ return g_path_mask; }

static uint32_t cp_mem_read(uint32_t addr, uint32_t is_byte){
 (void)is_byte;
 switch(addr){
  case 0x10a66e0u: return g_cur_active;
  case 0x10a66e2u: return g_cur_kind;
  case 0x10a66e4u: return g_cur_word4;
  case 0x111782cu: return g_actor_busy;
  case 0x16a5ab0u: return g_cur_active ? 2u : g_state_override;
  case 0x16a5ac8u: return g_cur_active ? 1u : g_active_flag_override;
  case 0x16a5ae8u: return g_preempt_flag;
  case 0x16a5aecu: return g_preempt_active;
  case 0x16a5aeeu: return g_preempt_kind;
  case 0x198ad8cu: return g_prestarted_kind;
  case 0xf48a1c1cu: return g_mmio_busy;
  default: return 0u;
 }
}
unsigned r5ss_completion_read(unsigned a, unsigned b){ return cp_mem_read(a, b); }
uint32_t r5ss_gain_test_read(uint32_t a, uint32_t b){ return cp_mem_read(a, b); }
uint32_t r5ss_snapshot_test_read(uint32_t a, uint32_t b){ return cp_mem_read(a, b); }
uint32_t r5ss_snapshot_test_registry_constructed(void){ return g_registry_ready; }
uint32_t r5ss_snapshot_test_exists_kind(uint32_t kind){
 return (kind <= 20 && g_reg[kind].valid) ? 2u : 1u;
}
uint32_t r5ss_snapshot_test_lookup_kind(uint32_t kind, uint32_t *out){
 if(kind <= 20 && g_reg[kind].valid){
  memcpy(out, g_reg[kind].d, 40);
  return 0u;
 }
 return 0xe002u;
}
uint32_t r5ss_gain_test_exists_kind(uint32_t kind){ return r5ss_snapshot_test_exists_kind(kind); }
uint32_t r5ss_gain_test_lookup18(uint32_t *out){ return r5ss_snapshot_test_lookup_kind(18u, out); }
uint32_t r5ss_gain_test_prereq_original(void *self, uint8_t *req){
 (void)self;
 g_prereq_orig_calls++;
 g_prereq_orig_last_kind = req ? req[1] : 0;
 return 0u;
}
uint32_t r5ss_cp_completion_original(void *obj, uint32_t result){
 (void)obj; (void)result;
 g_cur_active = 0; g_cur_kind = 0; g_actor_busy = 0; g_mmio_busy = 0;
 return 0;
}
uint32_t r5ss_gain_test_pin_original(void *self, uint8_t *req){
 (void)self;
 g_pin_orig_calls++;
 g_pin_orig_last_kind = req[2];
 if(req[0] == 1u && g_reg[req[2]].valid){
  g_cur_active = 1u; g_cur_kind = req[2]; g_actor_busy = 1u; g_mmio_busy = 1u;
 }
 return 0u;
}

/* ---------------- AP Host Fixture Callbacks ---------------- */
int r5_session_current(void){ return (int)g_session_alive; }
uint32_t r5_session_epoch(void){ return g_session_epoch; }
uint32_t r5ss_native_silent_get(void){ return g_silent_raw; }
uint32_t r5ss_native_signals_get(void){ return g_signals_raw; }
void r5ss_original_pending(const void *ctx, uint32_t *out){ (void)ctx; *out = g_ap_pending_async; }
static int g_fake_errno = 0;
int *r5_ap_posix_errno(void){ return &g_fake_errno; }
static uint32_t g_last_msg_size = 0;
uint32_t r5_osal_msg_size(const void *p){ (void)p; return g_last_msg_size; }

static int fake_nanosleep(const void *req, void *rem){ (void)req; (void)rem; return 0; }
static int fake_clock_gettime(int id, void *ts){
 (void)id;
 struct timespec *t = ts;
 static int64_t ticks = 1000000000LL;
 ticks += 1000000LL; /* +1ms per call */
 t->tv_sec = ticks / 1000000000LL;
 t->tv_nsec = ticks % 1000000000LL;
 return 0;
}
void *r5_stage411_dlsym(void *h, const char *sym){
 (void)h;
 if(!strcmp(sym, "clock_gettime")) return (void *)(uintptr_t)fake_clock_gettime;
 if(!strcmp(sym, "nanosleep")) return (void *)(uintptr_t)fake_nanosleep;
 return NULL;
}
void r5_session_wake(void){}
int r5_session_has_futex(void){ return 0; }
/* Real closed-loop AP -> CP snapshot dispatch! */
int r5_native_ap_send(void *ctx, const uint8_t *p, size_t n){
 (void)ctx;
 uint8_t reply[R5SS_SNAPSHOT_REPLY_BYTES];
 int rc = r5ss_cp_snapshot_make_reply(p, (uint32_t)n, R5SS_SNAPSHOT_AP_QUEUE, reply);
 if(rc == 1){
  g_last_msg_size = R5SS_SNAPSHOT_REPLY_BYTES;
  int consumed = r5ss_snapshot_inbound(reply, R5SS_SNAPSHOT_CP_QUEUE);
  assert(consumed == 1);
 }
 return 0;
}
void r5ss_native_dmm_claim(const r5ss_dmm_claim_request *req, r5ss_dmm_extent *out){
 memset(out, 0, sizeof *out);
 assert(req->id == 0x70817u);
 for(int i = 0; i < 6; i++){
  if(!g_dmm[i].used){
   g_dmm[i].used = 1;
   g_dmm[i].stale = 0;
   g_dmm[i].side = req->side;
   g_dmm[i].handle = (int32_t)((req->side ? 0x8000u : 0u) | ((g_dmm_gen++ & 0x7fu) << 4) | (uint32_t)i);
   g_dmm[i].phys = 0x60000000ull + (uint64_t)i * 0x10000ull;
   if(req->side) g_dmm_active_cp++; else g_dmm_active_ap++;
   if(g_dmm_active_ap + g_dmm_active_cp > g_dmm_peak)
    g_dmm_peak = g_dmm_active_ap + g_dmm_active_cp;
   out->status = 0; out->id = 0x70817u; out->handle = g_dmm[i].handle;
   out->physical = g_dmm[i].phys; out->bytes = R5SS_NATIVE_CAPACITY;
   return;
  }
 }
 out->status = 0xe006u;
}
void r5ss_native_dmm_release(const r5ss_dmm_release_request *req, uint32_t *status){
 for(int i = 0; i < 6; i++){
  if(g_dmm[i].used && !g_dmm[i].stale && (uint32_t)g_dmm[i].handle == req->handle){
   if(g_dmm[i].side) g_dmm_active_cp--; else g_dmm_active_ap--;
   g_dmm[i].used = 0; *status = 0; return;
  }
 }
 *status = 0xe002u;
}
void r5ss_native_mem_map(const r5ss_mem_map_request *req, r5ss_mem_map_reply *out){
 memset(out, 0, sizeof *out);
 for(int i = 0; i < 6; i++){
  if(g_dmm[i].used && g_dmm[i].phys == req->physical){
   out->status = 0; out->fd = 10 + i;
   out->map_base = g_dmm[i].mem; out->view = g_dmm[i].mem;
   out->map_bytes = R5SS_NATIVE_CAPACITY; out->view_bytes = R5SS_NATIVE_CAPACITY;
   g_active_maps++;
   return;
  }
 }
 out->status = 0xe002u; out->fd = -1;
}
void r5ss_native_mem_unmap(const r5ss_mem_unmap_request *req, uint32_t *status){
 (void)req;
 assert(g_active_maps > 0);
 g_active_maps--;
 *status = 0;
}
void r5ss_native_copy(const r5ss_native_copy_request *req, uint32_t *status){
 struct sim_dmm_unit *src = NULL, *dst = NULL;
 for(int i = 0; i < 6; i++){
  if(g_dmm[i].used && (uint32_t)g_dmm[i].handle == req->source_handle) src = &g_dmm[i];
  if(g_dmm[i].used && (uint32_t)g_dmm[i].handle == req->dest_handle) dst = &g_dmm[i];
 }
 assert(src && dst && req->bytes <= R5SS_NATIVE_CAPACITY);
 memcpy(dst->mem + req->dest_offset, src->mem + req->source_offset, req->bytes);
 *status = 0;
}
void r5ss_native_set_table(const r5ss_table_request *req, uint32_t *status){
 g_set_table_calls++;
 assert(req->kind <= 20u);
 if(!req->enabled){
  g_reg[req->kind].valid = 0;
  memset(g_reg[req->kind].d, 0, 40);
  *status = 0;
  return;
 }
 g_reg[req->kind].valid = 1;
 g_reg[req->kind].d[0] = (uint32_t)req->physical;
 g_reg[req->kind].d[1] = (uint32_t)(req->physical >> 32);
 g_reg[req->kind].d[2] = req->bytes;
 g_reg[req->kind].d[3] = (req->kind & 0xffu) | ((req->priority & 0xffu) << 8) | (1u << 16);
 g_reg[req->kind].d[8] = (uint32_t)req->physical;
 if(g_busy_on_next_set_table){ g_actor_busy = 1u; g_busy_on_next_set_table = 0u; }
 *status = 0;
}
uint32_t r5ss_native_sysnd_result(uint32_t raw){ return raw; }
void r5ss_native_sysnd_command(uint32_t q, const void *req, uint32_t req_n, void *rep, uint32_t rep_n){
 (void)req_n;
 uint32_t *r = rep;
 memset(rep, 0, rep_n);
 if(q == 0x92840747u){
  const uint8_t *b = req;
  uint8_t op = b[8], kind = b[10];
  if(op == 2u){ /* Stop */
   if(kind == 18u){
    g_stop18_calls++;
    if(g_stop18_override){
     r[2] = g_stop18_override;
     return;
    }
   }
   if(kind == 17u) g_stop17_calls++;
   if(g_cur_active && g_cur_kind == kind){
    r5ss_cp_completion_hook(NULL, 0u); /* Simulate DMA stop + completion cleanup */
    r[2] = 0u;
   }else{
    r[2] = 0xe002u;
   }
  }
 }else if(q == 0x9061003cu){
  /* DMM GetUnitInfo (0x28) / Open (0x2a) */
  const uint32_t *in = req;
  uint32_t cmd = in[0], h = in[2];
  struct sim_dmm_unit *u = NULL;
  for(int i = 0; i < 6; i++) if(g_dmm[i].used && (uint32_t)g_dmm[i].handle == h) u = &g_dmm[i];
  if(!u || u->stale){
   r[0] = (cmd | 0x8000u) | ((uint32_t)(uint16_t)(int16_t)-5 << 16);
  }else{
   r[0] = (cmd | 0x8000u);
   r[2] = (1u) | (1u << 16);
   if(cmd == 0x28u){
    r[3] = 1u; r[4] = R5SS_NATIVE_CAPACITY; r[5] = 0x70817u;
   }else{
    r[3] = (uint32_t)u->handle; r[6] = (uint32_t)u->phys;
    r[7] = (uint32_t)(u->phys >> 32); r[8] = R5SS_NATIVE_CAPACITY;
   }
  }
 }
}
void r5ss_native_sysnd_start(const uint32_t req[3], int32_t *status){
 assert(req[0] == 17u);
 g_start17_calls++;
 g_cur_active = 1u; g_cur_kind = 17u; g_actor_busy = 1u; g_mmio_busy = 1u;
 g_ap_pending_async++;
 *status = 0;
}

/* Menu stubs for testing r5_sound_menu437.c */
const unsigned char r5_native_menu_template[0xc0] = {0};
const unsigned char r5_native_row_template[0x80] = {0};
static int g_menu_inserts = 0, g_row_inserts = 0;
void r5_native_menu_insert(void *m, const void *a, const void *b){
 (void)m; g_menu_inserts += (int)((const uint8_t *)b - (const uint8_t *)a) / 16;
}
void r5_native_row_insert(void *m, const void *a, const void *b){
 (void)m; g_row_inserts += (int)((const uint8_t *)b - (const uint8_t *)a) / 16;
}
unsigned r5sound_volume_get(void){ return g_shutter_vol; }
unsigned r5sound_revision(void){ return g_rev; }
int r5sound_volume_blocked(void){ return g_shutter_sel == 0; }
int r5sound_volume_enqueue(unsigned s){ g_shutter_vol = s; g_rev++; return 0; }
unsigned r5sound_count(void){ return g_catalog_cnt; }
const char *r5sound_name(unsigned i){
 static const char *names[] = {"", "maimai", "taffy", "leica"};
 return i <= 3 ? names[i] : "";
}
unsigned r5sound_selected(void){ return g_shutter_sel; }
int r5sound_request(unsigned i){ g_shutter_sel = i; g_rev++; return 0; }
const char *r5sound_status(void){ return g_shutter_sel ? "已启用" : "已关闭"; }
unsigned r5focus_volume_get(void){ return g_focus_vol; }
int r5focus_volume_blocked(void){ return g_focus_sel == 0; }
int r5focus_volume_enqueue(unsigned s){ g_focus_vol = s; g_rev++; return 0; }
unsigned r5focus_selected(void){ return g_focus_sel; }
int r5focus_request(unsigned i){ g_focus_sel = i; g_rev++; return 0; }
const char *r5focus_status(void){ return g_focus_sel ? "已启用" : "已关闭"; }
unsigned r5recstart_volume_get(void){ return g_recstart_vol; }
int r5recstart_volume_blocked(void){ return g_recstart_sel == 0; }
int r5recstart_volume_enqueue(unsigned s){ g_recstart_vol = s; g_rev++; return 0; }
unsigned r5recstart_selected(void){ return g_recstart_sel; }
int r5recstart_request(unsigned i){ g_recstart_sel = i; g_rev++; return 0; }
const char *r5recstart_status(void){ return g_recstart_sel ? "已启用" : "已关闭"; }
unsigned r5recstop_volume_get(void){ return g_recstop_vol; }
int r5recstop_volume_blocked(void){ return g_recstop_sel == 0; }
int r5recstop_volume_enqueue(unsigned s){ g_recstop_vol = s; g_rev++; return 0; }
unsigned r5recstop_selected(void){ return g_recstop_sel; }
int r5recstop_request(unsigned i){ g_recstop_sel = i; g_rev++; return 0; }
const char *r5recstop_status(void){ return g_recstop_sel ? "已启用" : "已关闭"; }

/* In-memory KV store for catalog/selection/volume persistence tests */
struct kv { char name[80]; uint8_t data[256]; size_t len; int used; };
static struct kv g_kv[16];
static int kv_read(void *ctx, const char *n, uint8_t *p, size_t cap, size_t *out){
 (void)ctx;
 for(int i = 0; i < 16; i++) if(g_kv[i].used && !strcmp(g_kv[i].name, n)){
  if(g_kv[i].len > cap) return -1;
  memcpy(p, g_kv[i].data, g_kv[i].len); *out = g_kv[i].len; return 0;
 }
 return 1;
}
static int kv_write(void *ctx, const char *n, const uint8_t *p, size_t len){
 (void)ctx;
 for(int i = 0; i < 16; i++) if(g_kv[i].used && !strcmp(g_kv[i].name, n)){
  memcpy(g_kv[i].data, p, len); g_kv[i].len = len; return 0;
 }
 for(int i = 0; i < 16; i++) if(!g_kv[i].used){
  g_kv[i].used = 1; strcpy(g_kv[i].name, n); memcpy(g_kv[i].data, p, len); g_kv[i].len = len; return 0;
 }
 return -1;
}

/* ---------------- Test Cases ---------------- */
static void test_cp_redirect_gain_completion(void){
 reset_sim();
 /* Unbound: PIN Start(4) stays 4 */
 uint8_t req[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, req);
 assert(req[2] == 4u && g_pin_orig_last_kind == 4u && r5ss_cp_focus_inflight() == 0u);
 /* Native stock kind4 completion does NOT advance comp17 or comp18 */
 r5ss_cp_completion_hook(NULL, 0u);
 assert(g_comp17.sequence == 0u && g_comp18.sequence == 0u);

 /* Bind kind18 via AP bridge + CP OP5 */
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 uint32_t tok = 0;
 assert(r5ss_native_first_owner18(&tok) == 0 && tok != 0);
 /* Register valid kind18 descriptor */
 r5ss_table_request tr = {.enabled=1, .kind=18u, .physical=0x60010000u, .bytes=6400u, .priority=3u};
 uint32_t st = ~0u;
 r5ss_native_set_table(&tr, &st);
 assert(st == 0);
 /* Bind via OP5 */
 assert(r5ss_native_focus_bind18(0x60010000u, 6400u) == 0);

 /* Now PIN Start(4) redirects to 18! */
 uint8_t req2[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, req2);
 assert(req2[2] == 18u && g_pin_orig_last_kind == 18u && g_cur_kind == 18u && r5ss_cp_focus_inflight() == 0u);

 /* Gain scalar for kind18 via PIN caller 0x655541 returns 7 (0dB unity)! */
 assert(r5ss_cp_gain_scalar(3u, 18u, g_reg[18].d, 0x655541u) == 7u);
 /* Gain scalar rejects wrong caller, stock kind4, muted path */
 assert(r5ss_cp_gain_scalar(3u, 18u, g_reg[18].d, 0x123456u) == 3u);
 assert(r5ss_cp_gain_scalar(3u, 4u, g_reg[4].d, 0x655541u) == 3u);
 g_path_mask = 0u;
 assert(r5ss_cp_gain_scalar(3u, 18u, g_reg[18].d, 0x655541u) == 3u);
 g_path_mask = 2u;

 /* PIN Stop(4) while kind18 playing redirects to 18! */
 uint8_t stop_req[12] = {2, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, stop_req);
 assert(stop_req[2] == 18u);

 /* Non-focus PIN Start(1/2/3) is never redirected */
 uint8_t shutter_pin[12] = {1, 0, 3, 0};
 r5ss_cp_focus_pin_hook(NULL, shutter_pin);
 assert(shutter_pin[2] == 3u);

 /* Completion for kind18 advances comp18 ONLY */
 g_cur_active = 1; g_cur_kind = 18;
 r5ss_cp_completion_hook(NULL, 0u);
 assert(g_comp18.sequence == 1u && g_comp17.sequence == 0u);

 /* OP6 unbind immediately disables redirect even if descriptor still present */
 uint32_t p18 = 0, idle = 0;
 assert(r5ss_native_focus_unbind18(&p18, &idle) == 0 && idle == 1u);
 uint8_t req3[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, req3);
 assert(req3[2] == 4u && g_pin_orig_last_kind == 4u);
 assert(r5ss_cp_gain_scalar(3u, 18u, g_reg[18].d, 0x655541u) == 3u);
 printf("[PASS] test_cp_redirect_gain_completion\n");
}

static void test_dual_slot_preemption_and_resume(void){
 reset_sim();
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 static uint8_t pcm17[4096 + 64], pcm18a[3200 + 64], pcm18b[4800 + 64];
 memset(pcm17, 0x55, 4096); memset(pcm17 + 4096, 0, 64);
 memset(pcm18a, 0x33, 3200); memset(pcm18a + 3200, 0, 64);
 memset(pcm18b, 0x77, 4800); memset(pcm18b + 4800, 0, 64);

 /* Authorize & install Shutter (kind17) + Focus (kind18) simultaneously */
 r5ss_native_backend sb = {0}, fb = {0};
 r5ss_scheduler sched; r5ss_init(&sched);
 uint32_t tok17 = 0, tok18 = 0;
 assert(r5ss_native_first_owner17(&tok17) == 0);
 assert(r5ss_backend_first_authorize(&sb, tok17) == 0);
 g_shutter_vol = 8u;
 assert(r5ss_backend_stage(&sb, 1u, pcm17, 4096u, 4096u + 64u, 8u) == 0);
 assert(r5ss_backend_install(&sb, 1u) == 0);
 assert(g_dmm_active_cp == 1 && g_dmm_active_ap == 0 && g_active_maps == 0);

 assert(r5ss_native_first_owner18(&tok18) == 0);
 assert(r5ss_backend_first_authorize(&fb, tok18) == 0);
 g_focus_vol = 3u;
 assert(r5ss_backend_stage(&fb, 1u, pcm18a, 3200u, 3200u + 64u, 3u) == 0);
 assert(r5ss_focus_install(&fb, 1u) == 0);
 assert(g_dmm_active_cp == 2 && g_dmm_active_ap == 0 && g_active_maps == 0 && g_dmm_peak == 3);
 int32_t orig_cp18_handle = fb.cp.handle;

 /* Configure shutter scheduler */
 assert(r5ss_configure(&sched, 1u, 1u) == 0);

 /* Trigger CP Focus Lock -> kind18 starts playing! */
 uint8_t pin[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, pin);
 assert(pin[2] == 18u && g_cur_active == 1u && g_cur_kind == 18u);

 /* NOW SLAM SHUTTER WHILE KIND 18 IS ACTIVELY PLAYING! */
 r5ss_exposure exp1 = {100u, 1u, 1u};
 assert(r5ss_expose(&sched, exp1) == 0);
 r5ss_ops ops = r5ss_backend_ops(&sb);
 int rc = r5ss_tick(&sched, &ops);
 assert(rc == 0);
 /* Must have preempted kind18 via Stop(18) AND immediately started kind17! */
 assert(g_stop18_calls == 1 && g_start17_calls == 1 && g_cur_kind == 17u && g_comp18.sequence == 1u);

 /* Finish kind17 playback and verify clean retirement */
 r5ss_cp_completion_hook(NULL, 0u);
 g_ap_pending_async = 0u;
 assert(g_comp17.sequence == 1u);
 assert(r5ss_tick(&sched, &ops) == 0);
 assert(r5ss_bridge_active() == 0);

 /* Now trigger kind18 again, and HOT-SWAP Focus Sound while playing! */
 uint8_t pin2[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, pin2);
 assert(pin2[2] == 18u && g_cur_kind == 18u);
 assert(r5ss_backend_stage(&fb, 2u, pcm18b, 4800u, 4800u + 64u, 6u) == 0);
 /* Tick 1: unbinds CP + sends Stop(18) -> returns BUSY */
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 assert(g_stop18_calls == 2 && g_cur_active == 0u);
 /* Tick 2: first idle snapshot -> streak=1 -> still BUSY (safety margin!) */
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 /* Tick 3: second consecutive idle snapshot -> installs new kind18 reusing SAME CP lease! */
 assert(r5ss_focus_install(&fb, 2u) == R5SS_OK);
 assert(fb.cp.handle == orig_cp18_handle && fb.installed_bytes == 4800u && g_dmm_active_cp == 2);

 /* Unload Focus Sound -> releases CP lease cleanly while Shutter stays active */
 assert(r5ss_focus_unload(&fb) == R5SS_BUSY);
 assert(r5ss_focus_unload(&fb) == R5SS_BUSY);
 assert(r5ss_focus_unload(&fb) == R5SS_OK);
 assert(fb.cp_owned == 0 && fb.registered == 0 && g_dmm_active_cp == 1 && g_reg[18].valid == 0 && g_reg[17].valid == 1);

 /* Re-enable Focus, then simulate SLEEP / WAKE with CP cold reset (stale handles!) */
 assert(r5ss_backend_stage(&fb, 3u, pcm18a, 3200u, 3200u + 64u, 5u) == 0);
 assert(r5ss_focus_install(&fb, 3u) == R5SS_OK);
 assert(g_dmm_active_cp == 2);
 for(int i = 0; i < 6; i++) if(g_dmm[i].used) g_dmm[i].stale = 1;
 g_reg[17].valid = 0; g_reg[18].valid = 0;
 memset(&g_bind17, 0, sizeof g_bind17); memset(&g_bind18, 0, sizeof g_bind18);
 r5ss_bridge_power();
 g_session_epoch = 2u;
 assert(r5ss_bridge_bind_epoch(2u) == 0);
 assert(r5ss_configure(&sched, 0u, 0u) == 0);
 assert(r5ss_backend_resume(&sb) == R5SS_OK && sb.cp_owned == 0 && sb.abandoned == 1u);
 assert(r5ss_focus_resume(&fb) == R5SS_BUSY); /* first tick unbinds */
 assert(r5ss_focus_resume(&fb) == R5SS_OK && fb.cp_owned == 0 && fb.abandoned == 1u);
 printf("[PASS] test_dual_slot_preemption_and_resume\n");
}

static void test_persistence_and_menu(void){
 memset(g_kv, 0, sizeof g_kv);
 r5sound_storage st = {.ctx=NULL, .read=kv_read, .write_atomic=kv_write};
 r5sound_catalog cat = {0};
 cat.count = 2;
 strcpy(cat.entries[0].name, "maimai.R5S"); memset(cat.entries[0].sha, 0x11, 32);
 strcpy(cat.entries[1].name, "taffy.R5S");  memset(cat.entries[1].sha, 0x22, 32);

 /* Save independent shutter & focus selections + volumes */
 assert(r5sound_selection_save(&st, &cat, 1u) == 0);
 assert(r5sound_volume_save(&st, 9u) == 0);
 assert(r5focus_selection_save(&st, &cat, 2u) == 0);
 assert(r5focus_volume_save(&st, 3u) == 0);

 unsigned s_sel = 0, s_vol = 0, f_sel = 0, f_vol = 0;
 assert(r5sound_selection_load(&st, &cat, &s_sel) == 0 && s_sel == 1u);
 assert(r5sound_volume_load(&st, &s_vol) == 0 && s_vol == 9u);
 assert(r5focus_selection_load(&st, &cat, &f_sel) == 0 && f_sel == 2u);
 assert(r5focus_volume_load(&st, &f_vol) == 0 && f_vol == 3u);

 /* Corrupt R5FOCUS.VOL CRC -> rejected cleanly */
 for(int i = 0; i < 16; i++) if(g_kv[i].used && !strcmp(g_kv[i].name, "R5FOCUS.VOL")) g_kv[i].data[12] ^= 1u;
 assert(r5focus_volume_load(&st, &f_vol) == R5SOUND_BAD);

 /* Menu registration & UI callbacks */
 g_menu_inserts = 0; g_row_inserts = 0;
 g_shutter_sel = 1; g_focus_sel = 2; g_shutter_vol = 8; g_focus_vol = 4;
 g_recstart_sel = 3; g_recstop_sel = 1; g_recstart_vol = 7; g_recstop_vol = 2;
 r5sound_menu_register_extra(NULL);
 r5sound_rows_register_extra(NULL);
 assert(g_menu_inserts == 8);
 assert(g_row_inserts == (int)(R5SOUND_ROW_COUNT + R5SOUND_VOLUME_ROW_COUNT + R5FOCUS_ROW_COUNT + R5FOCUS_VOLUME_ROW_COUNT +
                               R5RECSTART_ROW_COUNT + R5RECSTART_VOLUME_ROW_COUNT + R5RECSTOP_ROW_COUNT + R5RECSTOP_VOLUME_ROW_COUNT));
 assert(!strcmp(r5sound_menu_text(R5FOCUS_TITLE_RESOURCE), "自定义对焦音"));
 assert(!strcmp(r5sound_menu_text(R5FOCUS_VOLUME_TITLE_RESOURCE), "自定义对焦音量"));
 assert(!strcmp(r5sound_menu_text(R5RECSTART_TITLE_RESOURCE), "自定义开始录像音"));
 assert(!strcmp(r5sound_menu_text(R5RECSTART_VOLUME_TITLE_RESOURCE), "自定义开始录像音量"));
 assert(!strcmp(r5sound_menu_text(R5RECSTOP_TITLE_RESOURCE), "自定义停止录像音"));
 assert(!strcmp(r5sound_menu_text(R5RECSTOP_VOLUME_TITLE_RESOURCE), "自定义停止录像音量"));
 assert(!strcmp(r5sound_menu_text(R5RECSTART_NAME_RESOURCE + 3u), "leica"));
 assert(!strcmp(r5sound_menu_text(R5RECSTOP_VOLUME_NAME_RESOURCE + 1u), "20%"));
 /* Verify Still-only (0x456) vs Movie/S&Q-only (0x457) visibility masks */
 uint32_t w2c_still, w38_still, w2c_movie, w38_movie;
 memcpy(&w2c_still, r5sound_menu_descriptor + 0x2c, 4);
 memcpy(&w38_still, r5sound_menu_descriptor + 0x38, 4);
 memcpy(&w2c_movie, r5recstart_menu_descriptor + 0x2c, 4);
 memcpy(&w38_movie, r5recstart_menu_descriptor + 0x38, 4);
 assert(w2c_still == 0u && w38_still == 0x10001u);
 assert(w2c_movie == 0x10001u && w38_movie == 0u);
 assert(r5recstart_menu_selected() == 3u && r5recstop_menu_selected() == 1u);
 assert(r5recstart_volume_menu_get() == 6u && r5recstop_volume_menu_get() == 1u);
 assert(r5recstart_menu_commit(R5RECSTART_ROW_FIRST + 2u) == 0 && g_recstart_sel == 2u);
 assert(r5recstop_volume_menu_commit(R5RECSTOP_VOLUME_ROW_FIRST + 8u) == 0 && g_recstop_vol == 9u);
 /* Independent REC Start/Stop eMMC persistence */
 assert(r5recstart_selection_save(&st, &cat, 2u) == 0);
 assert(r5recstart_volume_save(&st, 6u) == 0);
 assert(r5recstop_selection_save(&st, &cat, 1u) == 0);
 assert(r5recstop_volume_save(&st, 4u) == 0);
 unsigned rs_sel = 0, rs_vol = 0, rp_sel = 0, rp_vol = 0;
 assert(r5recstart_selection_load(&st, &cat, &rs_sel) == 0 && rs_sel == 2u);
 assert(r5recstart_volume_load(&st, &rs_vol) == 0 && rs_vol == 6u);
 assert(r5recstop_selection_load(&st, &cat, &rp_sel) == 0 && rp_sel == 1u);
 assert(r5recstop_volume_load(&st, &rp_vol) == 0 && rp_vol == 4u);
 assert(!strcmp(r5sound_menu_text(R5FOCUS_NAME_RESOURCE), "关闭"));
 assert(!strcmp(r5sound_menu_text(R5FOCUS_NAME_RESOURCE + 2u), "taffy"));
 assert(!strcmp(r5sound_menu_text(R5FOCUS_VOLUME_NAME_RESOURCE + 3u), "40%"));
 assert(r5focus_menu_selected() == 2u);
 assert(r5focus_volume_menu_get() == 3u); /* 40% -> index 3 */
 r5focus_volume_menu_stage(6u); /* 70% */
 assert(r5focus_volume_menu_get() == 6u);
 assert(r5sound_menu_gui_changed() == 1u);
 assert(r5focus_volume_menu_commit(R5FOCUS_VOLUME_ROW_FIRST + 6u) == 0 && g_focus_vol == 7u);
 assert(r5focus_menu_commit(R5FOCUS_ROW_FIRST + 1u) == 0 && g_focus_sel == 1u);
 assert(r5sound_menu_row_available(R5FOCUS_ROW_FIRST + 3u) == 1u);
 assert(r5sound_menu_row_available(R5FOCUS_ROW_FIRST + 4u) == 0u);
 assert(r5sound_menu_row_available(R5FOCUS_VOLUME_ROW_FIRST) == 1u);
 g_focus_sel = 0;
 assert(r5sound_menu_row_available(R5FOCUS_VOLUME_ROW_FIRST) == 0u);
 printf("[PASS] test_persistence_and_menu\n");
}

static void test_preempt_stale_buffer_and_busy_bind(void){
 reset_sim();
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 static uint8_t pcm1[3200 + 64], pcm2[4800 + 64], pcm3[6400 + 64];
 memset(pcm1, 0x22, 3200); memset(pcm1 + 3200, 0, 64);
 memset(pcm2, 0x44, 4800); memset(pcm2 + 4800, 0, 64);
 memset(pcm3, 0x66, 6400); memset(pcm3 + 6400, 0, 64);

 r5ss_native_backend fb = {0};
 uint32_t tok18 = 0;
 assert(r5ss_native_first_owner18(&tok18) == 0);
 assert(r5ss_backend_first_authorize(&fb, tok18) == 0);
 assert(r5ss_backend_stage(&fb, 1u, pcm1, 3200u, 3200u + 64u, 9u) == 0);
 assert(r5ss_focus_install(&fb, 1u) == R5SS_OK);

 /* 1. Simulate exact real-camera 0x654282 preemption + 0x654430 completion:
  *    0x16a5aec permanently keeps {1, 0, 18}, while flag 0x16a5ae8 toggles 1 -> 0! */
 g_preempt_flag = 1u; g_preempt_active = 1u; g_preempt_kind = 18u;
 assert(r5ss_backend_stage(&fb, 2u, pcm2, 4800u, 4800u + 64u, 9u) == 0);
 /* While 0x16a5ae8 == 1, focus_drain MUST wait (BUSY) after unbinding. */
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 /* Once 0x654430 clears 0x16a5ae8 = 0 (leaving 0x16a5aec = {1, 0, 18} stale!),
  * AND even with stock PreStart(4) bits (0x16a5ab0=1, 0x16a5ac8=1, 0x198ad8c=4),
  * focus_drain MUST complete in 2 idle ticks and install pcm2! */
 g_preempt_flag = 0u;
 g_state_override = 1u; g_active_flag_override = 1u; g_prestarted_kind = 4u;
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY); /* idle streak 1 */
 assert(r5ss_focus_install(&fb, 2u) == R5SS_OK);   /* idle streak 2 -> installed! */
 assert(fb.installed_bytes == 4800u && fb.fault == 0u);
 /* Verify kind4->18 redirect works right after swap */
 uint8_t req[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, req);
 assert(req[2] == 18u);
 r5ss_cp_completion_hook(NULL, 0u);
 g_state_override = 0u; g_active_flag_override = 0u; g_prestarted_kind = 0u;

 /* 2. Verify Shutter arm17 ALSO succeeds cleanly despite stale 0x16a5aec = {1,0,18} */
 r5ss_native_backend sb = {0};
 uint32_t tok17 = 0;
 assert(r5ss_native_first_owner17(&tok17) == 0);
 assert(r5ss_backend_first_authorize(&sb, tok17) == 0);
 assert(r5ss_backend_stage(&sb, 1u, pcm1, 3200u, 3200u + 64u, 5u) == 0);
 assert(r5ss_backend_install(&sb, 1u) == R5SS_OK);
 assert(r5ss_native_start_arm17() == 0);
 r5ss_cp_completion_hook(NULL, 0u);
 assert(r5ss_native_retirement_poll(17u) == 0);

 /* 3. Simulate transient menu beep (g_actor_busy = 1) arriving right during OP5 FOCUS_BIND:
  *    r5ss_focus_install MUST retry OP5 without faulting (0x58) and without re-calling set_table! */
 assert(r5ss_backend_stage(&fb, 3u, pcm3, 6400u, 6400u + 64u, 8u) == 0);
 assert(r5ss_focus_install(&fb, 3u) == R5SS_BUSY); /* unbind */
 assert(r5ss_focus_install(&fb, 3u) == R5SS_BUSY); /* idle 1 */
 /* Now force OP5 busy by setting g_actor_busy right after set_table via hook check?
  * Test directly via r5ss_native_focus_bind18 + focus_pending_bind retry path! */
 assert(r5ss_focus_install(&fb, 3u) == R5SS_OK);
 assert(fb.installed_bytes == 6400u);
 /* Now test OP5 transient busy directly and through focus_pending_bind */
 g_actor_busy = 1u;
 assert(r5ss_native_focus_bind18(fb.cp.physical, fb.installed_bytes) == 1); /* BUSY, not -1! */
 fb.focus_pending_bind = 1u;
 int before_tbl = g_set_table_calls;
 assert(r5ss_focus_install(&fb, 3u) == R5SS_BUSY);
 assert(g_set_table_calls == before_tbl && fb.fault == 0u);
 g_actor_busy = 0u;
 assert(r5ss_focus_install(&fb, 3u) == R5SS_OK);
 assert(g_set_table_calls == before_tbl && fb.focus_pending_bind == 0u && fb.fault == 0u);
 printf("[PASS] test_preempt_stale_buffer_and_busy_bind\n");
}

static void test_rapid_switch_busy_bind17_and_stop18_preempt(void){
 reset_sim();
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 static uint8_t pcm1[3200 + 64], pcm2[4800 + 64];
 memset(pcm1, 0x33, 3200); memset(pcm1 + 3200, 0, 64);
 memset(pcm2, 0x77, 4800); memset(pcm2 + 4800, 0, 64);

 /* 1. Shutter OP3 (r5ss_native_gain_bind17) hits transient menu beep / focus playback
  *    right after set_table: MUST return R5SS_BUSY without 0x58 fault, refuse start
  *    while shutter_pending_bind == 1, and succeed on retry without re-calling set_table! */
 r5ss_native_backend sb = {0};
 uint32_t tok17 = 0;
 assert(r5ss_native_first_owner17(&tok17) == 0);
 assert(r5ss_backend_first_authorize(&sb, tok17) == 0);
 assert(r5ss_backend_stage(&sb, 1u, pcm1, 3200u, 3200u + 64u, 5u) == 0);
 g_busy_on_next_set_table = 1u;
 assert(r5ss_backend_install(&sb, 1u) == R5SS_BUSY);
 assert(sb.fault == 0u && sb.registered == 1u && sb.shutter_pending_bind == 1u);
 assert(r5ss_backend_start(&sb, 1u, 1u) == R5SS_NATIVE); /* refuses start before OP3 completes */
 int tbl_before = g_set_table_calls;
 assert(r5ss_backend_install(&sb, 1u) == R5SS_BUSY); /* still busy -> no extra set_table */
 assert(g_set_table_calls == tbl_before && sb.fault == 0u);
 g_actor_busy = 0u;
 assert(r5ss_backend_install(&sb, 1u) == R5SS_OK);
 assert(g_set_table_calls == tbl_before && sb.shutter_pending_bind == 0u && sb.fault == 0u);
 /* Now shutter starts cleanly! */
 assert(r5ss_backend_start(&sb, 1u, 1u) == R5SS_OK);
 r5ss_cp_completion_hook(NULL, 0u);
 assert(r5ss_backend_poll(&sb) == 0);

 /* 2. Focus Stop(18) receiving 0xe006 (CP lock busy -> retry) and 0xe005 (preempted
  *    by Shutter Kind 17 -> accept without 0x92 fault!), while unknown 0xe007 still faults. */
 r5ss_native_backend fb = {0};
 uint32_t tok18 = 0;
 assert(r5ss_native_first_owner18(&tok18) == 0);
 assert(r5ss_backend_first_authorize(&fb, tok18) == 0);
 assert(r5ss_backend_stage(&fb, 1u, pcm1, 3200u, 3200u + 64u, 8u) == 0);
 assert(r5ss_focus_install(&fb, 1u) == R5SS_OK);

 /* Fire kind18, then switch to pcm2 while Stop(18) first returns 0xe006 (lock busy),
  * then returns 0xe005 (preempted by Shutter Kind 17). */
 uint8_t req[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, req);
 assert(req[2] == 18u && g_cur_active == 1u && g_cur_kind == 18u);

 assert(r5ss_backend_stage(&fb, 2u, pcm2, 4800u, 4800u + 64u, 8u) == 0);
 g_stop18_override = 0xe006u;
 int stops_before = g_stop18_calls;
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 assert(fb.fault == 0u && fb.focus_stop_sent == 0u && g_stop18_calls == stops_before + 1);
 /* Next tick: Stop(18) returns 0xe005 (preempted by Shutter) -> accepted, no fault! */
 g_stop18_override = 0xe005u;
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 assert(fb.fault == 0u && fb.focus_stop_sent == 1u && g_stop18_calls == stops_before + 2);
 /* CP finishes preempted clip -> 2 idle ticks -> pcm2 installs cleanly! */
 g_stop18_override = 0u;
 r5ss_cp_completion_hook(NULL, 0u);
 assert(r5ss_focus_install(&fb, 2u) == R5SS_BUSY);
 assert(r5ss_focus_install(&fb, 2u) == R5SS_OK);
 assert(fb.installed_bytes == 4800u && fb.fault == 0u);

 /* 3. Unknown unexpected Stop(18) error (0xe007) must still fail closed with 0x92. */
 g_stop18_override = 0xe007u;
 assert(r5ss_native_focus_stop18() == -1);
 g_stop18_override = 0u;
 printf("[PASS] test_rapid_switch_busy_bind17_and_stop18_preempt\n");
}

static void test_op7_gain_only_and_burst_bind_modes(void){
 reset_sim();
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 static uint8_t pcm1[3200 + 64], pcm2[4800 + 64];
 memset(pcm1, 0x33, 3200); memset(pcm1 + 3200, 0, 64);
 memset(pcm2, 0x77, 4800); memset(pcm2 + 4800, 0, 64);

 r5ss_native_backend fb = {0};
 uint32_t tok18 = 0;
 assert(r5ss_native_first_owner18(&tok18) == 0);
 assert(r5ss_backend_first_authorize(&fb, tok18) == 0);

 /* 1. Install with bind_mode=2 (Movie REC Stop: OP7 gain-only, NO kind4->18 redirect!) */
 assert(r5ss_backend_stage(&fb, 1u, pcm1, 3200u, 3200u + 64u, 7u) == 0);
 assert(r5ss_focus_install_mode(&fb, 1u, 2u) == R5SS_OK);
 assert(fb.registered == 1u && fb.focus_bind_mode == 2u && g_bind18.valid == 2u);
 /* Gain scalar returns 7u (unity) for AP sysnd_start caller 0x6550fb! */
 assert(r5ss_cp_gain_scalar(3u, 18u, g_reg[18].d, 0x6550fbu) == 7u);
 /* PIN Start(4) MUST NOT redirect to 18 in Movie REC Stop mode! */
 uint8_t pin4[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, pin4);
 assert(pin4[2] == 4u && g_pin_orig_last_kind == 4u);
 r5ss_cp_completion_hook(NULL, 0u);
 /* PIN Stop(4) while kind18 is actively playing MUST NOT hijack kind18 in Movie mode! */
 g_cur_active = 1u; g_cur_kind = 18u;
 uint8_t stop4[12] = {2, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, stop4);
 assert(stop4[2] == 4u);
 g_cur_active = 0u; g_cur_kind = 0u;

 /* 2. Install with bind_mode=0 (Still Hi/Hi+ burst fallback: DMM hot, unbound!) */
 assert(r5ss_backend_stage(&fb, 2u, pcm2, 4800u, 4800u + 64u, 5u) == 0);
 assert(r5ss_focus_install_mode(&fb, 2u, 0u) == R5SS_BUSY); /* unbind */
 assert(r5ss_focus_install_mode(&fb, 2u, 0u) == R5SS_BUSY); /* idle 1 */
 assert(r5ss_focus_install_mode(&fb, 2u, 0u) == R5SS_OK);   /* installed unbound! */
 assert(fb.registered == 1u && fb.focus_unbound == 1u && fb.focus_bind_mode == 0u && g_bind18.valid == 0u);
 uint8_t pin4b[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, pin4b);
 assert(pin4b[2] == 4u && g_pin_orig_last_kind == 4u);
 r5ss_cp_completion_hook(NULL, 0u);

 /* 3. Instant zero-DMM rebind via OP5 when leaving Hi/Hi+ burst -> kind4->18 active again! */
 assert(r5ss_native_focus_bind18_mode(fb.cp.physical, fb.installed_bytes, 0u) == 0);
 assert(g_bind18.valid == 1u);
 uint8_t pin4c[12] = {1, 0, 4, 0};
 r5ss_cp_focus_pin_hook(NULL, pin4c);
 assert(pin4c[2] == 18u && g_pin_orig_last_kind == 18u);
 r5ss_cp_completion_hook(NULL, 0u);
 printf("[PASS] test_op7_gain_only_and_burst_bind_modes\n");
}

static void test_ver440_zero_conflict_cp_hooks(void){
 reset_sim();
 assert(r5ss_bridge_bind_epoch(1u) == 0);
 static uint8_t pcm1[3200 + 64];
 memset(pcm1, 0x44, 3200); memset(pcm1 + 3200, 0, 64);

 r5ss_native_backend sb = {0}, fb = {0};
 uint32_t tok17 = 0, tok18 = 0;
 assert(r5ss_native_first_owner17(&tok17) == 0);
 assert(r5ss_backend_first_authorize(&sb, tok17) == 0);
 assert(r5ss_native_first_owner18(&tok18) == 0);
 assert(r5ss_backend_first_authorize(&fb, tok18) == 0);

 assert(r5ss_backend_stage(&sb, 1u, pcm1, 3200u, 3200u + 64u, 6u) == 0);
 assert(r5ss_backend_install_mode(&sb, 1u, 1u) == R5SS_OK);
 assert(sb.shutter_bind_mode == 1u && g_bind17.valid == 1u);
 static const uint8_t shut_kinds[6] = {1,2,3,7,8,9};
 int pin_before = g_pin_orig_calls, pre_before = g_prereq_orig_calls;
 for (int i = 0; i < 6; i++) {
  uint8_t sreq[12] = {1, 0, shut_kinds[i], 0};
  assert(r5ss_cp_focus_pin_hook(NULL, sreq) == 0xe002u);
  uint8_t preq[8] = {1, shut_kinds[i], 0, 0};
  assert(r5ss_cp_prereq_hook(NULL, preq) == 0xe002u);
 }
 assert(g_pin_orig_calls == pin_before && g_prereq_orig_calls == pre_before);

 assert(r5ss_native_gain_unbind17() == 0);
 assert(g_bind17.valid == 0u);
 {
  uint8_t sreq[12] = {1, 0, 7, 0};
  assert(r5ss_cp_focus_pin_hook(NULL, sreq) == 0u && g_pin_orig_last_kind == 7u);
  r5ss_cp_completion_hook(NULL, 0u);
  uint8_t preq[8] = {1, 7, 0, 0};
  assert(r5ss_cp_prereq_hook(NULL, preq) == 0u && g_prereq_orig_last_kind == 7u);
 }

 assert(r5ss_native_gain_bind17_mode(sb.cp.physical, sb.installed_bytes, 1u) == 0);
 assert(g_bind17.valid == 2u);
 g_path_mask = 5u;
 assert(r5ss_cp_gain_scalar(2u, 17u, g_reg[17].d, 0x6550fbu) == 7u);
 assert(r5ss_cp_gain_scalar(2u, 17u, g_reg[17].d, 0x655541u) == 2u);
 g_path_mask = 4u;
 assert(r5ss_cp_gain_scalar(2u, 17u, g_reg[17].d, 0x6550fbu) == 2u);
 g_path_mask = 7u;
 {
  uint8_t sreq[12] = {1, 0, 3, 0};
  assert(r5ss_cp_focus_pin_hook(NULL, sreq) == 0u && g_pin_orig_last_kind == 3u);
  r5ss_cp_completion_hook(NULL, 0u);
 }

 assert(r5ss_backend_stage(&fb, 1u, pcm1, 3200u, 3200u + 64u, 7u) == 0);
 assert(r5ss_focus_install_mode(&fb, 1u, 1u) == R5SS_OK);
 {
  uint8_t preq4[8] = {1, 4, 0, 0};
  assert(r5ss_cp_prereq_hook(NULL, preq4) == 0xe002u);
  g_reg[4].valid = 0;
  uint8_t pin4[12] = {1, 0, 4, 0};
  r5ss_cp_focus_pin_hook(NULL, pin4);
  assert(pin4[2] == 4u && g_pin_orig_last_kind == 4u);
  g_reg[4].valid = 1;
  g_prestarted_kind = 18u;
  uint8_t stop4[12] = {2, 0, 4, 0};
  r5ss_cp_focus_pin_hook(NULL, stop4);
  assert(stop4[2] == 18u && g_pin_orig_last_kind == 18u);
  g_prestarted_kind = 0u;
 }

 assert(r5ss_native_gain_bind17_mode(sb.cp.physical, sb.installed_bytes, 0u) == 0);
 assert(g_bind17.valid == 1u);
 assert(r5ss_backend_unload(&sb) == R5SS_OK);
 assert(g_bind17.valid == 0u);
 {
  uint8_t sreq[12] = {1, 0, 1, 0};
  assert(r5ss_cp_focus_pin_hook(NULL, sreq) == 0u && g_pin_orig_last_kind == 1u);
  r5ss_cp_completion_hook(NULL, 0u);
 }
 printf("[PASS] test_ver440_zero_conflict_cp_hooks\n");
}

int main(void){
 test_cp_redirect_gain_completion();
 test_dual_slot_preemption_and_resume();
 test_persistence_and_menu();
 test_preempt_stale_buffer_and_busy_bind();
 test_rapid_switch_busy_bind17_and_stop18_preempt();
 test_op7_gain_only_and_burst_bind_modes();
 test_ver440_zero_conflict_cp_hooks();
 printf("ALL FOCUS SOUND CLOSED-LOOP TESTS PASS\n");
 return 0;
}
