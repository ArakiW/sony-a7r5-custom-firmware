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
};

_Static_assert(sizeof(struct r5_og_cp_ram) <= 12288u, "r5_og_cp_ram must fit in 12 KiB RW2");

/* Sole .bss object in RX2/RW2 module -> placed at 0x01afd000. */
struct r5_og_cp_ram g_og_cp_ram;

/* Unified VIDB config entry point called from RX1 wfm2_cp_on_orient_msg. */
void r5_vidb_cp_set(uint32_t flags, uint32_t raw_bit, uint32_t burst, uint32_t og_dsq) {
    struct r5_og_cp_ram *r = &g_og_cp_ram;
    (void)og_dsq;
    if ((flags & VIDB_F_RAW_BIT) != 0u && raw_bit < VIDB_RAWBIT_COUNT) {
        __atomic_store_n(&r->raw_bit_mode, raw_bit, __ATOMIC_RELEASE);
    }
    if ((flags & VIDB_F_BURST_BOOST) != 0u && burst < VIDB_BURST_COUNT) {
        __atomic_store_n(&r->elec_burst_boost, burst, __ATOMIC_RELEASE);
    }
}

uint32_t r5_burst_get_bit_mode(void) {
    return __atomic_load_n(&g_og_cp_ram.raw_bit_mode, __ATOMIC_ACQUIRE);
}

/* Electronic Hi+ burst interval uncapper (hooked at 0x00ae9890 after stock 0x00483eac).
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
