/* CP OPD 1200+ zone metering waveform collector (V2) for Sony ILCE-7RM5 4.00. */
#include <stdint.h>
#include "wfm2_protocol.h"

#define OPD_RUN_STATE_VA            0x0192b6b4u /* 2 == OPD active running state */
#define OPD_SCALE_B2C_VA            0x01f13a1eu /* uint16_t readout-mode scale_b2c (nominal 113) */
#define OPD_CTRL_CUR_COMPLETED_OFF  0x1c8u      /* SyncOpdController::current_completed */
#define OPD_CTRL_4CMAP_SA_OFF       0x1d0u      /* SyncOpdController::4cmap 64-bit SA */
#define CP_WB_ROOT_PTR_VA           0x0165d79cu /* *(0x0165d758 + 0x44) -> active wb_blk (+0x20/22/24 Q12 R/G/B) */
#define OPD_SCALE_NOMINAL           113u
#define OPD_BLACK_FLOOR             5u          /* BK4 0x02a6000c black floor */
#define OPD_CLIP_RAW                4090u       /* 12-bit hardware saturation threshold */
#define OPD_MAX_P                   460800u     /* +4.47 EV full-well ceiling (4x 115200); >= maps to 100% IRE */

#define VFX_HIST_INTERLACE_VA       0x02165470u /* 0 == progressive LCD/EVF */
#define VFX_HIST_CONT_VA            0x02165474u /* 1 == continuous LiveView histogram active */
#define VFX_HIST_DONE_CB_VA         0x0193e90cu /* non-zero when continuous or one-shot VFX histogram is armed */

#define CP_GFW_ASPECT_VA            0x0157aadcu /* [GFW + 0xcc]: 0=16:9, 1=4:3, 2=3:2/ASP1, 3=1:1 */
#define CP_GFW_EXEC_MODE_VA         0x0157b7bcu /* [GFW + 0xdac]: 1=Still EE, 2=Movie/S&Q EE, 3=Movie/S&Q REC, 4=PB */
#define CP_EXEC_MODE_STILL_EE       1u
#define CP_EXEC_MODE_MOVIE_EE       2u
#define CP_EXEC_MODE_MOVIE_REC      3u
#define WFM_ASPECT_DESC_VA          0x00bef218u /* 8B read-only descriptor */
#define WFM_ASPECT_DESC_MAGIC_V2    0x32505341u /* 'ASP2': 4.74 native seq@+0 (0x1a39498), sel@+8 (0x1a394a0) */

#define WFM2_STALE_MAX              6u          /* Max consecutive notify ticks without new OPD frame */

struct wfm2_cp_state {
    uint32_t pub_seq;                    /* Monotonic count of published OPD frames */
    uint32_t active_idx;                 /* Latest completed slot index (0 or 1) */
    uint32_t slot_seq[2];                /* Per-slot seqlock: odd = writing, even = stable */
    uint32_t last_seen_seq;              /* Consumer-side last observed pub_seq */
    uint32_t stale_ticks;                /* Consumer-side consecutive unchanged ticks */
    uint8_t  last_aspect;                /* Producer-side cached ASP2 aspect id */
    uint8_t  screen_orient;              /* AP-synced UI screen orientation (WFM2_ORIENT_*) */
    uint8_t  lwb_active_override;        /* 1 when AP-matched lens WB gain override is active */
    uint8_t  lwb_has_lens;               /* 1 when E-mount lens has valid ASCII LensModel */
    uint32_t lwb_last_crc;               /* FNV-1a of last observed BL_LENS_DATA+0x17b (IPC thread) */
    uint32_t lwb_active_rb;              /* Packed Q8 (b << 16) | r transmittance override (180..350) */
    uint32_t spot_seq;                   /* Seqlock (odd=writing, even=stable) for Phase 2 spot meter */
    uint16_t spot_c[4];                  /* Center 2x2 4cmap Bayer quad (c0,c1,c2,c3) */
    uint16_t spot_wb[3];                 /* Active CP wb_blk Q12 gains (r,g,b; 0x1000=1.0) */
    uint8_t  spot_ire;                   /* Center 2x2 calibrated IRE (0..100) */
    uint8_t  spot_flags;                 /* bit0=smap_valid, bit1=4cmap_valid, bit2=wb_valid */
    struct wfm2_wire_frame slots[2] __attribute__((aligned(4)));
};

_Static_assert(sizeof(struct wfm2_cp_state) <= 1600u, "CP WFM2 state must fit comfortably in 4 KiB RW");
_Static_assert((sizeof(struct wfm2_wire_frame) & 1u) == 0u, "Wire frame size must be 2-byte multiple");
_Static_assert(__builtin_offsetof(struct wfm2_cp_state, spot_wb) == __builtin_offsetof(struct wfm2_cp_state, spot_c) + 8u,
               "spot_c and spot_wb must be contiguous 14-byte payload");

/* Placed at 0x00127000 (sole .bss object in CP module, zeroed by wfm2_cp_loader). */
struct wfm2_cp_state g_wfm2_cp_state;

/*
 * 224-byte log-indexed C1-continuous extended-highlight knee LUT mapping
 * p = (raw - 5) * scale_b2c in [32, 460799] to 0..99% IRE (raw >= 4090 or p >= 460800 -> 100% IRE).
 * Index: msb = 31 - clz(p) in [5..18], idx = ((msb - 5) << 4) | ((p >> (msb - 4)) & 0xf).
 * S=90.0*sRGB(p/115200) below knee k0=0.60 smoothly joined to log shoulder up to x_max=4.0 (+4.47 EV):
 * 18% gray -> 41..42% IRE, 100% diffuse white (+2.47 EV) -> 83% IRE (warm zone); max error <= 1.15 IRE.
 */
static const uint8_t k_smap_to_ire_lut[224] = {
      0,   0,   0,   0,   0,   0,   0,   0,   0,   1,   1,   1,   1,   1,   1,   1,
      1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,   1,
      1,   1,   1,   2,   2,   2,   2,   2,   2,   2,   2,   2,   2,   2,   2,   3,
      3,   3,   3,   3,   3,   3,   4,   4,   4,   4,   4,   4,   5,   5,   5,   5,
      5,   5,   6,   6,   6,   6,   7,   7,   7,   7,   7,   8,   8,   8,   8,   8,
      8,   9,   9,   9,  10,  10,  10,  11,  11,  11,  11,  12,  12,  12,  12,  13,
     13,  13,  14,  14,  15,  15,  15,  16,  16,  17,  17,  17,  18,  18,  18,  19,
     19,  20,  20,  21,  21,  22,  22,  23,  23,  24,  24,  25,  25,  26,  26,  26,
     27,  28,  29,  29,  30,  31,  31,  32,  33,  33,  34,  35,  35,  36,  36,  37,
     38,  39,  40,  41,  42,  43,  44,  44,  45,  46,  47,  48,  49,  49,  50,  51,
     52,  53,  55,  56,  57,  59,  60,  61,  62,  63,  64,  66,  67,  68,  69,  70,
     71,  73,  74,  76,  77,  78,  79,  80,  81,  81,  82,  83,  83,  84,  84,  85,
     85,  86,  87,  88,  88,  89,  90,  90,  91,  91,  92,  92,  92,  93,  93,  94,
     94,  95,  95,  96,  97,  97,  98,  98,  99,  99,  99,  99,  99, 100, 100, 100,
};

/* Stock 0x00cace60 4-entry 64-bit SA -> 32-bit CP VA translation with full range validation. */
static inline uintptr_t opd_sa_to_va(uint32_t sa_lo, uint32_t sa_hi, uint32_t byte_len) {
    uint32_t va = 0u;
    if (sa_hi == 5u) {
        if (sa_lo < 0x7e000000u && byte_len <= 0x7e000000u - sa_lo) {
            va = sa_lo + 0x80000000u;
        }
    } else if (sa_hi == 8u) {
        if (sa_lo != 0u && sa_lo < 0x80000000u && byte_len <= 0x80000000u - sa_lo) {
            va = sa_lo;
        }
    } else if (sa_hi == 0u) {
        if (sa_lo >= 0xfe000000u && sa_lo < 0xfe500000u && byte_len <= 0xfe500000u - sa_lo) {
            va = sa_lo;
        } else if (sa_lo >= 0xfe800000u && sa_lo < 0xfed00000u && byte_len <= 0xfed00000u - sa_lo) {
            va = sa_lo;
        }
    }
    if ((va & 1u) != 0u) {
        return 0u;
    }
    return (uintptr_t)va;
}

static inline uint32_t smap_to_ire(uint32_t raw, uint32_t scale) {
    if (raw <= OPD_BLACK_FLOOR) {
        return 0u;
    }
    if (raw >= OPD_CLIP_RAW) {
        return 100u;
    }
    uint32_t p = (raw - OPD_BLACK_FLOOR) * scale;
    if (p < 32u) {
        return 0u;
    }
    if (p >= OPD_MAX_P) {
        return 100u;
    }
    uint32_t msb = 31u - (uint32_t)__builtin_clz(p);
    uint32_t idx = ((msb - 5u) << 4) | ((p >> (msb - 4u)) & 0xfu);
    return k_smap_to_ire_lut[idx];
}

/* Exact round(ire * 88 / 100) for all ire in 0..100 without division. */
static inline uint32_t ire_to_bin89(uint32_t ire) {
    return ((ire * 88u + 50u) * 5243u) >> 19;
}

/* Exact divisionless quotient floor(num / den) for 0 <= num / den < 32 (margin <= 24).
 * Uses constant shifts only (<< 4 then >>= 1) to stay 100% free of __aeabi_* helpers. */
static inline uint32_t udiv_lt32_u64(uint64_t num, uint64_t den) {
    uint32_t q = 0u;
    uint64_t d = den << 4;
    for (uint32_t bit = 16u; bit != 0u; bit >>= 1) {
        if (num >= d) {
            num -= d;
            q |= bit;
        }
        d >>= 1;
    }
    return q;
}

/* Exact strictly-symmetric inward ceiling single-side margin: ceil(size*(big-small)/(2*big)).
 * Excludes every coarse cell straddling the mask boundary (trading <1 active edge cell per side). */
static uint32_t crop_margin_ceil(uint32_t size, uint64_t big, uint64_t small) {
    uint64_t num = (uint64_t)size * (big - small);
    uint64_t den = big << 1;
    uint32_t margin = udiv_lt32_u64(num + den - 1ULL, den);
    if (2u * margin >= size) {
        margin = (size - 1u) >> 1;
    }
    return margin;
}

static uint32_t read_active_custom_aspect(struct wfm2_cp_state *s) {
    const volatile uint32_t *desc = (const volatile uint32_t *)(uintptr_t)WFM_ASPECT_DESC_VA;
    uintptr_t base = desc[1];
    if (desc[0] != WFM_ASPECT_DESC_MAGIC_V2 || base == 0u) {
        s->last_aspect = 0u;
        return 0u;
    }
    const volatile uint32_t *seq_p = (const volatile uint32_t *)(base + 0u);
    const volatile uint32_t *sel_p = (const volatile uint32_t *)(base + 8u);
    if (*(const volatile uint32_t *)(uintptr_t)CP_GFW_ASPECT_VA != 2u) {
        s->last_aspect = 0u;
        return 0u;
    }
    uint32_t seq1 = __atomic_load_n(seq_p, __ATOMIC_ACQUIRE);
    if ((seq1 & 1u) != 0u) {
        return s->last_aspect;
    }
    uint32_t id = __atomic_load_n(sel_p, __ATOMIC_ACQUIRE);
    uint32_t seq2 = __atomic_load_n(seq_p, __ATOMIC_ACQUIRE);
    if (seq1 != seq2) {
        return s->last_aspect;
    }
    uint32_t aspect = (id >= 4u && id <= 7u) ? id : 0u;
    s->last_aspect = (uint8_t)aspect;
    return aspect;
}

static void zero_u16(uint8_t *dst, uint32_t count_u16) {
    volatile uint16_t *p = (volatile uint16_t *)dst;
    for (uint32_t i = 0u; i < count_u16; ++i) {
        p[i] = 0u;
    }
}

static uint32_t lwb_get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void lwb_put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static uint32_t lwb_fnv(const uint8_t *p, uint32_t n, uint32_t skip_chk) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0u; i < n; ++i) {
        uint8_t b = (skip_chk != 0u && i >= 12u && i < 16u) ? 0u : p[i];
        h ^= b;
        h *= 16777619u;
    }
    return h;
}

static int lwb_send_pkt(uint8_t op, uint8_t flags, uint32_t field8,
                        const uint8_t *body, uint32_t body_len) {
    typedef int (*fn_alloc_t)(uint32_t, void **, uint32_t, uint32_t);
    typedef void (*fn_set_src_t)(void *, uint32_t);
    typedef int (*fn_send_t)(uint32_t, void *);
    typedef int (*fn_free_t)(uint32_t, void *);
    uint32_t total = 16u + body_len;
    void *allocation = 0;
    if (((fn_alloc_t)(uintptr_t)0x0053c221u)(WFM2_IPC_AP_SRC, &allocation, total, 0u) != 0
        || allocation == 0) {
        return 0;
    }
    uint8_t *q = (uint8_t *)allocation;
    ((fn_set_src_t)(uintptr_t)0x00baaaa1u)(q, WFM2_IPC_CP_QUEUE);
    q[0] = LWB_IPC_TAG;
    q[1] = LWB_IPC_VER;
    q[2] = op;
    q[3] = flags;
    lwb_put32(q + 4u, LWB_MAGIC);
    lwb_put32(q + 8u, field8);
    lwb_put32(q + 12u, 0u);
    for (uint32_t i = 0u; i < body_len; ++i) q[16u + i] = body[i];
    lwb_put32(q + 12u, lwb_fnv(q, total, 1u));
    if (((fn_send_t)(uintptr_t)0x0053bb55u)(WFM2_IPC_AP_SRC, q) != 0) {
        (void)((fn_free_t)(uintptr_t)0x0053c31du)(WFM2_IPC_AP_SRC, q);
        return 0;
    }
    return 1;
}

static int lwb_send_notify(uint8_t has_lens, uint32_t lens_crc, const uint8_t name[LWB_NAME_LEN]) {
    return lwb_send_pkt(LWB_OP_LENS_NOTIFY, has_lens, lens_crc, name, LWB_NAME_LEN);
}

static int lwb_send_spot_reply(void) {
    struct wfm2_cp_state *s = &g_wfm2_cp_state;
    uint8_t body[20];
    for (uint32_t i = 0u; i < 20u; ++i) body[i] = 0u;
    uint8_t flg = 0u;
    uint32_t pub = 0u;
    if (*(const volatile uint32_t *)(uintptr_t)OPD_RUN_STATE_VA == 2u) {
        for (uint32_t a = 0u; a < 3u; ++a) {
            uint32_t sq1 = __atomic_load_n(&s->spot_seq, __ATOMIC_ACQUIRE);
            if ((sq1 & 1u) != 0u || sq1 == 0u) continue;
            body[0] = s->spot_ire;
            flg = s->spot_flags;
            const uint8_t *src = (const uint8_t *)s->spot_c;
            for (uint32_t i = 0u; i < 14u; ++i) body[2u + i] = src[i];
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if (sq1 == __atomic_load_n(&s->spot_seq, __ATOMIC_ACQUIRE)) {
                pub = sq1 >> 1;
                break;
            }
        }
    }
    return lwb_send_pkt(LWB_OP_SPOT_REPLY, flg, pub, body, 20u);
}

static uint32_t lwb_read_lens(uint8_t *out_has_lens, uint8_t name[LWB_NAME_LEN]) {
    for (uint32_t i = 0u; i < LWB_NAME_LEN; ++i) {
        name[i] = 0u;
    }
    uint8_t has_lens = 0u;
    uint32_t cur_crc = 0u;
    uint32_t is_emount = *(const volatile uint32_t *)(uintptr_t)0x0110b420u;
    uint32_t handshake = *(const volatile uint32_t *)(uintptr_t)0x018c94d0u;
    const uint8_t *bl = *(const uint8_t * const volatile *)(uintptr_t)0x018c96ecu;
    if (is_emount == 1u && handshake >= 2u && bl != 0) {
        const volatile uint8_t *raw = (const volatile uint8_t *)(bl + 0x17bu);
        uint32_t len = 0u;
        uint32_t bad = 0u;
        while (len < LWB_NAME_LEN) {
            uint8_t c = raw[len];
            if (c == 0u) break;
            if (c < 0x20u || c >= 0x7fu) { bad = 1u; break; }
            name[len++] = c;
        }
        if (bad == 0u) {
            while (len > 0u && name[len - 1u] == (uint8_t)' ') {
                name[--len] = 0u;
            }
            if (len > 0u) {
                has_lens = 1u;
                cur_crc = lwb_fnv(name, LWB_NAME_LEN, 0u);
                if (cur_crc == 0u) cur_crc = 1u;
            }
        } else {
            for (uint32_t i = 0u; i < LWB_NAME_LEN; ++i) name[i] = 0u;
        }
    }
    if (out_has_lens != 0) {
        *out_has_lens = has_lens;
    }
    return cur_crc;
}

static void lwb_check_and_notify(uint32_t force_notify) {
    struct wfm2_cp_state *s = &g_wfm2_cp_state;
    uint8_t name[LWB_NAME_LEN];
    uint8_t has_lens = 0u;
    uint32_t cur_crc = lwb_read_lens(&has_lens, name);
    uint32_t prev_crc = __atomic_load_n(&s->lwb_last_crc, __ATOMIC_ACQUIRE);
    if (cur_crc != prev_crc) {
        __atomic_store_n(&s->lwb_active_override, 0u, __ATOMIC_RELEASE);
        if (lwb_send_notify(has_lens, cur_crc, name) != 0) {
            __atomic_store_n(&s->lwb_last_crc, cur_crc, __ATOMIC_RELEASE);
            s->lwb_has_lens = has_lens;
        }
    } else if (force_notify != 0u) {
        (void)lwb_send_notify(has_lens, cur_crc, name);
    }
}

void wfm2_cp_on_lens_wb(uint16_t *out_r, uint16_t *out_b) {
    /* Zero-stack, zero-OSAL read-only fast path; bounds and lens CRC validated on SET_WB. */
    struct wfm2_cp_state *s = &g_wfm2_cp_state;
    if (__atomic_load_n(&s->lwb_active_override, __ATOMIC_ACQUIRE) == 0u) {
        return;
    }
    uint32_t rb = __atomic_load_n(&s->lwb_active_rb, __ATOMIC_ACQUIRE);
    *out_r = (uint16_t)(rb & 0xffffu);
    *out_b = (uint16_t)(rb >> 16);
}

uint32_t wfm2_cp_on_orient_msg(const uint8_t *p, uint32_t source) {
    if (source != WFM2_IPC_AP_SRC || p == 0) {
        return 0u;
    }
    typedef uint32_t (*fn_msg_size_t)(const void *);
    uint32_t n = ((fn_msg_size_t)(uintptr_t)0x00baad0du)(p);
    if (p[0] == LWB_IPC_TAG && n >= LWB_QUERY_LEN && lwb_get32(p + 4u) == LWB_MAGIC) {
        if (p[1] == LWB_IPC_VER && lwb_get32(p + 12u) == lwb_fnv(p, n, 1u)) {
            struct wfm2_cp_state *s = &g_wfm2_cp_state;
            if (p[2] == LWB_OP_SET_WB && n == LWB_SET_WB_LEN) {
                uint32_t pkt_crc = lwb_get32(p + 8u);
                uint32_t cur_crc = __atomic_load_n(&s->lwb_last_crc, __ATOMIC_ACQUIRE);
                if (p[3] == 0u) {
                    if (pkt_crc == 0u || pkt_crc == cur_crc) {
                        __atomic_store_n(&s->lwb_active_override, 0u, __ATOMIC_RELEASE);
                    }
                } else if (p[3] == 1u && cur_crc != 0u && pkt_crc == cur_crc) {
                    uint16_t r = (uint16_t)((uint16_t)p[16] | ((uint16_t)p[17] << 8));
                    uint16_t b = (uint16_t)((uint16_t)p[18] | ((uint16_t)p[19] << 8));
                    if (r >= LWB_GAIN_MIN && r <= LWB_GAIN_MAX
                        && b >= LWB_GAIN_MIN && b <= LWB_GAIN_MAX) {
                        __atomic_store_n(&s->lwb_active_rb, ((uint32_t)b << 16) | (uint32_t)r, __ATOMIC_RELEASE);
                        __atomic_store_n(&s->lwb_active_override, 1u, __ATOMIC_RELEASE);
                    }
                }
            } else if (p[2] == LWB_OP_QUERY_LENS && n == LWB_QUERY_LEN) {
                lwb_check_and_notify(p[3]);
            } else if (p[2] == LWB_OP_QUERY_SPOT && n == LWB_QUERY_LEN) {
                (void)lwb_send_spot_reply();
            }
        }
        return 1u;
    }
    if (n != WFM2_IPC_ORIENT_LEN || p[0] != WFM2_IPC_ORIENT_TAG) {
        return 0u;
    }
    uint32_t magic = lwb_get32(p + 4u);
    if (magic != WFM2_IPC_ORIENT_MAGIC) {
        return 0u;
    }
    uint8_t ver = p[1];
    uint8_t orient = p[2];
    uint8_t chk = p[3];
    uint32_t token = lwb_get32(p + 8u);
    if (ver == WFM2_IPC_ORIENT_VER && orient < WFM2_ORIENT_COUNT
        && chk == (uint8_t)(orient ^ WFM2_IPC_ORIENT_XOR)
        && token == (WFM2_IPC_ORIENT_MAGIC ^ (uint32_t)orient)) {
        __atomic_store_n(&g_wfm2_cp_state.screen_orient, orient, __ATOMIC_RELEASE);
    }
    return 1u;
}

void wfm2_cp_on_opd_publish(const uint8_t *ctrl) {
    if (*(const volatile uint32_t *)(uintptr_t)OPD_RUN_STATE_VA != 2u || ctrl == 0) {
        return;
    }
    struct wfm2_cp_state *s = &g_wfm2_cp_state;
    const uint8_t *item = *(const uint8_t * const volatile *)(ctrl + OPD_CTRL_CUR_COMPLETED_OFF);
    if (item == 0) {
        return;
    }

    uint32_t sa_lo = *(const volatile uint32_t *)(item + 0x00u);
    uint32_t sa_hi = *(const volatile uint32_t *)(item + 0x04u);
    uint32_t x_size = *(const volatile uint16_t *)(item + 0x0cu);
    uint32_t y_size = *(const volatile uint16_t *)(item + 0x0eu);
    if (x_size < 40u || x_size > WFM2_COLS || y_size < 26u || y_size > WFM2_MAX_ROWS) {
        return;
    }

    uintptr_t smap_va = opd_sa_to_va(sa_lo, sa_hi, x_size * y_size * 2u);
    if (smap_va == 0u) {
        return;
    }
    const uint16_t *smap = (const uint16_t *)smap_va;

    uint32_t scale = *(const volatile uint16_t *)(uintptr_t)OPD_SCALE_B2C_VA;
    if (scale < 16u || scale > 1024u) {
        scale = OPD_SCALE_NOMINAL;
    }

    /* Phase 2 Spot Meter + Gray-Card WB telemetry (runs on ALL LiveView screens, even histogram OFF!) */
    {
        uint32_t cx = x_size >> 1;
        uint32_t cy = y_size >> 1;
        uint32_t ssum = (uint32_t)smap[(cy - 1u) * x_size + (cx - 1u)]
                      + (uint32_t)smap[(cy - 1u) * x_size + cx]
                      + (uint32_t)smap[cy * x_size + (cx - 1u)]
                      + (uint32_t)smap[cy * x_size + cx];
        uint8_t s_ire = (uint8_t)smap_to_ire((ssum + 2u) >> 2, scale);
        uint8_t s_flg = 1u;
        uint16_t sc[4] = {0u, 0u, 0u, 0u};
        /* 4.51 safe: do not dereference unverified msaout SA offset on CP LiveView path. */
        uint16_t swb[3] = {0x1000u, 0x1000u, 0x1000u};
        uintptr_t wbp = *(const volatile uint32_t *)(uintptr_t)CP_WB_ROOT_PTR_VA;
        if (wbp >= 0x00100000u && wbp < 0xf0000000u && (wbp & 3u) == 0u) {
            uint16_t wr = *(const volatile uint16_t *)(wbp + 0x20u);
            uint16_t wg = *(const volatile uint16_t *)(wbp + 0x22u);
            uint16_t wb = *(const volatile uint16_t *)(wbp + 0x24u);
            if (wr >= 1u && wr < 0x8000u && wg >= 1u && wg < 0x8000u && wb >= 1u && wb < 0x8000u) {
                swb[0] = wr; swb[1] = wg; swb[2] = wb;
                s_flg |= 4u;
            }
        }
        uint32_t sq = s->spot_seq;
        __atomic_store_n(&s->spot_seq, sq + 1u, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQ_REL);
        s->spot_ire = s_ire;
        s->spot_flags = s_flg;
        for (uint32_t k = 0u; k < 4u; ++k) s->spot_c[k] = sc[k];
        for (uint32_t k = 0u; k < 3u; ++k) s->spot_wb[k] = swb[k];
        __atomic_store_n(&s->spot_seq, sq + 2u, __ATOMIC_RELEASE);
    }

    if (*(const volatile uint32_t *)(uintptr_t)VFX_HIST_CONT_VA == 0u
        && *(const volatile uint32_t *)(uintptr_t)VFX_HIST_DONE_CB_VA == 0u) {
        if (__atomic_load_n(&s->slot_seq[0], __ATOMIC_RELAXED) != 0u
            || __atomic_load_n(&s->slot_seq[1], __ATOMIC_RELAXED) != 0u) {
            __atomic_store_n(&s->slot_seq[0], 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&s->slot_seq[1], 0u, __ATOMIC_RELEASE);
        }
        return;
    }

    uint32_t x0 = 0u;
    uint32_t x1 = x_size;
    uint32_t y0 = 0u;
    uint32_t y1 = y_size;
    uint8_t flags = (uint8_t)WFM2_FLAG_VALID;

    /*
     * Determine current frame's physical smap FOV aspect ratio:
     * - 48x26 grid (16:9 native/video readout) has physical base 16:9.
     * - 44x30 and 40x30 grids run on the 3:2 still sensor; use stock item's
     *   full active readout (item+0x10/0x12) and actual smap sensor coverage
     *   Crop_B (item+0x20/0x22) so H/V binning/skipping and isotropic zoom
     *   cancel out: src = (3/2) * (crop_w / full_w) / (crop_h / full_h).
     */
    uint64_t src_num, src_den;
    uint8_t src_aspect;
    if (x_size * 3u > y_size * 5u) {
        src_num = 16u;
        src_den = 9u;
        src_aspect = (uint8_t)WFM2_ASPECT_16_9;
    } else {
        uint32_t full_w = *(const volatile uint16_t *)(item + 0x10u);
        uint32_t full_h = *(const volatile uint16_t *)(item + 0x12u);
        uint32_t crop_w = *(const volatile uint16_t *)(item + 0x20u);
        uint32_t crop_h = *(const volatile uint16_t *)(item + 0x22u);
        if (full_w != 0u && full_h != 0u && crop_w != 0u && crop_h != 0u
            && crop_w <= full_w && crop_h <= full_h) {
            src_num = 3ULL * (uint64_t)crop_w * (uint64_t)full_h;
            src_den = 2ULL * (uint64_t)crop_h * (uint64_t)full_w;
        } else {
            src_num = 3u;
            src_den = 2u;
        }
        if (src_num * 3ULL > src_den * 5ULL) {
            src_aspect = (uint8_t)WFM2_ASPECT_16_9;
        } else if (src_num * 20ULL < src_den * 23ULL) {
            src_aspect = (uint8_t)WFM2_ASPECT_1_1;
        } else if (src_num * 10ULL < src_den * 14ULL) {
            src_aspect = (uint8_t)WFM2_ASPECT_4_3;
        } else {
            src_aspect = (uint8_t)WFM2_ASPECT_3_2;
        }
    }

    uint32_t exec_mode = *(const volatile uint32_t *)(uintptr_t)CP_GFW_EXEC_MODE_VA;
    uint8_t aspect_id = src_aspect;
    uint32_t do_crop = 0u;

    if (exec_mode == CP_EXEC_MODE_MOVIE_EE || exec_mode == CP_EXEC_MODE_MOVIE_REC) {
        /* Movie / S&Q EE & REC: strictly block GFW+0xcc & ASP1, output 16:9. */
        s->last_aspect = 0u;
        aspect_id = (uint8_t)WFM2_ASPECT_16_9;
        do_crop = 1u;
    } else if (exec_mode == CP_EXEC_MODE_STILL_EE) {
        uint32_t gfw_aspect = *(const volatile uint32_t *)(uintptr_t)CP_GFW_ASPECT_VA;
        if (gfw_aspect == 0u) {
            s->last_aspect = 0u;
            aspect_id = (uint8_t)WFM2_ASPECT_16_9;
            do_crop = 1u;
        } else if (gfw_aspect == 1u) {
            s->last_aspect = 0u;
            aspect_id = (uint8_t)WFM2_ASPECT_4_3;
            do_crop = 1u;
        } else if (gfw_aspect == 2u) {
            uint32_t custom = read_active_custom_aspect(s);
            aspect_id = (custom >= 4u && custom <= 7u)
                ? (uint8_t)custom : (uint8_t)WFM2_ASPECT_3_2;
            do_crop = 1u;
        } else if (gfw_aspect == 3u) {
            s->last_aspect = 0u;
            aspect_id = (uint8_t)WFM2_ASPECT_1_1;
            do_crop = 1u;
        } else {
            s->last_aspect = 0u;
            aspect_id = src_aspect;
        }
    } else {
        s->last_aspect = 0u;
        aspect_id = src_aspect;
    }

    /* Unified strictly-symmetric inward ceiling crop against current frame's physical FOV. */
    if (do_crop != 0u) {
        static const uint16_t k_aspect_num[WFM2_ASPECT_COUNT] = {
            3u, 4u, 16u, 1u, 809u, 239u, 5u, 37u
        };
        static const uint16_t k_aspect_den[WFM2_ASPECT_COUNT] = {
            2u, 3u,  9u, 1u, 500u, 100u, 4u, 20u
        };
        uint64_t lhs = (uint64_t)k_aspect_num[aspect_id] * src_den;
        uint64_t rhs = src_num * (uint64_t)k_aspect_den[aspect_id];
        if (lhs < rhs) {
            uint32_t margin = crop_margin_ceil(x_size, rhs, lhs);
            if (margin != 0u) {
                x0 = margin;
                x1 = x_size - margin;
                flags |= (uint8_t)WFM2_FLAG_ASPECT_CROPPED;
            }
        } else if (lhs > rhs) {
            uint32_t margin = crop_margin_ceil(y_size, lhs, rhs);
            if (margin != 0u) {
                y0 = margin;
                y1 = y_size - margin;
                flags |= (uint8_t)WFM2_FLAG_ASPECT_CROPPED;
            }
        }
    }

    uint32_t next_idx = (s->active_idx ^ 1u) & 1u;
    uint32_t sseq = s->slot_seq[next_idx];
    __atomic_store_n(&s->slot_seq[next_idx], sseq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQ_REL);

    struct wfm2_wire_frame *wf = &s->slots[next_idx];
    uint32_t eff_w = x1 - x0;
    uint32_t eff_h = y1 - y0;
    uint32_t orient = __atomic_load_n(&s->screen_orient, __ATOMIC_ACQUIRE);
    if (orient >= WFM2_ORIENT_COUNT) {
        orient = WFM2_ORIENT_LANDSCAPE;
    }
    uint32_t is_portrait = (orient != WFM2_ORIENT_LANDSCAPE) ? 1u : 0u;
    uint32_t active_rows = is_portrait ? eff_w : eff_h;
    if (active_rows > WFM2_MAX_ROWS) {
        active_rows = WFM2_MAX_ROWS;
    }
    uint8_t peak_ire = 0u;
    uint8_t floor_ire = 100u;

    for (uint32_t i = 0u; i < WFM2_MASK_BYTES; ++i) {
        wf->clip_mask[i] = 0u;
        wf->crush_mask[i] = 0u;
    }

    for (uint32_t c = 0u; c < WFM2_COLS; ++c) {
        uint8_t cnt[WFM2_BINS];
        for (uint32_t b = 0u; b < WFM2_BINS; ++b) {
            cnt[b] = 0u;
        }
        uint32_t c_clip = 0u;
        uint32_t c_crush = 0u;

        if (is_portrait == 0u) {
            /* Landscape: screen L->R = sensor x0 -> x1-1, aggregate vertically along sensor y. */
            uint32_t pos_q5 = (eff_w > 1u)
                ? (uint32_t)(((uint64_t)(c * (eff_w - 1u) * 32u + 23u) * 0x0572620bu) >> 32)
                : 0u;
            uint32_t idx0 = pos_q5 >> 5;
            uint32_t w1 = pos_q5 & 31u;
            uint32_t w0 = 32u - w1;
            uint32_t sx_a = x0 + idx0;
            uint32_t sx_b = (w1 != 0u && idx0 + 1u < eff_w) ? (sx_a + 1u) : sx_a;
            const uint16_t *cell_a = smap + y0 * x_size + sx_a;
            const uint16_t *cell_b = smap + y0 * x_size + sx_b;
            for (uint32_t r = 0u; r < active_rows; ++r) {
                uint32_t ra = *cell_a;
                uint32_t rb = *cell_b;
                cell_a += x_size;
                cell_b += x_size;
                uint32_t raw = (w0 * ra + w1 * rb + 16u) >> 5;
                uint32_t raw_dom = (w0 >= w1) ? ra : rb;
                uint32_t ire = smap_to_ire(raw, scale);
                if (ire > peak_ire) {
                    peak_ire = (uint8_t)ire;
                }
                if (ire < floor_ire) {
                    floor_ire = (uint8_t)ire;
                }
                if (ire >= 100u || raw_dom >= OPD_CLIP_RAW) {
                    c_clip = 1u;
                }
                if (ire <= 2u) {
                    c_crush = 1u;
                }
                cnt[ire_to_bin89(ire)]++;
            }
        } else {
            /* Portrait: screen L->R = sensor y (CW90: y1-1->y0, CCW90: y0->y1-1), aggregate along sensor x. */
            uint32_t sc = (orient == WFM2_ORIENT_PORTRAIT_CW90) ? (WFM2_COLS - 1u - c) : c;
            uint32_t pos_q5 = (eff_h > 1u)
                ? (uint32_t)(((uint64_t)(sc * (eff_h - 1u) * 32u + 23u) * 0x0572620bu) >> 32)
                : 0u;
            uint32_t idx0 = pos_q5 >> 5;
            uint32_t w1 = pos_q5 & 31u;
            uint32_t w0 = 32u - w1;
            uint32_t sy_a = y0 + idx0;
            uint32_t sy_b = (w1 != 0u && idx0 + 1u < eff_h) ? (sy_a + 1u) : sy_a;
            const uint16_t *row_a = smap + sy_a * x_size + x0;
            const uint16_t *row_b = smap + sy_b * x_size + x0;
            for (uint32_t r = 0u; r < active_rows; ++r) {
                uint32_t rx = (eff_w <= WFM2_MAX_ROWS)
                    ? r
                    : (uint32_t)(((uint64_t)(r * (eff_w - 1u) + 14u) * 0x08d3dcb1u) >> 32);
                uint32_t ra = row_a[rx];
                uint32_t rb = row_b[rx];
                uint32_t raw = (w0 * ra + w1 * rb + 16u) >> 5;
                uint32_t raw_dom = (w0 >= w1) ? ra : rb;
                uint32_t ire = smap_to_ire(raw, scale);
                if (ire > peak_ire) {
                    peak_ire = (uint8_t)ire;
                }
                if (ire < floor_ire) {
                    floor_ire = (uint8_t)ire;
                }
                if (ire >= 100u || raw_dom >= OPD_CLIP_RAW) {
                    c_clip = 1u;
                }
                if (ire <= 2u) {
                    c_crush = 1u;
                }
                cnt[ire_to_bin89(ire)]++;
            }
        }

        if (c_clip != 0u) {
            wf->clip_mask[c >> 3u] |= (uint8_t)(1u << (c & 7u));
            flags |= (uint8_t)WFM2_FLAG_CLIP_HI;
        }
        if (c_crush != 0u) {
            wf->crush_mask[c >> 3u] |= (uint8_t)(1u << (c & 7u));
            flags |= (uint8_t)WFM2_FLAG_CRUSH_LO;
        }

        uint8_t *stream = wf->col_stream[c];
        for (uint32_t i = 0u; i < WFM2_COL_BYTES; ++i) {
            stream[i] = 0u;
        }
        uint32_t bit = 0u;
        for (uint32_t b = 0u; b < WFM2_BINS; ++b) {
            uint32_t n = cnt[b];
            while (n != 0u) {
                stream[bit >> 3u] |= (uint8_t)(1u << (bit & 7u));
                ++bit;
                --n;
            }
            ++bit; /* 0-bit separator between bin b and bin b+1 */
        }
    }

    uint32_t next_pub = s->pub_seq + 1u;
    wf->magic = WFM2_MAGIC;
    wf->seq = (uint16_t)next_pub;
    wf->cols = (uint8_t)WFM2_COLS;
    wf->bins = (uint8_t)WFM2_BINS;
    wf->flags = flags;
    wf->active_rows = (uint8_t)active_rows;
    wf->col_start = 0u;
    wf->col_end = (uint8_t)WFM2_COLS;
    wf->peak_ire = peak_ire;
    wf->floor_ire = floor_ire;
    wf->aspect_id = aspect_id;
    wf->orient = (uint8_t)orient;

    __atomic_store_n(&s->slot_seq[next_idx], sseq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&s->active_idx, next_idx, __ATOMIC_RELEASE);
    __atomic_store_n(&s->pub_seq, next_pub, __ATOMIC_RELEASE);
}

uint32_t wfm2_cp_override_vsync_arm(uint32_t native_arm) {
    if (native_arm != 0u) {
        return native_arm;
    }
    if (*(const volatile uint32_t *)(uintptr_t)VFX_HIST_CONT_VA == 1u
        && *(const volatile uint32_t *)(uintptr_t)VFX_HIST_INTERLACE_VA == 0u) {
        return 1u;
    }
    return 0u;
}

void wfm2_cp_pack_notify(const uint16_t *y_src, uint8_t *pkt_base) {
    volatile uint16_t *y_dst = (volatile uint16_t *)(pkt_base + 0x0au);
    for (uint32_t i = 0u; i < 128u; ++i) {
        y_dst[i] = y_src[i];
    }

    uint8_t *tail = pkt_base + 0x10au;
    struct wfm2_cp_state *s = &g_wfm2_cp_state;

    if (*(const volatile uint32_t *)(uintptr_t)OPD_RUN_STATE_VA != 2u) {
        s->stale_ticks = WFM2_STALE_MAX + 1u;
        zero_u16(tail, WFM2_NOTIFY_AUX_CAP / 2u);
        return;
    }

    uint32_t cur_pub = __atomic_load_n(&s->pub_seq, __ATOMIC_ACQUIRE);
    if (cur_pub == 0u) {
        zero_u16(tail, WFM2_NOTIFY_AUX_CAP / 2u);
        return;
    }

    if (cur_pub == s->last_seen_seq) {
        if (s->stale_ticks <= WFM2_STALE_MAX) {
            s->stale_ticks++;
        }
    } else {
        s->last_seen_seq = cur_pub;
        s->stale_ticks = 0u;
    }

    if (s->stale_ticks > WFM2_STALE_MAX) {
        zero_u16(tail, WFM2_NOTIFY_AUX_CAP / 2u);
        return;
    }

    uint32_t copied = 0u;
    for (uint32_t attempt = 0u; attempt < 3u; ++attempt) {
        uint32_t idx = __atomic_load_n(&s->active_idx, __ATOMIC_ACQUIRE) & 1u;
        uint32_t sq1 = __atomic_load_n(&s->slot_seq[idx], __ATOMIC_ACQUIRE);
        if ((sq1 & 1u) != 0u || sq1 == 0u) {
            continue;
        }
        const volatile uint16_t *src = (const volatile uint16_t *)(const void *)&s->slots[idx];
        volatile uint16_t *dst = (volatile uint16_t *)tail;
        for (uint32_t i = 0u; i < sizeof(struct wfm2_wire_frame) / 2u; ++i) {
            dst[i] = src[i];
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        uint32_t sq2 = __atomic_load_n(&s->slot_seq[idx], __ATOMIC_ACQUIRE);
        if (sq1 == sq2) {
            copied = 1u;
            break;
        }
    }

    if (copied != 0u) {
        zero_u16(tail + sizeof(struct wfm2_wire_frame),
                 (WFM2_NOTIFY_AUX_CAP - sizeof(struct wfm2_wire_frame)) / 2u);
    } else {
        zero_u16(tail, WFM2_NOTIFY_AUX_CAP / 2u);
    }
}
