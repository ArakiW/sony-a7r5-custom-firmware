/* SPDX-License-Identifier: Apache-2.0
 * Native VFX MLUT (17x17x17 3D-LUT + Built-in Look + EI Gain) CP driver for Sony ILCE-7RM5 4.00.
 * Adapted from xcsilent/a7iv-video-extensions (Apache-2.0) onto A7R V 4.00 native CP infrastructure:
 *   - A7R V 4.00 retains real AP<->CP LUT IPC (0x4154..0x4158 + 0x4063) -> no 'LUT1' UIPC bridge needed.
 *   - Uses verified A7R V 4.00 Task 171 (0xAB), mlut_on_desc_init (0x00b41955, 15 entries),
 *     CP_DESIRED_STATE_G (0x0157aa10), and VFX_SH1100_TBL (0x0193e6d0).
 */
#include <stdint.h>

typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t  s32;

/* Verified A7R V 4.00 CP ROM functions */
typedef s32  (*fn_act_tsk_t)(s32 tskid);
typedef s32  (*fn_clr_int_t)(s32 intno);
typedef s32  (*fn_ena_int_t)(u32 intno);
typedef s32  (*fn_dmac_open_t)(u32 ch);
typedef void (*fn_desc_init_t)(void);
typedef s32  (*fn_vfx_handle_ch_t)(s32 type, u32 handle, u32 *ch);
typedef u32  (*fn_mlut_apply_desc_t)(u32 ch, const u32 *desc);
typedef s32  (*fn_uipc_alloc_t)(u32 qid, void **msg, u32 sz, u32 flg);
typedef void (*fn_uipc_set_src_t)(void *msg, u32 qid);
typedef s32  (*fn_uipc_send_t)(u32 qid, void *msg);
typedef s32  (*fn_uipc_free_t)(u32 qid, void *msg);
typedef u32  (*fn_get_lookname_t)(u32 a1, u32 a2, u32 a3, u32 a4, u32 a5);
typedef s32  (*fn_mlut_exec_cmd_t)(const u32 *msg);
typedef void (*fn_dma_build_t)(u32 *job, u32 chain_va);
typedef s32  (*fn_dma_run_t)(u32 chain_va, u32 flg);

#define CP_ACT_TSK         ((fn_act_tsk_t)0x005C57E0u)      /* ARM */
#define CP_CLR_INT         ((fn_clr_int_t)0x005E6100u)      /* ARM */
#define CP_ENA_INT         ((fn_ena_int_t)0x005BB910u)      /* ARM */
#define CP_DMAC_OPEN       ((fn_dmac_open_t)0x00BB595Bu)    /* Thumb */
#define CP_MLUT_DESC_INIT  ((fn_desc_init_t)0x00B41955u)    /* Thumb */
#define CP_VFX_HANDLE_CH   ((fn_vfx_handle_ch_t)0x00525071u)/* Thumb */
#define CP_MLUT_APPLY_DESC ((fn_mlut_apply_desc_t)0x00B436BFu)
#define CP_UIPC_ALLOC      ((fn_uipc_alloc_t)0x0053C221u)
#define CP_UIPC_SET_SRC    ((fn_uipc_set_src_t)0x00BAAAA1u)
#define CP_UIPC_SEND       ((fn_uipc_send_t)0x0053BB55u)
#define CP_UIPC_FREE       ((fn_uipc_free_t)0x0053C31Du)
#define CP_GET_LOOKNAME    ((fn_get_lookname_t)0x004C9641u)
#define CP_MLUT_EXEC_CMD   ((fn_mlut_exec_cmd_t)0x0050CFC5u)
#define CP_MLUT_DMA_BUILD  ((fn_dma_build_t)0x0050D07Du)
#define CP_MLUT_DMA_RUN    ((fn_dma_run_t)0x00B43A99u)

#define MLUT_TASK_ID       171       /* 0xAB on A7R V 4.00 */
#define MLUT_DMAC_CH       5u
#define MLUT_DMAC_IRQ      0x17Fu
#define MLUT_UIPC_QID      0x02AE085Au
#define MLUT_USER_BYTES    0xBB80u   /* 48000 B (17^3 * 3D-LUT hardware table) */
#define MLUT_USER_WORDS    (MLUT_USER_BYTES / 4u)
#define MLUT_CONFIG_WORDS  31u       /* 124 B nonuniform sampling grid @ +0xBB80 */
#define MLUT_CONFIG_ENABLE 0x4C334443u /* 'L3DC' */
#define MLUT_DMA_CHAIN     0x02505134u
#define CP_DESIRED_STATE_G 0x0157AA10u

#define MLUT_FW_STATE      ((volatile u32 *)0x0192B700u)
#define MLUT_FW_LOOK       ((volatile u32 *)0x0192B704u)
#define MLUT_FW_TAG        ((volatile u32 *)0x0192B714u)
#define MLUT_DMA_PENDING   ((volatile uint8_t *)0x019D1A0Fu)
#define MLUT_DBG_OVERRIDE  ((volatile uint8_t *)0x01915DE1u)

#define VFX_BASE_TBL       ((const u32 *)0x00E62BE4u)
#define VFX_SH1100_TBL     ((volatile u32 *)0x0193E6D0u)
#define VFX_SH_DUMMY       ((volatile u32 *)0x0193E6BCu)
#define MLUT_DUMMY_RB      ((volatile u32 *)0x019366B4u)
#define MLUT_ON_DESC_TBL   0x01938EB4u /* 15 entries * 0x90 on A7R V 4.00 */
#define MLUT_ON_DESC_COUNT 15u

struct ddr_map_entry {
    u64 cp_base;
    u64 cp_alias;
    u64 ap_base;
    u64 size;
};
#define CP_DDR_MAP_TBL     ((const struct ddr_map_entry *)0x00CAD2E0u)

static inline void mlut_dsb(void) {
    __asm__ volatile ("dsb sy" ::: "memory");
}

static inline volatile u32 *mlut_reg(u32 ch, u32 off) {
    return (volatile u32 *)(0xF4009000u + (ch << 20) + off);
}

static __attribute__((noinline)) void mlut_wr(u32 ch, u32 off, u32 val) {
    volatile u32 *p = mlut_reg(ch, off);
    *p = val;
    *MLUT_DUMMY_RB = *p;
    mlut_dsb();
}

static __attribute__((noinline)) void mlut_or(u32 ch, u32 off, u32 mask) {
    volatile u32 *p = mlut_reg(ch, off);
    *p = *p | mask;
    *MLUT_DUMMY_RB = *p;
    mlut_dsb();
}

static void mlut_clkrst_init(u32 ch) {
    static const uint8_t offs[4] = { 0x04u, 0x0Cu, 0x08u, 0x00u };
    for (u32 i = 0u; i < 4u; ++i) {
        volatile u32 *p = mlut_reg(ch, offs[i]);
        *p = *p | 1u;
        *p = *p | 0x10000u;
        *MLUT_DUMMY_RB = (*p >> 16) & 1u;
        mlut_dsb();
    }
}

static void mlut_clkrst_start(u32 ch) {
    mlut_or(ch, 0x04u, 1u);
    mlut_or(ch, 0x0Cu, 1u);
    mlut_or(ch, 0x08u, 1u);
    mlut_or(ch, 0x00u, 1u);
}

static void mlut_clkrst_stop(u32 ch) {
    mlut_or(ch, 0x04u, 1u);
    mlut_or(ch, 0x0Cu, 1u);
}

static __attribute__((noinline)) s32 mlut_ch_range(u32 ch, u32 *lo, u32 *hi) {
    if (ch <= 3u) { *lo = ch; *hi = ch; return 0; }
    if (ch == 4u) { *lo = 0u; *hi = 3u; return 0; }
    if (ch == 5u) { *lo = 0u; *hi = 1u; return 0; }
    if (ch == 6u) { *lo = 2u; *hi = 3u; return 0; }
    return 1;
}

static __attribute__((noinline)) void mlut_set_sh1100_bit(u32 ch, u32 bit, u32 val) {
    u32 lo = 0u, hi = 0u;
    u32 mask = 1u << bit;
    if (mlut_ch_range(ch, &lo, &hi) != 0)
        return;
    for (u32 i = lo; i <= hi; ++i) {
        u32 cur = VFX_SH1100_TBL[i];
        u32 next = val ? (cur | mask) : (cur & ~mask);
        volatile u32 *reg = (volatile u32 *)(VFX_BASE_TBL[i] + 0x1100u);
        *reg = next;
        VFX_SH1100_TBL[i] = next;
        *VFX_SH_DUMMY = *reg;
        mlut_dsb();
    }
}

static __attribute__((noinline)) u32 mlut_all_bit21_set(u32 ch) {
    u32 lo = 0u, hi = 0u;
    if (mlut_ch_range(ch, &lo, &hi) != 0)
        return 0u;
    for (u32 i = lo; i <= hi; ++i) {
        if (((VFX_SH1100_TBL[i] >> 21) & 1u) == 0u)
            return 0u;
    }
    return 1u;
}

static __attribute__((noinline)) s32 mlut_resolve_handle(const u32 *handle_ptr, u32 *ch_out) {
    if (!handle_ptr)
        return 1;
    u32 handle = *handle_ptr;
    if (CP_VFX_HANDLE_CH(0, handle, ch_out) == 0)
        return 0;
    return CP_VFX_HANDLE_CH(1, handle, ch_out);
}

static void mlut_zero_subblock(u32 ch, u32 desc_id) {
    static const u32 zeros[4] = { 0u, 0u, 0u, 0u };
    for (u32 idx = 0u; idx < MLUT_ON_DESC_COUNT; ++idx) {
        const u32 *slot = (const u32 *)(MLUT_ON_DESC_TBL + idx * 0x90u);
        if (slot[0] == desc_id) {
            u32 desc[3];
            desc[0] = slot[1];
            desc[1] = (u32)(uintptr_t)zeros;
            desc[2] = slot[3];
            if (desc[2] <= 4u)
                CP_MLUT_APPLY_DESC(ch, desc);
            return;
        }
    }
}

static s32 mlut_uipc_post(u32 w0, u32 w1, u32 w2, u32 w3, u32 w5, u32 w6, u32 l3d_on) {
    void *buf = 0;
    s32 rc = CP_UIPC_ALLOC(MLUT_UIPC_QID, &buf, 0x38u, 0u);
    if (rc != 0 || !buf)
        return 1;
    CP_UIPC_SET_SRC(buf, MLUT_UIPC_QID);
    volatile u32 *dst = (volatile u32 *)buf;
    dst[0] = w0;
    dst[1] = w1;
    dst[2] = w2;
    dst[3] = w3;
    dst[4] = MLUT_UIPC_QID;
    dst[5] = w5;
    dst[6] = w6;
    for (u32 i = 7u; i < 13u; ++i)
        dst[i] = l3d_on;
    dst[13] = 0u;
    rc = CP_UIPC_SEND(MLUT_UIPC_QID, buf);
    if (rc != 0) {
        CP_UIPC_FREE(MLUT_UIPC_QID, buf);
        return 1;
    }
    return 0;
}

static u32 mlut_ap_phys_to_cp(u64 ap_phys) {
    for (u32 i = 0u; i < 4u; ++i) {
        u64 ab = CP_DDR_MAP_TBL[i].ap_base;
        u64 sz = CP_DDR_MAP_TBL[i].size;
        if (ap_phys >= ab && (ap_phys - ab) < sz)
            return (u32)((ap_phys - ab) + CP_DDR_MAP_TBL[i].cp_base);
    }
    if (ap_phys >= 0x80000000ULL && ap_phys < 0xFE000000ULL)
        return (u32)ap_phys;
    return 0u;
}

static u32 mlut_all_10fc_bypassed(u32 ch) {
    u32 lo = 0u, hi = 0u;
    if (mlut_ch_range(ch, &lo, &hi) != 0)
        return 1u;
    for (u32 i = lo; i <= hi; ++i) {
        u32 mux = *(volatile u32 *)(VFX_BASE_TBL[i] + 0x10FCu);
        if ((mux & 0x3u) == 0u || (mux & 0x10u) == 0u ||
            (mux & 0x100u) == 0u || (mux & 0x1000u) == 0u)
            return 0u;
    }
    return 1u;
}

static u32 mlut_desired_lookname(u32 *out_eff_look, u32 *out_tag, u32 *out_apply) {
    const volatile u32 *g = (const volatile u32 *)CP_DESIRED_STATE_G;
    u32 g_look  = g[0xBD4u / 4u];
    u32 g_apply = g[0xBD8u / 4u];
    u32 g_arg3  = g[0xBDCu / 4u];
    u32 g_arg2  = g[0xBE0u / 4u];
    u32 g_arg5  = g[0xBE4u / 4u];
    u32 g_size  = g[0x070u / 4u];
    u32 g_tag   = g[0x0B4u / 4u];
    u32 eff_look = (g_look == 10u && g_size != MLUT_USER_BYTES) ? 0u : g_look;
    if (out_eff_look) *out_eff_look = eff_look;
    if (out_tag)      *out_tag = g_tag;
    if (out_apply)    *out_apply = g_apply;
    uint8_t dbg_ov = *MLUT_DBG_OVERRIDE;
    if (dbg_ov == 0xFFu)
        return 0u;
    if (dbg_ov != 0u)
        return (u32)dbg_ov;
    if (g_apply <= 1u && (g_look == 7u || g_look == 8u || g_look == 9u || g_look == 10u))
        return CP_GET_LOOKNAME(g_apply, eff_look, g_arg2, g_arg3, g_arg5);
    return 0u;
}

/* 1. Boot init (called from 0x00657074 after 0x0051fe30) */
void r5_mlut_boot_init(void) {
    *MLUT_DBG_OVERRIDE = 0u;
    CP_MLUT_DESC_INIT();
    (void)CP_ACT_TSK(MLUT_TASK_ID);
    (void)CP_CLR_INT((s32)MLUT_DMAC_IRQ);
    (void)CP_ENA_INT(MLUT_DMAC_IRQ);
    (void)CP_DMAC_OPEN(MLUT_DMAC_CH);
}

/* 2. ddl_VfxSetMlutPre (0x00b73064) */
s32 r5_mlut_pre(u32 *handle_ptr) {
    u32 ch = 8u;
    if (mlut_resolve_handle(handle_ptr, &ch) != 0 || ch >= 7u)
        return 1;
    if (!mlut_all_bit21_set(ch)) {
        mlut_set_sh1100_bit(ch, 21u, 1u);
        mlut_clkrst_init(ch);
    } else if (mlut_all_10fc_bypassed(ch)) {
        mlut_or(ch, 0x08u, 1u);
        mlut_clkrst_start(ch);
    }
    mlut_set_sh1100_bit(ch, 28u, 0u);
    static const uint8_t sub_idx[6] = { 3u, 4u, 5u, 11u, 12u, 13u };
    for (u32 i = 0u; i < 6u; ++i)
        mlut_zero_subblock(ch, sub_idx[i]);
    return 0;
}

/* 3. ddl_VfxSetMlutLookname (0x00b7308a) */
s32 r5_mlut_lookname(u32 lookname, u32 cb, u32 *handle_ptr) {
    u32 ch = 8u;
    if (mlut_resolve_handle(handle_ptr, &ch) != 0 || ch >= 7u)
        return 1;
    if (lookname == 0u || lookname >= 30u)
        return 1;
    if (!mlut_all_bit21_set(ch))
        return 8;
    if (mlut_uipc_post(0u, lookname, ch, cb, 0u, 0u, 0u) != 0)
        return 1;
    mlut_set_sh1100_bit(ch, 28u, 1u);
    return 0;
}

/* 4. ddl_VfxSetMlutEiGain (0x00b730b0) */
s32 r5_mlut_ei_gain(u32 ei, u32 base_iso, u32 *handle_ptr) {
    u32 ch = 8u;
    if (mlut_resolve_handle(handle_ptr, &ch) != 0 || ch >= 7u)
        return 1;
    if (ei == 0u || base_iso == 0u)
        return 1;
    if (!mlut_all_bit21_set(ch))
        return 8;
    if (ei > 0x7FFFFFu)
        ei = 0x7FFFFFu;
    /* Hardware UDIV is enabled (-mhwdiv=thumb,arm) on Cortex-A7/A5x CP. */
    u32 g = (ei << 9) / base_iso;
    u32 shift = 0u;
    while (g >= 0x2000u && shift < 12u) {
        g >>= 1;
        ++shift;
    }
    if (g >= 0x2000u)
        g = 0x1FFFu;
    u32 s = (shift + 3u) & 0xFu;
    u32 s_pack = s | (s << 8) | (s << 16);
    u32 g13 = g & 0x1FFFu;
    for (u32 off = 0x300u; off <= 0x324u; off += 4u)
        mlut_wr(ch, off, 0u);
    mlut_wr(ch, 0x304u, s_pack);
    mlut_wr(ch, 0x314u, g13 | (g13 << 16));
    mlut_wr(ch, 0x318u, g13);
    mlut_wr(ch, 0x300u, 1u);
    return 0;
}

/* 5. ddl_VfxSetMlutUserLut (0x00b730d6) */
s32 r5_mlut_user_lut(const u32 *lut_info, u32 lookname, u32 cb, u32 *handle_ptr) {
    u32 ch = 8u;
    if (!lut_info || mlut_resolve_handle(handle_ptr, &ch) != 0 || ch >= 7u)
        return 1;
    if (lookname == 0u || lookname >= 30u)
        return 1;
    if (!mlut_all_bit21_set(ch))
        return 8;
    u64 ap_phys = ((u64)lut_info[1] << 32) | (u64)lut_info[0];
    u32 size_bytes = lut_info[2];
    u32 cp_addr = mlut_ap_phys_to_cp(ap_phys);
    if (size_bytes != MLUT_USER_BYTES || !cp_addr || (cp_addr & 3u) ||
        cp_addr > UINT32_MAX - MLUT_USER_BYTES - 124u ||
        mlut_ap_phys_to_cp(ap_phys + MLUT_USER_BYTES + 123u) != cp_addr + MLUT_USER_BYTES + 123u)
        return 1;
    if (mlut_uipc_post(1u, 0u, ch, 0u, cp_addr, MLUT_USER_WORDS, 0u) != 0)
        return 1;
    if (mlut_uipc_post(0u, lookname, ch, 0u, 0u, 0u, 0u) != 0)
        return 1;
    if (mlut_uipc_post(MLUT_CONFIG_ENABLE, 0u, ch, cb, cp_addr + MLUT_USER_BYTES,
                       MLUT_CONFIG_WORDS, 1u) != 0)
        return 1;
    mlut_set_sh1100_bit(ch, 28u, 1u);
    return 0;
}

/* 6. Task 171 124B nonuniform grid DMA + MLUT enable (hooked at 0x00b4374e) */
void r5_mlut_config_enable(u32 *msg) {
    u32 descriptor[3] = { msg[5], 0x400u, MLUT_CONFIG_WORDS };
    u32 job[3] = { msg[2], 1u, (u32)(uintptr_t)descriptor };
    s32 rc = -13;
    if (msg[2] < 7u && msg[5] != 0u && (msg[5] & 3u) == 0u && msg[6] == MLUT_CONFIG_WORDS) {
        CP_MLUT_DMA_BUILD(job, MLUT_DMA_CHAIN);
        rc = CP_MLUT_DMA_RUN(MLUT_DMA_CHAIN, 0u);
    }
    if (rc != 0) {
        if (msg[3] != 0u)
            ((void (*)(s32))(uintptr_t)msg[3])(rc);
        return;
    }
    msg[0] = 2u;
    (void)CP_MLUT_EXEC_CMD(msg);
}

/* 7. ddl_VfxSetMlutOff (0x00b730fc) */
s32 r5_mlut_off(u32 *handle_ptr) {
    u32 ch = 8u;
    if (mlut_resolve_handle(handle_ptr, &ch) != 0 || ch >= 7u)
        return 1;
    if (mlut_desired_lookname(0, 0, 0) != 0u)
        return 0;
    if (!mlut_all_10fc_bypassed(ch))
        return 8;
    if (mlut_all_bit21_set(ch))
        mlut_clkrst_stop(ch);
    mlut_set_sh1100_bit(ch, 28u, 1u);
    *MLUT_FW_STATE = 0u;
    return 0;
}

/* 8. Per-frame VSYNC routing hook at 0x00b73866 (before 0x00b72442(v13, ch)) */
void r5_mlut_frame_apply(u32 *v13, u32 ch, const u32 *a1) {
    if (ch >= 4u || !v13 || !a1)
        return;
    const volatile u32 *g = (const volatile u32 *)CP_DESIRED_STATE_G;
    u32 eff_look = 0u, g_tag = 0u, g_apply = 2u;
    u32 want_lookname = mlut_desired_lookname(&eff_look, &g_tag, &g_apply);

    u32 sh = VFX_SH1100_TBL[ch];
    if (*MLUT_FW_STATE != 2u || *MLUT_DMA_PENDING != 0u ||
        ((sh >> 21) & 1u) == 0u || ((sh >> 28) & 1u) == 0u)
        return;

    u32 cur_mux = *(volatile u32 *)(VFX_BASE_TBL[ch] + 0x10FCu);
    u32 all_bypassed = ((cur_mux & 0x3u) != 0u && (cur_mux & 0x10u) != 0u &&
                        (cur_mux & 0x100u) != 0u && (cur_mux & 0x1000u) != 0u) ? 1u : 0u;

    u32 ready_on = (want_lookname != 0u &&
                    *MLUT_FW_LOOK == want_lookname &&
                    (eff_look != 10u || *MLUT_FW_TAG == g_tag)) ? 1u : 0u;

    /* Safe drain guard: hold already-active MLUT across draining S-Log3 frames (g_look == 11) */
    u32 drain_hold = (!ready_on &&
                      want_lookname == 0u &&
                      *MLUT_FW_LOOK != 0u &&
                      !all_bypassed &&
                      *MLUT_DBG_OVERRIDE != 0xFFu &&
                      g[0xBD4u / 4u] == 11u) ? 1u : 0u;

    if (!ready_on && !drain_hold)
        return;

    static const u32 active_off[4] = { 0x150u / 4u, 0x1C0u / 4u, 0x230u / 4u, 0x2A0u / 4u };
    u32 any = 0u;
    for (u32 i = 0u; i < 4u; ++i) {
        if (a1[active_off[i]] == 0u)
            continue;
        if (ready_on ? (g_apply == 0u || i >= 1u) : (a1[active_off[i] + 27u] != 0u)) {
            v13[i] = 0u;
            any = 1u;
        }
    }
    if (!any)
        return;

    if (all_bypassed) {
        mlut_or(ch, 0x04u, 1u);
        mlut_or(ch, 0x0Cu, 1u);
        mlut_or(ch, 0x08u, 1u);
        mlut_clkrst_start(ch);
    }
    u32 w = a1[0x20u / 4u] & 0x7FFFu;
    u32 h = a1[0x24u / 4u] & 0x7FFFu;
    if (w != 0u && h != 0u) {
        mlut_wr(ch, 0x50u, w);
        mlut_wr(ch, 0x54u, h);
    }
}

/* 9a. Preserve bit21 & bit28 at 0x00b764f2 (before 0x00b71076(a1, ch)) */
void r5_mlut_preserve_bits(u32 *a1, u32 ch) {
    if (ch < 4u && a1) {
        u32 sh = VFX_SH1100_TBL[ch];
        a1[0x2B8u / 4u] = (sh >> 21) & 1u;
        a1[0x2CCu / 4u] = (sh >> 28) & 1u;
    }
}

/* 9b. Preserve bit21 & bit28 at 0x00b764fc (before 0x00b72034(a1 + 0x264, ch)) */
void r5_mlut_preserve_bits_sub(u32 *s612, u32 ch) {
    if (ch < 4u && s612) {
        u32 sh = VFX_SH1100_TBL[ch];
        s612[0x54u / 4u] = (sh >> 21) & 1u;
        s612[0x68u / 4u] = (sh >> 28) & 1u;
    }
}
