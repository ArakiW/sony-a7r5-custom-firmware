/* Host ASan/UBSan unit tests for Ver. 4.18 3-page (36-slot) FN3CFG.BIN v3 codec,
 * Sony Still/Movie whitelist validation (incl. 0x1e9/0x429 & 0x642..0x645), v2 migration, & swipe. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r5_fn_pages.h"

int main(void) {
    /* 1. Default 3-page layout & Sony whitelist checks */
    uint32_t still_p[3][12], movie_p[3][12];
    r5_fn_default_pages(still_p, movie_p);
    assert(R5_FN_CFG_VER == 3u);
    assert(R5_FN_CFG_SIZE == 320u);
    assert(R5_FN_PAGE_BADGE_RES_BASE == 0x02ff4860u);
    assert(still_p[0][0] == 0x4fbu && still_p[0][11] == 0x1e6u);
    assert(movie_p[0][0] == 0x1f0u && movie_p[0][11] == 0x159u);
    assert(still_p[1][0] == 0x635u && still_p[1][6] == 0x643u && still_p[1][7] == 0x644u && still_p[1][9] == 0x430u && still_p[1][11] == 0x638u);
    assert(movie_p[1][0] == 0x635u && movie_p[1][1] == 0x645u && movie_p[1][2] == 0x146u && movie_p[1][3] == 0x429u && movie_p[1][4] == 0x1e9u && movie_p[1][11] == 0x647u);
    assert(still_p[2][0] == 0x021u && still_p[2][1] == 0x0aeu && still_p[2][11] == 0x18cu);
    assert(movie_p[2][0] == 0x022u && movie_p[2][1] == 0x0aeu && movie_p[2][11] == 0x427u);
    for (int p = 0; p < 3; p++) {
        for (int i = 0; i < 12; i++) {
            assert(r5_fn_slot_allowed(still_p[p][i], 0));
            assert(r5_fn_slot_allowed(movie_p[p][i], 1));
        }
    }
    /* Cross-mode, Ver. 4.18 custom (0x642..0x645), native Movie LUT (0x1e9/0x429) & invalid rejection */
    assert(r5_fn_slot_allowed(0x021u, 0) && !r5_fn_slot_allowed(0x021u, 1)); /* Aspect Ratio Still-only */
    assert(!r5_fn_slot_allowed(0x022u, 0) && r5_fn_slot_allowed(0x022u, 1)); /* File Format Movie-only */
    assert(!r5_fn_slot_allowed(0x1e9u, 0) && r5_fn_slot_allowed(0x1e9u, 1)); /* SelectLUT Movie-only */
    assert(!r5_fn_slot_allowed(0x429u, 0) && r5_fn_slot_allowed(0x429u, 1)); /* DisplayLUT Movie-only */
    for (uint32_t m = 0x635u; m <= 0x644u; m++) {
        if (m == 0x636u) {
            assert(!r5_fn_slot_allowed(m, 0) && !r5_fn_slot_allowed(m, 1));
            continue;
        }
        assert(r5_fn_slot_allowed(m, 0));
        int still_only_sound = (m == 0x637u || m == 0x639u || m == 0x63au);
        assert(r5_fn_slot_allowed(m, 1) == !still_only_sound);
    }
    assert(r5_fn_slot_allowed(0x64au, 0) && !r5_fn_slot_allowed(0x64au, 1)); /* Custom Shutter Still-only */
    assert(!r5_fn_slot_allowed(0x645u, 0) && r5_fn_slot_allowed(0x645u, 1));  /* REC Start Movie-only */
    assert(!r5_fn_slot_allowed(0x646u, 0) && !r5_fn_slot_allowed(0x646u, 1)); /* volume submenu */
    assert(!r5_fn_slot_allowed(0x647u, 0) && r5_fn_slot_allowed(0x647u, 1));  /* REC Stop Movie-only */
    assert(!r5_fn_slot_allowed(0x648u, 0) && !r5_fn_slot_allowed(0x648u, 1)); /* volume submenu */
    assert(r5_fn_slot_allowed(0x649u, 0) && r5_fn_slot_allowed(0x649u, 1));   /* LocalSend Still+Movie */
    assert(!r5_fn_slot_allowed(0x000u, 0) && !r5_fn_slot_allowed(0x000u, 1));
    assert(!r5_fn_slot_allowed(0x123u, 0) && !r5_fn_slot_allowed(0x999u, 1));
    assert(r5_fn_slot_allowed(0x430u, 0) && r5_fn_slot_allowed(0x430u, 1));
    assert(r5_fn_slot_allowed(0x575u, 0) && r5_fn_slot_allowed(0x575u, 1));

    /* 2. FN3CFG.BIN v3 encode/decode round-trip across pages 0..2 & flags 0..1 */
    for (uint32_t fl = 0; fl <= 1u; fl++) {
        for (uint32_t pg = 0; pg < 3u; pg++) {
            uint8_t raw[R5_FN_CFG_SIZE];
            still_p[0][2] = 0x63bu;
            still_p[1][3] = 0x63fu;
            movie_p[2][11] = 0x427u;
            r5_fn_encode_cfg(pg, fl, still_p, movie_p, raw);

            uint32_t out_pg = 99u, out_fl = 99u;
            uint32_t os[3][12], om[3][12];
            memset(os, 0, sizeof(os));
            memset(om, 0, sizeof(om));
            assert(r5_fn_decode_cfg(raw, sizeof(raw), &out_pg, &out_fl, os, om) == 0);
            assert(out_pg == pg && out_fl == fl);
            assert(memcmp(os, still_p, sizeof(os)) == 0);
            assert(memcmp(om, movie_p, sizeof(om)) == 0);

            /* Reject unknown flag bits */
            raw[20] = 2u;
            assert(r5_fn_decode_cfg(raw, sizeof(raw), &out_pg, &out_fl, os, om) != 0);
            raw[20] = (uint8_t)fl;

            /* Reject corrupt CRC */
            raw[100] ^= 0x80u;
            assert(r5_fn_decode_cfg(raw, sizeof(raw), &out_pg, &out_fl, os, om) != 0);
            raw[100] ^= 0x80u;

            /* Reject corrupt magic */
            raw[0] ^= 1u;
            assert(r5_fn_decode_cfg(raw, sizeof(raw), &out_pg, &out_fl, os, om) != 0);
        }
    }

    /* 3. Reject unwhitelisted Still or Movie slot inside valid CRC v3 file */
    {
        uint8_t raw[R5_FN_CFG_SIZE];
        uint32_t bad_s[3][12], bad_m[3][12];
        r5_fn_default_pages(bad_s, bad_m);
        bad_s[0][5] = 0x022u; /* Movie-only slot in Still page -> must reject! */
        r5_fn_encode_cfg(0u, 1u, bad_s, bad_m, raw);
        uint32_t op = 0u, of = 0u;
        assert(r5_fn_decode_cfg(raw, sizeof(raw), &op, &of, still_p, movie_p) != 0);

        r5_fn_default_pages(bad_s, bad_m);
        bad_m[2][1] = 0x021u; /* Still-only slot in Movie page -> must reject! */
        r5_fn_encode_cfg(0u, 1u, bad_s, bad_m, raw);
        assert(r5_fn_decode_cfg(raw, sizeof(raw), &op, &of, still_p, movie_p) != 0);

        /* Legacy Still 0x636 auto-migrates to 0x64a; legacy Movie 0x636 / 0x639 auto-migrate to 0x645 / 0x647 */
        r5_fn_default_pages(bad_s, bad_m);
        bad_s[1][2] = 0x636u;
        bad_m[1][1] = 0x636u;
        bad_m[1][11] = 0x639u;
        r5_fn_encode_cfg(0u, 1u, bad_s, bad_m, raw);
        assert(r5_fn_decode_cfg(raw, sizeof(raw), &op, &of, still_p, movie_p) == 0);
        assert(still_p[1][2] == 0x64au && movie_p[1][1] == 0x645u && movie_p[1][11] == 0x647u);
    }

    /* 4. Swipe state machine tests */
    struct r5_fn_swipe_state st;
    memset(&st, 0, sizeof(st));
    int delta = 0, cancel = 0;

    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 420, 320, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 340, 325, 1, &delta, &cancel) == 1);
    assert(delta == 1 && cancel == 1);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 210, 330, 1, &delta, &cancel) == 1);
    assert(delta == 0 && cancel == 1 && st.active == 0);

    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 120, 300, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 210, 310, 1, &delta, &cancel) == 1);
    assert(delta == -1 && cancel == 1);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 220, 310, 1, &delta, &cancel) == 1);
    assert(delta == 0 && cancel == 1);

    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 450, 240, 0, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 100, 240, 0, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);

    puts("FN_PAGES_HOST_TEST PASS");
    return 0;
}
