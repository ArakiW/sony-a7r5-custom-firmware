/* Host ASan/UBSan unit tests for Ver. 4.19 VIDBST.BIN codec & op-0x147 De-Squeeze rewrite. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r5_video_burst.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void make_op147_pkt(uint8_t pkt[584], uint16_t dy, uint16_t dh, int dup_row) {
    memset(pkt, 0, 584);
    wr16(pkt + 2, 0x0147u);
    /* Row 2 at offset 8 + 2*32 = 72: LCD-only (1), auto (1), 16:9 (1), src (0,0,640,480) */
    uint8_t *r = pkt + 8 + 2 * 32;
    r[0] = 1; r[1] = 1; r[3] = 1;
    wr16(r + 4, 0);  wr16(r + 6, 0);   wr16(r + 8, 640);  wr16(r + 10, 480);
    wr16(r + 12, 0); wr16(r + 14, dy); wr16(r + 16, 640); wr16(r + 18, dh);
    if (dup_row) {
        memcpy(pkt + 8 + 5 * 32, r, 32);
    }
}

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
        r5_vidbst_encode_file(1, 2, 1, 8, raw);
        assert(r5_vidbst_decode_file(raw, 31, &out) != 0);
        raw[0] ^= 1u;
        assert(r5_vidbst_decode_file(raw, 32, &out) != 0);
    }

    /* 2. op-0x147 De-Squeeze rewrite: stock (404-row) expected geometry for all 9 states */
    const uint16_t exp_stock_404[9][4] = {
        { 0, 38, 640, 404 },   /* 0: untouched */
        { 0, 60, 640, 360 },   /* 1: 2:1 -> (404*16/18+1)&~1 = 360, y=38+22=60 */
        { 0, 80, 640, 320 },   /* 2: 2.25:1 -> 320, y=38+42=80 */
        { 0, 90, 640, 300 },   /* 3: 2.4:1 -> 300, y=38+52=90 */
        { 0, 99, 640, 282 },   /* 4: 2.55:1 -> 282, y=38+61=99 */
        { 80, 38, 480, 404 },  /* 5: 1.33V -> w=480, x=80, y=38, h=404 */
        { 107, 38, 426, 404 }, /* 6: 1.5V -> w=426, x=107 */
        { 120, 38, 400, 404 }, /* 7: 1.6V -> w=400, x=120 */
        { 132, 38, 376, 404 }, /* 8: 1.7V -> w=376, x=132 */
    };
    const uint16_t exp_og_404[9][4] = {
        { 0, 0, 640, 480 },    /* 0: Open Gate 3:2 full panel */
        { 0, 60, 640, 360 },   /* 1..4: letterbox identical */
        { 0, 80, 640, 320 },
        { 0, 90, 640, 300 },
        { 0, 99, 640, 282 },
        { 80, 0, 480, 480 },   /* 5..8: V-mode from full 640x480 */
        { 107, 0, 426, 480 },
        { 120, 0, 400, 480 },
        { 132, 0, 376, 480 },
    };
    for (uint32_t sel = 0; sel < 9u; sel++) {
        uint8_t pkt[584];
        /* Stock 16:9 */
        make_op147_pkt(pkt, 38, 404, 0);
        int chg = r5_dsq_rewrite_packet(pkt, sel, 0u);
        assert(chg == (sel != 0u));
        const uint8_t *r = pkt + 8 + 2 * 32;
        assert(r[1] == (sel == 0u ? 1u : 0u));
        assert(rd16(r + 12) == exp_stock_404[sel][0] && rd16(r + 14) == exp_stock_404[sel][1] &&
               rd16(r + 16) == exp_stock_404[sel][2] && rd16(r + 18) == exp_stock_404[sel][3]);

        /* Open Gate 3:2 */
        make_op147_pkt(pkt, 38, 404, 0);
        chg = r5_dsq_rewrite_packet(pkt, sel, 1u);
        assert(chg == 1);
        assert(r[1] == 0u);
        assert(rd16(r + 12) == exp_og_404[sel][0] && rd16(r + 14) == exp_og_404[sel][1] &&
               rd16(r + 16) == exp_og_404[sel][2] && rd16(r + 18) == exp_og_404[sel][3]);

        /* Native 2.35:1 (og == 2): sel==0 -> (0,87,640,306); H-mode 1..4 matches 404 base; V-mode 5..8 uses y=87,h=306 */
        const uint16_t exp_w235_404[9][4] = {
            { 0, 87, 640, 306 },
            { 0, 60, 640, 360 },
            { 0, 80, 640, 320 },
            { 0, 90, 640, 300 },
            { 0, 99, 640, 282 },
            { 80, 87, 480, 306 },
            { 107, 87, 426, 306 },
            { 120, 87, 400, 306 },
            { 132, 87, 376, 306 },
        };
        make_op147_pkt(pkt, 38, 404, 0);
        chg = r5_dsq_rewrite_packet(pkt, sel, 2u);
        assert(chg == 1);
        assert(r[1] == 0u);
        assert(rd16(r + 12) == exp_w235_404[sel][0] && rd16(r + 14) == exp_w235_404[sel][1] &&
               rd16(r + 16) == exp_w235_404[sel][2] && rd16(r + 18) == exp_w235_404[sel][3]);
    }
    /* Native 2.35:1 on 4:3 panel (dy=60, dh=360) -> (0, 104, 640, 272) */
    {
        uint8_t pkt[584];
        make_op147_pkt(pkt, 60, 360, 0);
        assert(r5_dsq_rewrite_packet(pkt, 0u, 2u) == 1);
        const uint8_t *r = pkt + 8 + 2 * 32;
        assert(r[1] == 0u && rd16(r + 12) == 0 && rd16(r + 14) == 104 && rd16(r + 16) == 640 && rd16(r + 18) == 272);
    }
    /* Duplicate matching row or wrong opcode -> must refuse & leave stock */
    {
        uint8_t pkt[584], snap[584];
        make_op147_pkt(pkt, 38, 404, 1);
        memcpy(snap, pkt, 584);
        assert(r5_dsq_rewrite_packet(pkt, 2u, 1u) == 0);
        assert(memcmp(pkt, snap, 584) == 0);

        make_op147_pkt(pkt, 60, 360, 0);
        wr16(pkt + 2, 0x0148u);
        memcpy(snap, pkt, 584);
        assert(r5_dsq_rewrite_packet(pkt, 2u, 1u) == 0);
        assert(memcmp(pkt, snap, 584) == 0);
    }

    puts("VIDBST_HOST_TEST PASS");
    return 0;
}
