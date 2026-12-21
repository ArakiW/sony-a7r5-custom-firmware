#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>
#include "r5_pro_tools.h"
#include "r5_uhdr_engine.h"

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

static void write_synth_preview_jpg(const char *path, uint32_t jw, uint32_t jh) {
    FILE *fj = fopen(path, "wb");
    assert(fj != NULL);
    uint8_t soi[] = {0xff, 0xd8}; fwrite(soi, 1, 2, fj);
    uint8_t dqt[69] = {0xff, 0xdb, 0, 67, 0}; memset(dqt + 5, 1, 64); fwrite(dqt, 1, 69, fj);
    uint8_t sof[19] = {0xff, 0xc0, 0, 17, 8, (uint8_t)(jh >> 8), (uint8_t)jh, (uint8_t)(jw >> 8), (uint8_t)jw, 3,
                       1, 0x11, 0,  2, 0x11, 0,  3, 0x11, 0};
    fwrite(sof, 1, 19, fj);
    uint8_t dhd[33] = {0xff, 0xc4, 0, 31, 0x00};
    dhd[5 + 3] = 12; for (int i = 0; i < 12; i++) dhd[21 + i] = (uint8_t)i;
    fwrite(dhd, 1, 33, fj);
    uint8_t ahd[22] = {0xff, 0xc4, 0, 20, 0x10};
    ahd[5 + 0] = 1; ahd[21] = 0x00;
    fwrite(ahd, 1, 22, fj);
    uint8_t sos[14] = {0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0};
    fwrite(sos, 1, 14, fj);

    uint32_t bbuf = 0; int bcnt = 0; int prev_dc = 0;
    for (uint32_t by = 0; by < jh; by += 8) {
        for (uint32_t bx = 0; bx < jw; bx += 8) {
            int pix = 48 + (int)((bx * 140u) / jw) + (int)((by * 50u) / jh);
            int dc = (pix - 128) * 8;
            int diff = dc - prev_dc; prev_dc = dc;
            int a = diff < 0 ? -diff : diff, s = 0;
            while (a) { a >>= 1; s++; }
            bbuf = (bbuf << 4) | (uint32_t)s; bcnt += 4;
            if (s) {
                uint32_t ex = (uint32_t)(diff < 0 ? (diff + (1 << s) - 1) : diff);
                bbuf = (bbuf << s) | (ex & ((1u << s) - 1u)); bcnt += s;
            }
            bbuf = (bbuf << 11) | 0u; bcnt += 11;
            while (bcnt >= 8) {
                bcnt -= 8; uint8_t b = (uint8_t)(bbuf >> bcnt);
                fputc(b, fj); if (b == 0xff) fputc(0x00, fj);
            }
        }
    }
    if (bcnt > 0) {
        uint8_t b = (uint8_t)((bbuf << (8 - bcnt)) | ((1u << (8 - bcnt)) - 1u));
        fputc(b, fj); if (b == 0xff) fputc(0, fj);
    }
    uint8_t eoi[] = {0xff, 0xd9}; fwrite(eoi, 1, 2, fj);
    fclose(fj);
}

int main(void) {
    struct r5_pro_spot_snap snap;

    /* IMX455 calibrated daylight (~5500K: B/R ~ 1.71, wbR/wbB ~ 1.71) */
    uint16_t c_day[4] = { 585, 1005, 1005, 1000 };
    uint16_t wb_day[3] = { 0x1b60, 0x1000, 0x1000 };
    r5_pro_compute_spot_hud(1, 68, 7, 0, c_day, wb_day, &snap);
    printf("IRE only:  [%s]\n", snap.hud);
    assert(strcmp(snap.hud, "68%") == 0);

    r5_pro_compute_spot_hud(2, 52, 7, 0, c_day, wb_day, &snap);
    printf("Daylight:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.kelvin >= 5300 && snap.kelvin <= 5700);
    assert(snap.ab_steps == 0 && snap.gm_steps == 0);
    assert(strstr(snap.hud, "(OK)") != NULL);

    /* IMX455 calibrated tungsten (~3200K: R/B ~ 2.05) */
    uint16_t c_tung[4] = { 1025, 1005, 1005, 500 };
    uint16_t wb_tung[3] = { 0x0fb0, 0x1000, 0x2000 };
    r5_pro_compute_spot_hud(2, 45, 7, 0, c_tung, wb_tung, &snap);
    printf("Tungsten:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.kelvin >= 3000 && snap.kelvin <= 3400);

    uint16_t c_wg[4] = { 760, 1300, 1300, 800 };
    r5_pro_compute_spot_hud(2, 71, 7, 0, c_wg, wb_day, &snap);
    printf("Warm+Grn:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.ab_steps > 0 && snap.gm_steps > 0);
    assert(strchr(snap.hud, 'A') != NULL && strchr(snap.hud, 'G') != NULL);

    uint16_t c_cm[4] = { 420, 820, 820, 1250 };
    r5_pro_compute_spot_hud(2, 39, 7, 0, c_cm, wb_day, &snap);
    printf("Cool+Mag:  [%s] K=%u ab=%d gm=%d\n", snap.hud, snap.kelvin, snap.ab_steps, snap.gm_steps);
    assert(snap.ab_steps < 0 && snap.gm_steps < 0);
    assert(strchr(snap.hud, 'B') != NULL && strchr(snap.hud, 'M') != NULL);

    uint16_t k0 = 0;
    uint16_t perms[4][4] = {
        { 585, 1005, 1005, 1000 },
        { 1005, 585, 1000, 1005 },
        { 1005, 1000, 585, 1005 },
        { 1000, 1005, 1005, 585 },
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

    r5_uhdr_io io = { NULL, io_open_ro, io_open_wo, io_read, io_write, io_seek, io_flush, io_close, io_alloc, io_free, io_alive };
    uint16_t *px = (uint16_t *)calloc(R5_MEXP_TEX_PIXELS, sizeof(uint16_t));
    assert(px != NULL);
    const char *sample_jpg = getenv("R5_SAMPLE_JPG");
    const char *preview_path = (sample_jpg && *sample_jpg) ? sample_jpg : "/tmp/r5_pro_tools_preview.jpg";
    if (!sample_jpg || !*sample_jpg) write_synth_preview_jpg(preview_path, 320u, 208u);
    int rc = r5_uhdr_jpg_preview_rgba4444(&io, preview_path,
                                          px, R5_MEXP_TEX_W, R5_MEXP_TEX_H, 8u);
    if (!sample_jpg || !*sample_jpg) remove(preview_path);
    assert(rc == R5_UHDR_OK);
    uint32_t nonblack = 0;
    for (uint32_t i = 0; i < R5_MEXP_TEX_PIXELS; i++) {
        assert((px[i] & 0xfu) == 8u);
        if ((px[i] >> 4) != 0u) nonblack++;
    }
    printf("RGBA4444 320x208: rc=%d nonblack=%u/%u PASS\n", rc, nonblack, R5_MEXP_TEX_PIXELS);
    assert(nonblack > R5_MEXP_TEX_PIXELS / 4u);
    free(px);
    printf("ALL PRO TOOLS HOST TESTS PASS\n");
    return 0;
}
