/* Supplied reference's five-page native-mask integration, adapted to exact455
 * and the shared r5_aspect full-epoch API. No file I/O, traces or model pointers
 * retained across unlock; drawing uses scalar snapshots only. */
#include "ui_preview.h"
#include "r5_pro_tools.h"
#include "r5_fn_pages.h"
#include "r5_filter_menu423.h"
#include "r5_runtime_session.h"
extern unsigned r5_filter_selected(void);
extern unsigned r5_filter_pending(void);

extern void r5_ui_native_guide_producer(void *, void *, void *, const void *);
extern void r5_ui_native_guide_body(void *, void *, void *, const void *);
extern void r5_ui_original_guide_update(void *);
extern void r5_ui_original_guide_destroy(void *);
extern unsigned r5_ui_original_guide_model_0(void *, unsigned);
extern unsigned r5_ui_original_guide_model_1(void *, unsigned);
extern unsigned r5_ui_original_guide_shootmode_0(void *, unsigned);
extern unsigned r5_ui_original_guide_shootmode_1(void *, unsigned);
extern unsigned r5_ui_original_guide_big6_0(void *, unsigned);
extern unsigned r5_ui_original_guide_big6_1(void *, unsigned);
extern void r5_ui_native_guide_rect(void *, unsigned, unsigned, const r5_ui_rect *, unsigned);
extern void r5_ui_native_widget_mode(void *, unsigned);
extern void r5_ui_native_model_lock(void *);
extern void r5_ui_native_model_unlock(void *);
extern const uint32_t *r5_ui_native_model_x(void), *r5_ui_native_model_y(void), *r5_ui_native_model_w(void), *r5_ui_native_model_h(void);
extern const uint32_t *r5_ui_native_model_route(void), *r5_ui_native_model_format(void), *r5_ui_native_model_direction(void), *r5_ui_native_model_mapping(void);
extern const uint32_t *r5_ui_native_model_mode(void), *r5_ui_native_model_aspect(void);
extern unsigned r5_ui_native_sprite_image(const void *);
extern void r5_ui_native_gui_tick_orig(void);
extern void r5_ui_native_request_present_draw(void);

void *r5_ui_guide_cookie;
static uint32_t g_pro_gui_tick_rev;
static uint32_t g_pro_gui_was_active;
static uint32_t g_ui_diag_produce_cnt;
static uint32_t g_ui_diag_update_cnt;
static uint32_t g_ui_diag_tick_fires;
static uint32_t g_ui_diag_last_disp;
static uint32_t g_clook_sync_epoch;

void r5_ui_gui_tick(void) {
    r5_ui_native_gui_tick_orig();
    r5_fn_ui_tick();
    uint32_t ep = r5_session_epoch();
    if (ep && ep != g_clook_sync_epoch && r5_filter_selected() && !r5_filter_pending()) {
        g_clook_sync_epoch = ep;
        r5_filter_ensure_neutral_clook();
    }
    uint32_t rev = r5_pro_overlay_revision();
    if (rev != g_pro_gui_tick_rev) {
        uint32_t active = (uint32_t)r5_pro_any_overlay_active();
        g_pro_gui_tick_rev = rev;
        if (active || g_pro_gui_was_active) {
            g_pro_gui_was_active = active;
            __atomic_fetch_add(&g_ui_diag_tick_fires, 1u, __ATOMIC_RELEASE);
            r5_ui_native_request_present_draw();
        }
    }
}

void r5_ui_get_diag(uint32_t out[6]) {
    uint32_t draw[3];
    r5_ui_draw_get_diag(draw);
    out[0] = __atomic_load_n(&g_ui_diag_produce_cnt, __ATOMIC_ACQUIRE);
    out[1] = __atomic_load_n(&g_ui_diag_update_cnt, __ATOMIC_ACQUIRE);
    out[2] = draw[0];
    out[3] = __atomic_load_n(&g_ui_diag_tick_fires, __ATOMIC_ACQUIRE);
    out[4] = draw[1];
    out[5] = draw[2] ? draw[2] : __atomic_load_n(&g_ui_diag_last_disp, __ATOMIC_ACQUIRE);
}
static uint32_t get32(const void *p, unsigned off) { return *(const uint32_t *)((const unsigned char *)p + off); }
static void put32(void *p, unsigned off, uint32_t value) { *(uint32_t *)((unsigned char *)p + off) = value; }
static void *getptr(const void *p, unsigned off) { return *(void * const *)((const unsigned char *)p + off); }
static struct r5_ui_guide_slot *guide(void *p) {
    for (unsigned i = 0; i < 12; ++i) if (r5_ui_guides[i].parameter == p) return &r5_ui_guides[i];
    return 0;
}

/* Gate 1 (shooting mode Still vs Movie/S&Q) for shoot585 LCD (row 4) and shoot442 EVF (row 3).
 * Native table disables AspectGuideDisplay in all Movie/S&Q modes (bytes 4..12 = 0); allow it
 * strictly when Pro Tools live overlays (Spot Meter / Rangefinder / MEXP) are enabled. */
static unsigned guide_shootmode(void *presenter, unsigned row, unsigned page) {
    unsigned allowed = page ? r5_ui_original_guide_shootmode_1(presenter, row) :
                              r5_ui_original_guide_shootmode_0(presenter, row);
    if (!allowed && row == (page ? 3u : 4u) &&
        (r5_pro_any_overlay_active() || r5_ui_page_has_dirty_slots(page))) {
        return 1u;
    }
    return allowed;
}
unsigned r5_ui_guide_shootmode_0(void *presenter, unsigned row) { return guide_shootmode(presenter, row, 0); }
unsigned r5_ui_guide_shootmode_1(void *presenter, unsigned row) { return guide_shootmode(presenter, row, 1); }

/* Gate 4 (Movie Big 6 overlay suppression) for shoot585 LCD (row 4) and shoot442 EVF (row 3).
 * Native table disables AspectGuideDisplay whenever Movie + Big 6 is active (0x02dc0b60 == 1);
 * allow it strictly when Pro Tools live overlays (Spot Meter / Rangefinder / MEXP) are enabled. */
static unsigned guide_big6(void *presenter, unsigned row, unsigned page) {
    unsigned allowed = page ? r5_ui_original_guide_big6_1(presenter, row) :
                              r5_ui_original_guide_big6_0(presenter, row);
    if (!allowed && row == (page ? 3u : 4u) &&
        (r5_pro_any_overlay_active() || r5_ui_page_has_dirty_slots(page))) {
        return 1u;
    }
    return allowed;
}
unsigned r5_ui_guide_big6_0(void *presenter, unsigned row) { return guide_big6(presenter, row, 0); }
unsigned r5_ui_guide_big6_1(void *presenter, unsigned row) { return guide_big6(presenter, row, 1); }

/* R5 product2 -> internal23 -> feature3 -> column16. Adapt only the static
 * model gate and only the completed private Guide. Original exposure/display/
 * output gates and the second page's subsequent bulk rejection remain live. */
static unsigned guide_model(void *presenter, unsigned row, unsigned page) {
    unsigned allowed = page ? r5_ui_original_guide_model_1(presenter, row) :
                              r5_ui_original_guide_model_0(presenter, row);
    uint32_t selected = r5_aspect_token();
    int has_asp = (r5_ui_selection_id(selected) != 0u);
    int pro_on = r5_pro_any_overlay_active();
    int page_dirty = r5_ui_page_has_dirty_slots(page);
    if (allowed || row != (page ? 3u : 4u) || (!has_asp && !pro_on && !page_dirty)) return allowed;
    uint32_t col = get32(presenter, page ? 0x478c0 : 0x4ff14);
    if (col != 16u) return allowed;
    unsigned char *parameters = getptr(presenter, page ? 0x1e0 : 0x270);
    if (!parameters || get32(parameters, row * 16) != 61) return allowed;
    unsigned char *parameter = getptr(parameters, row * 16 + 8);
    struct r5_ui_guide_slot *s = guide(parameter);
    if (!s || s < r5_ui_guides + page * 6 || s >= r5_ui_guides + (page + 1) * 6) return allowed;
    if (pro_on || r5_ui_slot_is_dirty((unsigned)(s - r5_ui_guides))) return 1;
    if (!parameter[0x44] || !s->token || s->token != selected) return allowed;
    return 1;
}
unsigned r5_ui_guide_model_0(void *presenter, unsigned row) { return guide_model(presenter, row, 0); }
unsigned r5_ui_guide_model_1(void *presenter, unsigned row) { return guide_model(presenter, row, 1); }

static unsigned pixels(r5_ui_preview *s, unsigned route, unsigned format) {
    s->pixel_numerator = 1; s->pixel_denominator = 1;
    if (route == 0) return 1;
    if (route != 1) return 0;
    if (format == 1) return 1;
    if (format == 2) { s->pixel_numerator = 4; s->pixel_denominator = 3; return 1; }
    if (format == 3) { s->pixel_numerator = 9; s->pixel_denominator = 8; return 1; }
    return 0;
}

void r5_ui_guide_produce(void *context, void *parameter, void *changed, const void *snapshot) {
    struct r5_ui_guide_slot *s = guide(parameter);
    uint32_t selected = r5_aspect_token(), generation = s ? s->generation : 0;
    if (s) s->token = 0;
    uint32_t disp_mode = get32(snapshot, 0x24d8);
    uint32_t snap_vw = get32(snapshot, 0x2540);
    uint32_t snap_vh = get32(snapshot, 0x2560);
    __atomic_store_n(&g_ui_diag_last_disp,
                     ((disp_mode & 0xffu) << 24) | ((snap_vw & 0xfffu) << 12) | (snap_vh & 0xfffu),
                     __ATOMIC_RELEASE);
    int has_aspect = (r5_ui_selection_id(selected) != 0u) &&
                     disp_mode == 2u && get32(snapshot, 0x24b0) == 0u;
    int slot_dirty = s ? r5_ui_slot_is_dirty((unsigned)(s - r5_ui_guides)) : 0;
    int has_pro = r5_pro_any_overlay_active() || slot_dirty;
    if (!s || (!has_aspect && !has_pro)) {
        r5_ui_native_guide_producer(context, parameter, changed, snapshot); return;
    }
    void *previous = r5_ui_guide_cookie; r5_ui_guide_cookie = parameter;
    r5_ui_native_guide_body(context, parameter, changed, snapshot);
    r5_ui_guide_cookie = previous;
    if (s->parameter != parameter || s->generation != generation) return;
    unsigned char *par = (unsigned char *)parameter;
    if (!par[0x44] && has_pro) {
        /* Aspect != 3:2, Movie mode, or native cleared [par+0x44]: populate live viewport from snapshot
         * with safe 640x480 full-plane fallback so Movie Big 6 / S&Q HUD always renders cleanly. */
        uint32_t vx = get32(snapshot, 0x2500), vy = get32(snapshot, 0x2520);
        uint32_t vw = get32(snapshot, 0x2540), vh = get32(snapshot, 0x2560);
        if (vw > 16u && vh > 16u && vx + vw <= 640u && vy + vh <= 480u) {
            put32(par, 0x30, vx); put32(par, 0x34, vy);
            put32(par, 0x38, vw); put32(par, 0x3c, vh);
        } else {
            put32(par, 0x30, 0u); put32(par, 0x34, 0u);
            put32(par, 0x38, 640u); put32(par, 0x3c, 480u);
        }
        par[0x46] = (get32(snapshot, 0x2688) == 4u) ? 1u : 0u;
        par[0x44] = 1u;
    }
    if (!par[0x44]) return;
    par[0x2c] = 1;
    put32(par, 0x4c, 15); /* Native full-opacity color level. */
    s->route = get32(snapshot, 0x25c0); s->format = get32(snapshot, 0x25e0);
    if (has_aspect && r5_aspect_token() == selected) s->token = selected;
    if (has_pro) __atomic_fetch_add(&g_ui_diag_produce_cnt, 1u, __ATOMIC_RELEASE);
}

void r5_ui_guide_update(void *owner) {
    unsigned char *parameter = (unsigned char *)owner + 0x1d8;
    struct r5_ui_guide_slot *s = guide(parameter);
    unsigned slot_idx = s ? (unsigned)(s - r5_ui_guides) : 12u;
    uint32_t selected = r5_aspect_token();
    int has_aspect = (s && s->token && s->token == selected && r5_ui_selection_id(selected) &&
                      parameter[0x2c] && parameter[0x44]);
    int has_pro = (s && r5_pro_any_overlay_active());

    if (!has_pro) {
        int was_dirty = (slot_idx < 12u) ? r5_ui_slot_is_dirty(slot_idx) : 0;
        if (was_dirty) {
            r5_ui_destroy_pro_slot(owner, slot_idx);
            if (!has_aspect) {
                /* Tear down synthetic par[0x44] forced by cleanup pass so native hides owner cleanly. */
                parameter[0x2c] = 0u;
                parameter[0x44] = 0u;
            }
        }
        r5_ui_original_guide_update(owner);
        if (!has_aspect) return;
        r5_ui_preview snapshot = {.viewport = {get32(parameter, 0x30), get32(parameter, 0x34),
            get32(parameter, 0x38), get32(parameter, 0x3c)}, .plane_width = 640, .plane_height = 480};
        r5_ui_rect bars[2], zero = {0, 0, 0, 0};
        if (!pixels(&snapshot, s->route, s->format) || !r5_ui_preview_bars(&snapshot, r5_ui_selection_id(selected), bars)) return;
        if (r5_aspect_token() != selected || s->token != selected) return;
        for (unsigned i = 0; i < 8; ++i)
            r5_ui_native_guide_rect(owner, i, i < 2, i < 2 ? bars + i : &zero, i < 2 ? 0x02094052u : ~0u);
        return;
    }

    /* Pro Tools active: avoid calling original_guide_update so children 6 & 7 keep
     * their expanded GPU texture & 256-rect Sprite intact. Always clear unused 0..5 when !has_aspect. */
    __atomic_fetch_add(&g_ui_diag_update_cnt, 1u, __ATOMIC_RELEASE);
    r5_ui_native_widget_mode(owner, 2u);
    int32_t vx = (int32_t)get32(parameter, 0x30), vy = (int32_t)get32(parameter, 0x34);
    int32_t vw = (int32_t)get32(parameter, 0x38), vh = (int32_t)get32(parameter, 0x3c);
    r5_ui_rect vp = (parameter[0x44] && vw > 16 && vh > 16 && vx >= 0 && vy >= 0 && vx + vw <= 640 && vy + vh <= 480)
                  ? (r5_ui_rect){vx, vy, vw, vh}
                  : (r5_ui_rect){0, 0, 640, 480};
    r5_ui_rect zero = {0, 0, 0, 0};
    if (has_aspect) {
        r5_ui_preview snapshot = {.viewport = vp, .plane_width = 640, .plane_height = 480};
        r5_ui_rect bars[2];
        if (pixels(&snapshot, s->route, s->format) && r5_ui_preview_bars(&snapshot, r5_ui_selection_id(selected), bars)) {
            for (unsigned i = 0; i < 6; ++i)
                r5_ui_native_guide_rect(owner, i, i < 2, i < 2 ? bars + i : &zero, i < 2 ? 0x02094052u : ~0u);
        }
    } else {
        for (unsigned i = 0; i < 6; ++i)
            r5_ui_native_guide_rect(owner, i, 0u, &zero, ~0u);
    }

    /* Query exact orientation & selfie-flip state matching Guide::setRect (0x182da6c..0x182da90) */
    unsigned dir = 0u;
    unsigned flip = ((const unsigned char *)owner)[0x21eu];
    void * const *vt = *(void * const * const *)owner;
    if (vt) {
        typedef unsigned (*vfn_u)(void *);
        vfn_u is_rot_fn = (vfn_u)vt[0x190u / sizeof(void *)];
        vfn_u get_dir_fn = (vfn_u)vt[0x1a0u / sizeof(void *)];
        if (is_rot_fn && get_dir_fn && (is_rot_fn(owner) & 0xffu)) {
            dir = get_dir_fn(owner);
        }
    }
    r5_ui_draw_pro_overlays(owner, slot_idx, &vp, dir, flip);
}

void r5_ui_guide_destroy(void *owner) {
    struct r5_ui_guide_slot *s = guide((unsigned char *)owner + 0x1d8);
    if (s) r5_ui_destroy_pro_slot(owner, (unsigned)(s - r5_ui_guides));
    r5_ui_guide_unregister(owner);
    r5_ui_original_guide_destroy(owner);
}

void r5_ui_page_draw(void *presenter, unsigned page) {
    static const unsigned view_offsets[3] = {0x80, 0x40, 0x68};
    static const unsigned parameter_offsets[3] = {0x88, 0x48, 0x70};
    static const unsigned counts[3] = {98, 38, 76}, rows[3] = {4, 6, 6};
    static const unsigned directions[3] = {0x7278, 0x1340, 0x1378};
    static const unsigned routes[3] = {0x10e8, 0x3210, 0x5338};
    if (page >= 3 || !presenter) return;
    unsigned char *view = getptr(presenter, view_offsets[page]);
    unsigned char *parameters = getptr(presenter, parameter_offsets[page]);
    if (!view || !parameters || get32(view, 0x3e90) != counts[page] || get32(parameters, rows[page] * 16) != 0) return;
    unsigned char *widget = getptr(view, 0x3ec8 + rows[page] * 8);
    if (!widget || getptr(parameters, rows[page] * 16 + 8) != widget + 0x1d8) return;
    unsigned char *sprite = widget + 0x248;
    /* Actual Image construction leaves parameter+0x30 = 0; test the loaded
     * image and nine-rectangle Sprite, not a synthetic FFFFFFFF parameter. */
    if (get32(widget, 0x214) != ~0u || !getptr(sprite, 0xd0) ||
        get32(sprite, 0xd8) != 0x00090009u || r5_ui_native_sprite_image(sprite) != ~0u) return;
    r5_ui_preview snapshot = {.plane_width = 640, .plane_height = 480};
    r5_ui_rect bars[2]; unsigned id = 0, route = 0, format = 0;
    uint32_t selected = r5_aspect_token();
    if (!page) {
        if (get32(presenter, 0x5830) == R5_ASPECT_LEAF) {
            unsigned alias = get32(presenter, 0x7180);
            if (alias - R5_ASPECT_ALIAS_FIRST < 4) id = alias - R5_ASPECT_ALIAS_FIRST + 4;
        }
        const unsigned char *completed = (const unsigned char *)presenter + 0xf00;
        snapshot.viewport = (r5_ui_rect){get32(completed, 0x128), get32(completed, 0x148),
            get32(completed, 0x168), get32(completed, 0x188)};
        route = get32(completed, 0x1e8); format = get32(completed, 0x208);
        snapshot.direction = get32(completed, 0x6378); snapshot.mapping = get32(completed, 0x5a60);
    } else if ((id = r5_ui_selection_id(selected)) != 0) {
        unsigned char lock[16] = {0}; unsigned mode, aspect;
        r5_ui_native_model_lock(lock);
        snapshot.viewport = (r5_ui_rect){*r5_ui_native_model_x(), *r5_ui_native_model_y(), *r5_ui_native_model_w(), *r5_ui_native_model_h()};
        route = *r5_ui_native_model_route(); format = *r5_ui_native_model_format();
        snapshot.direction = *r5_ui_native_model_direction(); snapshot.mapping = *r5_ui_native_model_mapping();
        mode = *r5_ui_native_model_mode(); aspect = *r5_ui_native_model_aspect();
        r5_ui_native_model_unlock(lock);
        if (mode != 2 || aspect != 0 || r5_aspect_token() != selected) id = 0;
    }
    if (!id || snapshot.direction != get32(presenter, 8) ||
        snapshot.direction != get32(presenter, directions[page]) || route != get32(presenter, routes[page]) ||
        !pixels(&snapshot, route, format) || !r5_ui_preview_bars(&snapshot, id, bars)) {
        r5_ui_draw_sprite(widget, 0); return;
    }
    if (page == 1u || page == 2u) {
        /* Ver. 4.16: Clip Z=6 custom aspect mask above Fn footer bar (y=420 Landscape, y=580 Portrait)
         * so bottom bars never slice across Fn footer hints (Z=1..2 on fn38, Z=3..4 on fn76). */
        int32_t max_y = (snapshot.direction == 0u) ? 420 : 580;
        unsigned visible = 0u;
        for (unsigned i = 0u; i < 2u; ++i) {
            if (bars[i].width <= 0 || bars[i].height <= 0 || bars[i].y >= max_y) {
                bars[i] = (r5_ui_rect){0, 0, 0, 0};
            } else {
                if (bars[i].y + bars[i].height > max_y) {
                    bars[i].height = max_y - bars[i].y;
                }
                visible = 1u;
            }
        }
        if (!visible) {
            r5_ui_draw_sprite(widget, 0); return;
        }
    }
    r5_ui_draw_sprite(widget, bars);
}
