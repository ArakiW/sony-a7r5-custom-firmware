/* SPDX-License-Identifier: GPL-3.0-only
 * Dynamic in-camera switchable 3:2 Full-Frame Open Gate (3840x2560) & Native 2.35:1
 * Widescreen (3840x1632) CP driver for Sony ILCE-7RM5 4.00.
 * Based on Arcane Lantern's work <https://github.com/ArcaneLantern> (ogh2560_a7r5_v1, outsz2560_a7r5_v1,
 * lcdfill_a7r5_v1) and contributor lynchseattle (vwin_a7r5_v2).
 *
 * Linked into dedicated CP high-RAM pages:
 *   - RX: 0x01afc000..0x01afd000 (4 KiB, loaded by wfm2_cp_early_loader)
 *   - RW: 0x01afd000..0x01b00000 (12 KiB, zeroed at boot)
 * When active == 0 (Stock): 100% stock 16:9 4K & 8K tables, geometry, output size, and LCD fill.
 * When active == 1 (3:2 OG): swaps pobj tables, stored drive-param records (0x880/0x8c0 NTSC/PAL),
 *   picture records, vwin_a7r5_v2 col-11 fine window, geometry, output size (guarded vs 50/60p),
 *   and rear LCD 3:2 fill + focus frame rects cleanly in RAM without mutating ROM.
 * When active == 2 (2.35:1 Native): keeps 100% stock sensor/IMX451E tables (zero sensor risk),
 *   sets 4K output size to 3840x1632 (24/25/30/50/60p FF & S35), injects 40:17 aspect into
 *   native CalcRC (0x4b631e -> 0xb07a26) for 1:1 square-pixel centered crop on BOTH LiveView & REC,
 *   and sets VDF ratio 40:17 (0x1f10a0) + AF/Tracking rects (0,87,640,306 LCD / 0,104,640,272 EVF)
 *   strictly in Movie EE/REC (exec_mode 2/3).
 */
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
    uint8_t  lcd[3][120];      /* shadows of 0x00e89794/80c/884 (3:2 OG) */
    uint8_t  lcd_w235[3][120]; /* shadows of 0x00e89794/80c/884 (2.35:1 LCD+EVF) */
    uint32_t pobj_va;          /* captured ImagerDrvParam_IMX451E pobj */
    uint32_t materialized;     /* 1 once shadow tables have been built */
    uint32_t active;           /* 0=Stock 16:9, 1=3:2 OG, 2=2.35:1 Native */
    uint32_t desired;          /* pending desired state if IPC arrived pre-pobj */
    uint32_t raw_bit_mode;     /* 4.18: 0=Auto, 1=Force 14b, 2=Force 12b */
    uint32_t elec_burst_boost; /* 4.18: 0=Stock, 1=Elec Hi+ Boost (Mech<=10fps) */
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

static void og_materialize_once(void) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if (r->materialized != 0u) {
        return;
    }
    og_copy(r->pic0, OG_STOCK_PIC0, sizeof(r->pic0));
    og_apply_rle(r->pic0, sizeof(r->pic0), k_og_pic_rle);

    og_copy(r->pic1, OG_STOCK_PIC1, sizeof(r->pic1));
    og_apply_rle(r->pic1, sizeof(r->pic1), k_og_pic_rle);

    og_copy(r->geom, OG_STOCK_GEOM, sizeof(r->geom));
    og_apply_rle(r->geom, sizeof(r->geom), k_og_geom_rle);

    og_copy(r->crop, OG_STOCK_CROP, sizeof(r->crop));
    og_apply_rle(r->crop, sizeof(r->crop), k_og_crop_rle);

    og_copy(r->lc, OG_STOCK_LC, sizeof(r->lc));
    og_apply_rle(r->lc, sizeof(r->lc), k_og_lc_rle);

    og_copy(r->str0, OG_STOCK_STR0, sizeof(r->str0));
    og_apply_rle(r->str0, sizeof(r->str0), k_og_str0_rle);

    og_copy(r->str1, OG_STOCK_STR1, sizeof(r->str1));
    og_apply_rle(r->str1, sizeof(r->str1), k_og_str1_rle);

    og_copy(r->readout, OG_STOCK_READOUT, sizeof(r->readout));
    og_apply_rle(r->readout, sizeof(r->readout), k_og_readout_rle);

    static const uint32_t k_lcd_bases[3] = { OG_STOCK_LCD0, OG_STOCK_LCD1, OG_STOCK_LCD2 };
    for (uint32_t k = 0u; k < 3u; ++k) {
        og_copy(r->lcd[k], k_lcd_bases[k], 120u);
        /* lcdfill_a7r5_v1: offset +64 (0xe897d4/84c/8c4): (0,38,640,404) -> (0,0,640,480) */
        r->lcd[k][64] = 0x00u; r->lcd[k][65] = 0x00u;
        r->lcd[k][66] = 0x00u; r->lcd[k][67] = 0x00u;
        r->lcd[k][68] = 0x80u; r->lcd[k][69] = 0x02u;
        r->lcd[k][70] = 0xe0u; r->lcd[k][71] = 0x01u;

        og_copy(r->lcd_w235[k], k_lcd_bases[k], 120u);
        /* Native 2.35:1 (40:17): Rear LCD 3:2 grid +64 = (0,87,640,306), EVF 4:3 grid +104 = (0,104,640,272) */
        r->lcd_w235[k][64]  = 0x00u; r->lcd_w235[k][65]  = 0x00u;
        r->lcd_w235[k][66]  = 0x57u; r->lcd_w235[k][67]  = 0x00u;
        r->lcd_w235[k][68]  = 0x80u; r->lcd_w235[k][69]  = 0x02u;
        r->lcd_w235[k][70]  = 0x32u; r->lcd_w235[k][71]  = 0x01u;
        r->lcd_w235[k][104] = 0x00u; r->lcd_w235[k][105] = 0x00u;
        r->lcd_w235[k][106] = 0x68u; r->lcd_w235[k][107] = 0x00u;
        r->lcd_w235[k][108] = 0x80u; r->lcd_w235[k][109] = 0x02u;
        r->lcd_w235[k][110] = 0x10u; r->lcd_w235[k][111] = 0x01u;
    }
    __asm__ volatile ("dsb sy" ::: "memory");
    r->materialized = 1u;
}

static void og_patch_stored_records(uint32_t pobj_va, uint32_t enable) {
    uint32_t recs_base = *(const volatile uint32_t *)(uintptr_t)(pobj_va + 0x10u);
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

void r5_og_cp_set(uint32_t mode) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    uint32_t m = (mode < VIDB_OG_COUNT) ? mode : 0u;
    uint32_t og32 = (m == VIDB_OG_ON) ? 1u : 0u;
    r->desired = m;
    og_materialize_once();

    uint32_t pobj_va = r->pobj_va;
    if (pobj_va != 0u) {
        volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)pobj_va;
        if (og32 != 0u) {
            p[0x14u / 4u] = (uint32_t)(uintptr_t)r->crop;
            p[0x20u / 4u] = (uint32_t)(uintptr_t)r->lc;
            p[0x34u / 4u] = (uint32_t)(uintptr_t)r->str0;
            p[0x38u / 4u] = (uint32_t)(uintptr_t)r->str1;
            p[0x44u / 4u] = (uint32_t)(uintptr_t)r->readout;
        } else {
            p[0x14u / 4u] = OG_STOCK_CROP;
            p[0x20u / 4u] = OG_STOCK_LC;
            p[0x34u / 4u] = OG_STOCK_STR0;
            p[0x38u / 4u] = OG_STOCK_STR1;
            p[0x44u / 4u] = OG_STOCK_READOUT;
        }
        og_patch_stored_records(pobj_va, og32);
    }

    volatile uint32_t *outsz = (volatile uint32_t *)(uintptr_t)OG_OUTSZ_RAM_VA;
    uint32_t cur_out = *outsz;
    if (cur_out == OG_OUTSZ_STOCK || cur_out == OG_OUTSZ_2560 || cur_out == OG_OUTSZ_1632) {
        *outsz = (m == VIDB_OG_ON) ? OG_OUTSZ_2560
               : ((m == VIDB_OG_W235) ? OG_OUTSZ_1632 : OG_OUTSZ_STOCK);
    }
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

uint32_t r5_og_get_geom(void) {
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
    uint32_t act = __atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE);
    if (g_og_cp_ram.materialized != 0u) {
        if (act == VIDB_OG_ON) {
            return (uint32_t)(uintptr_t)g_og_cp_ram.lcd[idx];
        }
        if (act == VIDB_OG_W235) {
            uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
            if (em == 2u || em == 3u) {
                return (uint32_t)(uintptr_t)g_og_cp_ram.lcd_w235[idx];
            }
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
        /* Combined ogh2560_a7r5_v1 (sites 8,9,10) + vwin_a7r5_v2 (5 words) for col 11 (modes 0x880/0x8c0):
         *   0x01184ba4 = 0x05 (vwin flags=5, overrides ogh2560 0x00)
         *   0x01184ba8 = 0x49 (vwin start_lo = 73)
         *   0x01184bb0 = 0x3b (vwin size_lo = 0x3b)
         *   0x01184bb4 = 0x06 (vwin size_hi = 0x06 -> size = 1595)
         *   0x01184bc8 = 0x00 (ogh2560 site9 bs = 0)
         *   0x01184bd0 = 0x21 (vwin bh = 33, overrides ogh2560 0x00) */
        *(volatile uint8_t *)(uintptr_t)0x01184BA4u = 0x05u;
        *(volatile uint8_t *)(uintptr_t)0x01184BA8u = 0x49u;
        *(volatile uint8_t *)(uintptr_t)0x01184BB0u = 0x3bu;
        *(volatile uint8_t *)(uintptr_t)0x01184BB4u = 0x06u;
        *(volatile uint8_t *)(uintptr_t)0x01184BC8u = 0x00u;
        *(volatile uint8_t *)(uintptr_t)0x01184BD0u = 0x21u;
    }
}

/* Hook at 0x004b5940 (replaces ldr.w r0, [r0, #0x88] with r0=0x01915b30, r6=fmt_state) */
uint32_t r5_og_get_outsz(uint32_t base_r0, uint32_t fmt_r6) {
    uint32_t val = *(const volatile uint32_t *)(uintptr_t)(base_r0 + 0x88u);
    uint32_t act = __atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE);
    if (act == VIDB_OG_OFF) {
        return val;
    }
    if (val != OG_OUTSZ_STOCK && val != OG_OUTSZ_2560 && val != OG_OUTSZ_1632) {
        return val;
    }
    if (act == VIDB_OG_W235) {
        return OG_OUTSZ_1632; /* 3840x1632 supported at 24/25/30/50/60p (FF & S35) */
    }
    /* Guard 50p/60p (fps enum 5 or 6 at [r6 + 0x70]) from ever receiving 2560 height */
    if (fmt_r6 >= 0x01000000u && fmt_r6 < 0xF0000000u) {
        uint32_t fps = *(const volatile uint32_t *)(uintptr_t)(fmt_r6 + 0x70u);
        if (fps == 5u || fps == 6u) {
            return OG_OUTSZ_STOCK;
        }
    }
    return OG_OUTSZ_2560;
}

uint32_t r5_og_lcdfill_filter(uint32_t stock_val, uint32_t idx_r2) {
    if (idx_r2 == 1u && __atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) == VIDB_OG_ON) {
        return 0u; /* lcdfill_a7r5_v1: 0x1f0ea8 (3 -> 0) fills 3:2 rear LCD (3:2 OG only) */
    }
    return stock_val;
}

/* 4.19 Native 2.35:1 CalcRC pre-hook (at 0x004b631e before bl #0x00b07a26):
 * Strictly when active == 2 AND requested output is 3840x1632, inject aspect 40:17 into PRM+0x30/0x32
 * so CalcRC performs centered 1:1 square-pixel crop for BOTH Recording (ch 1) & LiveView (ch 0). */
void r5_og_calcrc_prepare(uint32_t inp_va, uint32_t prm_va) {
    if (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) != VIDB_OG_W235) {
        return;
    }
    if (inp_va < 0x01000000u || inp_va >= 0xF0000000u ||
        prm_va < 0x01000000u || prm_va >= 0xF0000000u) {
        return;
    }
    if (*(const volatile uint32_t *)(uintptr_t)(inp_va + 0x1cu) == 3840u &&
        *(const volatile uint32_t *)(uintptr_t)(inp_va + 0x20u) == 1632u) {
        *(volatile uint16_t *)(uintptr_t)(prm_va + 0x30u) = 40u;
        *(volatile uint16_t *)(uintptr_t)(prm_va + 0x32u) = 17u;
    }
}

/* 4.19 Native 2.35:1 VDF aspect ratio predicate (at 0x001f10a0 in RATIO_FN 0x001f107c):
 * Active ONLY in Movie EE (2) or Movie REC (3) — never affects Still 16:9 or Playback. */
uint32_t r5_og_vdf_is_w235(void) {
    if (__atomic_load_n(&g_og_cp_ram.active, __ATOMIC_ACQUIRE) != VIDB_OG_W235) {
        return 0u;
    }
    uint32_t em = *(const volatile uint32_t *)(uintptr_t)OG_EXEC_MODE_VA;
    return (em == 2u || em == 3u) ? 1u : 0u;
}

/* Unified 4.18 VIDB config entry point called from RX1 wfm2_cp_on_orient_msg */
void r5_vidb_cp_set(uint32_t flags, uint32_t raw_bit, uint32_t burst, uint32_t og) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if ((flags & VIDB_F_RAW_BIT) != 0u && raw_bit < VIDB_RAWBIT_COUNT) {
        __atomic_store_n(&r->raw_bit_mode, raw_bit, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_BURST_BOOST) != 0u && burst < VIDB_BURST_COUNT) {
        __atomic_store_n(&r->elec_burst_boost, burst, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_OPENGATE) != 0u && og < VIDB_OG_COUNT) {
        r5_og_cp_set(og);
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
