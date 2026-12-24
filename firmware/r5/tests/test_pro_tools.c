#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include "r5_pro_tools.h"
#include "r5_uhdr_engine.h"
#include "r5_stack_engine.h"

static int host_spawn_worker(void *(*entry)(void *), void *arg) {
    pthread_t tid;
    pthread_attr_t attr;
    if (pthread_attr_init(&attr)) return -1;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&tid, &attr, entry, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

static int io_open_ro(void *c, const char *p, uint64_t *h) { (void)c; FILE *f = fopen(p, "rb"); if (!f) return -1; *h = (uint64_t)(uintptr_t)f; return 0; }
static int io_open_wo(void *c, const char *p, uint64_t *h) { (void)c; FILE *f = fopen(p, "wb"); if (!f) return -1; *h = (uint64_t)(uintptr_t)f; return 0; }
static int io_read(void *c, uint64_t h, void *b, uint64_t n, uint64_t *g) { (void)c; size_t r = fread(b, 1, (size_t)n, (FILE *)(uintptr_t)h); *g = (uint64_t)r; return ferror((FILE *)(uintptr_t)h) ? -1 : 0; }
static int io_write(void *c, uint64_t h, const void *b, uint64_t n) { (void)c; return fwrite(b, 1, (size_t)n, (FILE *)(uintptr_t)h) == (size_t)n ? 0 : -1; }
static int io_seek(void *c, uint64_t h, int64_t o) { (void)c; return fseeko((FILE *)(uintptr_t)h, (off_t)o, SEEK_SET); }
static int io_flush(void *c, uint64_t h) { (void)c; return fflush((FILE *)(uintptr_t)h); }
static int io_close(void *c, uint64_t h) { (void)c; return fclose((FILE *)(uintptr_t)h); }
static void *io_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void io_free(void *c, void *p) { (void)c; free(p); }
static int io_alive(void *c) { (void)c; return 1; }

/* Emit a minimal valid 4:2:2 baseline JPEG (128x64, DC-only per 8x8 block) with APP1 EXIF + non-zero IFD1 ptr.
 * Left half uses (yL, cbL, crL); right half uses (yR, cbR, crR). */
typedef struct { FILE *f; uint32_t bbuf; int bcnt; } bw_t;
static void bw_put(bw_t *w, uint32_t bits, int n) {
    for (int i = n - 1; i >= 0; i--) {
        w->bbuf = (w->bbuf << 1) | ((bits >> i) & 1u);
        if (++w->bcnt == 8) {
            uint8_t b = (uint8_t)w->bbuf;
            fputc(b, w->f);
            if (b == 0xffu) fputc(0x00u, w->f);
            w->bbuf = 0; w->bcnt = 0;
        }
    }
}
static void bw_dc(bw_t *w, int diff) {
    /* Minimal DC Huffman table: cat 0..8 encoded with fixed 4-bit codes (0000..1000) */
    int ad = diff < 0 ? -diff : diff;
    int cat = 0;
    while ((1 << cat) <= ad) cat++;
    bw_put(w, (uint32_t)cat, 4);
    if (cat) {
        uint32_t v = (diff > 0) ? (uint32_t)diff : (uint32_t)(diff + (1 << cat) - 1);
        bw_put(w, v, cat);
    }
    /* AC EOB (0x00) = 1-bit code '0' */
    bw_put(w, 0u, 1);
}
static void write_synth_jpg_wh(const char *path, int w, int h, int yL, int cbL, int crL, int yR, int cbR, int crR) {
    FILE *f = fopen(path, "wb"); assert(f != NULL);
    const uint8_t soi[2] = {0xff, 0xd8}; fwrite(soi, 1, 2, f);
    uint8_t app1[56]; memset(app1, 0, sizeof(app1));
    app1[0] = 0xff; app1[1] = 0xe1; app1[2] = 0; app1[3] = 54;
    memcpy(app1 + 4, "Exif\0\0", 6);
    uint8_t *t = app1 + 10;
    t[0] = 'I'; t[1] = 'I'; t[2] = 42; t[4] = 8;
    t[8] = 1;
    t[10] = 0x12; t[11] = 0x01; t[12] = 3; t[14] = 1; t[18] = 6;
    t[22] = 0x20;
    fwrite(app1, 1, sizeof(app1), f);
    uint8_t dqt[69]; dqt[0] = 0xff; dqt[1] = 0xdb; dqt[2] = 0; dqt[3] = 67; dqt[4] = 0;
    memset(dqt + 5, 8, 64); fwrite(dqt, 1, 69, f);
    const uint8_t sof[19] = {0xff, 0xc0, 0, 17, 8, (uint8_t)(h >> 8), (uint8_t)h, (uint8_t)(w >> 8), (uint8_t)w, 3, 1, 0x21, 0, 2, 0x11, 0, 3, 0x11, 0};
    fwrite(sof, 1, 19, f);
    uint8_t dht_dc[37]; memset(dht_dc, 0, sizeof(dht_dc));
    dht_dc[0] = 0xff; dht_dc[1] = 0xc4; dht_dc[2] = 0; dht_dc[3] = 35; dht_dc[4] = 0x00;
    dht_dc[5 + 3] = 16;
    for (int i = 0; i < 16; i++) dht_dc[21 + i] = (uint8_t)i;
    fwrite(dht_dc, 1, 37, f);
    uint8_t dht_ac[22]; memset(dht_ac, 0, sizeof(dht_ac));
    dht_ac[0] = 0xff; dht_ac[1] = 0xc4; dht_ac[2] = 0; dht_ac[3] = 20; dht_ac[4] = 0x10;
    dht_ac[5 + 0] = 1; dht_ac[21] = 0x00;
    fwrite(dht_ac, 1, 22, f);
    const uint8_t sos[14] = {0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0};
    fwrite(sos, 1, 14, f);
    bw_t bw = { f, 0, 0 };
    int pred[3] = {0, 0, 0};
    int mx_cnt = w / 16, my_cnt = h / 8;
    for (int my = 0; my < my_cnt; my++) {
        for (int mx = 0; mx < mx_cnt; mx++) {
            int yy = (mx < mx_cnt / 2) ? (yL - 128) : (yR - 128);
            int cb = (mx < mx_cnt / 2) ? (cbL - 128) : (cbR - 128);
            int cr = (mx < mx_cnt / 2) ? (crL - 128) : (crR - 128);
            bw_dc(&bw, yy - pred[0]); pred[0] = yy;
            bw_dc(&bw, yy - pred[0]); pred[0] = yy;
            bw_dc(&bw, cb - pred[1]); pred[1] = cb;
            bw_dc(&bw, cr - pred[2]); pred[2] = cr;
        }
    }
    if (bw.bcnt) bw_put(&bw, 0x7fu, 8 - bw.bcnt);
    const uint8_t eoi[2] = {0xff, 0xd9}; fwrite(eoi, 1, 2, f);
    fclose(f);
}
static void write_synth_jpg(const char *path, int yL, int cbL, int crL, int yR, int cbR, int crR) {
    write_synth_jpg_wh(path, 128, 64, yL, cbL, crL, yR, cbR, crR);
}
static void write_synth_mpf_jpg(const char *path, const char *prim_path, const char *sub_path) {
    FILE *fp = fopen(prim_path, "rb"); assert(fp);
    fseek(fp, 0, SEEK_END); size_t plen = (size_t)ftell(fp); rewind(fp);
    uint8_t *pbuf = (uint8_t *)malloc(plen); assert(pbuf && fread(pbuf, 1, plen, fp) == plen); fclose(fp);
    FILE *fs = fopen(sub_path, "rb"); assert(fs);
    fseek(fs, 0, SEEK_END); size_t slen = (size_t)ftell(fs); rewind(fs);
    uint8_t *sbuf = (uint8_t *)malloc(slen); assert(sbuf && fread(sbuf, 1, slen, fs) == slen); fclose(fs);
    /* Build APP2 MPF segment right after SOI (seg_start = 2, tiff_base = 10) */
    uint8_t mpf[4 + 86]; memset(mpf, 0, sizeof(mpf));
    mpf[0] = 0xff; mpf[1] = 0xe2; mpf[2] = 0; mpf[3] = 88;
    memcpy(mpf + 4, "MPF\0", 4);
    uint8_t *t = mpf + 8; /* TIFF base @ file offset 10 */
    t[0] = 'I'; t[1] = 'I'; t[2] = 42; t[4] = 8;
    t[8] = 2; /* 2 IFD tags: 0xb001 (nimg=2), 0xb002 (entries @ +38, 32 bytes) */
    t[10] = 0x01; t[11] = 0xb0; t[12] = 4; t[14] = 1; t[18] = 2;
    t[22] = 0x02; t[23] = 0xb0; t[24] = 7; t[26] = 32; t[30] = 38;
    uint32_t prim_total = (uint32_t)(plen + sizeof(mpf));
    uint32_t sub_rel = prim_total - 10u; /* relative to tiff_base=10 */
    uint8_t *e0 = t + 38, *e1 = t + 54;
    e0[4] = (uint8_t)prim_total; e0[5] = (uint8_t)(prim_total >> 8); e0[6] = (uint8_t)(prim_total >> 16);
    e1[4] = (uint8_t)slen; e1[5] = (uint8_t)(slen >> 8); e1[6] = (uint8_t)(slen >> 16);
    e1[8] = (uint8_t)sub_rel; e1[9] = (uint8_t)(sub_rel >> 8); e1[10] = (uint8_t)(sub_rel >> 16);
    FILE *fo = fopen(path, "wb"); assert(fo);
    fwrite(pbuf, 1, 2, fo);
    fwrite(mpf, 1, sizeof(mpf), fo);
    fwrite(pbuf + 2, 1, plen - 2, fo);
    fwrite(sbuf, 1, slen, fo);
    fclose(fo);
    free(pbuf); free(sbuf);
}

int main(void) {
    struct r5_pro_spot_snap snap;

    uint16_t c_day[4] = { 517, 1005, 1005, 650 };
    uint16_t wb_day[3] = { 0x1f40, 0x1000, 0x18d0 };
    r5_pro_compute_spot_hud(1, 68, 7, 0, c_day, wb_day, &snap);
    printf("IRE only:  [%s]\n", snap.hud);
    assert(strcmp(snap.hud, "68%") == 0);

    r5_pro_compute_spot_hud(2, 52, 7, 0, c_day, wb_day, &snap);
    printf("Daylight:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.kelvin >= 4500 && snap.kelvin <= 5700);
    assert(snap.ab_steps == 0 && snap.gm_steps == 0);
    assert(strstr(snap.hud, "(OK)") != NULL);

    uint16_t c_tung[4] = { 1005, 1005, 1005, 620 };
    uint16_t wb_tung[3] = { 0x1000, 0x1000, 0x1a00 };
    r5_pro_compute_spot_hud(2, 45, 7, 0, c_tung, wb_tung, &snap);
    printf("Tungsten:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.kelvin >= 3000 && snap.kelvin <= 3600);

    uint16_t c_wg[4] = { 640, 1250, 1250, 560 };
    r5_pro_compute_spot_hud(2, 71, 7, 0, c_wg, wb_day, &snap);
    printf("Warm+Grn:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.ab_steps > 0 && snap.gm_steps > 0);
    assert(strchr(snap.hud, 'A') != NULL && strchr(snap.hud, 'G') != NULL);

    uint16_t c_cm[4] = { 420, 820, 820, 790 };
    r5_pro_compute_spot_hud(2, 39, 7, 0, c_cm, wb_day, &snap);
    printf("Cool+Mag:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.ab_steps < 0 && snap.gm_steps < 0);
    assert(strchr(snap.hud, 'B') != NULL && strchr(snap.hud, 'M') != NULL);

    uint16_t k0 = 0;
    uint16_t perms[4][4] = {
        { 517, 1005, 1005, 650 },
        { 1005, 517, 650, 1005 },
        { 1005, 650, 517, 1005 },
        { 650, 1005, 1005, 517 },
    };
    for (uint8_t ph = 0; ph < 4; ph++) {
        r5_pro_compute_spot_hud(2, 50, 7, ph, perms[ph], wb_day, &snap);
        if (ph == 0) k0 = snap.kelvin;
        assert(snap.kelvin == k0 && snap.ab_steps == 0 && snap.gm_steps == 0);
    }

    uint16_t c_dark[4] = { 6, 8, 8, 6 };
    r5_pro_compute_spot_hud(2, 1, 7, 0, c_dark, wb_day, &snap);
    printf("Dark:      [%s]\n", snap.hud);
    assert(strcmp(snap.hud, "1% ---K") == 0);
    uint16_t c_clip[4] = { 4096, 4096, 4096, 4096 };
    r5_pro_compute_spot_hud(2, 100, 7, 0, c_clip, wb_day, &snap);
    printf("Clipped:   [%s]\n", snap.hud);
    assert(strcmp(snap.hud, "100% ---K") == 0);

    /* Self-contained MEXP tests: 640x480 RGBA4444 ghost + ALL 5 blend modes + IFD1 strip */
    const char *p1 = "/tmp/r5_mexp_t1.jpg";
    const char *p2 = "/tmp/r5_mexp_t2.jpg";
    const char *po = "/tmp/r5_mexp_out.jpg";
    /* Shot 1: left bright (Y=200), right dark (Y=40); Shot 2: left dark (Y=60), right bright (Y=220) */
    write_synth_jpg(p1, 200, 128, 128,  40, 128, 128);
    write_synth_jpg(p2,  60, 128, 128, 220, 128, 128);

    r5_uhdr_io io = { NULL, io_open_ro, io_open_wo, io_read, io_write, io_seek, io_flush, io_close, io_alloc, io_free, io_alive };
    uint16_t *px = (uint16_t *)calloc(R5_MEXP_TEX_PIXELS, sizeof(uint16_t));
    assert(px != NULL);
    int rc = r5_uhdr_jpg_preview_rgba4444(&io, p1, px, R5_MEXP_TEX_W, R5_MEXP_TEX_H, 8u);
    assert(rc == R5_UHDR_OK);
    for (uint32_t i = 0; i < R5_MEXP_TEX_PIXELS; i++) assert((px[i] & 0xfu) == 8u);
    uint16_t left_r  = (px[240u * R5_MEXP_TEX_W + 100u] >> 12) & 0xfu;
    uint16_t right_r = (px[240u * R5_MEXP_TEX_W + 540u] >> 12) & 0xfu;
    printf("RGBA4444 %ux%u (fallback): left_r=%u right_r=%u PASS\n", R5_MEXP_TEX_W, R5_MEXP_TEX_H, left_r, right_r);
    assert(left_r >= 10u && right_r <= 4u);

    /* Test MPF embedded 640x480 screennail fast path (reversed left=dark, right=bright to prove MPF was used!) */
    const char *psub = "/tmp/r5_mexp_sub.jpg";
    const char *pmpf = "/tmp/r5_mexp_mpf.jpg";
    write_synth_jpg_wh(psub, 640, 480, 30, 128, 128, 225, 128, 128);
    write_synth_mpf_jpg(pmpf, p1, psub);
    memset(px, 0, (size_t)R5_MEXP_TEX_PIXELS * sizeof(uint16_t));
    rc = r5_uhdr_jpg_preview_rgba4444(&io, pmpf, px, R5_MEXP_TEX_W, R5_MEXP_TEX_H, 8u);
    assert(rc == R5_UHDR_OK);
    uint16_t mpf_l = (px[240u * R5_MEXP_TEX_W + 100u] >> 12) & 0xfu;
    uint16_t mpf_r = (px[240u * R5_MEXP_TEX_W + 540u] >> 12) & 0xfu;
    printf("RGBA4444 %ux%u (MPF fast path): left_r=%u right_r=%u PASS\n", R5_MEXP_TEX_W, R5_MEXP_TEX_H, mpf_l, mpf_r);
    assert(mpf_l <= 3u && mpf_r >= 12u);
    remove(psub); remove(pmpf);

    /* Test all 5 blend modes (1=Avg, 2=Lighten, 3=Darken, 4=Screen, 5=Additive) */
    const int exp_left[6]  = { 0, 130, 200,  60, 213, 255 };
    const int exp_right[6] = { 0, 130, 220,  40, 226, 255 };
    for (uint32_t m = 1u; m <= 5u; m++) {
        uint32_t ow = 0, oh = 0, ob = 0;
        rc = r5_uhdr_mexp_blend(&io, p1, p2, po, m, &ow, &oh, &ob);
        assert(rc == R5_UHDR_OK && ow == 64u && oh == 32u && ob > 500u);
        /* Verify IFD1 next_ifd pointer was zeroed in output APP1 */
        FILE *fo = fopen(po, "rb"); assert(fo != NULL);
        uint8_t hdr[64]; assert(fread(hdr, 1, 64, fo) == 64); fclose(fo);
        assert(hdr[2] == 0xff && hdr[3] == 0xe1 && memcmp(hdr + 6, "Exif\0\0", 6) == 0);
        /* t = hdr + 12; next_ifd at t+22 must be 0, Orientation at t+18 must still be 6 */
        assert(hdr[12 + 18] == 6);
        assert(hdr[12 + 22] == 0 && hdr[12 + 23] == 0 && hdr[12 + 24] == 0 && hdr[12 + 25] == 0);

        /* Verify blended left/right brightness via RGBA4444 preview decoder */
        uint16_t check[64 * 32];
        assert(r5_uhdr_jpg_preview_rgba4444(&io, po, check, 64u, 32u, 15u) == R5_UHDR_OK);
        int got_l = ((check[16u * 64u + 12u] >> 12) & 0xfu) * 17;
        int got_r = ((check[16u * 64u + 52u] >> 12) & 0xfu) * 17;
        printf("MEXP mode %u: %ux%u %uB left=%d(exp~%d) right=%d(exp~%d) PASS\n",
               m, ow, oh, ob, got_l, exp_left[m], got_r, exp_right[m]);
        assert(abs(got_l - exp_left[m]) <= 24);
        assert(abs(got_r - exp_right[m]) <= 24);
    }
    assert(r5_uhdr_mexp_blend(&io, p1, p2, po, 0u, NULL, NULL, NULL) == R5_UHDR_ERR_FORMAT);
    assert(r5_uhdr_mexp_blend(&io, p1, p2, po, 6u, NULL, NULL, NULL) == R5_UHDR_ERR_FORMAT);

    /* Ver. 4.38: Dual-thread MEXP blend on 2048x128 synthetic JPEG (exercises mexp_par_worker + sync!) */
    {
        const char *pb1 = "/tmp/r5_mexp_big1.jpg";
        const char *pb2 = "/tmp/r5_mexp_big2.jpg";
        const char *pbo = "/tmp/r5_mexp_bigo.jpg";
        write_synth_jpg_wh(pb1, 2048, 128, 200, 128, 128,  40, 128, 128);
        write_synth_jpg_wh(pb2, 2048, 128,  60, 128, 128, 220, 128, 128);
        uint32_t ow = 0, oh = 0, ob = 0;
        rc = r5_uhdr_mexp_blend_ex(&io, pb1, pb2, pbo, 1u, &ow, &oh, &ob, host_spawn_worker);
        assert(rc == R5_UHDR_OK && ow == 1024u && oh == 64u && ob > 1000u);
        printf("MEXP dual-thread 2048x128 -> %ux%u %uB PASS\n", ow, oh, ob);

        /* Ver. 4.38: All 7 adjustable focal-length lossless DCT crop stops (1.15x .. 2.5x) */
        const uint32_t stops[7] = { 1150u, 1250u, 1350u, 1500u, 1750u, 2000u, 2500u };
        uint32_t prev_w = 2048u;
        for (int i = 0; i < 7; i++) {
            uint32_t cw = 0, ch = 0, cb = 0;
            rc = r5_uhdr_dct_crop(&io, pb1, pbo, stops[i], &cw, &ch, &cb);
            assert(rc == R5_UHDR_OK && cw > 0u && cw < prev_w && ch > 0u && cb > 400u);
            printf("DCT crop %.2fx: %ux%u %uB PASS\n", (double)stops[i] / 1000.0, cw, ch, cb);
            prev_w = cw;
        }

        /* Ver. 4.38: Focus Stacking all 3 adjustable depth/sharpness ranges (0=soft, 1=std, 2=macro) */
        const char *fpaths[2] = { pb1, pb2 };
        for (uint32_t str = 0u; str <= 2u; str++) {
            r5_fstack_stats fs;
            rc = r5_fstack_process_ex(&io, fpaths, 2u, 0, str, pbo, &fs);
            assert(rc == R5_UHDR_OK && fs.out_w == 1024u && fs.out_h == 64u && fs.out_bytes > 1000u);
            printf("FSTACK strength %u: %ux%u %uB PASS\n", str, fs.out_w, fs.out_h, fs.out_bytes);
        }
        remove(pb1); remove(pb2); remove(pbo);
    }

    remove(p1); remove(p2); remove(po);
    free(px);
    printf("ALL PRO TOOLS HOST TESTS PASS\n");
    return 0;
}
