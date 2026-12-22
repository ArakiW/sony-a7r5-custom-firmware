/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic in-camera switchable 3:2 Full-Frame Open Gate (3840x2560), Native 2.35:1
 * Widescreen (3840x1632), and Unified LCD+EVF Anamorphic De-Squeeze CP driver for
 * Sony ILCE-7RM5 4.00 (Ver. 4.21).
 * Based on Arcane Lantern's work <https://github.com/ArcaneLantern> (ogh2560_a7r5_v1, outsz2560_a7r5_v1,
 * lcdfill_a7r5_v2) and contributor lynchseattle (vwin_a7r5_v2).
 *
 * Linked into dedicated CP high-RAM pages:
 *   - RX: 0x01afc000..0x01afd000 (4 KiB, loaded by wfm2_cp_early_loader)
 *   - RW: 0x01afd000..0x01b00000 (12 KiB, zeroed at boot)
 * When active == 0 && dsq_mode == 0 (Stock): 100% stock 16:9 4K & 8K tables, geometry, output size, and LCD/EVF fill.
 * When active == 1 (3:2 OG): swaps pobj tables, stored drive-param records (0x880/0x8c0 NTSC/PAL, re-applied
 *   in 0x00960506 epilogue hook so boot table init never clobbers rec[6..7]), picture records, vwin_a7r5_v2
 *   col-11 fine window, geometry, output size (guarded vs 50/60p), and lcdfill_a7r5_v2 (3:2 ratio on BOTH
 *   Rear LCD and EVF + dynamic AF focus frame rects).
 * When active == 2 (2.35:1 Native): keeps 100% stock sensor/IMX451E tables (zero sensor risk),
 *   sets 4K output size to 3840x1632 (24/25/30/50/60p FF & S35), injects 40:17 aspect into ALL 3
 *   CalcRC_core (0x00b074a0) call sites (Recording 0xb07a84, LiveView GetCutOutParam 0xb07b42, Aux 0xb07bee)
 *   for 1:1 square-pixel centered crop on BOTH LiveView & REC, and sets VDF ratio 40:17 + AF/Tracking rects
 *   strictly in Movie EE/REC (exec_mode 2/3).
 * When dsq_mode in 1..8 (Anamorphic De-Squeeze): computes exact letterbox/pillarbox fit & ratio natively in
 *   CP FIT_FN (0x1f0e82) + RATIO_FN (0x1f10a0) + dynamic AF rect tables for BOTH Rear LCD and EVF.
 */
#include <stddef.h>
#include <stdint.h>
#include "r5_opengate_cp_data.h"
#include "r5_vidbst_proto.h"

#define OG_STOCK_PIC0      0x00D15650u
#define OG_STOCK_PIC1      0x00D16208u
#define OG_STOCK_GEOM      0x00D5840Cu
#define OG_STOCK_CROP      0x00DB3770u
#define OG_STOCK_LC        0x00EA51C2u
#define OG_STOCK_STR0      0x00EA46C6u
#define OG_STOCK_STR1      0x00EA4C44u
#define OG_STOCK_READOUT   0x00EA53C8u
#define OG_STOCK_LCD0      0x00E89794u
#define OG_STOCK_LCD1      0x00E8980Cu
#define OG_STOCK_LCD2      0x00E89884u
#define OG_STOCK_RECS_BASE 0x024D506Cu /* ImagerDrvParam_IMX451E pobj+0x10 table array */

#define OG_OUTSZ_RAM_VA    0x01915BB8u
#define OG_OUTSZ_STOCK     0x08700F00u /* 3840x2160 */
#define OG_OUTSZ_2560      0x0A000F00u /* 3840x2560 */
#define OG_OUTSZ_1632      0x06600F00u /* 3840x1632 */
#define OG_EXEC_MODE_VA    0x0157B7BCu /* 2=Movie EE, 3=Movie REC */

#define OG_REGMAT_BASE     0x011024B4u
#define OG_MODE_COL_TBL    0x01102D6Cu

struct r5_og_cp_ram {
    uint8_t  pic0[3000];       /* shadow of 0x00d15650 */
    uint8_t  pic1[3000];       /* shadow of 0x00d16208 */
    uint8_t  crop[740];        /* shadow of 0x00db3770 (pobj+0x14) */
    uint8_t  lc[518];          /* shadow of 0x00ea51c2 (pobj+0x20) */
    uint8_t  str0[1406];       /* shadow of 0x00ea46c6 (pobj+0x34) */
    uint8_t  str1[1406];       /* shadow of 0x00ea4c44 (pobj+0x38) */
    uint8_t  readout[666];     /* shadow of 0x00ea53c8 (pobj+0x44) */
    uint8_t  geom[300];        /* shadow of 0x00d5840c (24 rows + sentinel) */
    uint8_t  lcd_cur[3][120];  /* dynamic active shadows of 0x00e89794/80c/884 (rows +24/+64/+104) */
    uint32_t pobj_va;          /* captured ImagerDrvParam_IMX451E pobj */
    uint32_t geom_obj_va;      /* captured 0x008a15a4 geom holder obj (ptr at +0x18) */
    uint32_t og32_fps_ok;      /* 4.23: 1 when Movie fps in {2,3,4} (24/25/30p); 0 for 50/60/100/120p */
    uint32_t materialized;     /* 1 once shadow tables have been built */
    uint32_t active;           /* 0=Stock 16:9, 1=3:2 OG, 2=2.35:1 Native */
    uint32_t desired;          /* pending desired state if IPC arrived pre-pobj */
    uint32_t raw_bit_mode;     /* 4.18: 0=Auto, 1=Force 14b, 2=Force 12b */
    uint32_t elec_burst_boost; /* 4.18: 0=Stock, 1=Elec Hi+ Boost (Mech<=10fps) */
    uint32_t dsq_mode;         /* 4.21: 0=Off, 1..4=Horiz 2:1..2.55:1, 5..8=Vert 1.33V..1.7V */
};

_Static_assert(sizeof(struct r5_og_cp_ram) <= 12288u, "r5_og_cp_ram must fit in 12 KiB RW2");

/* Sole .bss object in RX2/RW2 module -> placed at 0x01afd000. */
struct r5_og_cp_ram g_og_cp_ram;

static void og_copy(uint8_t *dst, uint32_t src_va, uint32_t n) {
    const uint8_t *src = (const uint8_t *)(uintptr_t)src_va;
    for (uint32_t i = 0u; i < n; ++i) {
        dst[i] = src[i];
    }
}

static void og_put_rect(uint8_t *dst, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint16_t *p = (uint16_t *)(void *)dst;
    p[0] = (uint16_t)x; p[1] = (uint16_t)y; p[2] = (uint16_t)w; p[3] = (uint16_t)h;
}

static void og_apply_rle(uint8_t *dst, uint32_t cap, const uint8_t *rle) {
    for (;;) {
        uint32_t off = (uint32_t)rle[0] | ((uint32_t)rle[1] << 8);
        if (off == 0xffffu) {
            break;
        }
        uint32_t len = rle[2];
        rle += 3u;
        for (uint32_t i = 0u; i < len; ++i) {
            if (off + i < cap) {
                dst[off + i] = rle[i];
            }
        }
        rle += len;
    }
}

static uint32_t og_effective_act(void) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t act = __atomic_load_n(&r->active, __ATOMIC_ACQUIRE);
    if (act == VIDB_OG_ON && __atomic_load_n(&r->og32_fps_ok, __ATOMIC_ACQUIRE) == 0u) {
        return VIDB_OG_OFF;
    }
    return act;
}

/* Compute unified target Movie display aspect ratio (rw:rh) for (act, dsq).
 * Returns 0 when stock 16:9 should pass through untouched; else (rh << 16) | rw. */
__attribute__((noinline))
static uint32_t og_target_ratio(uint32_t act, uint32_t dsq) {
    if (dsq == 0u) {
        if (act == VIDB_OG_ON)   return (2u << 16)  | 3u;   /* 3:2 Open Gate */
        if (act == VIDB_OG_W235) return (17u << 16) | 40u;  /* 2.35:1 Native (3840:1632) */
        return 0u;                                          /* Stock 16:9 */
    }
    if (dsq <= 4u) {
        static const uint32_t k_h[4] = {
            (1u << 16) | 2u, (4u << 16) | 9u, (5u << 16) | 12u, (20u << 16) | 51u
        };
        return k_h[dsq - 1u];
    }
    if (dsq < VIDB_DSQ_COUNT) {
        static const uint32_t k_v[3][4] = {
            { (3u << 16) | 4u,   (27u << 16) | 32u,  (9u << 16) | 10u,   (153u << 16) | 160u }, /* 16:9 */
            { (8u << 16) | 9u,   (1u << 16) | 1u,    (16u << 16) | 15u,  (17u << 16) | 15u   }, /* 3:2 OG */
            { (17u << 16) | 30u, (51u << 16) | 80u,  (17u << 16) | 25u,  (289u << 16) | 400u }, /* 40:17 */
        };
        uint32_t row = (act < 3u) ? act : 0u;
        return k_v[row][dsq - 5u];
    }
    return 0u;
}

/* Compute exact normalized 640x480 AF/Tracking rect for content (rw:rh) on panel (pw:ph). */
__attribute__((noinline))
static void og_calc_norm_rect(uint32_t rw, uint32_t rh, uint32_t pw, uint32_t ph,
                              uint32_t *ox, uint32_t *oy, uint32_t *ow, uint32_t *oh) {
    uint32_t lhs = rw * ph;
    uint32_t rhs = rh * pw;
    if (lhs == rhs) {
        *ox = 0u; *oy = 0u; *ow = 640u; *oh = 480u;
    } else if (lhs > rhs) {
        /* Letterbox: narrower height centered vertically, matching RATIO_FN (0x1f10f6) */
        uint32_t h;
        if (rw == 3u && rh == 2u && pw == 4u && ph == 3u) {
            h = 428u; /* Exact stock Sony 3:2 on 4:3 EVF/LCD */
        } else {
            h = ((480u * pw * rh) / (ph * rw) + 1u) & ~1u;
            if (h < 2u) h = 2u;
            if (h > 480u) h = 480u;
        }
        *ox = 0u; *oy = (480u - h) >> 1; *ow = 640u; *oh = h;
    } else {
        /* Pillarbox: narrower width centered horizontally, matching RATIO_FN (0x1f10c2) */
        uint32_t w = ((640u * ph * rw) / (pw * rh)) & ~1u;
        if (w < 2u) w = 2u;
        if (w > 640u) w = 640u;
        *ox = (640u - w) >> 1; *oy = 0u; *ow = w; *oh = 480u;
    }
}

__attribute__((noinline))
static void og_rebuild_lcd_rects(uint32_t act, uint32_t dsq) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t packed = og_target_ratio(act, dsq);
    uint32_t rw = packed ? (packed & 0xffffu) : 16u;
    uint32_t rh = packed ? (packed >> 16) : 9u;
    uint32_t x32, y32, w32, h32;
    uint32_t x43, y43, w43, h43;
    og_calc_norm_rect(rw, rh, 3u, 2u, &x32, &y32, &w32, &h32);
    og_calc_norm_rect(rw, rh, 4u, 3u, &x43, &y43, &w43, &h43);
    for (uint32_t k = 0u; k < 3u; ++k) {
        og_put_rect(&r->lcd_cur[k][24],  x43, y43, w43, h43); /* row 3: 4:3 rear panel */
        og_put_rect(&r->lcd_cur[k][64],  x32, y32, w32, h32); /* row 8: 3:2 rear LCD */
        og_put_rect(&r->lcd_cur[k][104], x43, y43, w43, h43); /* row 13: 4:3 EVF */
    }
    __asm__ volatile ("dsb sy" ::: "memory");
}

struct og_tbl_desc {
    uint16_t dst_off;
    uint16_t size;
    uint32_t stock_va;
    const uint8_t *rle;
};

static const struct og_tbl_desc k_og_tbls[8] = {
    { (uint16_t)offsetof(struct r5_og_cp_ram, pic0),    sizeof(((struct r5_og_cp_ram *)0)->pic0),    OG_STOCK_PIC0,    k_og_pic_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, pic1),    sizeof(((struct r5_og_cp_ram *)0)->pic1),    OG_STOCK_PIC1,    k_og_pic_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, crop),    sizeof(((struct r5_og_cp_ram *)0)->crop),    OG_STOCK_CROP,    k_og_crop_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, lc),      sizeof(((struct r5_og_cp_ram *)0)->lc),      OG_STOCK_LC,      k_og_lc_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, str0),    sizeof(((struct r5_og_cp_ram *)0)->str0),    OG_STOCK_STR0,    k_og_str0_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, str1),    sizeof(((struct r5_og_cp_ram *)0)->str1),    OG_STOCK_STR1,    k_og_str1_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, readout), sizeof(((struct r5_og_cp_ram *)0)->readout), OG_STOCK_READOUT, k_og_readout_rle },
    { (uint16_t)offsetof(struct r5_og_cp_ram, geom),    sizeof(((struct r5_og_cp_ram *)0)->geom),    OG_STOCK_GEOM,    k_og_geom_rle },
};

__attribute__((noinline))
static void og_materialize_once(void) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if (r->materialized != 0u) {
        return;
    }
    uint8_t *base = (uint8_t *)r;
    for (uint32_t i = 0u; i < 8u; ++i) {
        uint8_t *dst = base + k_og_tbls[i].dst_off;
        og_copy(dst, k_og_tbls[i].stock_va, k_og_tbls[i].size);
        og_apply_rle(dst, k_og_tbls[i].size, k_og_tbls[i].rle);
    }

    static const uint32_t k_lcd_bases[3] = { OG_STOCK_LCD0, OG_STOCK_LCD1, OG_STOCK_LCD2 };
    for (uint32_t k = 0u; k < 3u; ++k) {
        og_copy(r->lcd_cur[k], k_lcd_bases[k], 120u);
    }
    __atomic_store_n(&r->og32_fps_ok, 1u, __ATOMIC_RELEASE);
    og_rebuild_lcd_rects(r->active, r->dsq_mode);
    __asm__ volatile ("dsb sy" ::: "memory");
    r->materialized = 1u;
}

static void og_patch_stored_records_base(uint32_t recs_base, uint32_t enable) {
    if (recs_base < 0x01000000u || recs_base >= 0xF0000000u) {
        return;
    }
    for (uint32_t m = 23u; m <= 24u; ++m) {
        volatile uint8_t *rec = (volatile uint8_t *)(uintptr_t)(recs_base + m * 0x160u);
        /* Auto-detect NTSC (0x45/0xa9) vs PAL (0x4d/0xb3) at +0xec */
        uint8_t b_ec = rec[0xecu];
        uint32_t var;
        if (b_ec == 0x45u || b_ec == 0xa9u) {
            var = 0u; /* NTSC */
        } else if (b_ec == 0x4du || b_ec == 0xb3u) {
            var = 1u; /* PAL */
        } else {
            continue; /* Guard failed: never corrupt unexpected record */
        }
        const uint8_t *src = enable ? k_og_rec_new[var] : k_og_rec_stock[var];
        for (uint32_t i = 0u; i < OG_REC_BYTES; ++i) {
            rec[k_og_rec_offs[i]] = src[i];
        }
    }
}

static void og_patch_stored_records(uint32_t pobj_va, uint32_t enable) {
    uint32_t recs_base = *(const volatile uint32_t *)(uintptr_t)(pobj_va + 0x10u);
    og_patch_stored_records_base(recs_base, enable);
}

void r5_og_cp_set(uint32_t mode) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t m = (mode < VIDB_OG_COUNT) ? mode : 0u;
    uint32_t og32 = (m == VIDB_OG_ON) ? 1u : 0u;
    r->desired = m;
    og_materialize_once();

    uint32_t pobj_va = r->pobj_va;
    if (pobj_va != 0u) {
        static const uint8_t k_pobj_offs[5] = { 0x14u, 0x20u, 0x34u, 0x38u, 0x44u };
        uint32_t r_base = (uint32_t)(uintptr_t)r;
        for (uint32_t i = 0u; i < 5u; ++i) {
            const struct og_tbl_desc *t = &k_og_tbls[2u + i];
            *(volatile uint32_t *)(uintptr_t)(pobj_va + k_pobj_offs[i]) =
                og32 ? (r_base + t->dst_off) : t->stock_va;
        }
        og_patch_stored_records(pobj_va, og32);
    } else {
        og_patch_stored_records_base(OG_STOCK_RECS_BASE, og32);
    }

    if (r->geom_obj_va != 0u) {
        *(volatile uint32_t *)(uintptr_t)(r->geom_obj_va + 0x18u) =
            og32 ? (uint32_t)(uintptr_t)r->geom : OG_STOCK_GEOM;
    }

    /* Ver. 4.23: Keep OG_OUTSZ_RAM_VA at stock 3840x2160; 0x004b5940 (r5_og_get_outsz) is the sole
     * reader and strictly whitelists 24/25/30p for 2560 so 50p/60p can never receive 2560 height. */
    volatile uint32_t *outsz = (volatile uint32_t *)(uintptr_t)OG_OUTSZ_RAM_VA;
    uint32_t cur_out = *outsz;
    if (cur_out == OG_OUTSZ_2560 || cur_out == OG_OUTSZ_1632) {
        *outsz = OG_OUTSZ_STOCK;
    }
    uint32_t eff_m = (m == VIDB_OG_ON && __atomic_load_n(&r->og32_fps_ok, __ATOMIC_ACQUIRE) == 0u)
                   ? VIDB_OG_OFF : m;
    og_rebuild_lcd_rects(eff_m, __atomic_load_n(&r->dsq_mode, __ATOMIC_ACQUIRE));
    __asm__ volatile ("dsb sy" ::: "memory");
    __atomic_store_n(&r->active, m, __ATOMIC_RELEASE);
}

/* Captured at epilogue of 0x0095f94c (ImagerDrvParam_IMX451E ctor) with r0 = pobj */
void r5_og_on_pobj_init(uint32_t pobj_va) {
    if (pobj_va < 0x01000000u || pobj_va >= 0xF0000000u) {
        return;
    }
    if (*(const volatile uint32_t *)(uintptr_t)(pobj_va + 0x14u) != OG_STOCK_CROP) {
        return;
    }
    g_og_cp_ram.pobj_va = pobj_va;
    if (g_og_cp_ram.desired != 0u) {
        r5_og_cp_set(g_og_cp_ram.desired);
    }
}

/* Epilogue hook of 0x00960506 (init_table_records) at 0x0096053c with r5 = pobj.
 * Sony populates recs_base (0x024d506c) from unpatched pobj+0x24 (0x00db3a54) AFTER
 * IMX451E_ctor returns; re-apply stored record patches here whenever 3:2 OG is active/desired. */
void r5_og_on_table_init(uint32_t pobj_va) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if (pobj_va < 0x01000000u || pobj_va >= 0xF0000000u) {
        return;
    }
    uint32_t crop_p = *(const volatile uint32_t *)(uintptr_t)(pobj_va + 0x14u);
    if (crop_p != OG_STOCK_CROP && crop_p != (uint32_t)(uintptr_t)r->crop) {
        return;
    }
    if (r->pobj_va == 0u) {
        r->pobj_va = pobj_va;
    }
    if (__atomic_load_n(&r->active, __ATOMIC_ACQUIRE) == VIDB_OG_ON || r->desired == VIDB_OG_ON) {
        og_patch_stored_records(pobj_va, 1u);
        __asm__ volatile ("dsb sy" ::: "memory");
    }
}

uint32_t r5_og_get_pic0(void) {
    return (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) == VIDB_OG_ON &&
            g_og_cp_ram.materialized != 0u)
        ? (uint32_t)(uintptr_t)g_og_cp_ram.pic0
        : OG_STOCK_PIC0;
}

uint32_t r5_og_get_pic1(void) {
    return (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) == VIDB_OG_ON &&
            g_og_cp_ram.materialized != 0u)
        ? (uint32_t)(uintptr_t)g_og_cp_ram.pic1
        : OG_STOCK_PIC1;
}

/* Hook at 0x008a15ec (boot-time geom ctor): capture obj_va so r5_og_cp_set() can dynamically
 * swap [obj_va + 0x18] between r->geom (3:2 OG) and OG_STOCK_GEOM after AP IPC arrives! */
uint32_t r5_og_on_geom_init(uint32_t obj_va) {
    if (obj_va >= 0x01000000u && obj_va < 0xF0000000u) {
        g_og_cp_ram.geom_obj_va = obj_va;
    }
    return (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) == VIDB_OG_ON &&
            g_og_cp_ram.materialized != 0u)
        ? (uint32_t)(uintptr_t)g_og_cp_ram.geom
        : OG_STOCK_GEOM;
}

uint32_t r5_og_get_lcd(uint32_t idx) {
    static const uint32_t k_stock[3] = { OG_STOCK_LCD0, OG_STOCK_LCD1, OG_STOCK_LCD2 };
    if (idx >= 3u) {
        return OG_STOCK_LCD0;
    }
    uint32_t act = og_effective_act();
    uint32_t dsq = __atomic_load_n(&g_og_cp_ram.dsq_mode, __ATOMIC_ACQUIRE);
    if (g_og_cp_ram.materialized != 0u && og_target_ratio(act, dsq) != 0u) {
        uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
        if (em == 2u || em == 3u) {
            return (uint32_t)(uintptr_t)g_og_cp_ram.lcd_cur[idx];
        }
    }
    return k_stock[idx];
}

/* Re-implements 0x0095f462(this_unused, mode_idx) + applies vwin_a7r5_v2 & ogh2560 col-11 overrides */
void r5_og_regmat_load(uint32_t unused_r0, uint32_t mode_idx) {
    (void)unused_r0;
    const uint8_t *row = (const uint8_t *)(uintptr_t)OG_REGMAT_BASE;
    uint32_t reg_va = *(const uint32_t *)row;
    if (reg_va == 0u) {
        return;
    }
    uint32_t col = ((const uint32_t *)(uintptr_t)OG_MODE_COL_TBL)[mode_idx];
    do {
        *(volatile uint8_t *)(uintptr_t)reg_va = row[4u + col];
        row += 0x18u;
        reg_va = *(const uint32_t *)row;
    } while (reg_va != 0u);

    if (col == 11u && __atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) == VIDB_OG_ON) {
        volatile uint8_t *reg = (volatile uint8_t *)(uintptr_t)0x01184BA0u;
        reg[0x04u] = 0x05u;
        reg[0x08u] = 0x49u;
        reg[0x10u] = 0x3bu;
        reg[0x14u] = 0x06u;
        reg[0x28u] = 0x00u;
        reg[0x30u] = 0x21u;
    }
}

/* Hook at 0x004b5940 (replaces ldr.w r0, [r0, #0x88] with r0=0x01915b30, r6=fmt_state).
 * Ver. 4.23: STRICT 24/25/30p whitelist (fps in {2,3,4} matching Sony 0x004a056a).
 * 50p/60p (fps 0/1) and 100p/120p (fps 5/6) safely auto-fallback to stock 3840x2160 & 16:9 preview! */
uint32_t r5_og_get_outsz(uint32_t base_r0, uint32_t fmt_r6) {
    uint32_t val = *(const volatile uint32_t *)(uintptr_t)(base_r0 + 0x88u);
    uint32_t fps_ok = 0u;
    if (fmt_r6 >= 0x01000000u && fmt_r6 < 0xF0000000u) {
        uint32_t fps = *(const volatile uint32_t *)(uintptr_t)(fmt_r6 + 0x70u);
        if (fps >= 2u && fps <= 4u) {
            fps_ok = 1u;
        }
    }
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t prev_ok = __atomic_load_n(&r->og32_fps_ok, __ATOMIC_ACQUIRE);
    if (fps_ok != prev_ok) {
        __atomic_store_n(&r->og32_fps_ok, fps_ok, __ATOMIC_RELEASE);
        if (r->materialized != 0u && __atomic_load_n(&r->active, __ATOMIC_ACQUIRE) == VIDB_OG_ON) {
            og_rebuild_lcd_rects(fps_ok ? VIDB_OG_ON : VIDB_OG_OFF,
                                 __atomic_load_n(&r->dsq_mode, __ATOMIC_ACQUIRE));
        }
    }
    uint32_t act = __atomic_load_n(&r->active, __ATOMIC_ACQUIRE);
    if (act == VIDB_OG_OFF) {
        return val;
    }
    if (val != OG_OUTSZ_STOCK && val != OG_OUTSZ_2560 && val != OG_OUTSZ_1632) {
        return val;
    }
    if (act == VIDB_OG_W235) {
        return OG_OUTSZ_1632; /* 3840x1632 supported at 24/25/30/50/60p (FF & S35) */
    }
    return fps_ok ? OG_OUTSZ_2560 : OG_OUTSZ_STOCK;
}

/* Unified FIT_FN hook at 0x001f0e82 (content_aspect == 2 / Movie 16:9 path).
 * Handles Rear LCD (panel_code 1 = 3:2, or 0 = 4:3) AND EVF (panel_code 0 = 4:3)
 * for 3:2 Open Gate (lcdfill_a7r5_v2), 2.35:1 Native, and all 9 Anamorphic De-Squeeze modes. */
uint32_t r5_og_lcdfill_filter(uint32_t stock_val, uint32_t panel_code) {
    uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
    if (em != 2u && em != 3u) {
        return stock_val;
    }
    uint32_t act = og_effective_act();
    uint32_t dsq = __atomic_load_n(&g_og_cp_ram.dsq_mode, __ATOMIC_ACQUIRE);
    uint32_t packed = og_target_ratio(act, dsq);
    if (packed == 0u) {
        return stock_val;
    }
    uint32_t rw = packed & 0xffffu;
    uint32_t rh = packed >> 16;
    uint32_t pw, ph;
    if (panel_code == 0u) {
        pw = 4u; ph = 3u;
    } else if (panel_code == 1u) {
        pw = 3u; ph = 2u;
    } else if (panel_code == 2u) {
        pw = 16u; ph = 9u;
    } else {
        return stock_val;
    }
    uint32_t lhs = rw * ph;
    uint32_t rhs = rh * pw;
    if (lhs == rhs) return 0u; /* Exact fill */
    return (lhs > rhs) ? 3u : 2u; /* 3=letterbox, 2=pillarbox */
}

/* Unified RATIO_FN hook at 0x001f10a0 (content_aspect == 2 / Movie 16:9 path).
 * Returns 0 for stock 16:9, or (rh << 16) | rw strictly in Movie EE (2) / Movie REC (3). */
uint32_t r5_og_vdf_get_ratio(void) {
    uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
    if (em != 2u && em != 3u) {
        return 0u;
    }
    uint32_t act = og_effective_act();
    uint32_t dsq = __atomic_load_n(&g_og_cp_ram.dsq_mode, __ATOMIC_ACQUIRE);
    return og_target_ratio(act, dsq);
}

/* Ver. 4.21 Native 2.35:1 CalcRC_core pre-hook (hooked at ALL 3 bl #0x00b074a0 sites:
 *   0x00b07a84 Recording, 0x00b07b42 LiveView GetCutOutParam, 0x00b07bee Aux).
 * Strictly when active == 2 AND Movie EE/REC (exec_mode 2/3), inject aspect 40:17 into PRM+0x30/0x32
 * so CalcRC_core performs centered 1:1 square-pixel crop on BOTH LiveView & Recording! */
void r5_og_calcrc_prepare(uint32_t inp_va, uint32_t prm_va) {
    if (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) != VIDB_OG_W235) {
        return;
    }
    uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
    if (em != 2u && em != 3u) {
        return;
    }
    if (inp_va < 0x01000000u || inp_va >= 0xF0000000u ||
        prm_va < 0x01000000u || prm_va >= 0xF0000000u) {
        return;
    }
    uint32_t pw = *(const volatile uint16_t *)(uintptr_t)(prm_va + 0x30u);
    uint32_t ph = *(const volatile uint16_t *)(uintptr_t)(prm_va + 0x32u);
    if (pw != 0u && ph != 0u) {
        *(volatile uint16_t *)(uintptr_t)(prm_va + 0x30u) = 40u;
        *(volatile uint16_t *)(uintptr_t)(prm_va + 0x32u) = 17u;
    }
}

/* Unified 4.21 VIDB config entry point called from RX1 wfm2_cp_on_orient_msg
 * og_dsq packs (og & 0xff) | ((dsq & 0xff) << 8) to stay within 4 AAPCS registers. */
void r5_vidb_cp_set(uint32_t flags, uint32_t raw_bit, uint32_t burst, uint32_t og_dsq) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t og = og_dsq & 0xffu;
    uint32_t dsq = (og_dsq >> 8) & 0xffu;
    uint32_t dsq_changed = 0u;
    if ((flags & VIDB_F_RAW_BIT) != 0u && raw_bit < VIDB_RAWBIT_COUNT) {
        __atomic_store_n(&r->raw_bit_mode, raw_bit, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_BURST_BOOST) != 0u && burst < VIDB_BURST_COUNT) {
        __atomic_store_n(&r->elec_burst_boost, burst, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_DSQ) != 0u && dsq < VIDB_DSQ_COUNT) {
        __atomic_store_n(&r->dsq_mode, dsq, __ATOMIC_RELEASE);
        dsq_changed = 1u;
    }
    if ((flags & VIDB_F_OPENGATE) != 0u && og < VIDB_OG_COUNT) {
        r5_og_cp_set(og);
    } else if (dsq_changed != 0u) {
        og_materialize_once();
        og_rebuild_lcd_rects(og_effective_act(), dsq);
    }
}

uint32_t r5_burst_get_bit_mode(void) {
    return __atomic_load_n(&g_og_cp_ram.raw_bit_mode, __ATOMIC_ACQUIRE);
}

/* 4.18 Electronic Hi+ burst interval uncapper (hooked at 0x00ae9890 after stock 0x00483eac).
 * HARD SAFETY INVARIANT: Mechanical shutter (0) & EFCS (1) are NEVER permitted below 100 ms (10 fps). */
uint32_t r5_burst_interval_adjust(const uint8_t *cap, uint32_t orig_ms) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if (cap == 0 || orig_ms == 0u ||
        __atomic_load_n(&r->elec_burst_boost, __ATOMIC_ACQUIRE) == 0u) {
        return orig_ms;
    }
    if (*(const volatile uint32_t *)(cap + 0x5aecu) != 0u) {
        return orig_ms;
    }
    if (*(const volatile uint32_t *)(cap + 0x54u) != 3u) {
        return orig_ms;
    }
    uint32_t shutter = *(const volatile uint32_t *)(cap + 0x1618u);
    uint32_t bit_mode = __atomic_load_n(&r->raw_bit_mode, __ATOMIC_ACQUIRE);

    if (shutter == 2u) {
        if (*(const volatile uint32_t *)(cap + 0x918u) == 1u) {
            uint32_t is_ll = (*(const volatile uint8_t *)(cap + 0xb70u) == 0u &&
                              (*(const volatile uint8_t *)(cap + 0x3cu) & 2u) != 0u &&
                              *(const volatile uint32_t *)(cap + 0x38u) != 0u) ? 1u : 0u;
            uint32_t eff_14b = (bit_mode == VIDB_RAWBIT_14BIT ||
                                (bit_mode == VIDB_RAWBIT_AUTO && is_ll != 0u)) ? 1u : 0u;
            uint32_t target = eff_14b ? 71u : 40u;
            return (orig_ms > target) ? target : orig_ms;
        }
        if (bit_mode == VIDB_RAWBIT_12BIT && orig_ms > 60u) {
            return 60u;
        }
        return orig_ms;
    }

    if ((shutter == 0u || shutter == 1u) && bit_mode == VIDB_RAWBIT_12BIT && orig_ms > 100u) {
        return 100u;
    }
    return orig_ms;
}
