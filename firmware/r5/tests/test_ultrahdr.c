#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "r5_uhdr_engine.h"
#include "r5_uhdr_runtime.h"
extern int r5_uhdr_parse_dcf_dir(const char *name, uint32_t *num_out);
extern int r5_uhdr_parse_dcf_jpg(const char *name, uint32_t *num_out);
extern void r5_uhdr_encode_cfg(uint32_t mode, uint8_t out[16]);
extern int r5_uhdr_decode_cfg(const uint8_t in[16], uint32_t *mode_out);
extern void r5_uhdr_badge_reset(void);
extern void r5_uhdr_badge_add(uint32_t dnum, uint32_t fnum);
extern int r5_uhdr_badge_lookup(uint32_t dnum, uint32_t fnum);
extern uint32_t r5_uhdr_badge_export(uint32_t out[256]);
extern void r5_uhdr_encode_cfg_v2(uint32_t mode, const uint32_t *keys, uint32_t count, uint8_t out[1044]);
extern int r5_uhdr_decode_cfg_v2(const uint8_t in[1044], uint32_t *mode_out, uint32_t *keys_out, uint32_t *count_out);

/* Track exact peak & live heap bytes to guarantee zero leaks and low RAM */
static size_t g_live_bytes = 0, g_peak_bytes = 0;
static int g_cancel_after_reads = 0, g_reads = 0;

struct alloc_hdr { size_t n; size_t pad; };
static void *t_alloc(void *ctx, size_t n) {
 (void)ctx;
 struct alloc_hdr *h = (struct alloc_hdr *)malloc(sizeof(*h) + n);
 if (!h) return NULL;
 h->n = n;
 g_live_bytes += n;
 if (g_live_bytes > g_peak_bytes) g_peak_bytes = g_live_bytes;
 return (void *)(h + 1);
}
static void t_free(void *ctx, void *p) {
 (void)ctx;
 if (!p) return;
 struct alloc_hdr *h = ((struct alloc_hdr *)p) - 1;
 assert(g_live_bytes >= h->n);
 g_live_bytes -= h->n;
 free(h);
}
static int t_open_ro(void *ctx, const char *p, uint64_t *h) {
 (void)ctx;
 int fd = open(p, O_RDONLY);
 if (fd < 0) return -1;
 *h = (uint64_t)(fd + 1);
 return 0;
}
static int t_open_wo(void *ctx, const char *p, uint64_t *h) {
 (void)ctx;
 int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
 if (fd < 0) return -1;
 *h = (uint64_t)(fd + 1);
 return 0;
}
static int t_read(void *ctx, uint64_t h, void *buf, uint64_t len, uint64_t *got) {
 (void)ctx;
 g_reads++;
 ssize_t r = read((int)(h - 1), buf, (size_t)len);
 if (r < 0) return -1;
 *got = (uint64_t)r;
 return 0;
}
static int t_write(void *ctx, uint64_t h, const void *buf, uint64_t len) {
 (void)ctx;
 ssize_t w = write((int)(h - 1), buf, (size_t)len);
 return (w == (ssize_t)len) ? 0 : -1;
}
static int t_seek(void *ctx, uint64_t h, int64_t off) {
 (void)ctx;
 return (lseek((int)(h - 1), (off_t)off, SEEK_SET) < 0) ? -1 : 0;
}
static int t_flush(void *ctx, uint64_t h) { (void)ctx; (void)h; return 0; }
static int t_close(void *ctx, uint64_t h) { (void)ctx; return close((int)(h - 1)); }
static int t_alive(void *ctx) {
 (void)ctx;
 if (g_cancel_after_reads > 0 && g_reads >= g_cancel_after_reads) return 0;
 return 1;
}
static const r5_uhdr_io HOST_IO = {
 NULL, t_open_ro, t_open_wo, t_read, t_write, t_seek, t_flush, t_close, t_alloc, t_free, t_alive
};

static double now_ms(void) {
 struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
 return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
static uint16_t rd16be(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32be(const uint8_t *p) {
 return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr16le(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32le(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr16be(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

/* Build a realistic Sony straight-out-of-camera JPG by injecting a 2-entry APP2 MPF
 * + Sony's real 480KB 1616x1080 embedded preview extracted from a7r5_sample.arw! */
static void make_sony_mpf_jpg(const char *base_jpg, const char *arw_path,
                              const char *sony_jpg_out, uint8_t **prev_out, size_t *prev_len_out) {
 /* Extract Sony's real embedded 1616x1080 preview from ARW (IFD0 tag 0x201=0x220a2, 0x202=0x754e3) */
 FILE *fa = fopen(arw_path, "rb"); assert(fa);
 fseek(fa, 0x220a2, SEEK_SET);
 size_t prev_len = 0x754e3;
 uint8_t *prev = (uint8_t *)malloc(prev_len); assert(prev);
 assert(fread(prev, 1, prev_len, fa) == prev_len);
 fclose(fa);
 assert(prev[0] == 0xff && prev[1] == 0xd8 && prev[prev_len - 2] == 0xff && prev[prev_len - 1] == 0xd9);

 FILE *fb = fopen(base_jpg, "rb"); assert(fb);
 fseek(fb, 0, SEEK_END); size_t blen = (size_t)ftell(fb); fseek(fb, 0, SEEK_SET);
 uint8_t *base = (uint8_t *)malloc(blen); assert(base);
 assert(fread(base, 1, blen, fb) == blen);
 fclose(fb);

 /* Insert Sony APP2 MPF after first APP0/APP1 */
 size_t ins = 2;
 if (base[2] == 0xff && (base[3] == 0xe0 || base[3] == 0xe1)) ins += 2 + rd16be(base + 4);

 /* Sony 2-entry little-endian MPF (like real Sony cameras: II*\0!) */
 uint8_t mpf[86]; memset(mpf, 0, sizeof(mpf));
 memcpy(mpf, "MPF\0II", 6); wr16le(mpf + 6, 42); wr32le(mpf + 8, 8);
 wr16le(mpf + 12, 3);
 wr16le(mpf + 14, 0xb000); wr16le(mpf + 16, 7); wr32le(mpf + 18, 4); memcpy(mpf + 22, "0100", 4);
 wr16le(mpf + 26, 0xb001); wr16le(mpf + 28, 4); wr32le(mpf + 30, 1); wr32le(mpf + 34, 2);
 wr16le(mpf + 38, 0xb002); wr16le(mpf + 40, 7); wr32le(mpf + 42, 32); wr32le(mpf + 46, 50);
 size_t primary_total = blen + 4 + sizeof(mpf);
 size_t mpf_tiff = ins + 8;
 /* Entry 0: Primary */
 wr32le(mpf + 54, 0x00030000u); wr32le(mpf + 58, (uint32_t)primary_total); wr32le(mpf + 62, 0);
 /* Entry 1: Sony 1616x1080 Large Thumbnail (0x010002) */
 wr32le(mpf + 70, 0x00010002u); wr32le(mpf + 74, (uint32_t)prev_len);
 wr32le(mpf + 78, (uint32_t)(primary_total - mpf_tiff));

 FILE *fo = fopen(sony_jpg_out, "wb"); assert(fo);
 fwrite(base, 1, ins, fo);
 uint8_t mh[4] = { 0xff, 0xe2, 0, 0 }; wr16be(mh + 2, (uint16_t)(sizeof(mpf) + 2));
 fwrite(mh, 1, 4, fo); fwrite(mpf, 1, sizeof(mpf), fo);
 fwrite(base + ins, 1, blen - ins, fo);
 fwrite(prev, 1, prev_len, fo);
 fclose(fo);
 free(base);
 *prev_out = prev; *prev_len_out = prev_len;
}

/* Verify 3-entry MPF structure & confirm Entry 1 matches Sony's exact original preview bytes! */
static void verify_3entry_mpf(const char *path, const uint8_t *orig_prev, size_t orig_prev_len) {
 FILE *f = fopen(path, "rb"); assert(f);
 fseek(f, 0, SEEK_END); size_t sz = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
 uint8_t *buf = (uint8_t *)malloc(sz); assert(buf);
 assert(fread(buf, 1, sz, f) == sz);
 fclose(f);

 size_t pos = 2;
 int found_mpf = 0, found_iso = 0, found_xmp = 0;
 while (pos + 4 <= sz) {
  assert(buf[pos] == 0xff);
  uint8_t m = buf[pos + 1];
  if (m == 0xda) break;
  uint16_t slen = rd16be(buf + pos + 2);
  const uint8_t *pay = buf + pos + 4;
  uint32_t plen = slen - 2u;
  if (m == 0xe1 && plen > 29 && !memcmp(pay, "http://ns.adobe.com/xap/1.0/\0", 29) &&
      strstr((const char *)(pay + 29), "hdrgm:Version")) found_xmp++;
  if (m == 0xe2 && plen >= 28 && !memcmp(pay, "urn:iso:std:iso:ts:21496:-1\0", 28)) found_iso++;
  if (m == 0xe2 && plen >= 86 && !memcmp(pay, "MPF\0", 4)) {
   found_mpf++;
   size_t tiff_off = pos + 8;
   const uint8_t *t = pay + 4;
   assert(t[0] == 'M' && t[1] == 'M');
   uint32_t cnt = rd32be(t + 30);
   assert(cnt == 3u);
   uint32_t e0_sz = rd32be(t + 54);
   uint32_t e1_attr = rd32be(t + 66), e1_sz = rd32be(t + 70), e1_off = rd32be(t + 74);
   uint32_t e2_sz = rd32be(t + 86), e2_off = rd32be(t + 90);
   /* Primary ends with FF D9 */
   assert(e0_sz < sz && buf[e0_sz - 2] == 0xff && buf[e0_sz - 1] == 0xd9);
   /* Entry 1 is byte-for-byte identical to Sony's original 1616x1080 preview! */
   assert(e1_attr == 0x00010002u && e1_sz == orig_prev_len);
   assert(tiff_off + e1_off + e1_sz <= sz);
   assert(memcmp(buf + tiff_off + e1_off, orig_prev, orig_prev_len) == 0);
   /* Entry 2 is valid Gain Map JPEG ending at EOF */
   assert(tiff_off + e2_off + e2_sz == sz);
   assert(buf[tiff_off + e2_off] == 0xff && buf[tiff_off + e2_off + 1] == 0xd8);
   assert(buf[sz - 2] == 0xff && buf[sz - 1] == 0xd9);
  }
  pos += 2u + slen;
 }
 assert(found_mpf == 1 && found_iso == 1 && found_xmp == 1);
 free(buf);
}

/* Minimal synthetic Lossless JPEG SOF3 encoder (predictor 1, 2 or 4 components) for testing compression=7! */
static size_t encode_synth_lj92_tile(const uint16_t *bayer, uint32_t tw, uint32_t th, uint32_t ncomp,
                                     uint8_t *out, size_t cap) {
 /* Use fixed 16-symbol Huffman code: every ssss in 0..15 has fixed 4-bit code = ssss! */
 uint8_t *p = out;
 *p++ = 0xff; *p++ = 0xd8;
 /* DHT table 0: 16 codes of length 4 -> vals 0..15 */
 *p++ = 0xff; *p++ = 0xc4; wr16be(p, 2 + 1 + 16 + 16); p += 2;
 *p++ = 0x00;
 uint8_t bits[16] = {0}; bits[3] = 16; memcpy(p, bits, 16); p += 16;
 for (int i = 0; i < 16; i++) *p++ = (uint8_t)i;
 /* SOF3 */
 uint32_t sw = (ncomp == 1) ? tw : tw / 2;
 uint32_t sh = (ncomp == 4) ? th / 2 : th;
 *p++ = 0xff; *p++ = 0xc3; wr16be(p, (uint16_t)(8 + ncomp * 3)); p += 2;
 *p++ = 14; wr16be(p, (uint16_t)sh); p += 2; wr16be(p, (uint16_t)sw); p += 2; *p++ = (uint8_t)ncomp;
 for (uint32_t c = 0; c < ncomp; c++) { *p++ = (uint8_t)(c + 1); *p++ = 0x11; *p++ = 0; }
 /* SOS */
 *p++ = 0xff; *p++ = 0xda; wr16be(p, (uint16_t)(6 + ncomp * 2)); p += 2;
 *p++ = (uint8_t)ncomp;
 for (uint32_t c = 0; c < ncomp; c++) { *p++ = (uint8_t)(c + 1); *p++ = 0x00; }
 *p++ = 1; *p++ = 0; *p++ = 0; /* predictor = 1 */

 uint32_t bbuf = 0; int bcnt = 0;
 int32_t row_first[4] = { 1 << 13, 1 << 13, 1 << 13, 1 << 13 };
 for (uint32_t y = 0; y < sh; y++) {
  int32_t cur[4]; for (uint32_t c = 0; c < ncomp; c++) cur[c] = row_first[c];
  for (uint32_t x = 0; x < sw; x++) {
   for (uint32_t c = 0; c < ncomp; c++) {
    uint16_t v = (ncomp == 1) ? bayer[y * tw + x] :
                 (ncomp == 2) ? bayer[y * tw + x * 2 + c] :
                                bayer[(y * 2 + (c >> 1)) * tw + (x * 2 + (c & 1))];
    int32_t diff = (int32_t)v - cur[c];
    cur[c] = v;
    if (x == 0) row_first[c] = v;
    int a = diff < 0 ? -diff : diff, s = 0;
    while (a) { a >>= 1; s++; }
    assert(s <= 15);
    /* Write 4-bit Huffman code = s */
    bbuf = (bbuf << 4) | (uint32_t)s; bcnt += 4;
    if (s) {
     uint32_t extra = (uint32_t)(diff < 0 ? (diff + (1 << s) - 1) : diff);
     bbuf = (bbuf << s) | (extra & ((1u << s) - 1u)); bcnt += s;
    }
    while (bcnt >= 8) {
     bcnt -= 8;
     uint8_t b = (uint8_t)(bbuf >> bcnt);
     assert((size_t)(p - out) + 4 < cap);
     *p++ = b; if (b == 0xff) *p++ = 0x00;
    }
   }
  }
 }
 if (bcnt > 0) {
  uint8_t b = (uint8_t)((bbuf << (8 - bcnt)) | ((1u << (8 - bcnt)) - 1u));
  *p++ = b; if (b == 0xff) *p++ = 0x00;
 }
 *p++ = 0xff; *p++ = 0xd9;
 return (size_t)(p - out);
}

/* Write a synthetic uncompressed (comp=1) or tiled lossless LJ92 (comp=7) ARW + matching 16:9 SDR JPG */
static void test_synth_formats(const char *dir) {
 const uint32_t rw = 512, rh = 384; /* padded multiple of 128x128 tile; active 480x320 (3:2); JPG 16:9 480x270! */
 const uint32_t crop_w = 480, crop_h = 320;
 uint16_t *bayer = (uint16_t *)calloc(rw * rh, sizeof(uint16_t)); assert(bayer);
 /* Create a scene with midtone gradient + bright +2.5 stop HDR sun hotspot in center */
 for (uint32_t y = 0; y < rh; y++) {
  for (uint32_t x = 0; x < rw; x++) {
   float fx = (float)x / (float)crop_w, fy = (float)y / (float)crop_h;
   float dx = fx - 0.5f, dy = fy - 0.5f;
   float d2 = dx * dx + dy * dy;
   /* Midtone background 0.10..0.35 linear, sun disk rises up to 4.5x SDR white! */
   float lum = 0.08f + 0.25f * fx * (1.0f - 0.3f * fy);
   if (d2 < 0.04f) lum += 4.2f * expf(-d2 / 0.018f);
   /* Map into 14-bit sensor: SDR white ~ 3600 above black=512, sun up to 15800 */
   float raw_lin = lum * 3600.0f;
   uint32_t sample = 512u + (uint32_t)(raw_lin < 0 ? 0 : raw_lin);
   if (sample > 16383u) sample = 16383u;
   bayer[y * rw + x] = (uint16_t)sample;
  }
 }

 /* Build a simple 16:9 baseline SDR JPG (480x270, center-cropped from 480x320, clamped at 1.0 SDR white)
  * by encoding grayscale baseline JPEG via minimal helper -> wait: test with real 4:2:0 or grayscale baseline! */
 char jpg_path[512]; snprintf(jpg_path, sizeof(jpg_path), "%s/synth_16x9.jpg", dir);
 {
  /* Build a valid 480x270 1-comp baseline JPEG using simple DC-quantized blocks (Q=1) */
  uint32_t jw = 480, jh = 272; /* 60x34 blocks, 16:9 crop from 480x320 (y0=24..296) */
  FILE *fj = fopen(jpg_path, "wb"); assert(fj);
  uint8_t soi[] = {0xff, 0xd8}; fwrite(soi, 1, 2, fj);
  /* DQT all 1s */
  uint8_t dqt[69] = {0xff, 0xdb, 0, 67, 0}; memset(dqt + 5, 1, 64); fwrite(dqt, 1, 69, fj);
  /* SOF0 480x272, 3 comp YCbCr 4:4:4 (Apple ImageIO requires RGB/YCbCr primary for ISOGainMap!) */
  uint8_t sof[19] = {0xff, 0xc0, 0, 17, 8, (uint8_t)(jh>>8), (uint8_t)jh, (uint8_t)(jw>>8), (uint8_t)jw, 3,
                     1, 0x11, 0,  2, 0x11, 0,  3, 0x11, 0};
  fwrite(sof, 1, 19, fj);
  /* DHT DC0 (codes 0..11 of len 4) & AC0 (EOB=0x00 is 1-bit '0') */
  uint8_t dhd[33] = {0xff, 0xc4, 0, 31, 0x00};
  dhd[5 + 3] = 12; for (int i = 0; i < 12; i++) dhd[21 + i] = (uint8_t)i;
  fwrite(dhd, 1, 33, fj);
  uint8_t ahd[22] = {0xff, 0xc4, 0, 20, 0x10};
  ahd[5 + 0] = 1; ahd[21] = 0x00;
  fwrite(ahd, 1, 22, fj);
  uint8_t sos[14] = {0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x00, 3, 0x00, 0, 63, 0}; fwrite(sos, 1, 14, fj);

  uint32_t bbuf = 0; int bcnt = 0; int prev_dc = 0;
  for (uint32_t by = 0; by < jh; by += 8) {
   for (uint32_t bx = 0; bx < jw; bx += 8) {
    uint32_t ry = 24u + by + 4u, rx = bx + 4u;
    float lin = (float)(bayer[ry * rw + rx] - 512) / 3600.0f;
    if (lin > 1.0f) lin = 1.0f; /* SDR highlight clip! */
    float srgb = (lin <= 0.0031308f) ? (lin * 12.92f) : (1.055f * powf(lin, 1.0f / 2.4f) - 0.055f);
    int pix = (int)lroundf(srgb * 255.0f);
    int dc = (pix - 128) * 8; /* Q0=1 -> dc = (pix-128)*8 */
    int diff = dc - prev_dc; prev_dc = dc;
    int a = diff < 0 ? -diff : diff, s = 0; while (a) { a >>= 1; s++; }
    bbuf = (bbuf << 4) | (uint32_t)s; bcnt += 4;
    if (s) {
     uint32_t ex = (uint32_t)(diff < 0 ? (diff + (1 << s) - 1) : diff);
     bbuf = (bbuf << s) | (ex & ((1u << s) - 1u)); bcnt += s;
    }
    /* AC EOB for Y (1-bit '0'), then Cb (DC diff=0: 4-bit 0000 + EOB '0'), then Cr (DC diff=0 + EOB '0') */
    bbuf = (bbuf << 11) | 0u; bcnt += 11;
    while (bcnt >= 8) {
     bcnt -= 8; uint8_t b = (uint8_t)(bbuf >> bcnt);
     fputc(b, fj); if (b == 0xff) fputc(0x00, fj);
    }
   }
  }
  if (bcnt > 0) { uint8_t b = (uint8_t)((bbuf << (8 - bcnt)) | ((1u << (8 - bcnt)) - 1u)); fputc(b, fj); if (b == 0xff) fputc(0, fj); }
  uint8_t eoi[] = {0xff, 0xd9}; fwrite(eoi, 1, 2, fj);
  fclose(fj);
 }

 /* Test 3a: Uncompressed 14-bit ARW (compression=1) + 16:9 center-cropped JPG */
 char arw1[512], out1[512];
 snprintf(arw1, sizeof(arw1), "%s/synth_uncomp.arw", dir);
 snprintf(out1, sizeof(out1), "%s/synth_uncomp_uhdr.jpg", dir);
 {
  FILE *fa = fopen(arw1, "wb"); assert(fa);
  uint8_t hdr[256] = {0};
  hdr[0] = 'I'; hdr[1] = 'I'; wr16le(hdr + 2, 42); wr32le(hdr + 4, 8);
  wr16le(hdr + 8, 9);
  uint8_t *e = hdr + 10;
  /* width, height, comp=1, strip_off=256, strip_bytes, white=16383, black@160, wb@168, crop_wh@176 */
  wr16le(e, 0x0100); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, rw); e += 12;
  wr16le(e, 0x0101); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, rh); e += 12;
  wr16le(e, 0x0103); wr16le(e+2, 3); wr32le(e+4, 1); wr16le(e+8, 1); e += 12;
  wr16le(e, 0x0111); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, 256); e += 12;
  wr16le(e, 0x0117); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, rw * rh * 2); e += 12;
  wr16le(e, 0xc61d); wr16le(e+2, 3); wr32le(e+4, 1); wr16le(e+8, 16383); e += 12;
  wr16le(e, 0x7310); wr16le(e+2, 3); wr32le(e+4, 4); wr32le(e+8, 160); e += 12;
  wr16le(e, 0x7313); wr16le(e+2, 3); wr32le(e+4, 4); wr32le(e+8, 168); e += 12;
  wr16le(e, 0x74c8); wr16le(e+2, 4); wr32le(e+4, 2); wr32le(e+8, 176); e += 12;
  for (int k = 0; k < 4; k++) { wr16le(hdr + 160 + k*2, 512); wr16le(hdr + 168 + k*2, 1024); }
  wr32le(hdr + 176, crop_w); wr32le(hdr + 180, crop_h);
  fwrite(hdr, 1, 256, fa);
  for (uint32_t i = 0; i < rw * rh; i++) { uint8_t b[2]; wr16le(b, bayer[i]); fwrite(b, 1, 2, fa); }
  fclose(fa);
 }
 r5_uhdr_stats st = {0};
 assert(r5_uhdr_process(&HOST_IO, arw1, jpg_path, out1, 3000u, &st) == R5_UHDR_OK);
 assert(g_live_bytes == 0);
 printf("[PASS] Uncompressed 14-bit + 16:9 crop: corr=%.3f headroom=%.2f EV boosted=%.1f%% gm=%u B\n",
        st.corr_milli / 1000.0, st.headroom_milli / 1000.0, st.boosted_permille / 10.0, st.gm_bytes);
 assert(st.corr_milli >= 850 && st.headroom_milli >= 1500u);

 /* Test 3b & 3c: Tiled Lossless Compressed LJ92 ARW (compression=7, 128x128 tiles, ncomp=2 and ncomp=4!) */
 for (uint32_t nc = 2; nc <= 4; nc += 2) {
  char arw7[512], out7[512];
  snprintf(arw7, sizeof(arw7), "%s/synth_lj92_c%u.arw", dir, nc);
  snprintf(out7, sizeof(out7), "%s/synth_lj92_c%u_uhdr.jpg", dir, nc);
  const uint32_t tw = 128, th = 128, tx = rw / tw, ty = rh / th, nt = tx * ty;
  uint32_t toffs[64], tcnts[64];
  uint8_t *blobs[64];
  uint16_t *tpx = (uint16_t *)malloc(tw * th * sizeof(uint16_t));
  uint32_t data_off = 512u;
  for (uint32_t j = 0; j < ty; j++) {
   for (uint32_t i = 0; i < tx; i++) {
    for (uint32_t ly = 0; ly < th; ly++)
     memcpy(tpx + ly * tw, bayer + (j * th + ly) * rw + i * tw, tw * sizeof(uint16_t));
    uint32_t idx = j * tx + i;
    blobs[idx] = (uint8_t *)malloc(tw * th * 4);
    size_t nb = encode_synth_lj92_tile(tpx, tw, th, nc, blobs[idx], tw * th * 4);
    toffs[idx] = data_off; tcnts[idx] = (uint32_t)nb; data_off += (uint32_t)nb;
   }
  }
  free(tpx);
  FILE *fa = fopen(arw7, "wb"); assert(fa);
  uint8_t hdr[512] = {0};
  hdr[0] = 'I'; hdr[1] = 'I'; wr16le(hdr + 2, 42); wr32le(hdr + 4, 8);
  wr16le(hdr + 8, 11);
  uint8_t *e = hdr + 10;
  wr16le(e, 0x0100); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, rw); e += 12;
  wr16le(e, 0x0101); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, rh); e += 12;
  wr16le(e, 0x0103); wr16le(e+2, 3); wr32le(e+4, 1); wr16le(e+8, 7); e += 12;
  wr16le(e, 0x0142); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, tw); e += 12;
  wr16le(e, 0x0143); wr16le(e+2, 4); wr32le(e+4, 1); wr32le(e+8, th); e += 12;
  wr16le(e, 0x0144); wr16le(e+2, 4); wr32le(e+4, nt); wr32le(e+8, 224); e += 12;
  wr16le(e, 0x0145); wr16le(e+2, 4); wr32le(e+4, nt); wr32le(e+8, 352); e += 12;
  wr16le(e, 0xc61d); wr16le(e+2, 3); wr32le(e+4, 1); wr16le(e+8, 16383); e += 12;
  wr16le(e, 0x7310); wr16le(e+2, 3); wr32le(e+4, 4); wr32le(e+8, 160); e += 12;
  wr16le(e, 0x7313); wr16le(e+2, 3); wr32le(e+4, 4); wr32le(e+8, 168); e += 12;
  wr16le(e, 0x74c8); wr16le(e+2, 4); wr32le(e+4, 2); wr32le(e+8, 176); e += 12;
  for (int k = 0; k < 4; k++) { wr16le(hdr + 160 + k*2, 512); wr16le(hdr + 168 + k*2, 1024); }
  wr32le(hdr + 176, crop_w); wr32le(hdr + 180, crop_h);
  for (uint32_t i = 0; i < nt; i++) { wr32le(hdr + 224 + i*4, toffs[i]); wr32le(hdr + 352 + i*4, tcnts[i]); }
  fwrite(hdr, 1, 512, fa);
  for (uint32_t i = 0; i < nt; i++) { fwrite(blobs[i], 1, tcnts[i], fa); free(blobs[i]); }
  fclose(fa);

  memset(&st, 0, sizeof(st));
  int r7 = r5_uhdr_process(&HOST_IO, arw7, jpg_path, out7, 3000u, &st);
  if (r7 != R5_UHDR_OK) fprintf(stderr, "LJ92 failed: r7=%d nc=%u corr=%d\n", r7, nc, st.corr_milli);
  assert(r7 == R5_UHDR_OK);
  assert(g_live_bytes == 0);
  printf("[PASS] Lossless Tiled LJ92 (SOF3 ncomp=%u): corr=%.3f headroom=%.2f EV boosted=%.1f%% gm=%u B\n",
         nc, st.corr_milli / 1000.0, st.headroom_milli / 1000.0, st.boosted_permille / 10.0, st.gm_bytes);
  assert(st.corr_milli >= 850 && st.headroom_milli >= 1500u);
 }
 free(bayer);
}

int main(void) {
 const char *arw = getenv("R5_SAMPLE_ARW");
 const char *jpg = getenv("R5_SAMPLE_JPG");
 const char *dir = getenv("R5_TEST_DIR");
 if (!dir || !*dir) dir = "/tmp/r5_uhdr_test";
 (void)mkdir(dir, 0755);

 r5_uhdr_stats st = {0};
 int rc = 0;
 char skip_out[512]; snprintf(skip_out, sizeof(skip_out), "%s/should_not_write.jpg", dir);

 if (arw && *arw && jpg && *jpg) {
  /* Test 1: Real 61MP A7R V ARW2 + 61MP SDR JPG (no existing MPF) */
  char out_plain[512]; snprintf(out_plain, sizeof(out_plain), "%s/out_freestanding_61mp.jpg", dir);
  g_peak_bytes = 0; g_live_bytes = 0;
  memset(&st, 0, sizeof(st));
  double t0 = now_ms();
  rc = r5_uhdr_process(&HOST_IO, arw, jpg, out_plain, 2000u, &st);
  double dt = now_ms() - t0;
  assert(rc == R5_UHDR_OK && g_live_bytes == 0);
  printf("[PASS] Test 1 (61MP real A7R V ARW2+JPG): %.1f ms, peak_ram=%.2f MiB, gm=%ux%u (%u B), corr=%.3f, headroom=%.2f EV, out=%u B\n",
         dt, g_peak_bytes / (1024.0 * 1024.0), st.gm_w, st.gm_h, st.gm_bytes,
         st.corr_milli / 1000.0, st.headroom_milli / 1000.0, st.out_bytes);
  assert(g_peak_bytes < 4u * 1024u * 1024u);
  assert(st.corr_milli >= 900 && st.had_mpf == 0u);

  /* Test 2: Real 61MP Sony JPG WITH existing APP2 MPF + 480KB 1616x1080 Preview -> 3-entry MPF! */
  char sony_in[512], sony_out[512];
  snprintf(sony_in, sizeof(sony_in), "%s/sony_with_mpf.jpg", dir);
  snprintf(sony_out, sizeof(sony_out), "%s/out_sony_3entry_mpf.jpg", dir);
  uint8_t *orig_prev = NULL; size_t orig_prev_len = 0;
  make_sony_mpf_jpg(jpg, arw, sony_in, &orig_prev, &orig_prev_len);
  g_peak_bytes = 0; g_live_bytes = 0;
  memset(&st, 0, sizeof(st));
  rc = r5_uhdr_process(&HOST_IO, arw, sony_in, sony_out, 2000u, &st);
  assert(rc == R5_UHDR_OK && g_live_bytes == 0 && st.had_mpf == 1u);
  verify_3entry_mpf(sony_out, orig_prev, orig_prev_len);
  free(orig_prev);
  printf("[PASS] Test 2 (Sony 3-entry MPF + 1616x1080 preview preserved byte-for-byte!): gm=%u B, out=%u B\n",
         st.gm_bytes, st.out_bytes);

  /* Test 2b: Idempotent skip when already Ultra HDR */
  rc = r5_uhdr_process(&HOST_IO, arw, sony_out, skip_out, 2000u, &st);
  assert(rc == R5_UHDR_ALREADY_HDR && g_live_bytes == 0);
  printf("[PASS] Test 2b (Idempotent ALREADY_HDR skip verified)\n");
 } else {
  printf("[SKIP] Optional real-photo Tests 1/2/2b (set R5_SAMPLE_ARW & R5_SAMPLE_JPG to run)\n");
 }

 /* Test 3: Synthetic Uncompressed 14-bit + Tiled Lossless LJ92 (2-comp & 4-comp) + 16:9 crop */
 test_synth_formats(dir);

 /* Test 4: Mid-stream cancellation (power-off) leaves zero leaks */
 char synth_arw[512], synth_jpg[512];
 snprintf(synth_arw, sizeof(synth_arw), "%s/synth_uncomp.arw", dir);
 snprintf(synth_jpg, sizeof(synth_jpg), "%s/synth_16x9.jpg", dir);
 g_reads = 0; g_cancel_after_reads = 20;
 rc = r5_uhdr_process(&HOST_IO, (arw && *arw) ? arw : synth_arw, (jpg && *jpg) ? jpg : synth_jpg, skip_out, 2000u, &st);
 g_cancel_after_reads = 0;
 assert(rc == R5_UHDR_CANCELED && g_live_bytes == 0);
 printf("[PASS] Test 4 (Mid-stream cancellation clean exit, 0 leaked bytes)\n");

 /* Test 5: DCF parsers (incl. AdobeRGB _DSC + ignoring .TMP) & CRC32 eMMC config codec */
 uint32_t dnum = 0, fnum = 0, mode = 99;
 assert(r5_uhdr_parse_dcf_dir("101MSDCF", &dnum) == 1 && dnum == 101u);
 assert(r5_uhdr_parse_dcf_dir("999SONY1", &dnum) == 1 && dnum == 999u);
 assert(r5_uhdr_parse_dcf_dir("099MSDCF", &dnum) == 0);
 assert(r5_uhdr_parse_dcf_dir("UHDR", &dnum) == 0);
 assert(r5_uhdr_parse_dcf_jpg("DSC00850.JPG", &fnum) == 1 && fnum == 850u);
 assert(r5_uhdr_parse_dcf_jpg("_DSC0999.jpg", &fnum) == 1 && fnum == 999u);
 assert(r5_uhdr_parse_dcf_jpg("UHDRTMP0.TMP", &fnum) == 0);
 assert(r5_uhdr_parse_dcf_jpg("DSC00850.ARW", &fnum) == 0);
 uint8_t cfg[16];
 for (uint32_t m = 0; m < 5u; m++) {
  r5_uhdr_encode_cfg(m, cfg);
  assert(r5_uhdr_decode_cfg(cfg, &mode) == 0 && mode == m);
 }
 cfg[8] ^= 1u;
 assert(r5_uhdr_decode_cfg(cfg, &mode) == -1); /* CRC mismatch rejected */
 printf("[PASS] Test 5 (DCF naming + AdobeRGB + eMMC CRC32 config verified)\n");

 /* Test 6: Playback UHDR Badge (model_t 0x47a0, tag=0/1, native HLG preservation, v2 persistence) */
 {
  r5_uhdr_badge_reset();
  r5_uhdr_badge_add(101u, 863u);
  r5_uhdr_badge_add(0u, 900u); /* Wildcard from /UHDR/ boot scan */
  assert(r5_uhdr_badge_lookup(101u, 863u) == 1);
  assert(r5_uhdr_badge_lookup(102u, 863u) == 0);
  assert(r5_uhdr_badge_lookup(101u, 900u) == 1);
  assert(r5_uhdr_badge_lookup(102u, 900u) == 1);

  uint8_t *model = (uint8_t *)calloc(1, 0x47a0u);
  assert(model);
  /* tag=0: primary StillContentInfo at +0 */
  model[0xf2] = 1; /* has JPG */
  memcpy(model + 0xfb, "101MSDCF", 9);
  memcpy(model + 0x104, "DSC00863.JPG", 13);
  assert(r5_uhdr_playback_badge_id(model) == R5_UHDR_BADGE_ICON_ID);

  /* Native HLG flag must NEVER be overridden! */
  model[0x51] = 1;
  assert(r5_uhdr_playback_badge_id(model) == 0u);
  model[0x51] = 0;

  /* HEIF/RAW-only (no JPG) must NOT match */
  model[0xf2] = 0;
  assert(r5_uhdr_playback_badge_id(model) == 0u);
  model[0xf2] = 1;

  /* Unmatched photo returns 0 */
  memcpy(model + 0x104, "DSC00864.JPG", 13);
  assert(r5_uhdr_playback_badge_id(model) == 0u);

  /* Wildcard /UHDR/ match works on AdobeRGB stem too */
  memcpy(model + 0x104, "_DSC0900", 9);
  assert(r5_uhdr_playback_badge_id(model) == R5_UHDR_BADGE_ICON_ID);

  /* tag=1: secondary StillContentInfo at +0x23e0 */
  memset(model, 0, 0x47a0u);
  wr32le(model + 0x23c0u, 1u);
  model[0x23e0u + 0xf2u] = 1;
  memcpy(model + 0x23e0u + 0xfbu, "101", 4);
  memcpy(model + 0x23e0u + 0x104u, "DSC00863", 9);
  assert(r5_uhdr_playback_badge_id(model) == R5_UHDR_BADGE_ICON_ID);
  model[0x23e0u + 0x51u] = 1;
  assert(r5_uhdr_playback_badge_id(model) == 0u);
  free(model);

  /* v2 config encode/decode + CRC32 verification */
  uint32_t exp_keys[256], dec_keys[256], dec_cnt = 0;
  uint32_t exp_cnt = r5_uhdr_badge_export(exp_keys);
  assert(exp_cnt == 1u && exp_keys[0] == ((101u << 16) | 863u));
  uint8_t cfg2[1044];
  r5_uhdr_encode_cfg_v2(3u, exp_keys, exp_cnt, cfg2);
  assert(r5_uhdr_decode_cfg_v2(cfg2, &mode, dec_keys, &dec_cnt) == 0);
  assert(mode == 3u && dec_cnt == 1u && dec_keys[0] == ((101u << 16) | 863u));
  cfg2[20] ^= 1u;
  assert(r5_uhdr_decode_cfg_v2(cfg2, &mode, dec_keys, &dec_cnt) == -1);
  printf("[PASS] Test 6 (Playback UHDR badge + tag0/tag1 + HLG preservation + v2 eMMC config verified)\n");
 }

 printf("ALL FREESTANDING ULTRA HDR ENGINE TESTS PASS!\n");
 return 0;
}
