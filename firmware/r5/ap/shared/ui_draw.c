/* Native Sprite primitive ABI + 4.48 Pro Tools LiveView Overlay Renderer
 * (Phase 1 Rangefinder Bright-Line/Mask, Phase 2 Pixel Spot Meter + Gray-Card WB HUD,
 *  Phase 3 Native Sony RGBA4444 GPU 50% Ghost Double Exposure).
 * Compiled with FP enabled; outer wrappers preserve GPR/SIMD/NZCV/FPCR/FPSR state. */
#include "ui_preview.h"
#include "r5_pro_tools.h"
#include <stddef.h>

struct vector { float x, y; };
extern void *r5_stage411_dlsym(void *, const char *);
extern void r5_ui_native_widget_position(void *, const struct vector *);
extern void r5_ui_native_widget_size(void *, float, float);
extern void r5_ui_native_widget_mode(void *, unsigned);
extern void r5_ui_native_rect_position(void *, unsigned, const struct vector *);
extern void r5_ui_native_rect_size(void *, unsigned, float, float);
extern void r5_ui_native_rect_size_uv(void *, unsigned, float, float, float, float, unsigned);
extern void r5_ui_native_rect_color(void *, unsigned, const void *);
extern void r5_ui_native_color_construct(void *, unsigned char, unsigned char, unsigned char, unsigned char);
extern void r5_ui_native_init_sprite(void *, void *, uint16_t);
extern void r5_ui_native_sprite_set_image(void *, uint32_t, uint8_t);

/* Verified stock view_qrcode GPU RGBA4444 texture upload PLT imports */
extern void r5_ui_native_imagedata_ctor(void *);
extern void r5_ui_native_imagedata_dtor(void *);
extern void r5_ui_native_imagedata_detach(void *);
extern uint32_t r5_ui_native_imagedata_resid(const void *);
extern void *r5_ui_native_imagedata_gfx(void *);
extern void *r5_ui_native_gfx_internal(void *);
extern void r5_ui_native_create_param(void *, uint16_t, uint16_t, int);
extern void r5_ui_native_resmgr_create(const void *, void *);
extern int  r5_ui_native_bmp_lock(void *, int, void **);
extern void r5_ui_native_bmp_unlock(void *);

#define PRO_SPRITE_RECTS 256u
#define PRO_SPRITE_STAMP (((uint32_t)PRO_SPRITE_RECTS << 16) | (uint32_t)PRO_SPRITE_RECTS)

void r5_ui_draw_sprite(void *widget, const r5_ui_rect *rectangles) {
    void *sprite = (unsigned char *)widget + 0x248;
    uint32_t color[4]; struct vector zero = {0, 0};
    r5_ui_native_widget_position(widget, &zero);
    if (rectangles) r5_ui_native_color_construct(color, 0, 0, 0, 255);
    for (unsigned i = 0; i < 9; ++i) {
        float width = 0, height = 0;
        if (rectangles && i < 2) {
            struct vector position = {(float)rectangles[i].x, (float)rectangles[i].y};
            r5_ui_native_rect_position(sprite, i, &position);
            r5_ui_native_rect_color(sprite, i, color);
            width = (float)rectangles[i].width; height = (float)rectangles[i].height;
        }
        r5_ui_native_rect_size(sprite, i, width, height);
    }
    r5_ui_native_widget_mode(widget, rectangles ? 2 : 3);
}

/* Exact coordinate transform matching Sony Guide::setRect (0x182db4c..0x182db7c) */
static r5_ui_rect xform_rect(r5_ui_rect r, unsigned dir, unsigned flip) {
    if (dir == 1u || dir == 2u) {
        if ((dir == 1u) != (flip != 0u)) {
            return (r5_ui_rect){ 480 - (r.y + r.height), r.x, r.height, r.width };
        }
        return (r5_ui_rect){ r.y, 640 - (r.x + r.width), r.height, r.width };
    }
    return r;
}

struct rect_cursor {
    void *sprite;
    unsigned idx;
    unsigned dir;
    unsigned flip;
};

static void emit_rect(struct rect_cursor *rc, int32_t x, int32_t y, int32_t w, int32_t h,
                      const uint32_t col[4]) {
    if (rc->idx >= PRO_SPRITE_RECTS || w <= 0 || h <= 0) return;
    r5_ui_rect t = xform_rect((r5_ui_rect){x, y, w, h}, rc->dir, rc->flip);
    struct vector pos = { (float)t.x, (float)t.y };
    r5_ui_native_rect_position(rc->sprite, rc->idx, &pos);
    r5_ui_native_rect_color(rc->sprite, rc->idx, col);
    r5_ui_native_rect_size(rc->sprite, rc->idx, (float)t.width, (float)t.height);
    rc->idx++;
}

/* Compact crisp 5x7 bitmap font (bit4 = left .. bit0 = right) */
static void glyph_5x7(char c, uint8_t out[7]) {
    static const uint8_t d0[7] = {0x0e,0x11,0x13,0x15,0x19,0x11,0x0e};
    static const uint8_t d1[7] = {0x04,0x0c,0x04,0x04,0x04,0x04,0x0e};
    static const uint8_t d2[7] = {0x0e,0x11,0x01,0x06,0x08,0x10,0x1f};
    static const uint8_t d3[7] = {0x0e,0x11,0x01,0x06,0x01,0x11,0x0e};
    static const uint8_t d4[7] = {0x02,0x06,0x0a,0x12,0x1f,0x02,0x02};
    static const uint8_t d5[7] = {0x1f,0x10,0x1e,0x01,0x01,0x11,0x0e};
    static const uint8_t d6[7] = {0x06,0x08,0x10,0x1e,0x11,0x11,0x0e};
    static const uint8_t d7[7] = {0x1f,0x01,0x02,0x04,0x08,0x08,0x08};
    static const uint8_t d8[7] = {0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e};
    static const uint8_t d9[7] = {0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c};
    static const uint8_t cP[7] = {0x19,0x19,0x02,0x04,0x08,0x13,0x13}; /* % */
    static const uint8_t cK[7] = {0x11,0x12,0x14,0x18,0x14,0x12,0x11}; /* K */
    static const uint8_t cA[7] = {0x0e,0x11,0x11,0x1f,0x11,0x11,0x11}; /* A */
    static const uint8_t cB[7] = {0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e}; /* B */
    static const uint8_t cG[7] = {0x0e,0x11,0x10,0x17,0x11,0x11,0x0f}; /* G */
    static const uint8_t cM[7] = {0x11,0x1b,0x15,0x15,0x11,0x11,0x11}; /* M */
    static const uint8_t cO[7] = {0x0e,0x11,0x11,0x11,0x11,0x11,0x0e}; /* O */
    static const uint8_t cE[7] = {0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f}; /* E */
    static const uint8_t cF[7] = {0x1f,0x10,0x10,0x1e,0x10,0x10,0x10}; /* F */
    static const uint8_t cN[7] = {0x11,0x19,0x15,0x13,0x11,0x11,0x11}; /* N */
    static const uint8_t gV[7] = {0x11,0x11,0x11,0x11,0x11,0x0a,0x04}; /* V */
    static const uint8_t gR[7] = {0x1e,0x11,0x11,0x1e,0x14,0x12,0x11}; /* R */
    static const uint8_t gT[7] = {0x1f,0x04,0x04,0x04,0x04,0x04,0x04}; /* T */
    static const uint8_t gD[7] = {0x1c,0x12,0x11,0x11,0x11,0x12,0x1c}; /* D */
    static const uint8_t gS[7] = {0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e}; /* S */
    static const uint8_t gC[7] = {0x0e,0x11,0x10,0x10,0x10,0x11,0x0e}; /* C */
    static const uint8_t cL[7] = {0x02,0x04,0x08,0x08,0x08,0x04,0x02}; /* ( */
    static const uint8_t cR[7] = {0x08,0x04,0x02,0x02,0x02,0x04,0x08}; /* ) */
    static const uint8_t cD[7] = {0x00,0x00,0x00,0x0e,0x00,0x00,0x00}; /* - */
    static const uint8_t cS[7] = {0x01,0x01,0x02,0x04,0x08,0x10,0x10}; /* / */
    const uint8_t *src = 0;
    switch (c) {
        case '0': src = d0; break; case '1': src = d1; break; case '2': src = d2; break;
        case '3': src = d3; break; case '4': src = d4; break; case '5': src = d5; break;
        case '6': src = d6; break; case '7': src = d7; break; case '8': src = d8; break;
        case '9': src = d9; break; case '%': src = cP; break; case 'K': src = cK; break;
        case 'A': src = cA; break; case 'B': src = cB; break; case 'G': src = cG; break;
        case 'M': src = cM; break; case 'O': src = cO; break; case 'E': src = cE; break;
        case 'F': src = cF; break; case 'N': src = cN; break; case 'V': src = gV; break;
        case 'R': src = gR; break; case 'T': src = gT; break; case 'D': src = gD; break;
        case 'S': src = gS; break; case 'C': src = gC; break;
        case '(': src = cL; break; case ')': src = cR; break; case '-': src = cD; break;
        case '/': src = cS; break; default: break;
    }
    for (unsigned i = 0; i < 7u; i++) out[i] = src ? src[i] : 0u;
}

static void draw_text_5x7(struct rect_cursor *rc, int32_t x, int32_t y, int32_t sc,
                          const char *s, const uint32_t col[4]) {
    for (; *s; s++) {
        if (*s != ' ') {
            uint8_t rows[7];
            glyph_5x7(*s, rows);
            for (int r = 0; r < 7; r++) {
                uint8_t bits = rows[r];
                int c = 0;
                while (c < 5) {
                    if (bits & (1u << (4 - c))) {
                        int c0 = c;
                        while (c < 5 && (bits & (1u << (4 - c)))) c++;
                        emit_rect(rc, x + c0 * sc, y + r * sc, (c - c0) * sc, sc, col);
                    } else {
                        c++;
                    }
                }
            }
        }
        x += 6 * sc;
    }
}

/* Per-slot state for Phase 3 GPU RGBA4444 texture + child_7 active flag */
struct pro_gpu_slot {
    uint8_t img_data[16] __attribute__((aligned(8)));
    uint8_t img_created;
    uint8_t uploaded_dir;
    uint8_t uploaded_flip;
    uint8_t vec_active;
    uint32_t uploaded_seq;
};
static struct pro_gpu_slot g_pro_slots[12];
static uint32_t g_ui_diag_draw_cnt;
static uint32_t g_ui_diag_last_vp;
static uint32_t g_ui_diag_last_rects;

void r5_ui_draw_get_diag(uint32_t out[3]) {
    out[0] = __atomic_load_n(&g_ui_diag_draw_cnt, __ATOMIC_ACQUIRE);
    out[1] = __atomic_load_n(&g_ui_diag_last_vp, __ATOMIC_ACQUIRE);
    out[2] = __atomic_load_n(&g_ui_diag_last_rects, __ATOMIC_ACQUIRE);
}

int r5_ui_slot_is_dirty(unsigned slot_idx) {
    if (slot_idx >= 12u) return 0;
    const struct pro_gpu_slot *gs = &g_pro_slots[slot_idx];
    return (gs->img_created != 0u) || (gs->vec_active != 0u);
}

int r5_ui_page_has_dirty_slots(unsigned page) {
    unsigned base = (page ? 6u : 0u);
    for (unsigned i = 0u; i < 6u; i++) {
        if (r5_ui_slot_is_dirty(base + i)) return 1;
    }
    return 0;
}

static void *guide_child(void *owner, unsigned idx) {
    if (!owner || idx >= 8u) return 0;
    return *(void * const *)((const uint8_t *)owner + 0x1a68u + idx * 8u);
}

static void release_slot_texture(void *owner, struct pro_gpu_slot *gs) {
    if (!gs->img_created) return;
    void *c6 = guide_child(owner, 6u);
    if (c6) {
        r5_ui_native_widget_mode(c6, 3u);
        r5_ui_native_sprite_set_image((uint8_t *)c6 + 0x210u, ~0u, 0x80u);
    }
    r5_ui_native_imagedata_detach(gs->img_data);
    r5_ui_native_imagedata_dtor(gs->img_data);
    gs->img_created = 0u;
    gs->uploaded_seq = 0u;
}

void r5_ui_destroy_pro_slot(void *owner, unsigned slot_idx) {
    if (slot_idx >= 12u) return;
    struct pro_gpu_slot *gs = &g_pro_slots[slot_idx];
    release_slot_texture(owner, gs);
    if (gs->vec_active) {
        void *c7 = guide_child(owner, 7u);
        if (c7) {
            void *spr = (uint8_t *)c7 + 0x210u;
            if (*(const uint32_t *)((const uint8_t *)spr + 0xd8u) == PRO_SPRITE_STAMP) {
                for (unsigned i = 0u; i < PRO_SPRITE_RECTS; i++) {
                    r5_ui_native_rect_size(spr, i, 0.0f, 0.0f);
                }
            }
            r5_ui_native_widget_mode(c7, 3u);
        }
        gs->vec_active = 0u;
    }
}

static void update_mexp_gpu_ghost(void *owner, struct pro_gpu_slot *gs,
                                  const struct r5_pro_mexp_snap *mexp,
                                  const r5_ui_rect *vp, unsigned dir, unsigned flip) {
    void *c6 = guide_child(owner, 6u);
    if (!c6) return;
    void *spr = (uint8_t *)c6 + 0x210u;

    if (!mexp->has_shot1) {
        release_slot_texture(owner, gs);
        r5_ui_native_widget_mode(c6, 3u);
        return;
    }

    int is_rot = (dir == 1u || dir == 2u);
    uint16_t tex_w = is_rot ? (uint16_t)R5_MEXP_TEX_H : (uint16_t)R5_MEXP_TEX_W; /* both 16px aligned! */
    uint16_t tex_h = is_rot ? (uint16_t)R5_MEXP_TEX_W : (uint16_t)R5_MEXP_TEX_H;

    if (!gs->img_created || gs->uploaded_seq != mexp->seq ||
        gs->uploaded_dir != (uint8_t)dir || gs->uploaded_flip != (uint8_t)flip) {
        release_slot_texture(owner, gs);

        void *(*alloc_fn)(size_t) = (void *)r5_stage411_dlsym(0, "malloc");
        void (*free_fn)(void *)   = (void *)r5_stage411_dlsym(0, "free");
        if (!alloc_fn || !free_fn) return;
        uint16_t *src_px = (uint16_t *)alloc_fn((size_t)R5_MEXP_TEX_PIXELS * sizeof(uint16_t));
        if (!src_px) return;
        uint32_t seq_got = 0u;
        int ok = r5_pro_mexp_copy_tex(src_px, &seq_got);
        if (!ok) { free_fn(src_px); return; }

        uint8_t param[64];
        for (unsigned i = 0; i < 64u; i++) param[i] = 0u;
        r5_ui_native_imagedata_ctor(gs->img_data);
        r5_ui_native_create_param(param, tex_w, tex_h, 7 /* RGBA4444 */);
        r5_ui_native_resmgr_create(param, gs->img_data);
        void *gfx = r5_ui_native_imagedata_gfx(gs->img_data);
        void *bmp = gfx ? r5_ui_native_gfx_internal(gfx) : 0;
        void *dst_void = 0;
        if (bmp && r5_ui_native_bmp_lock(bmp, -1, &dst_void) == 0 && dst_void) {
            uint16_t *dst = (uint16_t *)dst_void;
            if (!is_rot) {
                for (uint32_t i = 0; i < R5_MEXP_TEX_PIXELS; i++) dst[i] = src_px[i];
            } else {
                for (uint32_t i = 0; i < (uint32_t)tex_w * tex_h; i++) dst[i] = 0u;
                int cw = ((dir == 1u) != (flip != 0u));
                for (uint32_t y = 0; y < R5_MEXP_TEX_H; y++) {
                    for (uint32_t x = 0; x < R5_MEXP_TEX_W; x++) {
                        uint32_t dx = cw ? (R5_MEXP_TEX_H - 1u - y) : y;
                        uint32_t dy = cw ? x : (R5_MEXP_TEX_W - 1u - x);
                        dst[dy * tex_w + dx] = src_px[y * R5_MEXP_TEX_W + x];
                    }
                }
            }
            r5_ui_native_bmp_unlock(bmp);
            if (*(const uint32_t *)((const uint8_t *)spr + 0xd8u) != 0x00010001u) {
                r5_ui_native_init_sprite(c6, spr, 1u);
            }
            uint32_t res_id = r5_ui_native_imagedata_resid(gs->img_data);
            r5_ui_native_sprite_set_image(spr, res_id, 0x80u);
            gs->img_created = 1u;
            gs->uploaded_seq = seq_got;
            gs->uploaded_dir = (uint8_t)dir;
            gs->uploaded_flip = (uint8_t)flip;
        } else {
            r5_ui_native_imagedata_detach(gs->img_data);
            r5_ui_native_imagedata_dtor(gs->img_data);
        }
        free_fn(src_px);
    }

    if (gs->img_created) {
        struct vector zero = {0.0f, 0.0f};
        float plane_w = is_rot ? 480.0f : 640.0f;
        float plane_h = is_rot ? 640.0f : 480.0f;
        r5_ui_native_widget_position(c6, &zero);
        r5_ui_native_widget_size(c6, plane_w, plane_h);
        r5_ui_rect tv = xform_rect(*vp, dir, flip);
        struct vector pos = { (float)tv.x, (float)tv.y };
        uint32_t col[4];
        r5_ui_native_color_construct(col, 255, 255, 255, 255);
        r5_ui_native_rect_position(spr, 0u, &pos);
        r5_ui_native_rect_size_uv(spr, 0u, (float)tv.width, (float)tv.height,
                                  (float)tex_w, (float)tex_h, 0u);
        r5_ui_native_rect_color(spr, 0u, col);
        r5_ui_native_widget_mode(c6, 1u);
    } else {
        r5_ui_native_widget_mode(c6, 3u);
    }
}

void r5_ui_draw_pro_overlays(void *owner, unsigned slot_idx, const r5_ui_rect *vp,
                             unsigned dir, unsigned flip) {
    if (!owner || !vp || slot_idx >= 12u || vp->width <= 16 || vp->height <= 16) return;
    struct pro_gpu_slot *gs = &g_pro_slots[slot_idx];

    struct r5_pro_rf_cfg rf;
    struct r5_pro_spot_snap spot;
    struct r5_pro_mexp_snap mexp;
    r5_pro_get_rf_cfg(&rf);
    r5_pro_get_spot_snap(&spot);
    r5_pro_get_mexp_snap(&mexp);

    /* Phase 3 GPU 50% Ghost Texture on child_6 */
    if (mexp.has_shot1 || gs->img_created) {
        update_mexp_gpu_ghost(owner, gs, &mexp, vp, dir, flip);
    }

    /* Phase 1 Rangefinder + Phase 2 Spot Meter + Phase 3 ME 1/2 Pill on child_7 */
    int want_vec = (rf.scale_milli != 0u) || (spot.mode != 0u) || (mexp.has_shot1 != 0u);
    void *c7 = guide_child(owner, 7u);
    if (!c7) return;
    if (!want_vec && !gs->vec_active) return;

    void *spr = (uint8_t *)c7 + 0x210u;
    if (!want_vec) {
        r5_ui_native_widget_mode(c7, 3u);
        gs->vec_active = 0u;
        return;
    }

    if (*(const uint32_t *)((const uint8_t *)spr + 0xd8u) != PRO_SPRITE_STAMP) {
        r5_ui_native_init_sprite(c7, spr, (uint16_t)PRO_SPRITE_RECTS);
    }
    struct vector zero = {0.0f, 0.0f};
    float plane_w = (dir == 1u || dir == 2u) ? 480.0f : 640.0f;
    float plane_h = (dir == 1u || dir == 2u) ? 640.0f : 480.0f;
    r5_ui_native_widget_position(c7, &zero);
    r5_ui_native_widget_size(c7, plane_w, plane_h);

    struct rect_cursor rc = { spr, 0u, dir, flip };
    uint32_t c_white[4], c_shadow[4], c_mask[4], c_pill[4], c_border[4], c_hud[4], c_amber[4];
    r5_ui_native_color_construct(c_white,  255, 255, 255, 238);
    r5_ui_native_color_construct(c_shadow,   0,   0,   0, 165);
    r5_ui_native_color_construct(c_mask,     0,   0,   0, 136);
    r5_ui_native_color_construct(c_pill,     0,   0,   0, 178);
    r5_ui_native_color_construct(c_border, 170, 185, 200, 145);
    r5_ui_native_color_construct(c_amber,  255, 195,  55, 240);

    /* Layer A: Phase 1 Rangefinder Bright-Line or Semi-Transparent Dark Outer Mask */
    if (rf.scale_milli >= 1100u) {
        int32_t cw = (int32_t)(((uint32_t)vp->width  * 1000u + rf.scale_milli / 2u) / rf.scale_milli);
        int32_t ch = (int32_t)(((uint32_t)vp->height * 1000u + rf.scale_milli / 2u) / rf.scale_milli);
        int32_t cx = vp->x + (vp->width  - cw) / 2;
        int32_t cy = vp->y + (vp->height - ch) / 2;
        if (rf.dark_mask) {
            int32_t top_h = cy - vp->y;
            int32_t bot_y = cy + ch;
            int32_t bot_h = (vp->y + vp->height) - bot_y;
            int32_t lft_w = cx - vp->x;
            int32_t rgt_x = cx + cw;
            int32_t rgt_w = (vp->x + vp->width) - rgt_x;
            emit_rect(&rc, vp->x, vp->y, vp->width, top_h, c_mask);
            emit_rect(&rc, vp->x, bot_y, vp->width, bot_h, c_mask);
            emit_rect(&rc, vp->x, cy, lft_w, ch, c_mask);
            emit_rect(&rc, rgt_x, cy, rgt_w, ch, c_mask);
            /* Crisp 1px bright hairline around the crop window */
            emit_rect(&rc, cx, cy, cw, 1, c_white);
            emit_rect(&rc, cx, cy + ch - 1, cw, 1, c_white);
            emit_rect(&rc, cx, cy, 1, ch, c_white);
            emit_rect(&rc, cx + cw - 1, cy, 1, ch, c_white);
        } else {
            /* Leica-style 2px bright-line frame with 1px outer dark shadow for daylight contrast */
            emit_rect(&rc, cx - 1, cy - 1, cw + 2, 1, c_shadow);
            emit_rect(&rc, cx - 1, cy + ch, cw + 2, 1, c_shadow);
            emit_rect(&rc, cx - 1, cy, 1, ch, c_shadow);
            emit_rect(&rc, cx + cw, cy, 1, ch, c_shadow);
            emit_rect(&rc, cx, cy, cw, 2, c_white);
            emit_rect(&rc, cx, cy + ch - 2, cw, 2, c_white);
            emit_rect(&rc, cx, cy, 2, ch, c_white);
            emit_rect(&rc, cx + cw - 2, cy, 2, ch, c_white);
        }
    }

    /* Layer B: Phase 2 Panasonic Pixel Spot Meter Crosshair + Corner HUD Pill */
    if (spot.mode != 0u) {
        int32_t mx = vp->x + vp->width / 2;
        int32_t my = vp->y + vp->height / 2;
        /* Hollow center crosshair (3px gap so target pixel stays unobscured) */
        emit_rect(&rc, mx - 10, my - 1, 7, 3, c_shadow);
        emit_rect(&rc, mx +  4, my - 1, 7, 3, c_shadow);
        emit_rect(&rc, mx -  1, my - 10, 3, 7, c_shadow);
        emit_rect(&rc, mx -  1, my +  4, 3, 7, c_shadow);
        emit_rect(&rc, mx -  9, my, 6, 1, c_white);
        emit_rect(&rc, mx +  4, my, 6, 1, c_white);
        emit_rect(&rc, mx, my -  9, 1, 6, c_white);
        emit_rect(&rc, mx, my +  4, 1, 6, c_white);

        /* Color-code text by exposure zone (crush cyan / mid white / warm gold / clip coral) */
        if (spot.valid && spot.ire >= 99u)      r5_ui_native_color_construct(c_hud, 255,  95,  85, 245);
        else if (spot.valid && spot.ire >= 90u) r5_ui_native_color_construct(c_hud, 255, 220, 115, 245);
        else if (spot.valid && spot.ire <= 2u)  r5_ui_native_color_construct(c_hud,  90, 230, 255, 245);
        else                                    r5_ui_native_color_construct(c_hud, 245, 250, 255, 245);

        int32_t slen = 0;
        while (spot.hud[slen] && slen < 26) slen++;
        int32_t sc = 2;
        int32_t tx = vp->x + 14;
        int32_t ty = vp->y + 42;
        int32_t pw = slen * 6 * sc + 10;
        int32_t ph = 7 * sc + 10;
        emit_rect(&rc, tx - 5, ty - 5, pw, ph, c_pill);
        emit_rect(&rc, tx - 5, ty - 5, pw, 1, c_border);
        emit_rect(&rc, tx - 5, ty - 5 + ph - 1, pw, 1, c_border);
        draw_text_5x7(&rc, tx, ty, sc, spot.hud, c_hud);
    }

    /* Layer C: Phase 3 "ME 1/2 <MODE>" Live Armed Indicator */
    if (mexp.has_shot1) {
        const char *tag = "ME 1/2";
        switch (mexp.mode) {
            case 1u: tag = "ME 1/2 AVG"; break;
            case 2u: tag = "ME 1/2 BRT"; break;
            case 3u: tag = "ME 1/2 DRK"; break;
            case 4u: tag = "ME 1/2 SCR"; break;
            case 5u: tag = "ME 1/2 ADD"; break;
            default: break;
        }
        int32_t tlen = 0;
        while (tag[tlen] && tlen < 12) tlen++;
        int32_t sc = 2;
        int32_t pw = tlen * 6 * sc + 10;
        int32_t ph = 7 * sc + 10;
        int32_t tx = vp->x + vp->width - pw - 10;
        int32_t ty = vp->y + 42;
        emit_rect(&rc, tx - 5, ty - 5, pw, ph, c_pill);
        emit_rect(&rc, tx - 5, ty - 5, pw, 1, c_amber);
        draw_text_5x7(&rc, tx, ty, sc, tag, c_amber);
    }

    /* Hide remaining unused rects in the 256-rect Sprite */
    for (unsigned i = rc.idx; i < PRO_SPRITE_RECTS; i++) {
        r5_ui_native_rect_size(spr, i, 0.0f, 0.0f);
    }
    r5_ui_native_widget_mode(c7, rc.idx > 0u ? 1u : 3u);
    gs->vec_active = 1u;
    __atomic_fetch_add(&g_ui_diag_draw_cnt, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ui_diag_last_vp,
                     (((uint32_t)vp->width & 0xffffu) << 16) | ((uint32_t)vp->height & 0xffffu),
                     __ATOMIC_RELEASE);
    __atomic_store_n(&g_ui_diag_last_rects,
                     (((uint32_t)dir & 0xffu) << 16) | ((uint32_t)rc.idx & 0xffffu),
                     __ATOMIC_RELEASE);
}
