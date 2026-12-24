/* SPDX-License-Identifier: GPL-3.0-only
 * Ver. 4.25 Selectable RAW 14/12-bit ADC Mode & Electronic Hi+ Burst Boost CP driver
 * for Sony ILCE-7RM5 4.00.
 *
 * Linked into dedicated CP high-RAM pages:
 *   - RX2: 0x01afc000..0x01afd000 (4 KiB, loaded by wfm2_cp_early_loader)
 *   - RW2: 0x01afd000..0x01b00000 (12 KiB, zeroed at boot)
 * All video sensor / IMX451E / VDF / LCD / CalcRC paths are 100% stock Sony bytes.
 */
#include <stdint.h>
#include "r5_vidbst_proto.h"

struct r5_og_cp_ram {
    uint32_t raw_bit_mode;     /* 0=Auto, 1=Force 14b, 2=Force 12b */
    uint32_t elec_burst_boost; /* 0=Stock, 1=Elec Hi+ Boost (Mech/EFCS hard-locked <= 10 fps) */
    uint32_t s1_hires_lv;      /* 0=Stock 120/240Hz V-skip, 1=Lock 3x3 3168x2112 @ 60fps (0x5020/0x5021) */
};

_Static_assert(sizeof(struct r5_og_cp_ram) <= 12288u, "r5_og_cp_ram must fit in 12 KiB RW2");

/* Sole .bss object in RX2/RW2 module -> placed at 0x01afd000. */
struct r5_og_cp_ram g_og_cp_ram;

/* Unified VIDB config entry point called from RX1 wfm2_cp_on_orient_msg. */
void r5_vidb_cp_set(uint32_t flags, uint32_t raw_bit, uint32_t burst, uint32_t s1_hires) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    if ((flags & VIDB_F_RAW_BIT) != 0u && raw_bit < VIDB_RAWBIT_COUNT) {
        __atomic_store_n(&r->raw_bit_mode, raw_bit, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_BURST_BOOST) != 0u && burst < VIDB_BURST_COUNT) {
        __atomic_store_n(&r->elec_burst_boost, burst, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_S1_HIRES) != 0u && s1_hires < VIDB_S1_COUNT) {
        __atomic_store_n(&r->s1_hires_lv, s1_hires, __ATOMIC_RELEASE);
    }
}

uint32_t r5_burst_get_bit_mode(void) {
    return __atomic_load_n(&g_og_cp_ram.raw_bit_mode, __ATOMIC_ACQUIRE);
}

/* Ver. 4.31 Smart Electronic-Shutter Ceiling (physically exposure-exact across all stops):
 *  - Force 12-bit (VIDB_RAWBIT_12BIT == 2): 0x1EAA (1/25600 s = 38.52 us > IMX451E 12b 4H floor 36.75 us)
 *  - Auto / Force 14-bit (0 or 1):          0x1E00 (1/16000 s; IMX451E 14b 4H floor = 1/14575 s)
 * Strictly called only on Electronic/Silent Shutter paths; Mechanical/EFCS/Auto stay <= 0x1D00 (1/8000 s). */
uint32_t r5_eshut_max_tv(void) {
    return (__atomic_load_n(&g_og_cp_ram.raw_bit_mode, __ATOMIC_ACQUIRE) == VIDB_RAWBIT_12BIT)
           ? 0x1EAAu : 0x1E00u;
}

/* Ver. 4.27 Half-Shutter High-Res LiveView Lock (hooked at sole 0x00af746e callsite 0x004a0876).
 * When enabled, maps V-7x/V-13x line-skipped Still LV modes (0x5000/0x5200/0x5400 & APS-C
 * 0x5001/0x5201/0x5401) and S1 3x3 aliases (0x5002/0x5004) to native IMX451 3x3 60fps full-PDAF
 * modes 0x5020 (FF 3168x2112) / 0x5021 (APS-C). Leaves 0x8000 Focus Magnifier, Movie, and StillCap untouched. */
uint32_t r5_s1_hires_adjust(uint32_t mode) {
    if (__atomic_load_n(&g_og_cp_ram.s1_hires_lv, __ATOMIC_ACQUIRE) == 0u) {
        return mode;
    }
    switch (mode) {
    case 0x5000u:
    case 0x5002u:
    case 0x5200u:
    case 0x5400u:
        return 0x5020u;
    case 0x5001u:
    case 0x5004u:
    case 0x5201u:
    case 0x5401u:
        return 0x5021u;
    default:
        return mode;
    }
}

/* Electronic Hi+ burst interval uncapper (hooked at 0x00ae9890 after stock 0x00483eac).
 * Verified stock A7R V cap+0x1618 enum (0x0048d684 {0,1,1,1} & 0x00ae9780 mask 0b1110):
 *   0 = Mechanical shutter & EFCS (NEVER permitted below 100 ms / 10 fps — hard safety invariant!)
 *   1 = Electronic / Silent rolling shutter (A7R V)
 *   2 = BOF electronic shutter (A1/A9), 3 = Global shutter (A9 III)
 */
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

    if (shutter >= 1u && shutter <= 3u) {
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

    if (shutter == 0u && bit_mode == VIDB_RAWBIT_12BIT && orig_ms > 100u) {
        return 100u;
    }
    return orig_ms;
}
