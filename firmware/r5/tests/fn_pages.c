/* Host ASan/UBSan unit tests for 3-page (36-slot) Swipe Fn Menu codec & gesture state machine. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r5_fn_pages.h"

int main(void) {
    /* 1. Default pages check */
    uint32_t still_p[2][12], movie_p[2][12];
    r5_fn_default_pages(still_p, movie_p);
    assert(R5_FN_CFG_VER == 2u);
    assert(R5_FN_PAGE_BADGE_RES_BASE == 0x02ff4860u);
    assert(still_p[0][0] == 0x635u && still_p[0][7] == 0x430u && still_p[0][8] == 0x641u && still_p[0][11] == 0x639u);
    assert(still_p[1][0] == 0x021u && still_p[1][1] == 0x0aeu && still_p[1][11] == 0x18cu);
    assert(movie_p[1][0] == 0x022u && movie_p[1][1] == 0x0aeu && movie_p[1][11] == 0x427u);
    for (int i = 0; i < 12; i++) {
        assert(still_p[0][i] == movie_p[0][i]);
        assert(still_p[1][i] != 0u && movie_p[1][i] != 0u);
    }

    /* 2. FN3CFG.BIN encode/decode round-trip across pages 0, 1, 2 */
    for (uint32_t pg = 0; pg < 3u; pg++) {
        uint8_t raw[R5_FN_CFG_SIZE];
        still_p[0][3] = 0x63fu;
        movie_p[1][11] = 0x427u;
        r5_fn_encode_cfg(pg, still_p, movie_p, raw);

        uint32_t out_pg = 99u;
        uint32_t os[2][12], om[2][12];
        memset(os, 0, sizeof(os));
        memset(om, 0, sizeof(om));
        assert(r5_fn_decode_cfg(raw, &out_pg, os, om) == 0);
        assert(out_pg == pg);
        assert(memcmp(os, still_p, sizeof(os)) == 0);
        assert(memcmp(om, movie_p, sizeof(om)) == 0);

        /* Reject stale v1 config (auto-migrates Ver. 4.14 eMMC file) */
        raw[4] = 1u;
        assert(r5_fn_decode_cfg(raw, &out_pg, os, om) != 0);
        raw[4] = (uint8_t)R5_FN_CFG_VER;

        /* Corrupt CRC -> reject */
        raw[100] ^= 0x80u;
        assert(r5_fn_decode_cfg(raw, &out_pg, os, om) != 0);
        raw[100] ^= 0x80u;

        /* Corrupt magic -> reject */
        raw[0] ^= 1u;
        assert(r5_fn_decode_cfg(raw, &out_pg, os, om) != 0);
    }

    /* Reject out-of-range page and zero MID */
    {
        uint8_t raw[R5_FN_CFG_SIZE];
        uint32_t bad_s[2][12], bad_m[2][12];
        r5_fn_default_pages(bad_s, bad_m);
        bad_s[1][5] = 0u;
        r5_fn_encode_cfg(0u, bad_s, bad_m, raw);
        uint32_t op = 0u;
        assert(r5_fn_decode_cfg(raw, &op, still_p, movie_p) != 0);
    }

    /* 3. Swipe state machine tests */
    struct r5_fn_swipe_state st;
    memset(&st, 0, sizeof(st));
    int delta = 0, cancel = 0;

    /* 3a. Swipe left -> delta = +1, cancel release, no double trigger */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 420, 320, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 380, 322, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 340, 325, 1, &delta, &cancel) == 1);
    assert(delta == 1 && cancel == 1);
    /* Subsequent drags & UP stay canceled and never fire a second flip */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 220, 330, 1, &delta, &cancel) == 1);
    assert(delta == 0 && cancel == 1);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 210, 330, 1, &delta, &cancel) == 1);
    assert(delta == 0 && cancel == 1 && st.active == 0);

    /* 3b. Swipe right -> delta = -1, cancel release */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 120, 300, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 210, 310, 1, &delta, &cancel) == 1);
    assert(delta == -1 && cancel == 1);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 220, 310, 1, &delta, &cancel) == 1);
    assert(delta == 0 && cancel == 1);

    /* 3c. Quick flick (DOWN -> UP without intermediate DRAG) */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 400, 260, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 310, 270, 1, &delta, &cancel) == 1);
    assert(delta == 1 && cancel == 1 && st.active == 0);

    /* 3d. Normal tap with slight finger tremor -> passes through untouched! */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 250, 300, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 262, 306, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 258, 304, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0 && st.active == 0);

    /* 3e. Vertical / diagonal gesture (|dx| < 2*|dy|) -> rejected! */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 200, 150, 1, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 280, 220, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 285, 230, 1, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);

    /* 3f. Inactive screen (LiveView/Playback/Main Menu) -> NEVER intercepts! */
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DOWN, 450, 240, 0, &delta, &cancel) == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_DRAG, 100, 240, 0, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);
    assert(r5_fn_swipe_step(&st, R5_FN_TOUCH_UP, 100, 240, 0, &delta, &cancel) == 0);
    assert(delta == 0 && cancel == 0);

    puts("FN_PAGES_HOST_TEST PASS");
    return 0;
}
