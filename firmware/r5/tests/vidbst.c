/* Host ASan/UBSan unit tests for Ver. 4.25 VIDBST.BIN codec. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r5_video_burst.h"

int main(void) {
    /* 1. VIDBST.BIN round-trip + corruption + out-of-range tests */
    for (uint8_t og = 0; og < VIDB_OG_COUNT; og++) {
        for (uint8_t rb = 0; rb < VIDB_RAWBIT_COUNT; rb++) {
            for (uint8_t bs = 0; bs < VIDB_BURST_COUNT; bs++) {
                for (uint8_t dsq = 0; dsq < VIDB_DSQ_COUNT; dsq++) {
                    uint8_t raw[VIDB_FILE_SIZE];
                    struct r5_vidbst_file out;
                    r5_vidbst_encode_file(og, rb, bs, dsq, raw);
                    assert(r5_vidbst_decode_file(raw, sizeof(raw), &out) == 0);
                    assert(out.og_enable == og && out.raw_bit_mode == rb &&
                           out.elec_burst_boost == bs && out.dsq_mode == dsq);
                    raw[15] ^= 0x80u;
                    assert(r5_vidbst_decode_file(raw, sizeof(raw), &out) != 0);
                }
            }
        }
    }
    {
        uint8_t raw[VIDB_FILE_SIZE];
        struct r5_vidbst_file out;
        r5_vidbst_encode_file(0, 2, 1, 0, raw);
        assert(r5_vidbst_decode_file(raw, 31, &out) != 0);
        raw[0] ^= 1u;
        assert(r5_vidbst_decode_file(raw, 32, &out) != 0);
    }

    puts("VIDBST_HOST_TEST PASS");
    return 0;
}
