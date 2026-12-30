/* Zero-overhead no-op stubs compiled ONLY for trimmed modular firmware profiles
 * (R5_MODULAR_FULL_PROFILE == 0). Full Ver. 4.40 builds do not compile this file. */
#include <stdint.h>
#include <stddef.h>
#include "r5_feature_config.h"

#if !R5_FEAT_CUSTOM_AUDIO
void r5sound_menu_register_extra(void *m) { (void)m; }
void r5sound_rows_register_extra(void *m) { (void)m; }
void r5sound_menu_catalog_changed(void) {}
unsigned r5sound_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5sound_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5sound_menu_gui_changed(void) { return 0u; }
int r5sound_rec_start_gate(void) { return 1; }
int r5sound_rec_stop_gate(void) { return 1; }
int r5sound_burst_watch_active(void) { return 0; }
void r5sound_boot(void) {}
int r5sound_service(void) { return 0; }
void r5sound_initial(uint32_t a, uint32_t b) { (void)a; (void)b; }
void r5sound_completed(uint32_t slot) { (void)slot; }
void r5sound_media(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void r5sound_inbound(const uint8_t *p, uint32_t s) { (void)p; (void)s; }
void r5sound_power(const uint32_t *m) { (void)m; }
int r5ss_snapshot_inbound(const uint8_t *p, uint32_t s) { (void)p; (void)s; return 0; }
#include "r5_shutter_ap.h"
static uint32_t r5ss_stub_half(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}
static uint32_t r5ss_stub_word(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
int r5ss_parse_exposure(const void *packet, size_t bytes, uint32_t source, r5ss_exposure *out) {
    const uint8_t *p = (const uint8_t *)packet;
    if (!p || !out || bytes < 4u ||
        (source != 0x90030001u && source != 0x90040193u &&
         source != 0x8102021fu && source != 0x90bf0274u)) return 0;
    if (bytes != 28u || p[0] != 4u || r5ss_stub_half(p + 2) != 0x1001u || r5ss_stub_word(p + 8) != 0xf000u) return 0;
    *out = (r5ss_exposure){ r5ss_stub_word(p + 4), r5ss_stub_word(p + 12), r5ss_stub_word(p + 16) };
    return 1;
}
#endif

#if !R5_FEAT_LENS_WB
void r5_lenswb_menu_register_extra(void *m) { (void)m; }
void r5_lenswb_rows_register_extra(void *m) { (void)m; }
unsigned r5_lenswb_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_lenswb_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_lenswb_menu_gui_changed(void) { return 0u; }
int r5_lenswb_boot_done(void) { return 1; }
void r5_lenswb_boot(const uint32_t media_live[2], uint32_t req, int cold) {
    (void)media_live; (void)req; (void)cold;
}
int r5_lenswb_inbound(const uint8_t *p, uint32_t s) { (void)p; (void)s; return 0; }
void r5_lenswb_service(void) {}
#endif

#if !R5_FEAT_DCAL
void r5_dcal_menu_register_extra(void *m) { (void)m; }
void r5_dcal_rows_register_extra(void *m) { (void)m; }
unsigned r5_dcal_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_dcal_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_dcal_menu_gui_changed(void) { return 0u; }
int r5_dcal_boot_done(void) { return 1; }
void r5_dcal_boot(const uint32_t media_live[2], uint32_t req, int cold) {
    (void)media_live; (void)req; (void)cold;
}
void r5_dcal_service(void) {}
#endif

#if !R5_FEAT_FN_3PAGES
const char *r5_fn_menu_text(unsigned id) { (void)id; return 0; }
void r5_fn_ui_tick(void) {}
void r5_fn_boot(const uint32_t media_live[2], uint32_t req, int cold) {
    (void)media_live; (void)req; (void)cold;
}
void r5_fn_service(void) {}
#endif

#if !R5_FEAT_LOCALSEND
void r5_localsend_menu_register_extra(void *m) { (void)m; }
void r5_localsend_rows_register_extra(void *m) { (void)m; }
unsigned r5_localsend_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_localsend_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_localsend_menu_gui_changed(void) { return 0u; }
void r5_localsend_media(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void r5_localsend_boot(void) {}
void r5_localsend_service(void) {}
void r5_localsend_wake(void) {}
int r5_localsend_auto_enabled(void) { return 0; }
void r5_localsend_notify_new_file(char drv, const char *p, const char *n, uint64_t sz) {
    (void)drv; (void)p; (void)n; (void)sz;
}
void r5_localsend_on_playback_view(const char *dir, const char *stem, uint32_t is_movie) {
    (void)dir; (void)stem; (void)is_movie;
}
#endif

#if !R5_DRV_PRO_TOOLS
#include "r5_pro_tools.h"
void r5_pro_menu_register_extra(void *m) { (void)m; }
void r5_pro_rows_register_extra(void *m) { (void)m; }
unsigned r5_pro_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_pro_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_pro_rf_gui_changed(void) { return 0u; }
unsigned r5_pro_spot_gui_changed(void) { return 0u; }
unsigned r5_pro_mexp_gui_changed(void) { return 0u; }
void r5_pro_boot(void) {}
#if R5_FEAT_WAVEFORM_V2
#include "r5_runtime_session.h"
extern int r5_osal_alloc(uint32_t, void **, uint32_t, uint32_t);
extern int r5_osal_send(uint32_t, void *);
extern int r5_osal_free(uint32_t, void *);
extern void r5_osal_set_src(void *, uint32_t);
extern const volatile uint32_t r5_pro_native_081b_val;
static uint32_t g_stub_cp_gate_epoch;
static uint32_t g_stub_cp_gate_sent;
static void r5_stub_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
void r5_pro_service(void) {
    if (!r5_session_current()) return;
    uint32_t epoch = r5_session_epoch();
    uint8_t wfm_on = (__atomic_load_n(&r5_pro_native_081b_val, __ATOMIC_RELAXED) == 0u) ? 1u : 0u;
    uint32_t want = 0x80u | (uint32_t)wfm_on;
    if (g_stub_cp_gate_epoch != epoch || g_stub_cp_gate_sent != want) {
        g_stub_cp_gate_epoch = epoch;
        g_stub_cp_gate_sent = want;
        void *msg = 0;
        if (r5_osal_alloc(0x90030001u, &msg, 12u, 0u) == 0 && msg) {
            r5_osal_set_src(msg, 0x80020002u);
            uint8_t *q = (uint8_t *)msg;
            q[0] = 0xe8u; q[1] = 2u; q[2] = wfm_on; q[3] = (uint8_t)(wfm_on ^ 0x5au);
            r5_stub_put32(q + 4u, 0x4f4d4657u);
            r5_stub_put32(q + 8u, 0x4f4d4657u ^ (uint32_t)wfm_on);
            if (r5_osal_send(0x90030001u, msg) != 0) (void)r5_osal_free(0x90030001u, msg);
        }
    }
}
#else
void r5_pro_service(void) {}
#endif
int r5_pro_inbound(const uint8_t *p, uint32_t s) { (void)p; (void)s; return 0; }
void r5_pro_spot_poll(void) {}
int r5_pro_any_sd_job_configured(void) { return 0; }
int r5_pro_any_sd_job_enabled(void) { return 0; }
void r5_pro_get_rf_cfg(struct r5_pro_rf_cfg *out) {
    if (out) { out->mode = 0u; out->scale_milli = 0u; out->dark_mask = 0u; out->save_crop = 0u; }
}
void r5_pro_get_spot_snap(struct r5_pro_spot_snap *out) {
    if (out) {
        uint8_t *p = (uint8_t *)out;
        for (size_t i = 0; i < sizeof(*out); i++) p[i] = 0u;
    }
}
void r5_pro_get_mexp_snap(struct r5_pro_mexp_snap *out) {
    if (out) { out->seq = 0u; out->mode = 0u; out->has_shot1 = 0u; out->pad = 0u; }
}
uint32_t r5_pro_overlay_revision(void) { return 0u; }
int r5_pro_any_overlay_active(void) { return 0; }
int r5_pro_spot_enabled(void) { return 0; }
int r5_pro_mexp_is_armed(void) { return 0; }
void r5_pro_on_exposure(void) {}
int r5_pro_mexp_copy_tex(uint16_t *dst, uint32_t *seq) { (void)dst; (void)seq; return 0; }
void r5_pro_media_ready(char drv, r5_pro_log_fn log_fn) { (void)drv; (void)log_fn; }
void r5_pro_tick_diag(char drv, r5_pro_log_fn log_fn) { (void)drv; (void)log_fn; }
void r5_pro_on_new_jpg(char drv, const char *d, const char *j, const char *p,
                       int ha, const r5_uhdr_io *io, r5_pro_log_fn lf) {
    (void)drv; (void)d; (void)j; (void)p; (void)ha; (void)io; (void)lf;
}
void r5_pro_force_mexp_off(void) {}
void r5_pro_force_rf_crop_off(void) {}
#endif

#if !R5_DRV_STACK_RUNTIME
#include "r5_stack_runtime.h"
void r5_stack_menu_register_extra(void *m) { (void)m; }
void r5_stack_rows_register_extra(void *m) { (void)m; }
unsigned r5_stack_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_stack_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_stack_fstack_gui_changed(void) { return 0u; }
unsigned r5_stack_pxshift_gui_changed(void) { return 0u; }
void r5_stack_boot(void) {}
void r5_stack_service(void) {}
uint32_t r5_stack_fstack_mode(void) { return 0u; }
uint32_t r5_stack_pxshift_mode(void) { return 0u; }
int r5_stack_any_enabled(void) { return 0; }
int r5_stack_collecting_active(uint32_t now_ms) { (void)now_ms; return 0; }
char r5_stack_fstack_active_drv(void) { return 0; }
int r5_stack_copy_file_io(const r5_uhdr_io *io, const char *s, const char *d) { (void)io; (void)s; (void)d; return -1; }
int r5_stack_on_new_arw(char drv, const char *d, const char *a, const char *ap,
                        const char *jp, const r5_uhdr_io *io, uint32_t now_ms, r5_stack_log_fn lf) {
    (void)drv; (void)d; (void)a; (void)ap; (void)jp; (void)io; (void)now_ms; (void)lf; return 0;
}
int r5_stack_on_new_jpg(char drv, const char *d, const char *j, const char *jp,
                        const r5_uhdr_io *io, uint32_t now_ms, r5_stack_log_fn lf) {
    (void)drv; (void)d; (void)j; (void)jp; (void)io; (void)now_ms; (void)lf; return 0;
}
void r5_stack_idle_tick(char drv, const r5_uhdr_io *io, uint32_t now_ms, r5_stack_log_fn lf) {
    (void)drv; (void)io; (void)now_ms; (void)lf;
}
void r5_stack_reset_session(void) {}
void r5_stack_force_fstack_off(void) {}
void r5_stack_force_pxshift_off(void) {}
#endif

#if !R5_DRV_COMP_WORKER
void r5_uhdr_menu_register_extra(void *m) { (void)m; }
void r5_uhdr_rows_register_extra(void *m) { (void)m; }
unsigned r5_uhdr_menu_row_available(unsigned id) { (void)id; return 0u; }
const char *r5_uhdr_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_uhdr_menu_gui_changed(void) { return 0u; }
void r5_uhdr_media(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; }
void r5_uhdr_inbound(const uint8_t *p, uint32_t s) { (void)p; (void)s; }
void r5_uhdr_boot(void) {}
void r5_uhdr_service(void) {}
void r5_uhdr_wake(void) {}
uint32_t r5_uhdr_playback_badge_id(const uint8_t *model) { (void)model; return 0u; }
unsigned r5_constraint_state_sig(void) { return 0u; }
int r5_uhdr_menu_blocked(void) { return 0; }
int r5_mexp_menu_blocked(void) { return 0; }
int r5_rf_crop_row_allowed(void) { return 0; }
int r5_fstack_menu_blocked(void) { return 0; }
int r5_pxshift_menu_blocked(void) { return 0; }
void r5_uhdr_force_off(void) {}
#endif

#if !R5_DRV_VIDBST
extern void r5_native_fl23_load(void *, const uint32_t *);
void r5_fl23_heal_slots(uint32_t dst[18], const uint32_t src[18]) {
    for (unsigned i = 0; i < 18u; i++) dst[i] = src[i];
    if (dst[16] == 0u) dst[16] = 10u;
    if (dst[17] == 0u) dst[17] = 11u;
}
void r5_fl23_load_hook(void *desc, const uint32_t *src) {
    if (!src) { r5_native_fl23_load(desc, src); return; }
    uint32_t tmp[18];
    r5_fl23_heal_slots(tmp, src);
    r5_native_fl23_load(desc, tmp);
}
void r5_vidbst_menu_register_extra(void *m) { (void)m; }
void r5_vidbst_rows_register_extra(void *m) { (void)m; }
unsigned r5_vidbst_menu_row_available(unsigned id) { (void)id; return 0u; }
unsigned r5_vidbst_row_parent(unsigned id) { (void)id; return 0u; }
const char *r5_vidbst_menu_text(unsigned id) { (void)id; return 0; }
unsigned r5_vidbst_s1hires_gui_changed(void) { return 0u; }
unsigned r5_vidbst_rawbit_gui_changed(void) { return 0u; }
unsigned r5_vidbst_burst_gui_changed(void) { return 0u; }
int r5_vidbst_burst_blocked(void) { return 0; }
void r5_vidbst_force_burst_off(void) {}
uint32_t r5_vidbst_og_enabled(void) { return 0u; }
uint32_t r5_vidbst_s1hires_enabled(void) { return 0u; }
uint32_t r5_vidbst_rawbit_mode(void) { return 0u; }
uint32_t r5_vidbst_burst_enabled(void) { return 0u; }
uint32_t r5_vidbst_dsq_mode(void) { return 0u; }
void r5_vidbst_boot(int cold) { (void)cold; }
void r5_vidbst_service(void) {}
#endif
