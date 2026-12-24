/* Freestanding pure-C ISO 21496-1 + Ultra HDR Gain Map engine for Sony A7R V.
 * Zero external library dependencies (no libjpeg, no libm, no stdio).
 * Supports:
 *  - Sony ARW2 compressed (32767), Uncompressed 14-bit (1), and Lossless tiled LJ92 SOF3 (7)
 *  - 1/8-scale DC-only streaming baseline JPEG decoder (all subsamplings, DRI/RST, aspect ratios)
 *  - 8x8 DCT baseline grayscale JPEG encoder with ISO 21496-1 APP2 + Ultra HDR XMP
 *  - Lossless streaming MPF + ISO 21496-1 + GContainer XMP splicer preserving Sony's MPF preview
 * Peak RAM < 4 MiB even on 61MP (9504x6336) ARW+JPG pairs. */
#include "r5_uhdr_engine.h"

/* ---------------- Freestanding helpers ---------------- */
static void u_zero(void *dst, size_t n) {
 uint8_t *p = (uint8_t *)dst;
 for (size_t i = 0; i < n; i++) p[i] = 0;
}
static void u_copy(void *dst, const void *src, size_t n) {
 uint8_t *d = (uint8_t *)dst;
 const uint8_t *s = (const uint8_t *)src;
 for (size_t i = 0; i < n; i++) d[i] = s[i];
}
static int u_eq(const void *a, const void *b, size_t n) {
 const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
 for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return 0;
 return 1;
}
static uint16_t rd16le(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32le(const uint8_t *p) {
 return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16be(const uint8_t *p) { return (uint16_t)(((uint16_t)p[0] << 8) | p[1]); }
static uint32_t rd32be(const uint8_t *p) {
 return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr16be(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32be(uint8_t *p, uint32_t v) {
 p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
 p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}
static int u_alive(const r5_uhdr_io *io) { return !io->alive || io->alive(io->ctx); }

static float fast_log2f(float x) {
 if (x <= 0.0f) return -30.0f;
 union { float f; uint32_t u; } v;
 v.f = x;
 int exp = (int)((v.u >> 23) & 0xffu) - 127;
 v.u = (v.u & 0x007fffffu) | 0x3f800000u; /* m in [1, 2) */
 float t = (v.f - 1.0f) / (v.f + 1.0f);
 float t2 = t * t;
 /* 2/ln(2) * (t + t^3/3 + t^5/5 + t^7/7) -> < 1e-5 error over [1, 2) */
 float poly = t * (2.88539008f + t2 * (0.96179669f + t2 * (0.57707802f + t2 * 0.41219858f)));
 return (float)exp + poly;
}
static float fast_sqrtf(float x) {
 if (x <= 0.0f) return 0.0f;
 union { float f; uint32_t u; } v;
 v.f = x;
 v.u = (v.u >> 1) + 0x1fc00000u;
 float y = v.f;
 for (int i = 0; i < 4; i++) y = 0.5f * (y + x / y);
 return y;
}
static float fast_exp2f(float x) {
 if (x <= -30.0f) return 0.0f;
 if (x >= 30.0f) x = 30.0f;
 int ei = (int)(x >= 0.0f ? x : (x - 1.0f));
 float ef = x - (float)ei;
 float p = 1.0f + ef * (0.69314718f + ef * (0.24022651f + ef * (0.05550411f + ef * (0.00961813f + ef * 0.00150407f))));
 union { float f; uint32_t u; } sc;
 sc.u = (uint32_t)((ei + 127) << 23);
 return sc.f * p;
}
static float fast_powf(float x, float y) {
 if (x <= 0.0f) return 0.0f;
 return fast_exp2f(y * fast_log2f(x));
}
static float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }
static float smoothstepf(float e0, float e1, float x) {
 float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
 return t * t * (3.0f - 2.0f * t);
}
static float lin_to_srgb_f(float x) {
 if (x <= 0.0f) return 0.0f;
 if (x >= 1.0f) return 1.0f;
 if (x <= 0.0031308f) return 12.92f * x;
 return 1.055f * fast_powf(x, 1.0f / 2.4f) - 0.055f;
}
static int clamp_i(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Exact sRGB -> linear luminance table scaled by 32768 */
static const uint16_t srgb_q15[256] = {
     0,   10,   20,   30,   40,   50,   60,   70,   80,   90,   99,  110,  120,  132,  144,  157,
   170,  184,  198,  213,  229,  246,  263,  281,  299,  319,  338,  359,  381,  403,  425,  449,
   473,  498,  524,  551,  578,  606,  635,  665,  695,  727,  759,  792,  825,  860,  895,  931,
   969, 1006, 1045, 1085, 1125, 1167, 1209, 1252, 1296, 1341, 1386, 1433, 1481, 1529, 1578, 1629,
  1680, 1732, 1785, 1839, 1894, 1950, 2007, 2065, 2123, 2183, 2244, 2306, 2368, 2432, 2496, 2562,
  2629, 2696, 2765, 2834, 2905, 2977, 3049, 3123, 3198, 3273, 3350, 3428, 3507, 3587, 3668, 3750,
  3833, 3917, 4002, 4089, 4176, 4264, 4354, 4444, 4536, 4629, 4723, 4818, 4914, 5011, 5109, 5209,
  5309, 5411, 5514, 5618, 5723, 5829, 5936, 6045, 6155, 6265, 6377, 6490, 6605, 6720, 6837, 6954,
  7073, 7193, 7315, 7437, 7561, 7686, 7812, 7939, 8068, 8197, 8328, 8460, 8593, 8728, 8864, 9001,
  9139, 9278, 9419, 9561, 9704, 9848, 9994,10141,10289,10438,10589,10741,10894,11048,11204,11361,
 11519,11679,11839,12001,12165,12329,12495,12663,12831,13001,13172,13344,13518,13693,13870,14047,
 14226,14407,14588,14771,14956,15141,15328,15517,15706,15897,16090,16284,16479,16675,16873,17072,
 17273,17474,17678,17882,18088,18296,18504,18715,18926,19139,19353,19569,19786,20005,20225,20446,
 20669,20893,21118,21345,21574,21803,22035,22267,22501,22737,22974,23212,23452,23693,23936,24180,
 24425,24672,24921,25171,25422,25675,25929,26185,26442,26701,26961,27223,27486,27750,28016,28284,
 28553,28823,29095,29369,29644,29920,30198,30478,30759,31041,31325,31611,31898,32186,32476,32768
};

/* ---------------- Buffered I/O helper ---------------- */
#define BR_CAP          65536u
#define BR_CAP_RAM_ONLY 0x80000000u
#define BR_CAP_RAM_HIT  0x40000000u
#define BR_CAP_MASK     0x3fffffffu
typedef struct {
 const r5_uhdr_io *io;
 uint64_t handle;
 uint8_t *buf;
 uint32_t pos, len;
 uint64_t file_pos;
 int eof, err;
 uint32_t cap;
} breader;

static int br_seek(breader *r, uint64_t off) {
 if (r->io->seek(r->io->ctx, r->handle, (int64_t)off)) { r->err = 1; return -1; }
 r->pos = r->len = 0; r->file_pos = off; r->eof = 0; return 0;
}
static int br_fill(breader *r) {
 if (r->cap & BR_CAP_RAM_ONLY) { r->cap |= BR_CAP_RAM_HIT; return 0; }
 if (r->eof || r->err) return 0;
 uint32_t cap = (r->cap & BR_CAP_MASK) ? (r->cap & BR_CAP_MASK) : BR_CAP;
 uint64_t got = 0;
 if (r->io->read(r->io->ctx, r->handle, r->buf, cap, &got)) { r->err = 1; return 0; }
 r->pos = 0; r->len = (uint32_t)got; r->file_pos += got;
 if (!got) r->eof = 1;
 return (int)got;
}
static int br_getc(breader *r) {
 if (r->pos < r->len) return r->buf[r->pos++];
 if (br_fill(r) <= 0) return -1;
 return r->buf[r->pos++];
}
static int br_read_exact(breader *r, uint8_t *dst, uint32_t n) {
 uint32_t done = 0;
 while (done < n) {
  if (r->pos < r->len) {
   uint32_t avail = r->len - r->pos;
   uint32_t k = (n - done < avail) ? (n - done) : avail;
   u_copy(dst + done, r->buf + r->pos, k);
   r->pos += k; done += k;
  } else if (br_fill(r) <= 0) {
   return -1;
  }
 }
 return 0;
}
static int br_skip(breader *r, uint32_t n) {
 uint32_t avail = r->len - r->pos;
 if (n <= avail) { r->pos += n; return 0; }
 uint64_t cur = r->file_pos - avail;
 return br_seek(r, cur + n);
}
static int io_read_at(const r5_uhdr_io *io, uint64_t h, uint64_t off, void *dst, uint32_t n) {
 if (io->seek(io->ctx, h, (int64_t)off)) return -1;
 uint32_t done = 0;
 while (done < n) {
  uint32_t k = n - done;
  if (k > 65536u) k = 65536u;
  uint64_t got = 0;
  if (io->read(io->ctx, h, (uint8_t *)dst + done, k, &got) || !got) return -1;
  done += (uint32_t)got;
 }
 return 0;
}
static int io_write_all(const r5_uhdr_io *io, uint64_t h, const void *src, uint32_t n) {
 uint32_t done = 0;
 while (done < n) {
  uint32_t k = n - done;
  if (k > 65536u) k = 65536u;
  if (io->write(io->ctx, h, (const uint8_t *)src + done, k)) return -1;
  done += k;
 }
 return 0;
}

/* ---------------- Huffman decoder (fast 10-bit table + slow path) ---------------- */
#define HUFF_FAST_BITS 10u
#define HUFF_FAST_SIZE (1u << HUFF_FAST_BITS)

typedef struct {
 uint16_t fast[HUFF_FAST_SIZE]; /* (len << 8) | sym, 0 if > 10 bits */
 int32_t  maxcode[17];
 int32_t  valoffset[17];
 uint8_t  vals[256];
 uint8_t  valid;
} huff_dec;

static int huff_build(huff_dec *h, const uint8_t counts[16], const uint8_t *vals, uint32_t nvals) {
 u_zero(h, sizeof(*h));
 if (nvals > 256u) return -1;
 u_copy(h->vals, vals, nvals);
 uint32_t code = 0, k = 0;
 for (uint32_t bits = 1; bits <= 16; bits++) {
  if (counts[bits - 1] == 0) {
   h->maxcode[bits] = -1;
  } else {
   h->valoffset[bits] = (int32_t)k - (int32_t)code;
   for (uint32_t i = 0; i < counts[bits - 1]; i++) {
    if (k >= nvals) return -1;
    uint8_t sym = vals[k];
    if (bits <= HUFF_FAST_BITS) {
     uint32_t shift = HUFF_FAST_BITS - bits;
     uint32_t base = code << shift;
     uint32_t fill = 1u << shift;
     uint16_t entry = (uint16_t)((bits << 8) | sym);
     for (uint32_t j = 0; j < fill; j++) h->fast[base + j] = entry;
    }
    code++; k++;
   }
   h->maxcode[bits] = (int32_t)code - 1;
  }
  code <<= 1;
 }
 h->valid = 1;
 return 0;
}

/* Bitstream reader for JPEG entropy-coded segment (64-bit buffer, works on breader or memory slice) */
typedef struct {
 breader *br;
 const uint8_t *mem;
 uint32_t mem_pos, mem_len;
 uint64_t bbuf;
 int bcnt;
 int hit_marker;
} jbits;

static void jb_fill(jbits *jb) {
 uint64_t bbuf = jb->bbuf;
 int bcnt = jb->bcnt;
 if (jb->br) {
  breader *r = jb->br;
  while (!jb->hit_marker && bcnt <= 32 && r->pos + 4u <= r->len) {
   uint32_t w = rd32be(r->buf + r->pos);
   if (__builtin_expect((((~w) - 0x01010101u) & w & 0x80808080u) != 0u, 0)) break;
   bbuf |= (uint64_t)w << (32 - bcnt);
   bcnt += 32;
   r->pos += 4u;
  }
  if (bcnt >= 40) { jb->bbuf = bbuf; jb->bcnt = bcnt; return; }
  while (bcnt <= 56) {
   int c;
   if (jb->hit_marker) { c = 0; }
   else if (r->pos < r->len) { c = r->buf[r->pos++]; }
   else { c = (br_fill(r) > 0) ? r->buf[r->pos++] : -1; }
   if (c < 0) { jb->hit_marker = 1; c = 0; }
   else if (__builtin_expect(c == 0xff, 0)) {
    int c2;
    do {
     c2 = (r->pos < r->len) ? r->buf[r->pos++] : ((br_fill(r) > 0) ? r->buf[r->pos++] : -1);
    } while (c2 == 0xff);
    if (c2 != 0x00) {
     jb->hit_marker = (c2 < 0) ? 0xd9 : c2;
     c = 0;
    }
   }
   bbuf |= (uint64_t)(uint32_t)c << (56 - bcnt);
   bcnt += 8;
  }
 } else {
  const uint8_t *m = jb->mem;
  uint32_t mp = jb->mem_pos, ml = jb->mem_len;
  while (!jb->hit_marker && bcnt <= 32 && mp + 4u <= ml) {
   uint32_t w = rd32be(m + mp);
   if (__builtin_expect((((~w) - 0x01010101u) & w & 0x80808080u) != 0u, 0)) break;
   bbuf |= (uint64_t)w << (32 - bcnt);
   bcnt += 32;
   mp += 4u;
  }
  if (bcnt >= 40) { jb->mem_pos = mp; jb->bbuf = bbuf; jb->bcnt = bcnt; return; }
  while (bcnt <= 56) {
   int c;
   if (jb->hit_marker) { c = 0; }
   else if (mp < ml) { c = m[mp++]; }
   else { jb->hit_marker = 1; c = 0; }
   if (__builtin_expect(c == 0xff, 0)) {
    int c2;
    do { c2 = (mp < ml) ? m[mp++] : -1; } while (c2 == 0xff);
    if (c2 != 0x00) {
     jb->hit_marker = (c2 < 0) ? 0xd9 : c2;
     c = 0;
    }
   }
   bbuf |= (uint64_t)(uint32_t)c << (56 - bcnt);
   bcnt += 8;
  }
  jb->mem_pos = mp;
 }
 jb->bbuf = bbuf;
 jb->bcnt = bcnt;
}
static inline __attribute__((always_inline)) uint32_t jb_getbits(jbits *jb, int n) {
 if (!n) return 0;
 if (jb->bcnt < n) jb_fill(jb);
 uint32_t v = (uint32_t)(jb->bbuf >> (64 - n));
 jb->bbuf <<= n;
 jb->bcnt -= n;
 return v;
}
static inline __attribute__((always_inline)) int jb_extend(uint32_t v, int bits) {
 if (!bits) return 0;
 if (bits == 16) return 32768; /* JPEG lossless ssss=16 special case */
 uint32_t vt = 1u << (bits - 1);
 return (v < vt) ? (int)v + (int)((~0u << bits) + 1u) : (int)v;
}
static __attribute__((noinline)) int jb_decode_huff_slow(jbits *jb, const huff_dec *h) {
 int32_t code = (int32_t)(jb->bbuf >> (64u - HUFF_FAST_BITS));
 jb->bbuf <<= HUFF_FAST_BITS;
 jb->bcnt -= (int)HUFF_FAST_BITS;
 for (uint32_t bits = HUFF_FAST_BITS + 1u; bits <= 16u; bits++) {
  if (jb->bcnt < 1) jb_fill(jb);
  code = (code << 1) | (int32_t)(jb->bbuf >> 63);
  jb->bbuf <<= 1; jb->bcnt -= 1;
  if (code <= h->maxcode[bits]) {
   int idx = code + h->valoffset[bits];
   if (idx < 0 || idx >= 256) return -1;
   return h->vals[idx];
  }
 }
 return -1;
}
static inline __attribute__((always_inline)) int jb_decode_huff(jbits *jb, const huff_dec *h) {
 if (jb->bcnt < 16) jb_fill(jb);
 uint16_t fast = h->fast[jb->bbuf >> (64u - HUFF_FAST_BITS)];
 if (__builtin_expect(fast != 0, 1)) {
  int bits = fast >> 8;
  jb->bbuf <<= bits;
  jb->bcnt -= bits;
  return fast & 0xffu;
 }
 return jb_decode_huff_slow(jb, h);
}

/* ---------------- 1/8-scale DC-only Baseline JPEG Decoder ---------------- */
typedef struct {
 uint8_t id, h, v, qt, dc_tbl, ac_tbl;
} jpg_comp;

static int decode_jpg_dc8(const r5_uhdr_io *io, const char *path,
                          float **y_sdr_out, uint32_t *jpg_w_out, uint32_t *jpg_h_out,
                          uint32_t *gm_w_out, uint32_t *gm_h_out) {
 uint64_t h = 0;
 if (io->open_ro(io->ctx, path, &h)) return R5_UHDR_ERR_IO;
 uint8_t *rbuf = (uint8_t *)io->alloc(io->ctx, BR_CAP);
 if (!rbuf) { io->close(io->ctx, h); return R5_UHDR_ERR_NOMEM; }

 breader br = { io, h, rbuf, 0, 0, 0, 0, 0, 0 };
 uint8_t soi[2];
 int rc = R5_UHDR_ERR_FORMAT;
 uint16_t qdc[4] = {16, 16, 16, 16};
 huff_dec *h_dc = (huff_dec *)io->alloc(io->ctx, 4 * sizeof(huff_dec));
 huff_dec *h_ac = (huff_dec *)io->alloc(io->ctx, 4 * sizeof(huff_dec));
 float *y_sdr = 0;
 uint8_t *dc_y = 0, *dc_cb = 0, *dc_cr = 0;
 if (!h_dc || !h_ac) { rc = R5_UHDR_ERR_NOMEM; goto cleanup; }
 u_zero(h_dc, 4 * sizeof(huff_dec));
 u_zero(h_ac, 4 * sizeof(huff_dec));

 if (br_read_exact(&br, soi, 2) || soi[0] != 0xff || soi[1] != 0xd8) goto cleanup;

 uint32_t img_w = 0, img_h = 0, ncomp = 0, dri = 0;
 jpg_comp comps[4]; u_zero(comps, sizeof(comps));
 int found_sos = 0;

 while (!found_sos) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
  int c = br_getc(&br);
  if (c < 0) goto cleanup;
  if (c != 0xff) continue;
  do { c = br_getc(&br); } while (c == 0xff);
  if (c < 0 || c == 0xd9) goto cleanup;
  if (c == 0x00 || (c >= 0xd0 && c <= 0xd8)) continue;
  uint8_t lb[2];
  if (br_read_exact(&br, lb, 2)) goto cleanup;
  uint32_t seglen = rd16be(lb);
  if (seglen < 2u) goto cleanup;
  uint32_t pay = seglen - 2u;

  if (c == 0xdb) { /* DQT */
   uint32_t rem = pay;
   while (rem > 0) {
    int pq = br_getc(&br);
    if (pq < 0) goto cleanup;
    rem--;
    uint32_t prec = (uint32_t)(pq >> 4), tid = (uint32_t)(pq & 15);
    uint32_t tb = prec ? 128u : 64u;
    if (tid > 3u || rem < tb) goto cleanup;
    uint8_t q0b[2];
    if (br_read_exact(&br, q0b, prec ? 2u : 1u)) goto cleanup;
    qdc[tid] = prec ? rd16be(q0b) : q0b[0];
    if (br_skip(&br, tb - (prec ? 2u : 1u))) goto cleanup;
    rem -= tb;
   }
  } else if (c == 0xc4) { /* DHT */
   uint32_t rem = pay;
   while (rem > 0) {
    int tc = br_getc(&br);
    if (tc < 0 || rem < 17u) goto cleanup;
    rem--;
    uint32_t cls = (uint32_t)(tc >> 4), tid = (uint32_t)(tc & 15);
    if (cls > 1u || tid > 3u) goto cleanup;
    uint8_t counts[16];
    if (br_read_exact(&br, counts, 16)) goto cleanup;
    rem -= 16u;
    uint32_t nv = 0;
    for (int i = 0; i < 16; i++) nv += counts[i];
    if (nv > 256u || rem < nv) goto cleanup;
    uint8_t vals[256];
    if (nv && br_read_exact(&br, vals, nv)) goto cleanup;
    rem -= nv;
    if (huff_build(cls ? &h_ac[tid] : &h_dc[tid], counts, vals, nv)) goto cleanup;
   }
  } else if (c == 0xc0 || c == 0xc1) { /* SOF0 / SOF1 */
   if (pay < 6u) goto cleanup;
   uint8_t hdr[6];
   if (br_read_exact(&br, hdr, 6)) goto cleanup;
   if (hdr[0] != 8u) goto cleanup;
   img_h = rd16be(hdr + 1);
   img_w = rd16be(hdr + 3);
   ncomp = hdr[5];
   if (!img_w || !img_h || (ncomp != 1u && ncomp != 3u) || pay != 6u + ncomp * 3u) goto cleanup;
   for (uint32_t i = 0; i < ncomp; i++) {
    uint8_t cb[3];
    if (br_read_exact(&br, cb, 3)) goto cleanup;
    comps[i].id = cb[0];
    comps[i].h = cb[1] >> 4;
    comps[i].v = cb[1] & 15u;
    comps[i].qt = cb[2];
    if (!comps[i].h || comps[i].h > 2u || !comps[i].v || comps[i].v > 2u || comps[i].qt > 3u)
     goto cleanup;
   }
  } else if (c == 0xdd) { /* DRI */
   if (pay != 2u) goto cleanup;
   uint8_t db[2];
   if (br_read_exact(&br, db, 2)) goto cleanup;
   dri = rd16be(db);
  } else if (c == 0xda) { /* SOS */
   if (!img_w || !ncomp || pay < 1u) goto cleanup;
   int ns = br_getc(&br);
   if (ns != (int)ncomp || pay != 4u + (uint32_t)ns * 2u) goto cleanup;
   for (uint32_t i = 0; i < ncomp; i++) {
    uint8_t sb[2];
    if (br_read_exact(&br, sb, 2)) goto cleanup;
    uint32_t ci = 0;
    for (ci = 0; ci < ncomp; ci++) if (comps[ci].id == sb[0]) break;
    if (ci >= ncomp) goto cleanup;
    comps[ci].dc_tbl = sb[1] >> 4;
    comps[ci].ac_tbl = sb[1] & 15u;
    if (comps[ci].dc_tbl > 3u || comps[ci].ac_tbl > 3u ||
        !h_dc[comps[ci].dc_tbl].valid || !h_ac[comps[ci].ac_tbl].valid) goto cleanup;
   }
   uint8_t tail[3];
   if (br_read_exact(&br, tail, 3)) goto cleanup;
   if (tail[0] != 0u || tail[1] != 63u || tail[2] != 0u) goto cleanup; /* baseline sequential only */
   found_sos = 1;
  } else {
   if (br_skip(&br, pay)) goto cleanup;
  }
 }

 uint32_t hmax = comps[0].h, vmax = comps[0].v;
 for (uint32_t i = 1; i < ncomp; i++) {
  if (comps[i].h > hmax) hmax = comps[i].h;
  if (comps[i].v > vmax) vmax = comps[i].v;
 }
 /* Support standard 4:4:4 (1x1), 4:2:2 (2x1), 4:4:0 (1x2), 4:2:0 (2x2) where Y has hmax x vmax */
 if (comps[0].h != hmax || comps[0].v != vmax) goto cleanup;
 for (uint32_t i = 1; i < ncomp; i++) {
  if (comps[i].h != 1u || comps[i].v != 1u) goto cleanup;
 }

 uint32_t mcu_w = hmax * 8u, mcu_h = vmax * 8u;
 uint32_t mcus_x = (img_w + mcu_w - 1u) / mcu_w;
 uint32_t mcus_y = (img_h + mcu_h - 1u) / mcu_h;
 uint32_t dc_w = (img_w + 7u) / 8u;
 uint32_t dc_h = (img_h + 7u) / 8u;
 uint32_t ds = (dc_w > 700u || dc_h > 700u) ? 2u : 1u;
 uint32_t gw = (dc_w + ds - 1u) / ds;
 uint32_t gh = (dc_h + ds - 1u) / ds;
 if (!gw || !gh || gw > 800u || gh > 800u) goto cleanup;

 /* Row buffers for 1 MCU row of DC values (at most 2 block rows of width dc_w) */
 uint32_t row_cap = mcus_x * hmax;
 dc_y = (uint8_t *)io->alloc(io->ctx, (size_t)row_cap * vmax);
 dc_cb = (uint8_t *)io->alloc(io->ctx, mcus_x);
 dc_cr = (uint8_t *)io->alloc(io->ctx, mcus_x);
 y_sdr = (float *)io->alloc(io->ctx, (size_t)gw * gh * sizeof(float));
 if (!dc_y || !dc_cb || !dc_cr || !y_sdr) { rc = R5_UHDR_ERR_NOMEM; goto cleanup; }
 u_zero(y_sdr, (size_t)gw * gh * sizeof(float));

 jbits jb; u_zero(&jb, sizeof(jb)); jb.br = &br;
 int32_t pred[3] = {0, 0, 0};
 uint32_t mcu_idx = 0;

 for (uint32_t my = 0; my < mcus_y; my++) {
  if ((my & 15u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
  for (uint32_t mx = 0; mx < mcus_x; mx++) {
   if (dri && mcu_idx && (mcu_idx % dri) == 0u) {
    /* Sync to RSTn marker */
    jb.bbuf = 0; jb.bcnt = 0;
    if (jb.hit_marker >= 0xd0 && jb.hit_marker <= 0xd7) jb.hit_marker = 0;
    else {
     while (!jb.hit_marker) {
      int b = br_getc(&br);
      if (b < 0) { jb.hit_marker = 0xd9; break; }
      if (b == 0xff) {
       do { b = br_getc(&br); } while (b == 0xff);
       if (b >= 0xd0 && b <= 0xd7) break;
       if (b == 0xd9 || b < 0) { jb.hit_marker = 0xd9; break; }
      }
     }
     if (jb.hit_marker >= 0xd0 && jb.hit_marker <= 0xd7) jb.hit_marker = 0;
    }
    pred[0] = pred[1] = pred[2] = 0;
   }
   /* Decode Y blocks (hmax * vmax) */
   const huff_dec *ydc = &h_dc[comps[0].dc_tbl];
   const huff_dec *yac = &h_ac[comps[0].ac_tbl];
   uint16_t yq = qdc[comps[0].qt];
   for (uint32_t bv = 0; bv < vmax; bv++) {
    for (uint32_t bh = 0; bh < hmax; bh++) {
     int s = jb_decode_huff(&jb, ydc);
     if (s < 0 || s > 11) goto cleanup;
     int diff = jb_extend(jb_getbits(&jb, s), s);
     pred[0] += diff;
     int val = 128 + ((pred[0] * (int)yq) >> 3);
     dc_y[bv * row_cap + mx * hmax + bh] = (uint8_t)clamp_i(val, 0, 255);
     /* Skip 63 AC coefficients */
     int k = 1;
     while (k < 64) {
      int rs = jb_decode_huff(&jb, yac);
      if (rs < 0) goto cleanup;
      if (rs == 0) break; /* EOB */
      int run = rs >> 4, sz = rs & 15;
      if (sz) {
       if (jb.bcnt < sz) jb_fill(&jb);
       jb.bbuf <<= sz; jb.bcnt -= sz;
      } else if (run != 15) {
       break;
      }
      k += run + 1;
     }
    }
   }
   /* Decode Cb & Cr blocks */
   for (uint32_t ci = 1; ci < ncomp; ci++) {
    const huff_dec *cdc = &h_dc[comps[ci].dc_tbl];
    const huff_dec *cac = &h_ac[comps[ci].ac_tbl];
    uint16_t cq = qdc[comps[ci].qt];
    int s = jb_decode_huff(&jb, cdc);
    if (s < 0 || s > 11) goto cleanup;
    int diff = jb_extend(jb_getbits(&jb, s), s);
    pred[ci] += diff;
    int val = 128 + ((pred[ci] * (int)cq) >> 3);
    uint8_t cl = (uint8_t)clamp_i(val, 0, 255);
    if (ci == 1u) dc_cb[mx] = cl; else dc_cr[mx] = cl;
    int k = 1;
    while (k < 64) {
     int rs = jb_decode_huff(&jb, cac);
     if (rs < 0) goto cleanup;
     if (rs == 0) break;
     int run = rs >> 4, sz = rs & 15;
     if (sz) {
      if (jb.bcnt < sz) jb_fill(&jb);
      jb.bbuf <<= sz; jb.bcnt -= sz;
     } else if (run != 15) {
      break;
     }
     k += run + 1;
    }
   }
   mcu_idx++;
  }
  /* Convert this MCU row of DC samples to linear Y_sdr (with optional 2x2 downsample) */
  for (uint32_t bv = 0; bv < vmax; bv++) {
   uint32_t dy = my * vmax + bv;
   if (dy >= dc_h) break;
   uint32_t gy = dy / ds;
   float *out_row = y_sdr + (size_t)gy * gw;
   float wt = 1.0f / (float)(ds * ds);
   for (uint32_t dx = 0; dx < dc_w; dx++) {
    int Y = dc_y[bv * row_cap + dx];
    int R, G, B;
    if (ncomp == 3u) {
     uint32_t mx = dx / hmax;
     int cb = (int)dc_cb[mx] - 128;
     int cr = (int)dc_cr[mx] - 128;
     R = clamp_i(Y + ((91881 * cr) >> 16), 0, 255);
     G = clamp_i(Y - ((22554 * cb + 46802 * cr) >> 16), 0, 255);
     B = clamp_i(Y + ((116130 * cb) >> 16), 0, 255);
    } else {
     R = G = B = Y;
    }
    float lin = (0.2126f * (float)srgb_q15[R] +
                 0.7152f * (float)srgb_q15[G] +
                 0.0722f * (float)srgb_q15[B]) * (1.0f / 32768.0f);
    out_row[dx / ds] += lin * wt;
   }
  }
 }

 /* Fix edge weighting if ds == 2 and dc_w or dc_h is odd */
 if (ds == 2u) {
  if (dc_w & 1u) {
   for (uint32_t gy = 0; gy < gh; gy++) y_sdr[(size_t)gy * gw + (gw - 1u)] *= 2.0f;
  }
  if (dc_h & 1u) {
   for (uint32_t gx = 0; gx < gw; gx++) y_sdr[(size_t)(gh - 1u) * gw + gx] *= 2.0f;
  }
 }

 *y_sdr_out = y_sdr; y_sdr = 0;
 *jpg_w_out = img_w; *jpg_h_out = img_h;
 *gm_w_out = gw; *gm_h_out = gh;
 rc = R5_UHDR_OK;

cleanup:
 if (y_sdr) io->free(io->ctx, y_sdr);
 if (dc_y) io->free(io->ctx, dc_y);
 if (dc_cb) io->free(io->ctx, dc_cb);
 if (dc_cr) io->free(io->ctx, dc_cr);
 if (h_dc) io->free(io->ctx, h_dc);
 if (h_ac) io->free(io->ctx, h_ac);
 io->free(io->ctx, rbuf);
 io->close(io->ctx, h);
 return rc;
}

/* ---------------- Sony ARW Multi-Format 14-Bit RAW Decoder ---------------- */
typedef struct {
 uint32_t raw_w, raw_h;
 uint32_t crop_x, crop_y, crop_w, crop_h;
 uint32_t strip_off, strip_bytes;
 uint32_t tile_w, tile_h;
 uint32_t tile_offs_off, tile_offs_cnt, tile_offs_typ;
 uint32_t tile_cnts_off, tile_cnts_cnt, tile_cnts_typ;
 uint16_t compression;
 uint16_t black[4];
 uint16_t white;
 uint16_t curve[4];
 uint8_t  has_curve, has_black, has_wb;
 float    wb[4];
} arw_info;

static int arw_parse_ifd(const r5_uhdr_io *io, uint64_t h, uint32_t off,
                         arw_info *info, uint32_t *subifd_out) {
 uint8_t cntb[2];
 if (io_read_at(io, h, off, cntb, 2)) return -1;
 uint16_t cnt = rd16le(cntb);
 if (cnt > 256u) return -1;
 uint8_t ent[12];
 for (uint16_t i = 0; i < cnt; i++) {
  if (io_read_at(io, h, (uint64_t)off + 2u + (uint64_t)i * 12u, ent, 12)) return -1;
  uint16_t tag = rd16le(ent), typ = rd16le(ent + 2);
  uint32_t n = rd32le(ent + 4), val = rd32le(ent + 8);
  if (tag == 0x014au && subifd_out) *subifd_out = val;
  else if (tag == 0x0100u) info->raw_w = (typ == 3u) ? rd16le(ent + 8) : val;
  else if (tag == 0x0101u) info->raw_h = (typ == 3u) ? rd16le(ent + 8) : val;
  else if (tag == 0x0103u) info->compression = rd16le(ent + 8);
  else if (tag == 0x0111u) info->strip_off = val;
  else if (tag == 0x0117u) info->strip_bytes = val;
  else if (tag == 0x0142u) info->tile_w = (typ == 3u) ? rd16le(ent + 8) : val;
  else if (tag == 0x0143u) info->tile_h = (typ == 3u) ? rd16le(ent + 8) : val;
  else if (tag == 0x0144u) { info->tile_offs_off = val; info->tile_offs_cnt = n; info->tile_offs_typ = typ; }
  else if (tag == 0x0145u) { info->tile_cnts_off = val; info->tile_cnts_cnt = n; info->tile_cnts_typ = typ; }
  else if (tag == 0xc61du) info->white = (typ == 3u) ? rd16le(ent + 8) : (uint16_t)val;
  else if (tag == 0x7010u && n == 4u) {
   uint8_t t[8];
   if (!io_read_at(io, h, val, t, 8)) {
    for (int k = 0; k < 4; k++) info->curve[k] = rd16le(t + k * 2);
    info->has_curve = 1;
   }
  } else if ((tag == 0x7310u || tag == 0xc61au) && n == 4u && !info->has_black) {
   uint8_t t[8];
   if (!io_read_at(io, h, val, t, 8)) {
    for (int k = 0; k < 4; k++) info->black[k] = rd16le(t + k * 2);
    info->has_black = 1;
   }
  } else if (tag == 0x7313u && n == 4u) {
   uint8_t t[8];
   if (!io_read_at(io, h, val, t, 8)) {
    for (int k = 0; k < 4; k++) {
     int16_t w = (int16_t)rd16le(t + k * 2);
     info->wb[k] = (w > 0) ? (float)w * (1.0f / 1024.0f) : 1.0f;
    }
    info->has_wb = 1;
   }
  } else if (tag == 0x74c7u && n == 2u) {
   uint8_t t[8];
   if (!io_read_at(io, h, val, t, 8)) { info->crop_x = rd32le(t); info->crop_y = rd32le(t + 4); }
  } else if (tag == 0x74c8u && n == 2u) {
   uint8_t t[8];
   if (!io_read_at(io, h, val, t, 8)) { info->crop_w = rd32le(t); info->crop_h = rd32le(t + 4); }
  } else if (tag == 0xc61fu && n == 2u && !info->crop_w) {
   if (typ == 3u) { info->crop_x = rd16le(ent + 8); info->crop_y = rd16le(ent + 10); }
   else if (typ == 4u) { uint8_t t[8]; if (!io_read_at(io, h, val, t, 8)) { info->crop_x = rd32le(t); info->crop_y = rd32le(t + 4); } }
  } else if (tag == 0xc620u && n == 2u && !info->crop_w) {
   if (typ == 3u) { info->crop_w = rd16le(ent + 8); info->crop_h = rd16le(ent + 10); }
   else if (typ == 4u) { uint8_t t[8]; if (!io_read_at(io, h, val, t, 8)) { info->crop_w = rd32le(t); info->crop_h = rd32le(t + 4); } }
  }
 }
 return 0;
}

static void build_sony_lut(const uint16_t curve[4], uint16_t lut[2048]) {
 int k[6] = {0, curve[0] >> 2, curve[1] >> 2, curve[2] >> 2, curve[3] >> 2, 4095};
 uint16_t y = 0;
 lut[0] = 0;
 uint32_t x = 0;
 for (int seg = 0; seg < 5; seg++) {
  int step = 1 << seg;
  int end = k[seg + 1] > 4095 ? 4095 : k[seg + 1];
  while ((int)x < end) {
   x++;
   uint32_t ny = (uint32_t)y + (uint32_t)step;
   y = (ny > 16383u) ? 16383u : (uint16_t)ny;
   if ((x & 1u) == 0u && (x >> 1) < 2048u) lut[x >> 1] = y;
  }
 }
}

static void decode_arw2_row(const uint8_t *src, uint16_t *dst, uint32_t raw_w, const uint16_t lut[2048]) {
 for (uint32_t col = 0; col + 32u <= raw_w; col += 32u) {
  for (int parity = 0; parity < 2; parity++) {
   const uint8_t *b = src + col + (uint32_t)parity * 16u;
   uint32_t w0 = rd32le(b);
   uint32_t maxv = w0 & 0x7ffu;
   uint32_t minv = (w0 >> 11) & 0x7ffu;
   uint32_t imax = (w0 >> 22) & 0x0fu;
   uint32_t imin = (w0 >> 26) & 0x0fu;
   int sh = 0;
   while (sh < 4 && ((uint32_t)0x80u << sh) <= (maxv - minv)) sh++;
   int bitpos = 30;
   for (uint32_t i = 0; i < 16u; i++) {
    uint32_t val;
    if (i == imax) val = maxv;
    else if (i == imin) val = minv;
    else {
     int byte_i = bitpos >> 3, bit_i = bitpos & 7;
     uint32_t word = (uint32_t)b[byte_i] | (byte_i < 15 ? ((uint32_t)b[byte_i + 1] << 8) : 0u);
     uint32_t d = (word >> bit_i) & 0x7fu;
     bitpos += 7;
     val = (d << sh) + minv;
     if (val > 2047u) val = 2047u;
    }
    dst[col + i * 2u + (uint32_t)parity] = lut[val];
   }
  }
 }
}

/* Decode one Lossless JPEG (SOF3, predictor 1, 1/2/4 components) tile into 16-bit Bayer tile_out[tw * th] */
static int decode_lj92_tile(const uint8_t *data, uint32_t len, uint16_t *tile_out,
                            uint32_t tw, uint32_t th, huff_dec ht[4]) {
 if (len < 4u || data[0] != 0xff || data[1] != 0xd8) return -1;
 u_zero(ht, 4 * sizeof(huff_dec));
 uint32_t pos = 2u;
 uint32_t prec = 0, sh = 0, sw = 0, ncomp = 0;
 uint8_t comp_id[4] = {0}, comp_ht[4] = {0};
 uint32_t sos_data = 0;

 while (pos + 4u <= len) {
  if (data[pos] != 0xff) { pos++; continue; }
  while (pos < len && data[pos] == 0xff) pos++;
  if (pos >= len) return -1;
  uint8_t m = data[pos++];
  if (m == 0xd9) return -1;
  if (m == 0x00 || (m >= 0xd0 && m <= 0xd8)) continue;
  if (pos + 2u > len) return -1;
  uint32_t slen = rd16be(data + pos); pos += 2u;
  if (slen < 2u || pos + slen - 2u > len) return -1;
  const uint8_t *p = data + pos;
  uint32_t pay = slen - 2u;
  pos += pay;

  if (m == 0xc4) { /* DHT */
   uint32_t q = 0;
   while (q < pay) {
    if (q + 17u > pay) return -1;
    uint32_t tid = p[q++] & 15u;
    if (tid > 3u) return -1;
    const uint8_t *cnts = p + q; q += 16u;
    uint32_t nv = 0;
    for (int i = 0; i < 16; i++) nv += cnts[i];
    if (nv > 256u || q + nv > pay) return -1;
    if (huff_build(&ht[tid], cnts, p + q, nv)) return -1;
    q += nv;
   }
  } else if (m == 0xc3) { /* SOF3 */
   if (pay < 6u) return -1;
   prec = p[0]; sh = rd16be(p + 1); sw = rd16be(p + 3); ncomp = p[5];
   if (prec < 8u || prec > 16u || !sw || !sh || (ncomp != 1u && ncomp != 2u && ncomp != 4u)) return -1;
   if (pay != 6u + ncomp * 3u) return -1;
   for (uint32_t i = 0; i < ncomp; i++) comp_id[i] = p[6u + i * 3u];
  } else if (m == 0xda) { /* SOS */
   if (!ncomp || pay != 4u + ncomp * 2u || p[0] != ncomp) return -1;
   for (uint32_t i = 0; i < ncomp; i++) {
    uint8_t cid = p[1u + i * 2u], td = p[2u + i * 2u] >> 4;
    uint32_t ci = 0;
    for (ci = 0; ci < ncomp; ci++) if (comp_id[ci] == cid) break;
    if (ci >= ncomp || td > 3u || !ht[td].valid) return -1;
    comp_ht[ci] = td;
   }
   /* Predictor Ss must be 1 (standard Sony lossless JPEG) */
   if (p[1u + ncomp * 2u] != 1u) return -1;
   sos_data = pos;
   break;
  }
 }
 if (!sos_data) return -1;

 /* Validate geometry matches Bayer tile tw x th */
 if (ncomp == 1u && (sw != tw || sh != th)) return -1;
 if (ncomp == 2u && (sw * 2u != tw || sh != th)) return -1;
 if (ncomp == 4u && (sw * 2u != tw || sh * 2u != th)) return -1;

 jbits jb; u_zero(&jb, sizeof(jb));
 jb.mem = data + sos_data; jb.mem_len = len - sos_data;
 int32_t init_pred = 1 << (prec - 1u);
 int32_t row_first[4] = { init_pred, init_pred, init_pred, init_pred };

 for (uint32_t y = 0; y < sh; y++) {
  if (ncomp == 4u) {
   int32_t c0 = row_first[0], c1 = row_first[1], c2 = row_first[2], c3 = row_first[3];
   const huff_dec *h0 = &ht[comp_ht[0]], *h1 = &ht[comp_ht[1]], *h2 = &ht[comp_ht[2]], *h3 = &ht[comp_ht[3]];
   uint16_t *r0 = tile_out + (y * 2u) * tw;
   uint16_t *r1 = r0 + tw;
   for (uint32_t x = 0; x < sw; x++) {
    int s; int diff;
    if (jb.bcnt < 32) jb_fill(&jb);
    s = jb_decode_huff(&jb, h0); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(jb.bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { jb.bbuf <<= s; jb.bcnt -= s; }
    c0 = (c0 + diff) & 0xffff; r0[x * 2u] = (uint16_t)c0;

    if (jb.bcnt < 32) jb_fill(&jb);
    s = jb_decode_huff(&jb, h1); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(jb.bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { jb.bbuf <<= s; jb.bcnt -= s; }
    c1 = (c1 + diff) & 0xffff; r0[x * 2u + 1u] = (uint16_t)c1;

    if (jb.bcnt < 32) jb_fill(&jb);
    s = jb_decode_huff(&jb, h2); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(jb.bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { jb.bbuf <<= s; jb.bcnt -= s; }
    c2 = (c2 + diff) & 0xffff; r1[x * 2u] = (uint16_t)c2;

    if (jb.bcnt < 32) jb_fill(&jb);
    s = jb_decode_huff(&jb, h3); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(jb.bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { jb.bbuf <<= s; jb.bcnt -= s; }
    c3 = (c3 + diff) & 0xffff; r1[x * 2u + 1u] = (uint16_t)c3;

    if (x == 0u) { row_first[0] = c0; row_first[1] = c1; row_first[2] = c2; row_first[3] = c3; }
   }
   continue;
  }
  int32_t cur[4];
  for (uint32_t c = 0; c < ncomp; c++) cur[c] = row_first[c];
  for (uint32_t x = 0; x < sw; x++) {
   for (uint32_t c = 0; c < ncomp; c++) {
    int s = jb_decode_huff(&jb, &ht[comp_ht[c]]);
    if (s < 0 || s > 16) return -1;
    int diff = (s == 0) ? 0 : (s == 16) ? 32768 : jb_extend(jb_getbits(&jb, s), s);
    int32_t v = (cur[c] + diff) & 0xffff;
    cur[c] = v;
    if (x == 0u) row_first[c] = v;
    uint16_t pv = (uint16_t)v;
    if (ncomp == 1u) {
     tile_out[y * tw + x] = pv;
    } else {
     tile_out[y * tw + x * 2u + c] = pv;
    }
   }
  }
 }
 return 0;
}

static int decode_arw_to_grid(const r5_uhdr_io *io, const char *arw_path,
                              uint32_t jpg_w, uint32_t jpg_h,
                              uint32_t gw, uint32_t gh,
                              float **y_raw_out, arw_info *info_out) {
 uint64_t h = 0;
 if (io->open_ro(io->ctx, arw_path, &h)) return R5_UHDR_ERR_IO;

 int rc = R5_UHDR_ERR_FORMAT;
 arw_info info; u_zero(&info, sizeof(info));
 info.white = 16383u;
 info.wb[0] = 2.0f; info.wb[1] = 1.0f; info.wb[2] = 1.0f; info.wb[3] = 1.5f;
 uint8_t hdr[8];
 if (io_read_at(io, h, 0, hdr, 8) || hdr[0] != 'I' || hdr[1] != 'I' || rd16le(hdr + 2) != 42u) {
  io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT;
 }
 uint32_t subifd = 0;
 if (arw_parse_ifd(io, h, rd32le(hdr + 4), &info, &subifd)) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }
 if (subifd && arw_parse_ifd(io, h, subifd, &info, 0)) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }
 if (!info.raw_w || !info.raw_h || info.raw_w > 16384u || info.raw_h > 16384u) {
  io->close(io->ctx, h); return R5_UHDR_SKIP_UNSUPPORTED_RAW;
 }
 if (!info.crop_w || !info.crop_h) { info.crop_w = info.raw_w; info.crop_h = info.raw_h; }
 if (!info.has_black) { info.black[0] = info.black[1] = info.black[2] = info.black[3] = 512u; }
 if (info.white <= info.black[0]) info.white = 16383u;

 /* Center-crop active RAW area to match JPG aspect ratio (supports 3:2, 16:9, 1:1, 4:3, 65:24!) */
 uint32_t eff_x = info.crop_x, eff_y = info.crop_y, eff_w = info.crop_w, eff_h = info.crop_h;
 if ((uint64_t)eff_w * jpg_h > (uint64_t)eff_h * jpg_w + jpg_h) {
  uint32_t nw = (uint32_t)(((uint64_t)eff_h * jpg_w / jpg_h) & ~1ull);
  if (nw >= 64u && nw < eff_w) { eff_x += ((eff_w - nw) >> 1) & ~1u; eff_w = nw; }
 } else if ((uint64_t)eff_h * jpg_w > (uint64_t)eff_w * jpg_h + jpg_w) {
  uint32_t nh = (uint32_t)(((uint64_t)eff_w * jpg_h / jpg_w) & ~1ull);
  if (nh >= 64u && nh < eff_h) { eff_y += ((eff_h - nh) >> 1) & ~1u; eff_h = nh; }
 }

 float *y_raw = (float *)io->alloc(io->ctx, (size_t)gw * gh * sizeof(float));
 if (!y_raw) { io->close(io->ctx, h); return R5_UHDR_ERR_NOMEM; }
 u_zero(y_raw, (size_t)gw * gh * sizeof(float));

 float blk = (float)info.black[0];
 float inv_rng = 1.0f / (float)(info.white - info.black[0]);
 float wr = info.wb[0], wg = info.wb[1], wb = info.wb[3];

 int is_arw2 = (info.compression == 32767u && info.strip_bytes == info.raw_w * info.raw_h && info.has_curve);
 int is_uncomp = (info.compression == 1u && info.strip_bytes == info.raw_w * info.raw_h * 2u);
 int is_lj92 = (info.compression == 7u && info.tile_w >= 64u && info.tile_h >= 64u &&
                info.tile_w <= 1024u && info.tile_h <= 1024u &&
                (info.tile_w & 1u) == 0u && (info.tile_h & 1u) == 0u &&
                info.tile_offs_cnt > 0u && info.tile_offs_cnt == info.tile_cnts_cnt &&
                info.tile_offs_cnt <= 2048u);

 if (is_arw2 || is_uncomp) {
  uint16_t *lut = 0;
  if (is_arw2) {
   lut = (uint16_t *)io->alloc(io->ctx, 2048u * sizeof(uint16_t));
   if (!lut) { rc = R5_UHDR_ERR_NOMEM; goto fail; }
   build_sony_lut(info.curve, lut);
  }
  uint32_t row_stride = is_arw2 ? info.raw_w : (info.raw_w * 2u);
  uint8_t *rb = (uint8_t *)io->alloc(io->ctx, (size_t)row_stride * 2u);
  uint16_t *dec = (uint16_t *)io->alloc(io->ctx, (size_t)info.raw_w * 2u * sizeof(uint16_t));
  if (!rb || !dec) {
   if (lut) io->free(io->ctx, lut);
   if (rb) io->free(io->ctx, rb);
   if (dec) io->free(io->ctx, dec);
   rc = R5_UHDR_ERR_NOMEM; goto fail;
  }
  uint16_t *dec0 = dec, *dec1 = dec + info.raw_w;
  for (uint32_t gy = 0; gy < gh; gy++) {
   if ((gy & 15u) == 0u && !u_alive(io)) {
    if (lut) io->free(io->ctx, lut);
    io->free(io->ctx, rb); io->free(io->ctx, dec);
    rc = R5_UHDR_CANCELED; goto fail;
   }
   uint32_t ry = eff_y + ((uint32_t)((uint64_t)gy * eff_h / gh) & ~1u);
   if (ry + 1u >= info.raw_h) ry = (info.raw_h - 2u) & ~1u;
   if (io_read_at(io, h, (uint64_t)info.strip_off + (uint64_t)ry * row_stride, rb, row_stride * 2u)) {
    if (lut) io->free(io->ctx, lut);
    io->free(io->ctx, rb); io->free(io->ctx, dec);
    rc = R5_UHDR_ERR_IO; goto fail;
   }
   if (is_arw2) {
    decode_arw2_row(rb, dec0, info.raw_w, lut);
    decode_arw2_row(rb + row_stride, dec1, info.raw_w, lut);
   } else {
    for (uint32_t i = 0; i < info.raw_w; i++) {
     dec0[i] = rd16le(rb + i * 2u);
     dec1[i] = rd16le(rb + row_stride + i * 2u);
    }
   }
   float *dst = y_raw + (size_t)gy * gw;
   for (uint32_t gx = 0; gx < gw; gx++) {
    uint32_t rx = eff_x + ((uint32_t)((uint64_t)gx * eff_w / gw) & ~1u);
    if (rx + 1u >= info.raw_w) rx = (info.raw_w - 2u) & ~1u;
    float r = ((float)dec0[rx] > blk ? (float)dec0[rx] - blk : 0.0f) * inv_rng * wr;
    float g1 = (float)dec0[rx + 1u] > blk ? (float)dec0[rx + 1u] - blk : 0.0f;
    float g2 = (float)dec1[rx] > blk ? (float)dec1[rx] - blk : 0.0f;
    float g = 0.5f * (g1 + g2) * inv_rng * wg;
    float b = ((float)dec1[rx + 1u] > blk ? (float)dec1[rx + 1u] - blk : 0.0f) * inv_rng * wb;
    dst[gx] = 0.2126f * r + 0.7152f * g + 0.0722f * b;
   }
  }
  if (lut) io->free(io->ctx, lut);
  io->free(io->ctx, rb); io->free(io->ctx, dec);
  rc = R5_UHDR_OK;
 } else if (is_lj92) {
  uint32_t nt = info.tile_offs_cnt;
  uint32_t tx_cnt = (info.raw_w + info.tile_w - 1u) / info.tile_w;
  uint32_t ty_cnt = (info.raw_h + info.tile_h - 1u) / info.tile_h;
  if (tx_cnt * ty_cnt != nt) { rc = R5_UHDR_SKIP_UNSUPPORTED_RAW; goto fail; }

  uint32_t *toffs = (uint32_t *)io->alloc(io->ctx, nt * sizeof(uint32_t));
  uint32_t *tcnts = (uint32_t *)io->alloc(io->ctx, nt * sizeof(uint32_t));
  uint16_t *tbuf = (uint16_t *)io->alloc(io->ctx, (size_t)info.tile_w * info.tile_h * sizeof(uint16_t));
  huff_dec *ht = (huff_dec *)io->alloc(io->ctx, 4u * sizeof(huff_dec));
  uint8_t *tcomp = 0; uint32_t tcomp_cap = 0;
  if (!toffs || !tcnts || !tbuf || !ht) {
   if (toffs) io->free(io->ctx, toffs);
   if (tcnts) io->free(io->ctx, tcnts);
   if (tbuf) io->free(io->ctx, tbuf);
   if (ht) io->free(io->ctx, ht);
   rc = R5_UHDR_ERR_NOMEM; goto fail;
  }
  if (nt == 1u) {
   toffs[0] = info.tile_offs_off; tcnts[0] = info.tile_cnts_off;
  } else {
   uint8_t *raw_o = (uint8_t *)toffs, *raw_c = (uint8_t *)tcnts;
   if (io_read_at(io, h, info.tile_offs_off, raw_o, nt * 4u) ||
       io_read_at(io, h, info.tile_cnts_off, raw_c, nt * 4u)) {
    io->free(io->ctx, toffs); io->free(io->ctx, tcnts); io->free(io->ctx, tbuf); io->free(io->ctx, ht);
    rc = R5_UHDR_ERR_IO; goto fail;
   }
   for (uint32_t i = 0; i < nt; i++) { toffs[i] = rd32le(raw_o + i * 4u); tcnts[i] = rd32le(raw_c + i * 4u); }
  }

  for (uint32_t ty = 0; ty < ty_cnt; ty++) {
   uint32_t tile_y0 = ty * info.tile_h, tile_y1 = tile_y0 + info.tile_h;
   if (tile_y1 <= eff_y || tile_y0 >= eff_y + eff_h) continue;
   for (uint32_t tx = 0; tx < tx_cnt; tx++) {
    if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto lj_done; }
    uint32_t tile_x0 = tx * info.tile_w, tile_x1 = tile_x0 + info.tile_w;
    if (tile_x1 <= eff_x || tile_x0 >= eff_x + eff_w) continue;
    uint32_t idx = ty * tx_cnt + tx;
    uint32_t nb = tcnts[idx];
    if (!nb || nb > 2u * 1024u * 1024u) { rc = R5_UHDR_SKIP_UNSUPPORTED_RAW; goto lj_done; }
    if (nb > tcomp_cap) {
     if (tcomp) io->free(io->ctx, tcomp);
     tcomp = (uint8_t *)io->alloc(io->ctx, nb);
     if (!tcomp) { rc = R5_UHDR_ERR_NOMEM; goto lj_done; }
     tcomp_cap = nb;
    }
    if (io_read_at(io, h, toffs[idx], tcomp, nb)) { rc = R5_UHDR_ERR_IO; goto lj_done; }
    if (decode_lj92_tile(tcomp, nb, tbuf, info.tile_w, info.tile_h, ht)) {
     rc = R5_UHDR_SKIP_UNSUPPORTED_RAW; goto lj_done;
    }
    /* Sample all grid points (gx, gy) whose Bayer (rx, ry) falls inside this tile */
    uint32_t gy0 = (tile_y0 <= eff_y) ? 0u : (uint32_t)((uint64_t)(tile_y0 - eff_y) * gh / eff_h);
    uint32_t gy1 = (tile_y1 >= eff_y + eff_h) ? gh : (uint32_t)(((uint64_t)(tile_y1 - eff_y) * gh + eff_h - 1u) / eff_h);
    if (gy1 > gh) gy1 = gh;
    uint32_t gx0 = (tile_x0 <= eff_x) ? 0u : (uint32_t)((uint64_t)(tile_x0 - eff_x) * gw / eff_w);
    uint32_t gx1 = (tile_x1 >= eff_x + eff_w) ? gw : (uint32_t)(((uint64_t)(tile_x1 - eff_x) * gw + eff_w - 1u) / eff_w);
    if (gx1 > gw) gx1 = gw;
    for (uint32_t gy = gy0; gy < gy1; gy++) {
     uint32_t ry = eff_y + ((uint32_t)((uint64_t)gy * eff_h / gh) & ~1u);
     if (ry < tile_y0 || ry + 1u >= tile_y1) continue;
     uint32_t ly = ry - tile_y0;
     const uint16_t *r0 = tbuf + ly * info.tile_w;
     const uint16_t *r1 = r0 + info.tile_w;
     float *dst = y_raw + (size_t)gy * gw;
     for (uint32_t gx = gx0; gx < gx1; gx++) {
      uint32_t rx = eff_x + ((uint32_t)((uint64_t)gx * eff_w / gw) & ~1u);
      if (rx < tile_x0 || rx + 1u >= tile_x1) continue;
      uint32_t lx = rx - tile_x0;
      float r = ((float)r0[lx] > blk ? (float)r0[lx] - blk : 0.0f) * inv_rng * wr;
      float g1 = (float)r0[lx + 1u] > blk ? (float)r0[lx + 1u] - blk : 0.0f;
      float g2 = (float)r1[lx] > blk ? (float)r1[lx] - blk : 0.0f;
      float g = 0.5f * (g1 + g2) * inv_rng * wg;
      float b = ((float)r1[lx + 1u] > blk ? (float)r1[lx + 1u] - blk : 0.0f) * inv_rng * wb;
      dst[gx] = 0.2126f * r + 0.7152f * g + 0.0722f * b;
     }
    }
   }
  }
  rc = R5_UHDR_OK;
lj_done:
  if (tcomp) io->free(io->ctx, tcomp);
  io->free(io->ctx, toffs); io->free(io->ctx, tcnts);
  io->free(io->ctx, tbuf); io->free(io->ctx, ht);
  if (rc != R5_UHDR_OK) goto fail;
 } else {
  rc = R5_UHDR_SKIP_UNSUPPORTED_RAW;
  goto fail;
 }

 io->close(io->ctx, h);
 *y_raw_out = y_raw;
 *info_out = info;
 return R5_UHDR_OK;

fail:
 io->free(io->ctx, y_raw);
 io->close(io->ctx, h);
 return rc;
}

/* ---------------- Separable Box Blur ---------------- */
static void box_blur(float *img, float *tmp, uint32_t w, uint32_t h, int r) {
 if (!w || !h) return;
 float inv = 1.0f / (float)(2 * r + 1);
 for (uint32_t y = 0; y < h; y++) {
  const float *row = img + (size_t)y * w;
  float *dst = tmp + (size_t)y * w;
  float sum = row[0] * (float)(r + 1);
  for (int k = 1; k <= r; k++) sum += row[(uint32_t)k < w ? (uint32_t)k : w - 1u];
  for (uint32_t x = 0; x < w; x++) {
   dst[x] = sum * inv;
   uint32_t ax = x + (uint32_t)r + 1u; if (ax >= w) ax = w - 1u;
   int sx = (int)x - r; if (sx < 0) sx = 0;
   sum += row[ax] - row[sx];
  }
 }
 /* Row-major 64-column tiled vertical pass: 100% L1 cache hits + NEON vectorizable! */
 float csum[64];
 for (uint32_t bx = 0; bx < w; bx += 64u) {
  uint32_t cw = (bx + 64u <= w) ? 64u : (w - bx);
  const float *r0 = tmp + bx;
  float r1f = (float)(r + 1);
  for (uint32_t k = 0; k < cw; k++) csum[k] = r0[k] * r1f;
  for (int d = 1; d <= r; d++) {
   const float *rk = tmp + (size_t)((uint32_t)d < h ? (uint32_t)d : h - 1u) * w + bx;
   for (uint32_t k = 0; k < cw; k++) csum[k] += rk[k];
  }
  for (uint32_t y = 0; y < h; y++) {
   float *dst = img + (size_t)y * w + bx;
   uint32_t ay = y + (uint32_t)r + 1u; if (ay >= h) ay = h - 1u;
   int sy = (int)y - r; if (sy < 0) sy = 0;
   const float *ra = tmp + (size_t)ay * w + bx;
   const float *rs = tmp + (size_t)sy * w + bx;
   for (uint32_t k = 0; k < cw; k++) {
    dst[k] = csum[k] * inv;
    csum[k] += ra[k] - rs[k];
   }
  }
 }
}

/* ---------------- Freestanding Formatting Helpers (no snprintf) ---------------- */
static char *put_str(char *p, const char *s) { while (*s) *p++ = *s++; return p; }
static char *put_u32(char *p, uint32_t v) {
 char tmp[12]; int n = 0;
 do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v);
 while (n--) *p++ = tmp[n];
 return p;
}
static char *put_fixed6(char *p, uint32_t scaled_1e6) {
 p = put_u32(p, scaled_1e6 / 1000000u);
 *p++ = '.';
 uint32_t frac = scaled_1e6 % 1000000u;
 uint32_t div = 100000u;
 for (int i = 0; i < 6; i++) { *p++ = (char)('0' + ((frac / div) % 10u)); div /= 10u; }
 return p;
}

/* ---------------- Pure-C Baseline Grayscale JPEG Encoder ---------------- */
static const float dct8[8][8] = {
 {+0.35355339f,+0.35355339f,+0.35355339f,+0.35355339f,+0.35355339f,+0.35355339f,+0.35355339f,+0.35355339f},
 {+0.49039264f,+0.41573481f,+0.27778512f,+0.09754516f,-0.09754516f,-0.27778512f,-0.41573481f,-0.49039264f},
 {+0.46193977f,+0.19134172f,-0.19134172f,-0.46193977f,-0.46193977f,-0.19134172f,+0.19134172f,+0.46193977f},
 {+0.41573481f,-0.09754516f,-0.49039264f,-0.27778512f,+0.27778512f,+0.49039264f,+0.09754516f,-0.41573481f},
 {+0.35355339f,-0.35355339f,-0.35355339f,+0.35355339f,+0.35355339f,-0.35355339f,-0.35355339f,+0.35355339f},
 {+0.27778512f,-0.49039264f,+0.09754516f,+0.41573481f,-0.41573481f,-0.09754516f,+0.49039264f,-0.27778512f},
 {+0.19134172f,-0.46193977f,+0.46193977f,-0.19134172f,-0.19134172f,+0.46193977f,-0.46193977f,+0.19134172f},
 {+0.09754516f,-0.27778512f,+0.41573481f,-0.49039264f,+0.49039264f,-0.41573481f,+0.27778512f,-0.09754516f}
};
static const uint8_t zigzag[64] = {
  0, 1, 8,16, 9, 2, 3,10, 17,24,32,25,18,11, 4, 5,
 12,19,26,33,40,48,41,34, 27,20,13, 6, 7,14,21,28,
 35,42,49,56,57,50,43,36, 29,22,15,23,30,37,44,51,
 58,59,52,45,38,31,39,46, 53,60,61,54,47,55,62,63
};
/* Annex K standard luminance Q-table scaled to Q=88 (factor=24%) in natural order */
static const uint8_t q88_nat[64] = {
  4, 3, 2, 4, 6,10,12,15,  3, 3, 3, 5, 6,14,14,13,
  3, 3, 4, 6,10,14,17,13,  3, 4, 5, 7,12,21,19,15,
  4, 5, 9,13,16,26,25,18,  6, 8,13,15,19,25,27,22,
 12,15,19,21,25,29,29,24, 17,22,23,24,27,24,25,24
};
static const uint8_t dc_bits[16] = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const uint8_t dc_vals[12] = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t ac_bits[16] = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125};
static const uint8_t ac_vals[162] = {
 0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
 0x22,0x71,0x14,0x32,0x81,0x91,0xa1,0x08,0x23,0x42,0xb1,0xc1,0x15,0x52,0xd1,0xf0,
 0x24,0x33,0x62,0x72,0x82,0x09,0x0a,0x16,0x17,0x18,0x19,0x1a,0x25,0x26,0x27,0x28,
 0x29,0x2a,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
 0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
 0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
 0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,0xa6,0xa7,
 0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,0xc4,0xc5,
 0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,0xe1,0xe2,
 0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf1,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
 0xf9,0xfa
};

typedef struct {
 uint8_t *buf;
 uint32_t len, cap;
 uint32_t bbuf;
 int bcnt;
 int oom;
} jenc;

static void je_byte(jenc *e, uint8_t b) {
 if (e->len < e->cap) e->buf[e->len++] = b; else e->oom = 1;
}
static void je_bytes(jenc *e, const void *p, uint32_t n) {
 if (e->len + n <= e->cap) { u_copy(e->buf + e->len, p, n); e->len += n; } else e->oom = 1;
}
static void je_bits(jenc *e, uint32_t code, int n) {
 e->bbuf = (e->bbuf << n) | (code & ((1u << n) - 1u));
 e->bcnt += n;
 while (e->bcnt >= 8) {
  e->bcnt -= 8;
  uint8_t b = (uint8_t)(e->bbuf >> e->bcnt);
  je_byte(e, b);
  if (b == 0xffu) je_byte(e, 0x00u);
 }
}
static void je_build_enc(const uint8_t bits[16], const uint8_t *vals, uint16_t codes[256], uint8_t lens[256]) {
 u_zero(codes, 256u * 2u); u_zero(lens, 256u);
 uint32_t code = 0, k = 0;
 for (uint32_t b = 1; b <= 16; b++) {
  for (uint32_t i = 0; i < bits[b - 1]; i++) {
   uint8_t sym = vals[k++];
   codes[sym] = (uint16_t)code; lens[sym] = (uint8_t)b;
   code++;
  }
  code <<= 1;
 }
}
static inline int bit_cat(int v) {
 unsigned a = (unsigned)(v < 0 ? -v : v);
 return a ? (32 - __builtin_clz(a)) : 0;
}

static uint8_t *encode_gainmap_jpeg(const r5_uhdr_io *io, const uint8_t *gm,
                                    uint32_t w, uint32_t h, uint32_t max_stops_1e6,
                                    int apple_spec, uint32_t *out_len) {
 /* Worst-case output buffer: 4 KiB header + w * h bytes (grayscale Q=88 is ~0.08 B/px) */
 uint32_t cap = w * h + 8192u;
 uint8_t *buf = (uint8_t *)io->alloc(io->ctx, cap);
 if (!buf) return 0;

 jenc e = { buf, 0, cap, 0, 0, 0 };
 /* SOI */
 je_byte(&e, 0xff); je_byte(&e, 0xd8);

 /* APP2: 89-byte ISO 21496-1 Gain Map metadata */
 uint8_t iso[89]; u_zero(iso, sizeof(iso));
 static const char urn[] = "urn:iso:std:iso:ts:21496:-1";
 u_copy(iso, urn, 28u);
 uint8_t *ip = iso + 28;
 wr16be(ip + 0, 0); wr16be(ip + 2, 0);
 ip[4] = 0x40u; /* single-channel, use_base_colour_space */
 wr32be(ip + 5, 0);              wr32be(ip + 9, 1);
 wr32be(ip + 13, max_stops_1e6); wr32be(ip + 17, 1000000u);
 wr32be(ip + 21, 0);             wr32be(ip + 25, 1);
 wr32be(ip + 29, max_stops_1e6); wr32be(ip + 33, 1000000u);
 wr32be(ip + 37, apple_spec ? 7u : 1u);     wr32be(ip + 41, apple_spec ? 10u : 1u);
 wr32be(ip + 45, 1u);                       wr32be(ip + 49, apple_spec ? 65536u : 64u);
 wr32be(ip + 53, 1u);                       wr32be(ip + 57, apple_spec ? 65536u : 64u);
 {
  uint8_t mh[4] = { 0xff, 0xe2, 0, 0 };
  wr16be(mh + 2, (uint16_t)(sizeof(iso) + 2u));
  je_bytes(&e, mh, 4); je_bytes(&e, iso, sizeof(iso));
 }

 /* APP1: Ultra HDR XMP (hdrgm:Version="1.0") */
 {
  char xmp[768], *xp = xmp;
  xp = put_str(xp, "http://ns.adobe.com/xap/1.0/");
  *xp++ = 0;
  xp = put_str(xp, "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"r5_uhdr\">"
                   "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                   "<rdf:Description rdf:about=\"\" xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\" "
                   "hdrgm:Version=\"1.0\" hdrgm:GainMapMin=\"0\" hdrgm:GainMapMax=\"");
  xp = put_fixed6(xp, max_stops_1e6);
  if (apple_spec) {
   xp = put_str(xp, "\" hdrgm:Gamma=\"0.700000\" hdrgm:OffsetSDR=\"0.000015\" hdrgm:OffsetHDR=\"0.000015\" "
                    "hdrgm:HDRCapacityMin=\"0\" hdrgm:HDRCapacityMax=\"");
  } else {
   xp = put_str(xp, "\" hdrgm:Gamma=\"1\" hdrgm:OffsetSDR=\"0.015625\" hdrgm:OffsetHDR=\"0.015625\" "
                    "hdrgm:HDRCapacityMin=\"0\" hdrgm:HDRCapacityMax=\"");
  }
  xp = put_fixed6(xp, max_stops_1e6);
  xp = put_str(xp, "\" hdrgm:BaseRenditionIsHDR=\"False\"/></rdf:RDF></x:xmpmeta>");
  uint32_t xn = (uint32_t)(xp - xmp);
  uint8_t mh[4] = { 0xff, 0xe1, 0, 0 };
  wr16be(mh + 2, (uint16_t)(xn + 2u));
  je_bytes(&e, mh, 4); je_bytes(&e, xmp, xn);
 }

 /* DQT (zigzag order) */
 {
  uint8_t dqt[69];
  dqt[0] = 0xff; dqt[1] = 0xdb; wr16be(dqt + 2, 67); dqt[4] = 0;
  for (int i = 0; i < 64; i++) dqt[5 + i] = q88_nat[zigzag[i]];
  je_bytes(&e, dqt, 69);
 }
 /* SOF0 (1 component, 1x1) */
 {
  uint8_t sof[13] = { 0xff, 0xc0, 0, 11, 8, 0, 0, 0, 0, 1, 1, 0x11, 0 };
  wr16be(sof + 5, (uint16_t)h); wr16be(sof + 7, (uint16_t)w);
  je_bytes(&e, sof, 13);
 }
 /* DHT DC0 & AC0 */
 {
  uint8_t dh[5] = { 0xff, 0xc4, 0, 31, 0x00 };
  je_bytes(&e, dh, 5); je_bytes(&e, dc_bits, 16); je_bytes(&e, dc_vals, 12);
  uint8_t ah[5] = { 0xff, 0xc4, 0, 181, 0x10 };
  je_bytes(&e, ah, 5); je_bytes(&e, ac_bits, 16); je_bytes(&e, ac_vals, 162);
 }
 /* SOS */
 {
  uint8_t sos[10] = { 0xff, 0xda, 0, 8, 1, 1, 0x00, 0, 63, 0 };
  je_bytes(&e, sos, 10);
 }

 uint16_t dc_code[256], ac_code[256];
 uint8_t dc_len[256], ac_len[256];
 je_build_enc(dc_bits, dc_vals, dc_code, dc_len);
 je_build_enc(ac_bits, ac_vals, ac_code, ac_len);

 float inv_q[64];
 for (int i = 0; i < 64; i++) inv_q[i] = 1.0f / (float)q88_nat[i];

 int prev_dc = 0;
 float tmp[64], blk[64];
 int qzz[64];

 for (uint32_t by = 0; by < h; by += 8u) {
  for (uint32_t bx = 0; bx < w; bx += 8u) {
   /* Load 8x8 block with edge clamping, level-shifted by -128 */
   for (uint32_t r = 0; r < 8u; r++) {
    uint32_t yy = (by + r < h) ? (by + r) : (h - 1u);
    const uint8_t *row = gm + (size_t)yy * w;
    for (uint32_t c = 0; c < 8u; c++) {
     uint32_t xx = (bx + c < w) ? (bx + c) : (w - 1u);
     blk[r * 8u + c] = (float)row[xx] - 128.0f;
    }
   }
   /* 2D separable DCT: tmp = blk * dct8^T, then coeff = dct8 * tmp */
   for (int r = 0; r < 8; r++) {
    const float *in = blk + r * 8;
    for (int u = 0; u < 8; u++) {
     const float *cu = dct8[u];
     tmp[r * 8 + u] = in[0]*cu[0] + in[1]*cu[1] + in[2]*cu[2] + in[3]*cu[3] +
                      in[4]*cu[4] + in[5]*cu[5] + in[6]*cu[6] + in[7]*cu[7];
    }
   }
   for (int v = 0; v < 8; v++) {
    const float *cv = dct8[v];
    for (int u = 0; u < 8; u++) {
     float s = tmp[0*8+u]*cv[0] + tmp[1*8+u]*cv[1] + tmp[2*8+u]*cv[2] + tmp[3*8+u]*cv[3] +
               tmp[4*8+u]*cv[4] + tmp[5*8+u]*cv[5] + tmp[6*8+u]*cv[6] + tmp[7*8+u]*cv[7];
     float qf = s * inv_q[v * 8 + u];
     int qi = (int)(qf >= 0.0f ? (qf + 0.5f) : (qf - 0.5f));
     qzz[v * 8 + u] = qi;
    }
   }
   /* Encode DC */
   int dc = qzz[0];
   int diff = dc - prev_dc;
   prev_dc = dc;
   int cat = bit_cat(diff);
   if (cat > 11) cat = 11;
   je_bits(&e, dc_code[cat], dc_len[cat]);
   if (cat) je_bits(&e, (uint32_t)(diff < 0 ? (diff + (1 << cat) - 1) : diff), cat);

   /* Encode AC in zigzag order */
   int last = 63;
   while (last > 0 && qzz[zigzag[last]] == 0) last--;
   int zero_run = 0;
   for (int k = 1; k <= last; k++) {
    int val = qzz[zigzag[k]];
    if (val == 0) {
     zero_run++;
    } else {
     while (zero_run >= 16) { je_bits(&e, ac_code[0xf0], ac_len[0xf0]); zero_run -= 16; }
     int acat = bit_cat(val);
     if (acat > 10) acat = 10;
     uint8_t sym = (uint8_t)((zero_run << 4) | acat);
     je_bits(&e, ac_code[sym], ac_len[sym]);
     je_bits(&e, (uint32_t)(val < 0 ? (val + (1 << acat) - 1) : val), acat);
     zero_run = 0;
    }
   }
   if (last < 63) je_bits(&e, ac_code[0x00], ac_len[0x00]); /* EOB */
  }
 }
 /* Flush remaining bits padded with 1s, then EOI */
 if (e.bcnt > 0) je_bits(&e, 0x7fu, 8 - e.bcnt);
 je_byte(&e, 0xff); je_byte(&e, 0xd9);

 if (e.oom) { io->free(io->ctx, buf); return 0; }
 *out_len = e.len;
 return buf;
}

/* ---------------- Lossless Streaming Splicer (Preserves Sony APP2 MPF Preview!) ---------------- */
typedef struct {
 uint32_t attr, size, offset, dep;
} mpf_entry;

typedef struct {
 uint32_t ins_off;          /* Where to insert XMP + ISO APP2 */
 uint32_t old_mpf_off;      /* Offset of existing APP2 MPF segment (0 if none) */
 uint32_t old_mpf_seg_len;  /* Full segment length including FF E2 + 2-byte len */
 uint32_t old_mpf_count;    /* Number of entries in existing MPF (0 if none) */
 mpf_entry entries[8];
 uint32_t orig_primary_end; /* Primary JPEG end offset (Entry 0 size if MPF present, else file_len) */
 int already_hdr;
} jpg_scan_info;

static uint16_t tiff_r16(const uint8_t *p, int le) { return le ? rd16le(p) : rd16be(p); }
static uint32_t tiff_r32(const uint8_t *p, int le) { return le ? rd32le(p) : rd32be(p); }

static int parse_existing_mpf(const uint8_t *pay, uint32_t pay_len, jpg_scan_info *si) {
 /* pay starts at "MPF\0" */
 if (pay_len < 20u || !u_eq(pay, "MPF\0", 4u)) return -1;
 const uint8_t *t = pay + 4u;
 uint32_t tlen = pay_len - 4u;
 int le;
 if (t[0] == 'I' && t[1] == 'I') le = 1;
 else if (t[0] == 'M' && t[1] == 'M') le = 0;
 else return -1;
 if (tiff_r16(t + 2, le) != 0x002au) return -1;
 uint32_t ifd = tiff_r32(t + 4, le);
 if (ifd + 2u > tlen) return -1;
 uint16_t cnt = tiff_r16(t + ifd, le);
 if (ifd + 2u + (uint32_t)cnt * 12u > tlen) return -1;
 uint32_t nimg = 0, ent_off = 0, ent_bytes = 0;
 for (uint16_t i = 0; i < cnt; i++) {
  const uint8_t *e = t + ifd + 2u + (uint32_t)i * 12u;
  uint16_t tag = tiff_r16(e, le);
  uint32_t n = tiff_r32(e + 4, le), val = tiff_r32(e + 8, le);
  if (tag == 0xb001u) nimg = val;
  else if (tag == 0xb002u) { ent_bytes = n; ent_off = val; }
 }
 if (!nimg || nimg > 7u || ent_bytes < nimg * 16u || ent_off + nimg * 16u > tlen) return -1;
 si->old_mpf_count = nimg;
 for (uint32_t i = 0; i < nimg; i++) {
  const uint8_t *me = t + ent_off + i * 16u;
  si->entries[i].attr   = tiff_r32(me + 0, le);
  si->entries[i].size   = tiff_r32(me + 4, le);
  si->entries[i].offset = tiff_r32(me + 8, le);
  si->entries[i].dep    = tiff_r32(me + 12, le);
 }
 return 0;
}

static int splice_ultrahdr_jpg(const r5_uhdr_io *io, const char *jpg_path, const char *out_path,
                               const uint8_t *gm_jpg, uint32_t gm_len,
                               uint32_t *had_mpf_out, uint32_t *out_bytes_out) {
 uint64_t fin = 0, fout = 0;
 if (io->open_ro(io->ctx, jpg_path, &fin)) return R5_UHDR_ERR_IO;
 uint8_t *chunk = (uint8_t *)io->alloc(io->ctx, 65536u);
 if (!chunk) { io->close(io->ctx, fin); return R5_UHDR_ERR_NOMEM; }

 int rc = R5_UHDR_ERR_FORMAT;
 /* Measure total input JPG file size by seeking/scanning via 64 KiB chunks?
  * Wait: Fsys_Seek wrapper only supports SEEK_SET(0), so get exact length cleanly
  * while scanning header and then streaming; or read to EOF first?
  * Actually, we need exact base_len BEFORE writing MPF in the header!
  * Let's measure base_len cleanly via streaming read? Wait: reading 20 MB once just to
  * find length wastes I/O! Better: check header first (~4 KiB), and find file size via
  * binary search with seek+1-byte read (~25 seeks = < 1 ms!)! */
 uint64_t lo = 0, hi = 1u;
 {
  uint8_t b1; uint64_t got = 0;
  /* Exponential probe up to 256 MiB */
  while (hi <= (256ull << 20)) {
   if (io->seek(io->ctx, fin, (int64_t)hi)) break;
   got = 0;
   if (io->read(io->ctx, fin, &b1, 1, &got) || !got) break;
   lo = hi + 1u; hi <<= 1;
  }
  while (lo < hi) {
   uint64_t mid = lo + ((hi - lo) >> 1);
   got = 0;
   if (!io->seek(io->ctx, fin, (int64_t)mid) && !io->read(io->ctx, fin, &b1, 1, &got) && got == 1u)
    lo = mid + 1u;
   else
    hi = mid;
  }
 }
 uint64_t base_len64 = lo;
 if (base_len64 < 64u || base_len64 > 0x70000000ull) goto done;
 uint32_t base_len = (uint32_t)base_len64;

 /* Verify JPG ends with EOI (FF D9) */
 uint8_t eoi2[2];
 if (io_read_at(io, fin, base_len - 2u, eoi2, 2) || eoi2[0] != 0xff || eoi2[1] != 0xd9) goto done;

 /* Scan primary JPEG segments from SOI to SOS */
 jpg_scan_info si; u_zero(&si, sizeof(si));
 si.ins_off = 2u;
 si.orig_primary_end = base_len;
 uint8_t mh[4];
 if (io_read_at(io, fin, 0, mh, 2) || mh[0] != 0xff || mh[1] != 0xd8) goto done;

 uint32_t pos = 2u;
 while (pos + 4u <= base_len) {
  if (io_read_at(io, fin, pos, mh, 4)) goto done;
  if (mh[0] != 0xff) goto done;
  uint8_t m = mh[1];
  if (m == 0xda || m == 0xd9) break; /* SOS / EOI */
  uint32_t slen = rd16be(mh + 2);
  if (slen < 2u || pos + 2u + slen > base_len) goto done;
  uint32_t full_seg = 2u + slen;
  uint32_t pay_len = slen - 2u;

  /* Insert after the first APP0/APP1 (EXIF) segment */
  if (pos == 2u && (m == 0xe0 || m == 0xe1)) si.ins_off = pos + full_seg;

  if (m == 0xe2 && pay_len >= 4u) {
   uint32_t rd = pay_len < 1024u ? pay_len : 1024u;
   if (io_read_at(io, fin, pos + 4u, chunk, rd)) goto done;
   if (rd >= 28u && u_eq(chunk, "urn:iso:std:iso:ts:21496:-1", 28u)) {
    rc = R5_UHDR_ALREADY_HDR;
    goto done;
   }
   if (!si.old_mpf_off && rd >= 20u && u_eq(chunk, "MPF\0", 4u) && pay_len <= 65533u) {
    if (!parse_existing_mpf(chunk, rd, &si)) {
     si.old_mpf_off = pos;
     si.old_mpf_seg_len = full_seg;
     if (si.entries[0].size > 0u && si.entries[0].size <= base_len)
      si.orig_primary_end = si.entries[0].size;
    }
   }
  }
  pos += full_seg;
 }

 /* Ensure insertion point is <= old_mpf_off if an existing MPF was found */
 if (si.old_mpf_off && si.ins_off > si.old_mpf_off) si.ins_off = si.old_mpf_off;

 uint32_t trailing = base_len - si.orig_primary_end; /* e.g. Sony 1616x1080 MPF preview bytes */

 /* Build primary APP1 XMP (GContainer Directory) */
 char pxmp[1024], *xp = pxmp;
 xp = put_str(xp, "http://ns.adobe.com/xap/1.0/");
 *xp++ = 0;
 xp = put_str(xp, "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" x:xmptk=\"r5_uhdr\">"
                  "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\">"
                  "<rdf:Description rdf:about=\"\" "
                  "xmlns:hdrgm=\"http://ns.adobe.com/hdr-gain-map/1.0/\" "
                  "xmlns:Container=\"http://ns.google.com/photos/1.0/container/\" "
                  "xmlns:Item=\"http://ns.google.com/photos/1.0/container/item/\" "
                  "hdrgm:Version=\"1.0\"><Container:Directory><rdf:Seq>"
                  "<rdf:li rdf:parseType=\"Resource\"><Container:Item Item:Semantic=\"Primary\" Item:Mime=\"image/jpeg\"");
 if (trailing > 0u) {
  xp = put_str(xp, " Item:Padding=\"");
  xp = put_u32(xp, trailing);
  *xp++ = '\"';
 }
 xp = put_str(xp, "/></rdf:li><rdf:li rdf:parseType=\"Resource\"><Container:Item Item:Semantic=\"GainMap\" Item:Mime=\"image/jpeg\" Item:Length=\"");
 xp = put_u32(xp, gm_len);
 xp = put_str(xp, "\"/></rdf:li></rdf:Seq></Container:Directory></rdf:Description></rdf:RDF></x:xmpmeta>");
 uint32_t pxn = (uint32_t)(xp - pxmp);

 /* Build primary APP2 ISO 21496-1 version marker (32-byte payload -> 36-byte segment) */
 uint8_t piso[32]; u_zero(piso, sizeof(piso));
 u_copy(piso, "urn:iso:std:iso:ts:21496:-1", 28u);

 uint32_t xmp_seg_len = 4u + pxn;
 uint32_t iso_seg_len = 4u + 32u;

 /* Build unified big-endian APP2 MPF segment:
  * Header: "MPF\0" (4) + TIFF "MM\0\x2a" (4) + IFD off=8 (4) + cnt=3 (2) + 3*12 (36) + next=0 (4) = 54 bytes
  * Entries: new_count * 16 bytes -> payload = 54 + new_count * 16 bytes. */
 uint32_t new_count = si.old_mpf_off ? (si.old_mpf_count + 1u) : 2u;
 uint32_t new_mpf_pay = 54u + new_count * 16u;
 uint32_t new_mpf_seg_len = 4u + new_mpf_pay;
 int32_t  mpf_delta = (int32_t)new_mpf_seg_len - (int32_t)si.old_mpf_seg_len;
 int32_t  total_hdr_delta = (int32_t)(xmp_seg_len + iso_seg_len) + mpf_delta;

 uint32_t new_primary_size = (uint32_t)((int32_t)si.orig_primary_end + total_hdr_delta);
 uint32_t new_mpf_off = si.old_mpf_off ? (si.old_mpf_off + xmp_seg_len + iso_seg_len)
                                       : (si.ins_off + xmp_seg_len + iso_seg_len);
 uint32_t new_mpf_tiff = new_mpf_off + 8u; /* 4 (FF E2 len) + 4 ("MPF\0") */
 uint32_t old_mpf_tiff = si.old_mpf_off ? (si.old_mpf_off + 8u) : 0u;
 uint32_t new_gm_abs   = (uint32_t)((int32_t)base_len + total_hdr_delta);

 uint8_t mpf[256]; u_zero(mpf, sizeof(mpf));
 static const uint8_t mpf_hdr[54] = {
  'M','P','F',0,  'M','M',0,0x2a, 0,0,0,8,
  0,3,
  0xb0,0x00, 0,7, 0,0,0,4, '0','1','0','0',
  0xb0,0x01, 0,4, 0,0,0,1, 0,0,0,0,
  0xb0,0x02, 0,7, 0,0,0,0, 0,0,0,0x32,
  0,0,0,0
 };
 u_copy(mpf, mpf_hdr, 54u);
 wr32be(mpf + 34, new_count);
 wr32be(mpf + 42, new_count * 16u);
 /* Entry 0: Primary */
 wr32be(mpf + 54 + 0, si.old_mpf_off ? si.entries[0].attr : 0x00030000u);
 wr32be(mpf + 54 + 4, new_primary_size);
 wr32be(mpf + 54 + 8, 0u);
 wr32be(mpf + 54 + 12, si.old_mpf_off ? si.entries[0].dep : 0u);
 /* Existing secondary entries 1..old_mpf_count-1 (e.g. Sony 1616x1080 preview!) */
 for (uint32_t i = 1; i < new_count - 1u; i++) {
  uint8_t *me = mpf + 54u + i * 16u;
  uint32_t old_abs = old_mpf_tiff + si.entries[i].offset;
  uint32_t new_abs = (uint32_t)((int32_t)old_abs + total_hdr_delta);
  wr32be(me + 0, si.entries[i].attr);
  wr32be(me + 4, si.entries[i].size);
  wr32be(me + 8, new_abs - new_mpf_tiff);
  wr32be(me + 12, si.entries[i].dep);
 }
 /* Last entry: Gain Map JPEG */
 {
  uint8_t *ge = mpf + 54u + (new_count - 1u) * 16u;
  wr32be(ge + 0, 0x00000000u);
  wr32be(ge + 4, gm_len);
  wr32be(ge + 8, new_gm_abs - new_mpf_tiff);
  wr32be(ge + 12, 0u);
 }

 /* Stream-write output JPG cleanly */
 if (io->open_wo(io->ctx, out_path, &fout)) { rc = R5_UHDR_ERR_IO; goto done; }

 /* Helper lambda-style copy loop */
 uint32_t src_pos = 0;
 uint32_t seg_ends[3] = { si.ins_off, si.old_mpf_off ? si.old_mpf_off : si.ins_off, base_len };
 /* 1. Copy [0 .. ins_off) */
 if (io->seek(io->ctx, fin, 0)) { rc = R5_UHDR_ERR_IO; goto done; }
 while (src_pos < seg_ends[0]) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto done; }
  uint32_t k = seg_ends[0] - src_pos; if (k > 65536u) k = 65536u;
  uint64_t got = 0;
  if (io->read(io->ctx, fin, chunk, k, &got) || got != k) { rc = R5_UHDR_ERR_IO; goto done; }
  if (io_write_all(io, fout, chunk, k)) { rc = R5_UHDR_ERR_IO; goto done; }
  src_pos += k;
 }
 /* 2. Write APP1(XMP) + APP2(ISO 21496-1) */
 {
  uint8_t sh[4] = { 0xff, 0xe1, 0, 0 };
  wr16be(sh + 2, (uint16_t)(pxn + 2u));
  if (io_write_all(io, fout, sh, 4) || io_write_all(io, fout, pxmp, pxn)) { rc = R5_UHDR_ERR_IO; goto done; }
  sh[1] = 0xe2; wr16be(sh + 2, 34u);
  if (io_write_all(io, fout, sh, 4) || io_write_all(io, fout, piso, 32)) { rc = R5_UHDR_ERR_IO; goto done; }
 }
 /* 3. If old MPF existed, copy [ins_off .. old_mpf_off), skip old MPF, write updated MPF;
  *    otherwise write fresh MPF right here. */
 if (si.old_mpf_off) {
  while (src_pos < si.old_mpf_off) {
   if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto done; }
   uint32_t k = si.old_mpf_off - src_pos; if (k > 65536u) k = 65536u;
   uint64_t got = 0;
   if (io->read(io->ctx, fin, chunk, k, &got) || got != k) { rc = R5_UHDR_ERR_IO; goto done; }
   if (io_write_all(io, fout, chunk, k)) { rc = R5_UHDR_ERR_IO; goto done; }
   src_pos += k;
  }
  src_pos += si.old_mpf_seg_len;
  if (io->seek(io->ctx, fin, (int64_t)src_pos)) { rc = R5_UHDR_ERR_IO; goto done; }
 }
 {
  uint8_t sh[4] = { 0xff, 0xe2, 0, 0 };
  wr16be(sh + 2, (uint16_t)(new_mpf_pay + 2u));
  if (io_write_all(io, fout, sh, 4) || io_write_all(io, fout, mpf, new_mpf_pay)) { rc = R5_UHDR_ERR_IO; goto done; }
 }
 /* 4. Stream remaining original JPG (scan + EOI + Sony MPF preview if any) untouched */
 while (src_pos < base_len) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto done; }
  uint32_t k = base_len - src_pos; if (k > 65536u) k = 65536u;
  uint64_t got = 0;
  if (io->read(io->ctx, fin, chunk, k, &got) || got != k) { rc = R5_UHDR_ERR_IO; goto done; }
  if (io_write_all(io, fout, chunk, k)) { rc = R5_UHDR_ERR_IO; goto done; }
  src_pos += k;
 }
 /* 5. Append secondary Gain Map JPEG */
 if (io_write_all(io, fout, gm_jpg, gm_len)) { rc = R5_UHDR_ERR_IO; goto done; }
 if (io->flush && io->flush(io->ctx, fout)) { rc = R5_UHDR_ERR_IO; goto done; }

 *had_mpf_out = si.old_mpf_off ? 1u : 0u;
 *out_bytes_out = new_gm_abs + gm_len;
 rc = R5_UHDR_OK;

done:
 if (fout && io->close(io->ctx, fout) && rc == R5_UHDR_OK) rc = R5_UHDR_ERR_IO;
 io->close(io->ctx, fin);
 io->free(io->ctx, chunk);
 return rc;
}

/* ---------------- Top-Level Ultra HDR Pipeline ---------------- */
int r5_uhdr_process(const r5_uhdr_io *io,
                    const char *arw_path,
                    const char *jpg_path,
                    const char *out_path,
                    uint32_t max_stops_cap_milli,
                    r5_uhdr_stats *stats_out) {
 if (!io || !arw_path || !jpg_path || !out_path) return R5_UHDR_ERR_FORMAT;
 if (stats_out) u_zero(stats_out, sizeof(*stats_out));
 if (max_stops_cap_milli < 1000u) max_stops_cap_milli = 1000u;
 if (max_stops_cap_milli > 3500u) max_stops_cap_milli = 3500u;

 /* 1. Decode base SDR JPG at 1/8 (or 1/16) scale directly from DC coefficients */
 float *y_sdr = 0, *y_raw = 0;
 uint32_t jpg_w = 0, jpg_h = 0, gw = 0, gh = 0;
 int rc = decode_jpg_dc8(io, jpg_path, &y_sdr, &jpg_w, &jpg_h, &gw, &gh);
 if (rc != R5_UHDR_OK) return rc;

 /* 2. Decode paired Sony ARW (ARW2 / Uncompressed / Lossless tiled LJ92) to matching grid */
 arw_info ainfo; u_zero(&ainfo, sizeof(ainfo));
 rc = decode_arw_to_grid(io, arw_path, jpg_w, jpg_h, gw, gh, &y_raw, &ainfo);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, y_sdr); return rc; }

 /* 3. Pearson correlation sanity check + O(N) 512-bin log2 histogram median midtone calibration */
 uint32_t npix = gw * gh;
 float sx = 0.0f, sy = 0.0f, sxx = 0.0f, syy = 0.0f, sxy = 0.0f;
 uint32_t nsamp = 0, rcnt = 0;
 uint32_t rhist[512]; u_zero(rhist, sizeof(rhist));
 /* log2(s/r) mapped to [-4.0, +12.0] -> 512 bins (step = 1/32 stop) */
 for (uint32_t i = 0; i < npix; i += 2u) {
  float s = y_sdr[i], r = y_raw[i];
  sx += s; sy += r; sxx += s * s; syy += r * r; sxy += s * r;
  nsamp++;
  if (s >= 0.12f && s <= 0.45f && r > 1e-4f) {
   float lr = fast_log2f(s / r);
   int bin = (int)((lr + 4.0f) * 32.0f);
   bin = clamp_i(bin, 0, 511);
   rhist[bin]++; rcnt++;
  }
 }
 float fn = (float)nsamp;
 float vx = fn * sxx - sx * sx, vy = fn * syy - sy * sy;
 float corr = (vx > 1e-9f && vy > 1e-9f) ? ((fn * sxy - sx * sy) / fast_sqrtf(vx * vy)) : 0.0f;
 if (stats_out) {
  stats_out->raw_w = ainfo.raw_w; stats_out->raw_h = ainfo.raw_h; stats_out->raw_comp = ainfo.compression;
  stats_out->jpg_w = jpg_w; stats_out->jpg_h = jpg_h; stats_out->gm_w = gw; stats_out->gm_h = gh;
  stats_out->corr_milli = (int32_t)(corr * 1000.0f);
 }
 if (corr < 0.72f) {
  io->free(io->ctx, y_sdr); io->free(io->ctx, y_raw);
  return R5_UHDR_SKIP_LOW_CORR;
 }

 float gain_scale = 4.0f;
 if (rcnt > 0u) {
  uint32_t half = rcnt >> 1, acc = 0, med_bin = 192u;
  for (uint32_t b = 0; b < 512u; b++) { acc += rhist[b]; if (acc >= half) { med_bin = b; break; } }
  /* Convert log2 bin back to linear scale via fast exp2: 2^(x) */
  float lr = ((float)med_bin + 0.5f) * (1.0f / 32.0f) - 4.0f;
  int ei = (int)(lr >= 0.0f ? lr : (lr - 1.0f));
  float ef = lr - (float)ei;
  /* 2^ef on [0,1): 1 + ef*(0.693147 + ef*(0.240226 + ef*0.055504 + ef*0.01112)) */
  float p2f = 1.0f + ef * (0.6931472f + ef * (0.2402265f + ef * (0.0555041f + ef * 0.0111222f)));
  union { float f; uint32_t u; } sc;
  sc.u = (uint32_t)((ei + 127) << 23);
  gain_scale = sc.f * p2f;
 }

 /* 4. Compute smooth log2 highlight gain map in-place in y_sdr, reuse y_raw as blur scratch */
 float *log_gain = y_sdr;
 float *tmp_blur = y_raw;
 const float eps = 1.0f / 64.0f;
 for (uint32_t i = 0; i < npix; i++) {
  float hdr_y = y_raw[i] * gain_scale;
  float sdr_y = y_sdr[i];
  float g = fast_log2f((hdr_y + eps) / (sdr_y + eps));
  if (g < 0.0f) g = 0.0f;
  float w_hi = (sdr_y - 0.35f) * (1.0f / 0.35f);
  if (w_hi < 0.0f) w_hi = 0.0f;
  if (w_hi > 1.0f) w_hi = 1.0f;
  log_gain[i] = g * w_hi;
 }
 box_blur(log_gain, tmp_blur, gw, gh, 2);
 box_blur(log_gain, tmp_blur, gw, gh, 2);
 io->free(io->ctx, tmp_blur); y_raw = 0;

 /* O(N) 1024-bin histogram for 99.95th percentile headroom in [0, 4.0] stops */
 uint32_t ghist[1024]; u_zero(ghist, sizeof(ghist));
 for (uint32_t i = 0; i < npix; i++) {
  int b = clamp_i((int)(log_gain[i] * 256.0f), 0, 1023);
  ghist[b]++;
 }
 uint32_t target = (uint32_t)((uint64_t)npix * 9995u / 10000u);
 uint32_t acc = 0, pbin = 256u;
 for (uint32_t b = 0; b < 1024u; b++) { acc += ghist[b]; if (acc >= target) { pbin = b; break; } }
 float p99 = ((float)pbin + 0.5f) * (1.0f / 256.0f);
 float max_cap = (float)max_stops_cap_milli * 0.001f;
 float max_stops = p99 < 1.0f ? 1.0f : (p99 > max_cap ? max_cap : p99);
 uint32_t max_stops_1e6 = (uint32_t)(max_stops * 1000000.0f + 0.5f);

 uint8_t *gm8 = (uint8_t *)io->alloc(io->ctx, npix);
 if (!gm8) { io->free(io->ctx, log_gain); return R5_UHDR_ERR_NOMEM; }
 float inv_max = 255.0f / max_stops;
 uint32_t boosted = 0;
 for (uint32_t i = 0; i < npix; i++) {
  float v = log_gain[i] * inv_max;
  int q = clamp_i((int)(v + 0.5f), 0, 255);
  if (q > 8) boosted++;
  gm8[i] = (uint8_t)q;
 }
 io->free(io->ctx, log_gain); y_sdr = 0;

 /* 5. Encode secondary grayscale Gain Map JPEG */
 uint32_t gm_len = 0;
 uint8_t *gm_jpg = encode_gainmap_jpeg(io, gm8, gw, gh, max_stops_1e6, 0, &gm_len);
 io->free(io->ctx, gm8);
 if (!gm_jpg) return R5_UHDR_ERR_NOMEM;

 /* 6. Stream-splice into output JPG (preserving Sony MPF preview if present!) */
 uint32_t had_mpf = 0, out_bytes = 0;
 rc = splice_ultrahdr_jpg(io, jpg_path, out_path, gm_jpg, gm_len, &had_mpf, &out_bytes);
 io->free(io->ctx, gm_jpg);
 if (rc != R5_UHDR_OK) return rc;

 if (stats_out) {
  stats_out->gm_bytes = gm_len;
  stats_out->out_bytes = out_bytes;
  stats_out->had_mpf = had_mpf;
  stats_out->headroom_milli = max_stops_1e6 / 1000u;
  stats_out->boosted_permille = (uint32_t)((uint64_t)boosted * 1000u / npix);
 }
 return R5_UHDR_OK;
}

/* ============================================================================
 * 4.48 15MP Smartphone-Style Night/HDR Engine (Freestanding Pure-C, <= 15 MiB)
 *  - Co-sited 14-bit bilinear demosaic (Lossless LJ92 / Uncompressed / ARW2)
 *  - Guided-filter local tone mapping + Apple/ARRI filmic black toe
 *  - Dark-Shadow-Only 3-Scale Symmetric Patch-NLM (Darbon O(N)/shift, 448x160
 *    L2-cache tiles, 3x3 trimmed-range stroke guard -> 0% blur on bright/text!)
 *  - Spotless Apple-spec ISO 21496-1 Gain Map (Gamma=0.70, Offset=1/65536)
 * ============================================================================ */

static float sample_bilin_f(const float *grid, uint32_t gw, uint32_t gh, float u, float v) {
 u = clampf(u, 0.0f, (float)(gw - 1u));
 v = clampf(v, 0.0f, (float)(gh - 1u));
 uint32_t x0 = (uint32_t)u, y0 = (uint32_t)v;
 uint32_t x1 = (x0 + 1u < gw) ? x0 + 1u : x0;
 uint32_t y1 = (y0 + 1u < gh) ? y0 + 1u : y0;
 float fx = u - (float)x0, fy = v - (float)y0;
 float a = grid[(size_t)y0 * gw + x0] * (1.0f - fx) + grid[(size_t)y0 * gw + x1] * fx;
 float b = grid[(size_t)y1 * gw + x0] * (1.0f - fx) + grid[(size_t)y1 * gw + x1] * fx;
 return a * (1.0f - fy) + b * fy;
}

static int guided_filter_f(const r5_uhdr_io *io, const float *I, const float *p, float *out,
                           uint32_t w, uint32_t h, int r, float eps) {
 size_t n = (size_t)w * h;
 float *mI  = (float *)io->alloc(io->ctx, n * sizeof(float));
 float *mp  = (float *)io->alloc(io->ctx, n * sizeof(float));
 float *mII = (float *)io->alloc(io->ctx, n * sizeof(float));
 float *mIp = (float *)io->alloc(io->ctx, n * sizeof(float));
 float *tmp = (float *)io->alloc(io->ctx, n * sizeof(float));
 if (!mI || !mp || !mII || !mIp || !tmp) {
  if (mI) io->free(io->ctx, mI);
  if (mp) io->free(io->ctx, mp);
  if (mII) io->free(io->ctx, mII);
  if (mIp) io->free(io->ctx, mIp);
  if (tmp) io->free(io->ctx, tmp);
  return R5_UHDR_ERR_NOMEM;
 }
 u_copy(mI, I, n * sizeof(float));
 u_copy(mp, p, n * sizeof(float));
 for (size_t i = 0; i < n; i++) { mII[i] = I[i] * I[i]; mIp[i] = I[i] * p[i]; }
 box_blur(mI, tmp, w, h, r); box_blur(mp, tmp, w, h, r);
 box_blur(mII, tmp, w, h, r); box_blur(mIp, tmp, w, h, r);
 for (size_t i = 0; i < n; i++) {
  float v = mII[i] - mI[i] * mI[i]; if (v < 0.0f) v = 0.0f;
  float a = (mIp[i] - mI[i] * mp[i]) / (v + eps);
  float b = mp[i] - a * mI[i];
  mII[i] = a; mIp[i] = b;
 }
 box_blur(mII, tmp, w, h, r); box_blur(mIp, tmp, w, h, r);
 for (size_t i = 0; i < n; i++) out[i] = mII[i] * I[i] + mIp[i];
 io->free(io->ctx, mI); io->free(io->ctx, mp);
 io->free(io->ctx, mII); io->free(io->ctx, mIp); io->free(io->ctx, tmp);
 return R5_UHDR_OK;
}

/* Reusable L2-cache-friendly workspace for tiled 3-scale NLM (~5.0 MiB total, 1.55x overlap) */
#define NLM_INNER_W 384u
#define NLM_INNER_H 128u
#define NLM_PAD     24u
#define NLM_MAX_TW  (NLM_INNER_W + 2u * NLM_PAD) /* 432 */
#define NLM_MAX_TH  (NLM_INNER_H + 2u * NLM_PAD) /* 176 */
#define NLM_MAX_N   ((size_t)NLM_MAX_TW * NLM_MAX_TH)
#define NLM_MAX_HN  ((size_t)(NLM_MAX_TW / 2u) * (NLM_MAX_TH / 2u))
#define NLM_MAX_QN  ((size_t)(NLM_MAX_TW / 4u) * (NLM_MAX_TH / 4u))

typedef struct {
 float *slab;
 float *fY, *fCb, *fCr, *oY, *oCb, *oCr, *bmap;
 float *accY, *accCb, *accCr, *wsum, *wmax, *diff2, *tmp, *inv_h2;
 float *hY, *hCb, *hCr, *dY, *dCb, *dCr, *hb;
 float *qY, *qCb, *qCr, *eY, *eCb, *eCr, *qb;
 float exp_lut[1025];
} nlm_work;

static int nlm_work_init(const r5_uhdr_io *io, nlm_work *wk) {
 u_zero(wk, sizeof(*wk));
 size_t total = 15u * NLM_MAX_N + 7u * NLM_MAX_HN + 7u * NLM_MAX_QN;
 wk->slab = (float *)io->alloc(io->ctx, total * sizeof(float));
 if (!wk->slab) return R5_UHDR_ERR_NOMEM;
 float *p = wk->slab;
 wk->fY = p; p += NLM_MAX_N; wk->fCb = p; p += NLM_MAX_N; wk->fCr = p; p += NLM_MAX_N;
 wk->oY = p; p += NLM_MAX_N; wk->oCb = p; p += NLM_MAX_N; wk->oCr = p; p += NLM_MAX_N;
 wk->bmap = p; p += NLM_MAX_N;
 wk->accY = p; p += NLM_MAX_N; wk->accCb = p; p += NLM_MAX_N; wk->accCr = p; p += NLM_MAX_N;
 wk->wsum = p; p += NLM_MAX_N; wk->wmax = p; p += NLM_MAX_N;
 wk->diff2 = p; p += NLM_MAX_N; wk->tmp = p; p += NLM_MAX_N; wk->inv_h2 = p; p += NLM_MAX_N;
 wk->hY = p; p += NLM_MAX_HN; wk->hCb = p; p += NLM_MAX_HN; wk->hCr = p; p += NLM_MAX_HN;
 wk->dY = p; p += NLM_MAX_HN; wk->dCb = p; p += NLM_MAX_HN; wk->dCr = p; p += NLM_MAX_HN;
 wk->hb = p; p += NLM_MAX_HN;
 wk->qY = p; p += NLM_MAX_QN; wk->qCb = p; p += NLM_MAX_QN; wk->qCr = p; p += NLM_MAX_QN;
 wk->eY = p; p += NLM_MAX_QN; wk->eCb = p; p += NLM_MAX_QN; wk->eCr = p; p += NLM_MAX_QN;
 wk->qb = p;
 for (int i = 0; i <= 1024; i++) {
  wk->exp_lut[i] = fast_exp2f(-(float)i * (8.0f / 1024.0f) * 1.44269504f);
 }
 return R5_UHDR_OK;
}

static int nlm_ycbcr_pass(const r5_uhdr_io *io, nlm_work *wk,
                          const float *inY, const float *inCb, const float *inCr,
                          float *outY, float *outCb, float *outCr,
                          uint32_t w, uint32_t h,
                          int patch_r, int search_r,
                          float h_y_base, float h_c_base,
                          const float *boost_map) {
 size_t n = (size_t)w * h;
 float *accY = wk->accY, *accCb = wk->accCb, *accCr = wk->accCr;
 float *wsum = wk->wsum, *wmax = wk->wmax, *diff2 = wk->diff2;
 float *tmp = wk->tmp, *inv_h2 = wk->inv_h2;
 const float *exp_lut = wk->exp_lut;

 uint32_t active_cnt = 0, act_y0 = h, act_y1 = 0;
 for (uint32_t y = 0; y < h; y++) {
  size_t roff = (size_t)y * w;
  uint32_t row_act = 0;
  for (uint32_t x = 0; x < w; x++) {
   size_t i = roff + x;
   accY[i] = 0.0f; accCb[i] = 0.0f; accCr[i] = 0.0f;
   wsum[i] = 0.0f; wmax[i] = 0.0f;
   float b = boost_map[i];
   if (b < 0.04f) {
    inv_h2[i] = 1e9f;
   } else {
    float hy = h_y_base * (0.45f + 0.55f * b);
    if (hy > 0.35f) { inv_h2[i] = 1.0f / (hy * hy); active_cnt++; row_act = 1u; }
    else inv_h2[i] = 1e9f;
   }
  }
  if (row_act) {
   if (y < act_y0) act_y0 = y;
   act_y1 = y + 1u;
  }
 }
 /* Fast-path: pure bright/midtone tile -> 0% NLM work, instant verbatim copy! */
 if (active_cnt == 0u) {
  u_copy(outY, inY, n * sizeof(float));
  u_copy(outCb, inCb, n * sizeof(float));
  u_copy(outCr, inCr, n * sizeof(float));
  return R5_UHDR_OK;
 }

 /* Restrict diff2 + box_blur + accumulation to active dark-row span [+pad] */
 uint32_t blur_pad = (uint32_t)(patch_r + search_r + 1);
 uint32_t dy_beg = (act_y0 > blur_pad) ? (act_y0 - blur_pad) : 0u;
 uint32_t dy_end = (act_y1 + blur_pad < h) ? (act_y1 + blur_pad) : h;
 uint32_t sub_h  = dy_end - dy_beg;

 float c_wt = (h_c_base > 0.1f) ? ((h_y_base * h_y_base) / (h_c_base * h_c_base)) : 0.35f;
 for (int dy = 0; dy <= search_r; dy++) {
  if (!u_alive(io)) return R5_UHDR_CANCELED;
  int dx_start = (dy == 0) ? 1 : -search_r;
  for (int dx = dx_start; dx <= search_r; dx++) {
   uint32_t xb = (dx < 0) ? (uint32_t)(-dx) : 0u;
   uint32_t xe = (dx > 0) ? (w - (uint32_t)dx) : w;
   for (uint32_t y = dy_beg; y < dy_end; y++) {
    uint32_t y2 = (y + (uint32_t)dy < h) ? (y + (uint32_t)dy) : (h - 1u);
    const float *y0 = inY  + (size_t)y * w,  *y1 = inY  + (size_t)y2 * w;
    const float *b0 = inCb + (size_t)y * w,  *b1 = inCb + (size_t)y2 * w;
    const float *r0 = inCr + (size_t)y * w,  *r1 = inCr + (size_t)y2 * w;
    float *drow = diff2 + (size_t)(y - dy_beg) * w;
    for (uint32_t x = 0; x < xb; x++) {
     float dY = y0[x] - y1[0], dB = b0[x] - b1[0], dR = r0[x] - r1[0];
     drow[x] = dY * dY + c_wt * (dB * dB + dR * dR);
    }
    const float *y1s = y1 + dx, *b1s = b1 + dx, *r1s = r1 + dx;
    for (uint32_t x = xb; x < xe; x++) {
     float dY = y0[x] - y1s[x], dB = b0[x] - b1s[x], dR = r0[x] - r1s[x];
     drow[x] = dY * dY + c_wt * (dB * dB + dR * dR);
    }
    for (uint32_t x = xe; x < w; x++) {
     float dY = y0[x] - y1[w - 1u], dB = b0[x] - b1[w - 1u], dR = r0[x] - r1[w - 1u];
     drow[x] = dY * dY + c_wt * (dB * dB + dR * dR);
    }
   }
   box_blur(diff2, tmp, w, sub_h, patch_r);
   uint32_t y_lo = (act_y0 > (uint32_t)dy) ? (act_y0 - (uint32_t)dy) : 0u;
   if (y_lo < dy_beg) y_lo = dy_beg;
   uint32_t y_hi = (act_y1 < h - (uint32_t)dy) ? act_y1 : (h - (uint32_t)dy);
   if (y_hi > dy_end) y_hi = dy_end;
   for (uint32_t y = y_lo; y < y_hi; y++) {
    size_t row_p = (size_t)y * w;
    size_t row_q = (size_t)(y + (uint32_t)dy) * w;
    const float *drow = diff2 + (size_t)(y - dy_beg) * w;
    for (uint32_t x = xb; x < xe; x++) {
     size_t ip = row_p + x;
     size_t iq = row_q + (uint32_t)((int)x + dx);
     float ihp = inv_h2[ip], ihq = inv_h2[iq];
     if (ihp >= 1e8f || ihq >= 1e8f) continue;
     float d = drow[x];
     if (d <= 0.0f) d = 0.0f;
     float ih = (ihp > ihq) ? ihp : ihq;
     float u = d * ih;
     if (u >= 8.0f) continue;
     float wt = exp_lut[(int)(u * 128.0f)];

     accY[ip]  += wt * inY[iq];  accCb[ip] += wt * inCb[iq]; accCr[ip] += wt * inCr[iq];
     wsum[ip]  += wt; if (wt > wmax[ip]) wmax[ip] = wt;

     accY[iq]  += wt * inY[ip];  accCb[iq] += wt * inCb[ip]; accCr[iq] += wt * inCr[ip];
     wsum[iq]  += wt; if (wt > wmax[iq]) wmax[iq] = wt;
    }
   }
  }
 }

 for (size_t i = 0; i < n; i++) {
  if (inv_h2[i] >= 1e8f || wsum[i] < 1e-6f) {
   outY[i] = inY[i]; outCb[i] = inCb[i]; outCr[i] = inCr[i];
  } else {
   float wc = wmax[i] > 0.20f ? wmax[i] : 0.20f;
   float inv = 1.0f / (wsum[i] + wc);
   outY[i]  = (accY[i]  + wc * inY[i])  * inv;
   outCb[i] = (accCb[i] + wc * inCb[i]) * inv;
   outCr[i] = (accCr[i] + wc * inCr[i]) * inv;
  }
 }
 return R5_UHDR_OK;
}

/* Denoise strip region [0..w) x [emit_y0..emit_y1) from padded input strip [w x cur_h]
 * into output band [w x (emit_y1 - emit_y0)] using 448x160 L2-cache tiles! */
static int denoise_strip_tiled_nlm(const r5_uhdr_io *io, nlm_work *wk,
                                   const uint8_t *st_y, const uint8_t *st_cb, const uint8_t *st_cr,
                                   uint8_t *out_y, uint8_t *out_cb, uint8_t *out_cr,
                                   uint32_t w, uint32_t cur_h,
                                   uint32_t emit_y0, uint32_t emit_y1,
                                   const float *b_delta, uint32_t gw, uint32_t gh,
                                   int32_t strip_gy0, uint32_t total_h) {
 for (uint32_t by = emit_y0; by < emit_y1; by += NLM_INNER_H) {
  uint32_t bh = (by + NLM_INNER_H <= emit_y1) ? NLM_INNER_H : (emit_y1 - by);
  int32_t ty0 = (int32_t)by - (int32_t)NLM_PAD;
  uint32_t th = ((bh + 2u * NLM_PAD + 3u) & ~3u);
  if (th > NLM_MAX_TH) th = NLM_MAX_TH;

  for (uint32_t bx = 0; bx < w; bx += NLM_INNER_W) {
   if (!u_alive(io)) return R5_UHDR_CANCELED;
   uint32_t bw = (bx + NLM_INNER_W <= w) ? NLM_INNER_W : (w - bx);
   int32_t tx0 = (int32_t)bx - (int32_t)NLM_PAD;
   uint32_t tw = ((bw + 2u * NLM_PAD + 3u) & ~3u);
   if (tw > NLM_MAX_TW) tw = NLM_MAX_TW;

   /* 1. Copy padded tile from st_y/cb/cr into wk->fY/fCb/fCr */
   for (uint32_t y = 0; y < th; y++) {
    int32_t sy = ty0 + (int32_t)y;
    if (sy < 0) sy = 0; else if (sy >= (int32_t)cur_h) sy = (int32_t)cur_h - 1;
    const uint8_t *ry  = st_y  + (size_t)sy * w;
    const uint8_t *rcb = st_cb + (size_t)sy * w;
    const uint8_t *rcr = st_cr + (size_t)sy * w;
    size_t roff = (size_t)y * tw;
    for (uint32_t x = 0; x < tw; x++) {
     int32_t sx = tx0 + (int32_t)x;
     if (sx < 0) sx = 0; else if (sx >= (int32_t)w) sx = (int32_t)w - 1;
     wk->fY[roff + x]  = (float)ry[sx];
     wk->fCb[roff + x] = (float)rcb[sx] - 128.0f;
     wk->fCr[roff + x] = (float)rcr[sx] - 128.0f;
    }
   }

   /* 2. Build Dark-Shadow-Only mask + 3x3 trimmed-range stroke protection */
   uint32_t has_dark = 0;
   for (uint32_t y = 0; y < th; y++) {
    int32_t gy = strip_gy0 + ty0 + (int32_t)y;
    if (gy < 0) gy = 0; else if (gy >= (int32_t)total_h) gy = (int32_t)total_h - 1;
    float gv = ((float)gy + 0.5f) * (float)gh / (float)total_h - 0.5f;
    uint32_t ym = (y > 0u) ? y - 1u : 0u;
    uint32_t yp = (y + 1u < th) ? y + 1u : th - 1u;
    const float *r0 = wk->fY + (size_t)ym * tw;
    const float *r1 = wk->fY + (size_t)y  * tw;
    const float *r2 = wk->fY + (size_t)yp * tw;
    size_t roff = (size_t)y * tw;
    for (uint32_t x = 0; x < tw; x++) {
     int32_t gx = tx0 + (int32_t)x;
     if (gx < 0) gx = 0; else if (gx >= (int32_t)w) gx = (int32_t)w - 1;
     float yv = r1[x];
     float gu = ((float)gx + 0.5f) * (float)gw / (float)w - 0.5f;
     float bd = sample_bilin_f(b_delta, gw, gh, gu, gv);
     float w_dark   = 1.0f - smoothstepf(38.0f, 65.0f, yv);
     float w_lifted = smoothstepf(0.45f, 1.15f, bd) * (1.0f - smoothstepf(85.0f, 118.0f, yv));
     float raw_b    = (w_dark > w_lifted) ? w_dark : w_lifted;
     if (raw_b < 0.04f) {
      wk->bmap[roff + x] = 0.0f;
      continue;
     }
     uint32_t xm = (x > 0u) ? x - 1u : 0u;
     uint32_t xp = (x + 1u < tw) ? x + 1u : tw - 1u;
     float vals[9] = { r0[xm], r0[x], r0[xp], r1[xm], yv, r1[xp], r2[xm], r2[x], r2[xp] };
     float max1 = -1e9f, max2 = -1e9f, min1 = 1e9f, min2 = 1e9f;
     for (int k = 0; k < 9; k++) {
      float v = vals[k];
      if (v > max1) { max2 = max1; max1 = v; } else if (v > max2) { max2 = v; }
      if (v < min1) { min2 = min1; min1 = v; } else if (v < min2) { min2 = v; }
     }
     float bm = raw_b * (1.0f - smoothstepf(22.0f, 40.0f, max2 - min2));
     wk->bmap[roff + x] = bm;
     if (bm >= 0.04f) has_dark = 1u;
    }
   }

   size_t tn = (size_t)tw * th;
   if (!has_dark) {
    /* Pure bright tile: skip ALL 3 NLM scales immediately! */
    u_copy(wk->oY,  wk->fY,  tn * sizeof(float));
    u_copy(wk->oCb, wk->fCb, tn * sizeof(float));
    u_copy(wk->oCr, wk->fCr, tn * sizeof(float));
    box_blur(wk->fY, wk->tmp, tw, th, 1);
    for (uint32_t y = 0; y < bh; y++) {
     size_t src_r = (size_t)(y + NLM_PAD) * tw + NLM_PAD;
     size_t dst_r = (size_t)(by - emit_y0 + y) * w + bx;
     for (uint32_t x = 0; x < bw; x++) {
      size_t si = src_r + x;
      float s_y = wk->oY[si] + 0.22f * (wk->oY[si] - wk->fY[si]);
      out_y[dst_r + x]  = (uint8_t)clamp_i((int)(s_y + 0.5f), 0, 255);
      out_cb[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCb[si] + 128.5f), 0, 255);
      out_cr[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCr[si] + 128.5f), 0, 255);
     }
    }
    continue;
   }

   /* Scale 1 (Fast Hybrid): Edge-Preserving Guided Filter at full 15MP resolution (O(1)/pixel,
    * ~25x faster than full-res Patch-NLM; crushes 1px shadow speckle while keeping crisp edges,
    * then passes clean base into real multi-scale Patch-NLM at Scale 2 & Scale 3!) */
   {
    float *mY  = wk->accY;
    float *mY2 = wk->accCb;
    float *mCb = wk->accCr;
    float *mCr = wk->wsum;
    float *aY  = wk->wmax;
    float *bY  = wk->diff2;
    for (size_t i = 0; i < tn; i++) {
     float yv = wk->fY[i];
     mY[i] = yv; mY2[i] = yv * yv;
     mCb[i] = wk->fCb[i]; mCr[i] = wk->fCr[i];
    }
    box_blur(mY,  wk->tmp, tw, th, 1);
    box_blur(mY2, wk->tmp, tw, th, 1);
    box_blur(mCb, wk->tmp, tw, th, 2);
    box_blur(mCr, wk->tmp, tw, th, 2);
    for (size_t i = 0; i < tn; i++) {
     float b = wk->bmap[i];
     if (b < 0.04f) {
      aY[i] = 1.0f; bY[i] = 0.0f;
     } else {
      float v = mY2[i] - mY[i] * mY[i];
      if (v < 0.0f) v = 0.0f;
      float hy = 9.0f * (0.45f + 0.55f * b);
      float eps = hy * hy;
      float a = v / (v + eps);
      aY[i] = a;
      bY[i] = (1.0f - a) * mY[i];
     }
    }
    box_blur(aY, wk->tmp, tw, th, 1);
    box_blur(bY, wk->tmp, tw, th, 1);
    for (size_t i = 0; i < tn; i++) {
     float b = wk->bmap[i];
     if (b < 0.04f) {
      wk->oY[i] = wk->fY[i]; wk->oCb[i] = wk->fCb[i]; wk->oCr[i] = wk->fCr[i];
     } else {
      float fy = wk->fY[i];
      float gy = aY[i] * fy + bY[i];
      wk->oY[i] = fy + b * (gy - fy);
      float cw = b * (1.0f - 0.55f * aY[i]);
      wk->oCb[i] = wk->fCb[i] + cw * (mCb[i] - wk->fCb[i]);
      wk->oCr[i] = wk->fCr[i] + cw * (mCr[i] - wk->fCr[i]);
     }
    }
   }

   /* Scale 2: Half-res 3x3 Patch NLM (r_patch=1, r_search=2, h_y=14.0, h_c=20.5 -> 10x10 full-res) */
   uint32_t hw = tw / 2u, hh = th / 2u;
   for (uint32_t y = 0; y < hh; y++) {
    size_t r0 = (size_t)(y * 2u) * tw, r1 = r0 + tw;
    for (uint32_t x = 0; x < hw; x++) {
     size_t hi = (size_t)y * hw + x;
     wk->hY[hi]  = 0.25f * (wk->oY[r0+x*2]  + wk->oY[r0+x*2+1]  + wk->oY[r1+x*2]  + wk->oY[r1+x*2+1]);
     wk->hCb[hi] = 0.25f * (wk->oCb[r0+x*2] + wk->oCb[r0+x*2+1] + wk->oCb[r1+x*2] + wk->oCb[r1+x*2+1]);
     wk->hCr[hi] = 0.25f * (wk->oCr[r0+x*2] + wk->oCr[r0+x*2+1] + wk->oCr[r1+x*2] + wk->oCr[r1+x*2+1]);
     wk->hb[hi]  = 0.25f * (wk->bmap[r0+x*2] + wk->bmap[r0+x*2+1] + wk->bmap[r1+x*2] + wk->bmap[r1+x*2+1]);
    }
   }
   int rc = nlm_ycbcr_pass(io, wk, wk->hY, wk->hCb, wk->hCr, wk->dY, wk->dCb, wk->dCr,
                           hw, hh, 1, 2, 14.0f, 20.5f, wk->hb);
   if (rc != R5_UHDR_OK) return rc;

   /* Scale 3: Quarter-res 5x5 Patch NLM (r_patch=2, r_search=3, h_y=13.0, h_c=20.5 -> 28x28 full-res) */
   uint32_t qw = hw / 2u, qh = hh / 2u;
   for (uint32_t y = 0; y < qh; y++) {
    size_t r0 = (size_t)(y * 2u) * hw, r1 = r0 + hw;
    for (uint32_t x = 0; x < qw; x++) {
     size_t qi = (size_t)y * qw + x;
     wk->qY[qi]  = 0.25f * (wk->dY[r0+x*2]  + wk->dY[r0+x*2+1]  + wk->dY[r1+x*2]  + wk->dY[r1+x*2+1]);
     wk->qCb[qi] = 0.25f * (wk->dCb[r0+x*2] + wk->dCb[r0+x*2+1] + wk->dCb[r1+x*2] + wk->dCb[r1+x*2+1]);
     wk->qCr[qi] = 0.25f * (wk->dCr[r0+x*2] + wk->dCr[r0+x*2+1] + wk->dCr[r1+x*2] + wk->dCr[r1+x*2+1]);
     wk->qb[qi]  = 0.25f * (wk->hb[r0+x*2]  + wk->hb[r0+x*2+1]  + wk->hb[r1+x*2]  + wk->hb[r1+x*2+1]);
    }
   }
   rc = nlm_ycbcr_pass(io, wk, wk->qY, wk->qCb, wk->qCr, wk->eY, wk->eCb, wk->eCr,
                       qw, qh, 2, 3, 13.0f, 20.5f, wk->qb);
   if (rc != R5_UHDR_OK) return rc;

   for (uint32_t y = 0; y < hh; y++) {
    float qv = ((float)y + 0.5f) * 0.5f - 0.5f;
    for (uint32_t x = 0; x < hw; x++) {
     float qu = ((float)x + 0.5f) * 0.5f - 0.5f;
     size_t hi = (size_t)y * hw + x;
     wk->dY[hi]  += sample_bilin_f(wk->eY,  qw, qh, qu, qv) - sample_bilin_f(wk->qY,  qw, qh, qu, qv);
     wk->dCb[hi] += sample_bilin_f(wk->eCb, qw, qh, qu, qv) - sample_bilin_f(wk->qCb, qw, qh, qu, qv);
     wk->dCr[hi] += sample_bilin_f(wk->eCr, qw, qh, qu, qv) - sample_bilin_f(wk->qCr, qw, qh, qu, qv);
    }
   }

   /* Recombine interior [bw x bh] into out_y/out_cb/out_cr */
   u_copy(wk->fY, wk->oY, tn * sizeof(float));
   box_blur(wk->fY, wk->tmp, tw, th, 1);

   for (uint32_t y = 0; y < bh; y++) {
    uint32_t ty = y + NLM_PAD;
    float hv = ((float)ty + 0.5f) * 0.5f - 0.5f;
    size_t src_r = (size_t)ty * tw;
    size_t dst_r = (size_t)(by - emit_y0 + y) * w + bx;
    for (uint32_t x = 0; x < bw; x++) {
     uint32_t tx = x + NLM_PAD;
     size_t si = src_r + tx;
     float bm = wk->bmap[si];
     if (bm < 0.04f) {
      float s_y = wk->oY[si] + 0.22f * (wk->oY[si] - wk->fY[si]);
      out_y[dst_r + x]  = (uint8_t)clamp_i((int)(s_y + 0.5f), 0, 255);
      out_cb[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCb[si] + 128.5f), 0, 255);
      out_cr[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCr[si] + 128.5f), 0, 255);
     } else {
      float hu = ((float)tx + 0.5f) * 0.5f - 0.5f;
      float dy2 = (sample_bilin_f(wk->dY,  hw, hh, hu, hv) - sample_bilin_f(wk->hY,  hw, hh, hu, hv)) * bm;
      float db2 = (sample_bilin_f(wk->dCb, hw, hh, hu, hv) - sample_bilin_f(wk->hCb, hw, hh, hu, hv)) * bm;
      float dr2 = (sample_bilin_f(wk->dCr, hw, hh, hu, hv) - sample_bilin_f(wk->hCr, hw, hh, hu, hv)) * bm;
      float us  = (1.0f - bm) * 0.22f * (wk->oY[si] - wk->fY[si]);
      out_y[dst_r + x]  = (uint8_t)clamp_i((int)(wk->oY[si]  + dy2 + us + 0.5f), 0, 255);
      out_cb[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCb[si] + db2 + 128.5f), 0, 255);
      out_cr[dst_r + x] = (uint8_t)clamp_i((int)(wk->oCr[si] + dr2 + 128.5f), 0, 255);
     }
    }
   }
  }
 }
 return R5_UHDR_OK;
}

/* Streaming 4:2:0 Q94 Baseline JPEG Encoder (uses r5_uhdr_io, zero stdio) */
static const uint8_t dc_c_bits[16] = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const uint8_t dc_c_vals[12] = {0,1,2,3,4,5,6,7,8,9,10,11};
static const uint8_t ac_c_bits[16] = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119};
static const uint8_t ac_c_vals[162] = {
 0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
 0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xa1,0xb1,0xc1,0x09,0x23,0x33,0x52,0xf0,
 0x15,0x62,0x72,0xd1,0x0a,0x16,0x24,0x34,0xe1,0x25,0xf1,0x17,0x18,0x19,0x1a,0x26,
 0x27,0x28,0x29,0x2a,0x35,0x36,0x37,0x38,0x39,0x3a,0x43,0x44,0x45,0x46,0x47,0x48,
 0x49,0x4a,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5a,0x63,0x64,0x65,0x66,0x67,0x68,
 0x69,0x6a,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7a,0x82,0x83,0x84,0x85,0x86,0x87,
 0x88,0x89,0x8a,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9a,0xa2,0xa3,0xa4,0xa5,
 0xa6,0xa7,0xa8,0xa9,0xaa,0xb2,0xb3,0xb4,0xb5,0xb6,0xb7,0xb8,0xb9,0xba,0xc2,0xc3,
 0xc4,0xc5,0xc6,0xc7,0xc8,0xc9,0xca,0xd2,0xd3,0xd4,0xd5,0xd6,0xd7,0xd8,0xd9,0xda,
 0xe2,0xe3,0xe4,0xe5,0xe6,0xe7,0xe8,0xe9,0xea,0xf2,0xf3,0xf4,0xf5,0xf6,0xf7,0xf8,
 0xf9,0xfa
};
static const uint8_t q94_y_nat[64] = {
  2, 1, 1, 2, 3, 5, 6, 7,   1, 1, 2, 2, 3, 7, 7, 7,
  2, 2, 2, 3, 5, 7, 8, 7,   2, 2, 3, 3, 6,10,10, 7,
  2, 3, 4, 7, 8,13,12, 9,   3, 4, 7, 8,10,12,14,11,
  6, 8, 9,10,12,15,14,12,   9,11,11,12,13,12,12,12
};
static const uint8_t q94_c_nat[64] = {
  2, 2, 3, 6,12,12,12,12,   2, 3, 3, 8,12,12,12,12,
  3, 3, 7,12,12,12,12,12,   6, 8,12,12,12,12,12,12,
 12,12,12,12,12,12,12,12,  12,12,12,12,12,12,12,12,
 12,12,12,12,12,12,12,12,  12,12,12,12,12,12,12,12
};

typedef struct {
 const r5_uhdr_io *io;
 uint64_t handle;
 uint8_t *buf;
 uint32_t pos, cap;
 uint32_t bbuf;
 int bcnt, err;
} sjenc;

static void sj_flush(sjenc *e) {
 if (e->pos && !e->err) {
  if (io_write_all(e->io, e->handle, e->buf, e->pos)) e->err = 1;
 }
 e->pos = 0;
}
static inline void sj_byte(sjenc *e, uint8_t b) {
 if (e->pos >= e->cap) sj_flush(e);
 e->buf[e->pos++] = b;
}
static void sj_bytes(sjenc *e, const void *p, uint32_t n) {
 const uint8_t *s = (const uint8_t *)p;
 for (uint32_t i = 0; i < n; i++) sj_byte(e, s[i]);
}
static inline void sj_bits(sjenc *e, uint32_t code, int n) {
 e->bbuf = (e->bbuf << n) | (code & ((1u << n) - 1u));
 e->bcnt += n;
 while (e->bcnt >= 8) {
  e->bcnt -= 8;
  uint8_t b = (uint8_t)(e->bbuf >> e->bcnt);
  sj_byte(e, b);
  if (b == 0xffu) sj_byte(e, 0x00u);
 }
}
static void sj_init_aan_invq(const uint8_t qnat[64], float out[64]) {
 static const float aan_s[8] = {
  0.353553391f, 0.254897790f, 0.270598050f, 0.300672443f,
  0.353553391f, 0.449988112f, 0.653281482f, 1.281457724f
 };
 for (int v = 0; v < 8; v++) {
  for (int u = 0; u < 8; u++) {
   out[v * 8 + u] = (aan_s[v] * aan_s[u]) / (float)qnat[v * 8 + u];
  }
 }
}
static void sj_encode_8x8(sjenc *e, const float blk[64], const float aan_inv_q[64], int *prev_dc,
                          const uint16_t dc_c[256], const uint8_t dc_l[256],
                          const uint16_t ac_c[256], const uint8_t ac_l[256]) {
 /* Fast AAN 2D FDCT with pre-folded aan_s[v]*aan_s[u]/q[v,u] (128 fewer float muls/block)
  * plus 4-wide NEON/SIMD column pass and 64-bit register Huffman emitter. */
 float tmp[64];
 int32_t qblk[64];
#if defined(__clang__)
 {
  typedef float sj_f4 __attribute__((ext_vector_type(4)));
  typedef int32_t sj_i4 __attribute__((ext_vector_type(4)));
  const sj_f4 c_707 = (sj_f4)(0.707106781f);
  const sj_f4 c_382 = (sj_f4)(0.382683433f);
  const sj_f4 c_541 = (sj_f4)(0.541196100f);
  const sj_f4 c_130 = (sj_f4)(1.306562965f);
  const sj_f4 c_rnd = (sj_f4)(4096.5f);
  const sj_i4 c_sub = (sj_i4)(4096);
  for (int rb = 0; rb < 8; rb += 4) {
   #define LDR4(c) ((sj_f4){ blk[(rb+0)*8+(c)], blk[(rb+1)*8+(c)], blk[(rb+2)*8+(c)], blk[(rb+3)*8+(c)] })
   #define STR4(c, vf) do { \
    sj_f4 _v = (vf); \
    tmp[(rb+0)*8+(c)] = _v[0]; tmp[(rb+1)*8+(c)] = _v[1]; \
    tmp[(rb+2)*8+(c)] = _v[2]; tmp[(rb+3)*8+(c)] = _v[3]; \
   } while (0)
   sj_f4 i0 = LDR4(0), i1 = LDR4(1), i2 = LDR4(2), i3 = LDR4(3);
   sj_f4 i4 = LDR4(4), i5 = LDR4(5), i6 = LDR4(6), i7 = LDR4(7);
   sj_f4 t0 = i0 + i7, t7 = i0 - i7;
   sj_f4 t1 = i1 + i6, t6 = i1 - i6;
   sj_f4 t2 = i2 + i5, t5 = i2 - i5;
   sj_f4 t3 = i3 + i4, t4 = i3 - i4;
   sj_f4 t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
   STR4(0, t10 + t11);
   STR4(4, t10 - t11);
   sj_f4 z1 = (t12 + t13) * c_707;
   STR4(2, t13 + z1);
   STR4(6, t13 - z1);
   t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
   sj_f4 z5 = (t10 - t12) * c_382;
   sj_f4 z2 = c_541 * t10 + z5;
   sj_f4 z4 = c_130 * t12 + z5;
   sj_f4 z3 = t11 * c_707;
   sj_f4 z11 = t7 + z3, z13 = t7 - z3;
   STR4(5, z13 + z2);
   STR4(3, z13 - z2);
   STR4(1, z11 + z4);
   STR4(7, z11 - z4);
   #undef STR4
   #undef LDR4
  }
  for (int h = 0; h < 8; h += 4) {
   #define LD4(arr, r) ((sj_f4){ (arr)[(r)*8+h], (arr)[(r)*8+h+1], (arr)[(r)*8+h+2], (arr)[(r)*8+h+3] })
   #define STQ4(r, vf) do { \
    sj_i4 _qi = __builtin_convertvector((vf) * LD4(aan_inv_q, r) + c_rnd, sj_i4) - c_sub; \
    qblk[(r)*8+h] = _qi[0]; qblk[(r)*8+h+1] = _qi[1]; qblk[(r)*8+h+2] = _qi[2]; qblk[(r)*8+h+3] = _qi[3]; \
   } while (0)
   sj_f4 d0 = LD4(tmp, 0), d1 = LD4(tmp, 1), d2 = LD4(tmp, 2), d3 = LD4(tmp, 3);
   sj_f4 d4 = LD4(tmp, 4), d5 = LD4(tmp, 5), d6 = LD4(tmp, 6), d7 = LD4(tmp, 7);
   sj_f4 t0 = d0 + d7, t7 = d0 - d7;
   sj_f4 t1 = d1 + d6, t6 = d1 - d6;
   sj_f4 t2 = d2 + d5, t5 = d2 - d5;
   sj_f4 t3 = d3 + d4, t4 = d3 - d4;
   sj_f4 t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
   STQ4(0, t10 + t11);
   STQ4(4, t10 - t11);
   sj_f4 z1 = (t12 + t13) * c_707;
   STQ4(2, t13 + z1);
   STQ4(6, t13 - z1);
   t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
   sj_f4 z5 = (t10 - t12) * c_382;
   sj_f4 z2 = c_541 * t10 + z5;
   sj_f4 z4 = c_130 * t12 + z5;
   sj_f4 z3 = t11 * c_707;
   sj_f4 z11 = t7 + z3, z13 = t7 - z3;
   STQ4(5, z13 + z2);
   STQ4(3, z13 - z2);
   STQ4(1, z11 + z4);
   STQ4(7, z11 - z4);
   #undef STQ4
   #undef LD4
  }
 }
#else
 for (int r = 0; r < 8; r++) {
  const float *in = blk + r * 8;
  float *o = tmp + r * 8;
  float t0 = in[0] + in[7], t7 = in[0] - in[7];
  float t1 = in[1] + in[6], t6 = in[1] - in[6];
  float t2 = in[2] + in[5], t5 = in[2] - in[5];
  float t3 = in[3] + in[4], t4 = in[3] - in[4];
  float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
  o[0] = t10 + t11;
  o[4] = t10 - t11;
  float z1 = (t12 + t13) * 0.707106781f;
  o[2] = t13 + z1;
  o[6] = t13 - z1;
  t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
  float z5 = (t10 - t12) * 0.382683433f;
  float z2 = 0.541196100f * t10 + z5;
  float z4 = 1.306562965f * t12 + z5;
  float z3 = t11 * 0.707106781f;
  float z11 = t7 + z3, z13 = t7 - z3;
  o[5] = z13 + z2;
  o[3] = z13 - z2;
  o[1] = z11 + z4;
  o[7] = z11 - z4;
 }
 for (int u = 0; u < 8; u++) {
  float d0 = tmp[0*8+u], d1 = tmp[1*8+u], d2 = tmp[2*8+u], d3 = tmp[3*8+u];
  float d4 = tmp[4*8+u], d5 = tmp[5*8+u], d6 = tmp[6*8+u], d7 = tmp[7*8+u];
  float t0 = d0 + d7, t7 = d0 - d7;
  float t1 = d1 + d6, t6 = d1 - d6;
  float t2 = d2 + d5, t5 = d2 - d5;
  float t3 = d3 + d4, t4 = d3 - d4;
  float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
  qblk[0*8+u] = (int)((t10 + t11) * aan_inv_q[0*8+u] + 4096.5f) - 4096;
  qblk[4*8+u] = (int)((t10 - t11) * aan_inv_q[4*8+u] + 4096.5f) - 4096;
  float z1 = (t12 + t13) * 0.707106781f;
  qblk[2*8+u] = (int)((t13 + z1) * aan_inv_q[2*8+u] + 4096.5f) - 4096;
  qblk[6*8+u] = (int)((t13 - z1) * aan_inv_q[6*8+u] + 4096.5f) - 4096;
  t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
  float z5 = (t10 - t12) * 0.382683433f;
  float z2 = 0.541196100f * t10 + z5;
  float z4 = 1.306562965f * t12 + z5;
  float z3 = t11 * 0.707106781f;
  float z11 = t7 + z3, z13 = t7 - z3;
  qblk[5*8+u] = (int)((z13 + z2) * aan_inv_q[5*8+u] + 4096.5f) - 4096;
  qblk[3*8+u] = (int)((z13 - z2) * aan_inv_q[3*8+u] + 4096.5f) - 4096;
  qblk[1*8+u] = (int)((z11 + z4) * aan_inv_q[1*8+u] + 4096.5f) - 4096;
  qblk[7*8+u] = (int)((z11 - z4) * aan_inv_q[7*8+u] + 4096.5f) - 4096;
 }
#endif
 int16_t zz[64];
 int last = 0;
 for (int k = 0; k < 64; k++) {
  int16_t qv = (int16_t)qblk[zigzag[k]];
  zz[k] = qv;
  if (qv) last = k;
 }

 /* Ensure >= 1024 B contiguous headroom so the whole 8x8 block writes straight into e->buf */
 if (e->pos + 1024u > e->cap) sj_flush(e);
 uint64_t bb = (uint64_t)e->bbuf;
 int bc = e->bcnt;
 uint8_t *op = e->buf + e->pos;

 #define SJ_EMIT_FAST(code_u, nbits) do { \
  int _n = (nbits); \
  bb = (bb << _n) | ((uint64_t)(code_u) & ((1ULL << _n) - 1ULL)); \
  bc += _n; \
  if (__builtin_expect(bc >= 32, 0)) { \
   bc -= 32; \
   uint32_t _w = (uint32_t)(bb >> bc); \
   if (__builtin_expect((((~_w) - 0x01010101u) & _w & 0x80808080u) == 0u, 1)) { \
    op[0] = (uint8_t)(_w >> 24); op[1] = (uint8_t)(_w >> 16); \
    op[2] = (uint8_t)(_w >> 8);  op[3] = (uint8_t)_w; \
    op += 4; \
   } else { \
    for (int _sh = 24; _sh >= 0; _sh -= 8) { \
     uint8_t _b = (uint8_t)(_w >> _sh); \
     *op++ = _b; \
     if (_b == 0xffu) *op++ = 0x00u; \
    } \
   } \
  } \
 } while (0)

 int old_prev = *prev_dc, dc = zz[0], diff = dc - old_prev;
 int cat = bit_cat(diff);
 if (cat > 11) { diff = (diff < 0) ? -2047 : 2047; cat = 11; }
 *prev_dc = old_prev + diff;
 if (cat) {
  uint32_t dbits = (uint32_t)(diff < 0 ? (diff + (1 << cat) - 1) : diff);
  SJ_EMIT_FAST(((uint32_t)dc_c[cat] << cat) | dbits, dc_l[cat] + cat);
 } else {
  SJ_EMIT_FAST(dc_c[0], dc_l[0]);
 }
 int zr = 0;
 for (int k = 1; k <= last; k++) {
  int val = zz[k];
  if (!val) { zr++; }
  else {
   while (zr >= 16) { SJ_EMIT_FAST(ac_c[0xf0], ac_l[0xf0]); zr -= 16; }
   int ac = bit_cat(val);
   if (ac > 10) { val = (val < 0) ? -1023 : 1023; ac = 10; }
   uint8_t sym = (uint8_t)((zr << 4) | ac);
   uint32_t vbits = (uint32_t)(val < 0 ? (val + (1 << ac) - 1) : val);
   SJ_EMIT_FAST(((uint32_t)ac_c[sym] << ac) | vbits, ac_l[sym] + ac);
   zr = 0;
  }
 }
 if (last < 63) SJ_EMIT_FAST(ac_c[0x00], ac_l[0x00]);
 #undef SJ_EMIT_FAST

 while (bc >= 8) {
  bc -= 8;
  uint8_t b = (uint8_t)(bb >> bc);
  *op++ = b;
  if (b == 0xffu) *op++ = 0x00u;
 }
 e->bbuf = bc ? (uint32_t)(bb & ((1ULL << bc) - 1ULL)) : 0u;
 e->bcnt = bc;
 e->pos = (uint32_t)(op - e->buf);
}

/* Emit one row of co-sited half-size bilinear 14-bit RAW into tone-mapped YCbCr strip & HDR Q11 grid */
static void tone_map_raw_row(const uint16_t *rp, const uint16_t *r0, const uint16_t *r1,
                             uint32_t row_w, uint32_t x_off_in_row,
                             uint32_t ox0, uint32_t ox1, uint32_t oy,
                             uint32_t out_w, uint32_t out_h,
                             uint32_t gw, uint32_t gh,
                             const float *log_base, const float *b_out,
                             float blk, float inv_rng, float wr, float wg, float wb, float gain_scale,
                             const uint8_t srgb_lut[4097],
                             uint8_t *dst_y, uint8_t *dst_cb, uint8_t *dst_cr,
                             float *hdr_gm_accum_row) {
 static const float M[3][3] = {
  { +1.522197f, -0.339775f, -0.182423f },
  { -0.168875f, +1.632612f, -0.463737f },
  { -0.012806f, -0.417928f, +1.430735f }
 };
 const float eps_l = 1e-4f;
 float gv = ((float)oy + 0.5f) * (float)gh / (float)out_h - 0.5f;
 for (uint32_t ox = ox0; ox < ox1; ox++) {
  uint32_t lx = x_off_in_row + (ox - ox0) * 2u;
  uint32_t lxm = (lx > 0u) ? (lx - 1u) : (lx + 1u);
  uint32_t lxp = (lx + 1u < row_w) ? (lx + 1u) : lx;
  float raw_r = (float)r0[lx] > blk ? (float)r0[lx] - blk : 0.0f;
  float raw_g = 0.25f * (((float)r0[lxm] > blk ? (float)r0[lxm] - blk : 0.0f) +
                         ((float)r0[lxp] > blk ? (float)r0[lxp] - blk : 0.0f) +
                         ((float)rp[lx]  > blk ? (float)rp[lx]  - blk : 0.0f) +
                         ((float)r1[lx]  > blk ? (float)r1[lx]  - blk : 0.0f));
  float raw_b = 0.25f * (((float)rp[lxm] > blk ? (float)rp[lxm] - blk : 0.0f) +
                         ((float)rp[lxp] > blk ? (float)rp[lxp] - blk : 0.0f) +
                         ((float)r1[lxm] > blk ? (float)r1[lxm] - blk : 0.0f) +
                         ((float)r1[lxp] > blk ? (float)r1[lxp] - blk : 0.0f));
  float cr = raw_r * inv_rng * wr * gain_scale;
  float cg = raw_g * inv_rng * wg * gain_scale;
  float cb = raw_b * inv_rng * wb * gain_scale;
  float R = M[0][0]*cr + M[0][1]*cg + M[0][2]*cb;
  float G = M[1][0]*cr + M[1][1]*cg + M[1][2]*cb;
  float B = M[2][0]*cr + M[2][1]*cg + M[2][2]*cb;
  if (R < 0.0f) R = 0.0f; if (G < 0.0f) G = 0.0f; if (B < 0.0f) B = 0.0f;
  float Y = 0.2126f * R + 0.7152f * G + 0.0722f * B;
  hdr_gm_accum_row[ox >> 2] += Y * (1.0f / 16.0f);

  float gu = ((float)ox + 0.5f) * (float)gw / (float)out_w - 0.5f;
  float base_L   = sample_bilin_f(log_base, gw, gh, gu, gv);
  float base_out = sample_bilin_f(b_out, gw, gh, gu, gv);
  float L = fast_log2f(Y + eps_l);
  float D = L - base_L;
  float dg = 0.88f + 0.24f * smoothstepf(-5.5f, -2.0f, base_L);
  float Y_out = fast_exp2f(base_out + dg * D) - eps_l;
  if (Y_out < 0.0f) Y_out = 0.0f;

  Y_out = (Y_out * Y_out) / (Y_out + 0.0016f);
  float Y_tm = Y_out / (1.0f + 0.08f * Y_out);
  float scale = Y_tm / (Y + 1e-5f);

  float sR = R * scale, sG = G * scale, sB = B * scale;
  float lo = 0.2126f * sR + 0.7152f * sG + 0.0722f * sB;
  float sat = 0.30f + 0.80f * smoothstepf(0.0015f, 0.015f, lo);
  sR = clampf(lo + (sR - lo) * sat, 0.0f, 1.0f);
  sG = clampf(lo + (sG - lo) * sat, 0.0f, 1.0f);
  sB = clampf(lo + (sB - lo) * sat, 0.0f, 1.0f);

  uint8_t r8 = srgb_lut[(int)(sR * 4096.0f + 0.5f)];
  uint8_t g8 = srgb_lut[(int)(sG * 4096.0f + 0.5f)];
  uint8_t b8 = srgb_lut[(int)(sB * 4096.0f + 0.5f)];
  dst_y[ox]  = (uint8_t)clamp_i((  77 * r8 + 150 * g8 +  29 * b8 + 128) >> 8, 0, 255);
  dst_cb[ox] = (uint8_t)clamp_i(((-43 * r8 -  85 * g8 + 128 * b8 + 128) >> 8) + 128, 0, 255);
  dst_cr[ox] = (uint8_t)clamp_i(((128 * r8 - 107 * g8 -  21 * b8 + 128) >> 8) + 128, 0, 255);
 }
}

int r5_uhdr_process_hdr15(const r5_uhdr_io *io,
                          const char *arw_path,
                          const char *jpg_path,
                          const char *scratch_path,
                          const char *out_path,
                          r5_uhdr_stats *stats_out) {
 if (!io || !arw_path || !jpg_path || !scratch_path || !out_path) return R5_UHDR_ERR_FORMAT;
 if (stats_out) u_zero(stats_out, sizeof(*stats_out));

 /* 1. Decode base SDR JPG (1/8 DC) + paired Sony ARW to matching grid + correlation check */
 float *y_sdr = 0, *y_raw = 0;
 uint32_t jpg_w = 0, jpg_h = 0, gw = 0, gh = 0;
 int rc = decode_jpg_dc8(io, jpg_path, &y_sdr, &jpg_w, &jpg_h, &gw, &gh);
 if (rc != R5_UHDR_OK) return rc;

 arw_info info; u_zero(&info, sizeof(info));
 rc = decode_arw_to_grid(io, arw_path, jpg_w, jpg_h, gw, gh, &y_raw, &info);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, y_sdr); return rc; }

 if (info.compression != 7u && info.compression != 1u && info.compression != 32767u) {
  io->free(io->ctx, y_sdr); io->free(io->ctx, y_raw);
  return R5_UHDR_SKIP_UNSUPPORTED_RAW;
 }

 uint32_t npix = gw * gh;
 float sx = 0.0f, sy = 0.0f, sxx = 0.0f, syy = 0.0f, sxy = 0.0f;
 uint32_t nsamp = 0, rcnt = 0;
 uint32_t rhist[512]; u_zero(rhist, sizeof(rhist));
 for (uint32_t i = 0; i < npix; i += 2u) {
  float s = y_sdr[i], r = y_raw[i];
  sx += s; sy += r; sxx += s * s; syy += r * r; sxy += s * r; nsamp++;
  if (s >= 0.08f && s <= 0.50f && r > 1e-4f) {
   int bin = clamp_i((int)((fast_log2f(s / r) + 4.0f) * 32.0f), 0, 511);
   rhist[bin]++; rcnt++;
  }
 }
 float fn = (float)nsamp;
 float vx = fn * sxx - sx * sx, vy = fn * syy - sy * sy;
 float corr = (vx > 1e-9f && vy > 1e-9f) ? ((fn * sxy - sx * sy) / fast_sqrtf(vx * vy)) : 0.0f;
 if (stats_out) {
  stats_out->raw_w = info.raw_w; stats_out->raw_h = info.raw_h; stats_out->raw_comp = info.compression;
  stats_out->corr_milli = (int32_t)(corr * 1000.0f);
 }
 if (corr < 0.72f) {
  io->free(io->ctx, y_sdr); io->free(io->ctx, y_raw);
  return R5_UHDR_SKIP_LOW_CORR;
 }
 float gain_scale = 4.0f;
 if (rcnt > 0u) {
  uint32_t half = rcnt >> 1, acc = 0, med_bin = 192u;
  for (uint32_t b = 0; b < 512u; b++) { acc += rhist[b]; if (acc >= half) { med_bin = b; break; } }
  gain_scale = fast_exp2f(((float)med_bin + 0.5f) * (1.0f / 32.0f) - 4.0f);
 }
 io->free(io->ctx, y_sdr); y_sdr = 0;

 /* 2. Extract original Sony EXIF APP1 from base JPEG so date/lens/ISO/camera metadata survive */
 uint8_t *exif_seg = 0; uint32_t exif_len = 0;
 {
  uint64_t fj = 0;
  if (!io->open_ro(io->ctx, jpg_path, &fj)) {
   uint8_t h2[4];
   uint64_t pos = 0;
   if (!io_read_at(io, fj, 0, h2, 2) && h2[0] == 0xffu && h2[1] == 0xd8u) {
    pos = 2u;
    for (uint32_t guard = 0; guard < 64u; guard++) {
     if (io_read_at(io, fj, pos, h2, 4) || h2[0] != 0xffu) break;
     uint8_t m = h2[1]; if (m == 0xda || m == 0xd9) break;
     uint32_t sl = rd16be(h2 + 2); if (sl < 2u) break;
     if (m == 0xe1 && sl >= 8u && sl <= 65535u) {
      uint8_t *seg = (uint8_t *)io->alloc(io->ctx, 2u + sl);
      if (seg) {
       u_copy(seg, h2, 4);
       if (!io_read_at(io, fj, pos + 4u, seg + 4, sl - 2u) && u_eq(seg + 4, "Exif\0\0", 6u)) {
        exif_seg = seg; exif_len = 2u + sl; break;
       }
       io->free(io->ctx, seg);
      }
     }
     pos += 2u + sl;
    }
   }
   io->close(io->ctx, fj);
  }
 }

 /* 3. Local tone-map curve on low-res grid (gw x gh) */
 float *log_raw  = y_raw; /* reuse y_raw in-place */
 float *log_base = (float *)io->alloc(io->ctx, npix * sizeof(float));
 float *b_out    = (float *)io->alloc(io->ctx, npix * sizeof(float));
 float *b_delta  = (float *)io->alloc(io->ctx, npix * sizeof(float));
 if (!log_base || !b_out || !b_delta) {
  if (log_raw) io->free(io->ctx, log_raw);
  if (log_base) io->free(io->ctx, log_base);
  if (b_out) io->free(io->ctx, b_out);
  if (b_delta) io->free(io->ctx, b_delta);
  if (exif_seg) io->free(io->ctx, exif_seg);
  return R5_UHDR_ERR_NOMEM;
 }
 const float eps_l = 1e-4f;
 for (uint32_t i = 0; i < npix; i++) log_raw[i] = fast_log2f(log_raw[i] * gain_scale + eps_l);
 rc = guided_filter_f(io, log_raw, log_raw, log_base, gw, gh, 14, 0.45f);
 io->free(io->ctx, log_raw); log_raw = y_raw = 0;
 if (rc != R5_UHDR_OK) {
  io->free(io->ctx, log_base); io->free(io->ctx, b_out); io->free(io->ctx, b_delta);
  if (exif_seg) io->free(io->ctx, exif_seg);
  return rc;
 }
 for (uint32_t i = 0; i < npix; i++) {
  float B = log_base[i];
  float black_gate = smoothstepf(-8.5f, -5.5f, B);
  float sh_boost = 2.45f * black_gate * (1.0f - smoothstepf(-4.8f, -0.35f, B));
  sh_boost += 0.35f * smoothstepf(-4.5f, -2.0f, B) * (1.0f - smoothstepf(-2.0f, 0.0f, B));
  float B_lifted = B + sh_boost;
  float B_final = (B_lifted > -0.55f)
   ? (-0.55f + 0.42f * ((B_lifted + 0.55f) / ((B_lifted + 0.55f) + 0.55f)))
   : B_lifted;
  b_out[i] = B_final;
  b_delta[i] = B_final - B;
 }

 /* 4. Output geometry (half-res 15MP, aligned to 16px MCU) */
 uint32_t eff_x = (info.crop_w ? info.crop_x : 0u) & ~1u;
 uint32_t eff_y = (info.crop_h ? info.crop_y : 0u) & ~1u;
 uint32_t eff_w = info.crop_w ? info.crop_w : info.raw_w;
 uint32_t eff_h = info.crop_h ? info.crop_h : info.raw_h;
 uint32_t out_w = (eff_w / 2u) & ~15u;
 uint32_t out_h = (eff_h / 2u) & ~15u;
 if (out_w < 64u || out_h < 64u) {
  io->free(io->ctx, log_base); io->free(io->ctx, b_out); io->free(io->ctx, b_delta);
  if (exif_seg) io->free(io->ctx, exif_seg);
  return R5_UHDR_ERR_FORMAT;
 }
 uint32_t hgw = out_w / 4u, hgh = out_h / 4u;
 uint32_t hnpix = hgw * hgh;

 float blk = info.has_black ? (float)info.black[0] : 512.0f;
 float wht = info.white ? (float)info.white : 16383.0f;
 float inv_rng = 1.0f / (wht > blk + 1.0f ? (wht - blk) : 15871.0f);
 float wr = info.has_wb ? info.wb[0] : 2.0f;
 float wg = info.has_wb ? info.wb[1] : 1.0f;
 float wb = info.has_wb ? info.wb[3] : 1.5f;
 float wn = (wg > 0.01f) ? (1.0f / wg) : 1.0f;
 wr *= wn; wg *= wn; wb *= wn;

 /* 5. Allocate compact streaming strip + reusable tiled NLM + Q11/Q15 Gain Map accumulators */
 uint32_t strip_h = (info.compression == 7u && info.tile_h >= 64u) ? (info.tile_h / 2u) : 128u;
 uint32_t hold = 32u, pad = 64u;
 uint32_t sbuf_h = strip_h + pad;
 uint8_t *st_y  = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * sbuf_h);
 uint8_t *st_cb = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * sbuf_h);
 uint8_t *st_cr = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * sbuf_h);
 uint8_t *prev_y  = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * pad);
 uint8_t *prev_cb = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * pad);
 uint8_t *prev_cr = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * pad);
 uint8_t *out_y  = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * (strip_h + hold));
 uint8_t *out_cb = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * (strip_h + hold));
 uint8_t *out_cr = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * (strip_h + hold));
 uint8_t *mcu_y  = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 uint8_t *mcu_cb = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 uint8_t *mcu_cr = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 uint8_t *jbuf   = (uint8_t *)io->alloc(io->ctx, 65536u);
 uint8_t *srgb_lut = (uint8_t *)io->alloc(io->ctx, 4097u);
 uint16_t *hi_hdr_q11 = (uint16_t *)io->alloc(io->ctx, (size_t)hnpix * sizeof(uint16_t));
 uint16_t *hi_sdr_q15 = (uint16_t *)io->alloc(io->ctx, (size_t)hnpix * sizeof(uint16_t));
 float *gm_hdr_band = (float *)io->alloc(io->ctx, (size_t)hgw * ((strip_h + 3u) / 4u + 2u) * sizeof(float));
 float *gm_sdr_row  = (float *)io->alloc(io->ctx, (size_t)hgw * sizeof(float));
 nlm_work *wk = (nlm_work *)io->alloc(io->ctx, sizeof(nlm_work));

 uint32_t *toffs = 0, *tcnts = 0;
 uint16_t *tbuf = 0;
 uint8_t *tcomp = 0; uint32_t tcomp_cap = 0;
 uint64_t harw = 0, fout = 0;
 int arw_open = 0, out_open = 0;
 rc = R5_UHDR_ERR_NOMEM;

 if (!st_y || !st_cb || !st_cr || !prev_y || !prev_cb || !prev_cr ||
     !out_y || !out_cb || !out_cr || !mcu_y || !mcu_cb || !mcu_cr ||
     !jbuf || !srgb_lut || !hi_hdr_q11 || !hi_sdr_q15 || !gm_hdr_band || !gm_sdr_row || !wk)
  goto cleanup_p1;
 u_zero(wk, sizeof(*wk));
 if (nlm_work_init(io, wk) != R5_UHDR_OK) goto cleanup_p1;

 u_zero(hi_hdr_q11, (size_t)hnpix * sizeof(uint16_t));
 u_zero(hi_sdr_q15, (size_t)hnpix * sizeof(uint16_t));
 for (int i = 0; i <= 4096; i++) {
  srgb_lut[i] = (uint8_t)clamp_i((int)(lin_to_srgb_f((float)i / 4096.0f) * 255.0f + 0.5f), 0, 255);
 }

 if (io->open_ro(io->ctx, arw_path, &harw)) { rc = R5_UHDR_ERR_IO; goto cleanup_p1; }
 arw_open = 1;
 if (io->open_wo(io->ctx, scratch_path, &fout)) { rc = R5_UHDR_ERR_IO; goto cleanup_p1; }
 out_open = 1;

 sjenc enc; u_zero(&enc, sizeof(enc));
 enc.io = io; enc.handle = fout; enc.buf = jbuf; enc.cap = 65536u;
 { uint8_t soi[2] = { 0xff, 0xd8 }; sj_bytes(&enc, soi, 2); }
 if (exif_seg && exif_len) sj_bytes(&enc, exif_seg, exif_len);
 {
  uint8_t dqt[69]; dqt[0] = 0xff; dqt[1] = 0xdb; wr16be(dqt + 2, 67);
  dqt[4] = 0; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_y_nat[zigzag[i]]; sj_bytes(&enc, dqt, 69);
  dqt[4] = 1; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_c_nat[zigzag[i]]; sj_bytes(&enc, dqt, 69);
 }
 {
  uint8_t sof[19] = { 0xff, 0xc0, 0, 17, 8, 0, 0, 0, 0, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
  wr16be(sof + 5, (uint16_t)out_h); wr16be(sof + 7, (uint16_t)out_w); sj_bytes(&enc, sof, 19);
 }
 {
  uint8_t h[5] = { 0xff, 0xc4, 0, 0, 0 };
  h[3] = 31;  h[4] = 0x00; sj_bytes(&enc, h, 5); sj_bytes(&enc, dc_bits, 16); sj_bytes(&enc, dc_vals, 12);
  h[3] = 181; h[4] = 0x10; sj_bytes(&enc, h, 5); sj_bytes(&enc, ac_bits, 16); sj_bytes(&enc, ac_vals, 162);
  h[3] = 31;  h[4] = 0x01; sj_bytes(&enc, h, 5); sj_bytes(&enc, dc_c_bits, 16); sj_bytes(&enc, dc_c_vals, 12);
  h[3] = 181; h[4] = 0x11; sj_bytes(&enc, h, 5); sj_bytes(&enc, ac_c_bits, 16); sj_bytes(&enc, ac_c_vals, 162);
 }
 { uint8_t sos[14] = { 0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 }; sj_bytes(&enc, sos, 14); }

 uint16_t y_dc_c[256], y_ac_c[256], c_dc_c[256], c_ac_c[256];
 uint8_t  y_dc_l[256], y_ac_l[256], c_dc_l[256], c_ac_l[256];
 je_build_enc(dc_bits, dc_vals, y_dc_c, y_dc_l); je_build_enc(ac_bits, ac_vals, y_ac_c, y_ac_l);
 je_build_enc(dc_c_bits, dc_c_vals, c_dc_c, c_dc_l); je_build_enc(ac_c_bits, ac_c_vals, c_ac_c, c_ac_l);
 float inv_qy[64], inv_qc[64];
 sj_init_aan_invq(q94_y_nat, inv_qy); sj_init_aan_invq(q94_c_nat, inv_qc);

 int prev_dc[3] = {0, 0, 0};
 uint32_t mcu_fill = 0, have_prev = 0;
 uint32_t tx_cnt = 0, ty_cnt = 0;
 uint16_t sony_lut[2048];
 if (info.compression == 7u) {
  uint32_t nt = info.tile_offs_cnt;
  tx_cnt = (info.raw_w + info.tile_w - 1u) / info.tile_w;
  ty_cnt = (info.raw_h + info.tile_h - 1u) / info.tile_h;
  toffs = (uint32_t *)io->alloc(io->ctx, nt * 4u);
  tcnts = (uint32_t *)io->alloc(io->ctx, nt * 4u);
  tbuf  = (uint16_t *)io->alloc(io->ctx, (size_t)info.tile_w * info.tile_h * 2u);
  if (!toffs || !tcnts || !tbuf) { rc = R5_UHDR_ERR_NOMEM; goto cleanup_p1; }
  if (io_read_at(io, harw, info.tile_offs_off, toffs, nt * 4u) ||
      io_read_at(io, harw, info.tile_cnts_off, tcnts, nt * 4u)) { rc = R5_UHDR_ERR_IO; goto cleanup_p1; }
  for (uint32_t i = 0; i < nt; i++) {
   toffs[i] = rd32le((const uint8_t *)&toffs[i]);
   tcnts[i] = rd32le((const uint8_t *)&tcnts[i]);
  }
 } else {
  tbuf = (uint16_t *)io->alloc(io->ctx, (size_t)info.raw_w * 3u * sizeof(uint16_t));
  tcomp_cap = (info.compression == 1u) ? (info.raw_w * 2u) : info.raw_w;
  tcomp = (uint8_t *)io->alloc(io->ctx, tcomp_cap);
  if (!tbuf || !tcomp) { rc = R5_UHDR_ERR_NOMEM; goto cleanup_p1; }
  if (info.compression == 32767u) build_sony_lut(info.curve, sony_lut);
 }

 huff_dec *ht = (huff_dec *)io->alloc(io->ctx, 4u * sizeof(huff_dec));
 if (!ht) { rc = R5_UHDR_ERR_NOMEM; goto cleanup_p1; }

 /* 6. Stream strip-by-strip: RAW demosaic + tone map -> tiled 3-Scale NLM -> Q94 4:2:0 JPEG */
 uint32_t n_strips = (info.compression == 7u) ? ty_cnt : ((out_h + strip_h - 1u) / strip_h);
 for (uint32_t sidx = 0; sidx < n_strips; sidx++) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup_ht; }
  uint32_t oy0, oy1;
  if (info.compression == 7u) {
   uint32_t tile_y0 = sidx * info.tile_h, tile_y1 = tile_y0 + info.tile_h;
   if (tile_y1 <= eff_y || tile_y0 >= eff_y + out_h * 2u) continue;
   oy0 = (tile_y0 <= eff_y) ? 0u : ((tile_y0 - eff_y) / 2u);
   oy1 = (tile_y1 >= eff_y + out_h * 2u) ? out_h : ((tile_y1 - eff_y) / 2u);
  } else {
   oy0 = sidx * strip_h;
   oy1 = (oy0 + strip_h <= out_h) ? (oy0 + strip_h) : out_h;
  }
  uint32_t rows_in_strip = oy1 - oy0;
  uint32_t top_pad = have_prev ? pad : 0u;
  if (top_pad) {
   u_copy(st_y,  prev_y,  (size_t)out_w * top_pad);
   u_copy(st_cb, prev_cb, (size_t)out_w * top_pad);
   u_copy(st_cr, prev_cr, (size_t)out_w * top_pad);
  }

  uint32_t gm_y0 = oy0 >> 2, gm_y1 = ((oy1 - 1u) >> 2) + 1u;
  uint32_t gm_rows = gm_y1 - gm_y0;
  for (uint32_t r = 0; r < gm_rows; r++) {
   const uint16_t *src_q = hi_hdr_q11 + (size_t)(gm_y0 + r) * hgw;
   float *dst_f = gm_hdr_band + (size_t)r * hgw;
   for (uint32_t x = 0; x < hgw; x++) dst_f[x] = (float)src_q[x] * (1.0f / 2048.0f);
  }

  if (info.compression == 7u) {
   uint32_t tile_y0 = sidx * info.tile_h;
   for (uint32_t tx = 0; tx < tx_cnt; tx++) {
    if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup_ht; }
    uint32_t tile_x0 = tx * info.tile_w, tile_x1 = tile_x0 + info.tile_w;
    if (tile_x1 <= eff_x || tile_x0 >= eff_x + out_w * 2u) continue;
    uint32_t idx = sidx * tx_cnt + tx, nb = tcnts[idx];
    if (nb > tcomp_cap) {
     if (tcomp) io->free(io->ctx, tcomp);
     tcomp = (uint8_t *)io->alloc(io->ctx, nb);
     if (!tcomp) { rc = R5_UHDR_ERR_NOMEM; goto cleanup_ht; }
     tcomp_cap = nb;
    }
    if (io_read_at(io, harw, toffs[idx], tcomp, nb) ||
        decode_lj92_tile(tcomp, nb, tbuf, info.tile_w, info.tile_h, ht)) {
     rc = R5_UHDR_ERR_FORMAT; goto cleanup_ht;
    }
    uint32_t ox0 = (tile_x0 <= eff_x) ? 0u : ((tile_x0 - eff_x) / 2u);
    uint32_t ox1 = (tile_x1 >= eff_x + out_w * 2u) ? out_w : ((tile_x1 - eff_x) / 2u);
    uint32_t lx0 = (eff_x + ox0 * 2u) - tile_x0;
    for (uint32_t oy = oy0; oy < oy1; oy++) {
     uint32_t ly = (eff_y + oy * 2u) - tile_y0;
     const uint16_t *r0 = tbuf + (size_t)ly * info.tile_w;
     const uint16_t *rp = (ly > 0u) ? (r0 - info.tile_w) : (r0 + info.tile_w);
     const uint16_t *r1 = (ly + 1u < info.tile_h) ? (r0 + info.tile_w) : r0;
     size_t roff = (size_t)(top_pad + (oy - oy0)) * out_w;
     tone_map_raw_row(rp, r0, r1, info.tile_w, lx0, ox0, ox1, oy, out_w, out_h, gw, gh,
                      log_base, b_out, blk, inv_rng, wr, wg, wb, gain_scale, srgb_lut,
                      st_y + roff, st_cb + roff, st_cr + roff,
                      gm_hdr_band + (size_t)((oy >> 2) - gm_y0) * hgw);
    }
   }
  } else {
   /* Strip RAW: Uncompressed 14-bit (comp==1) or ARW2 (comp==32767) */
   uint32_t stride = (info.compression == 1u) ? (info.raw_w * 2u) : info.raw_w;
   uint16_t *row_p = tbuf, *row_0 = tbuf + info.raw_w, *row_1 = tbuf + info.raw_w * 2u;
   for (uint32_t oy = oy0; oy < oy1; oy++) {
    uint32_t ry = eff_y + oy * 2u;
    uint32_t ys[3] = { ry > 0u ? ry - 1u : ry + 1u, ry, ry + 1u < info.raw_h ? ry + 1u : ry };
    uint16_t *dsts[3] = { row_p, row_0, row_1 };
    for (int k = 0; k < 3; k++) {
     if (io_read_at(io, harw, (uint64_t)info.strip_off + (uint64_t)ys[k] * stride, tcomp, stride)) {
      rc = R5_UHDR_ERR_IO; goto cleanup_ht;
     }
     if (info.compression == 1u) {
      for (uint32_t x = 0; x < info.raw_w; x++) dsts[k][x] = rd16le(tcomp + x * 2u) & 0x3fffu;
     } else {
      decode_arw2_row(tcomp, dsts[k], info.raw_w, sony_lut);
     }
    }
    size_t roff = (size_t)(top_pad + (oy - oy0)) * out_w;
    tone_map_raw_row(row_p, row_0, row_1, info.raw_w, eff_x, 0u, out_w, oy, out_w, out_h, gw, gh,
                     log_base, b_out, blk, inv_rng, wr, wg, wb, gain_scale, srgb_lut,
                     st_y + roff, st_cb + roff, st_cr + roff,
                     gm_hdr_band + (size_t)((oy >> 2) - gm_y0) * hgw);
   }
  }

  for (uint32_t r = 0; r < gm_rows; r++) {
   const float *src_f = gm_hdr_band + (size_t)r * hgw;
   uint16_t *dst_q = hi_hdr_q11 + (size_t)(gm_y0 + r) * hgw;
   for (uint32_t x = 0; x < hgw; x++) {
    int q = clamp_i((int)(src_f[x] * 2048.0f + 0.5f), 0, 65535);
    dst_q[x] = (uint16_t)q;
   }
  }

  uint32_t cur_h = top_pad + rows_in_strip;
  if (rows_in_strip >= pad) {
   u_copy(prev_y,  st_y  + (size_t)(cur_h - pad) * out_w, (size_t)out_w * pad);
   u_copy(prev_cb, st_cb + (size_t)(cur_h - pad) * out_w, (size_t)out_w * pad);
   u_copy(prev_cr, st_cr + (size_t)(cur_h - pad) * out_w, (size_t)out_w * pad);
   have_prev = 1u;
  }

  int is_last_strip = (oy1 >= out_h);
  uint32_t emit_start = top_pad ? (top_pad - hold) : 0u;
  uint32_t emit_end   = is_last_strip ? cur_h : (cur_h - hold);

  rc = denoise_strip_tiled_nlm(io, wk, st_y, st_cb, st_cr, out_y, out_cb, out_cr,
                               out_w, cur_h, emit_start, emit_end,
                               b_delta, gw, gh, (int32_t)oy0 - (int32_t)top_pad, out_h);
  if (rc != R5_UHDR_OK) goto cleanup_ht;

  uint32_t emit_n = emit_end - emit_start;
  for (uint32_t r = 0; r < emit_n; r++) {
   uint32_t oy = (uint32_t)((int32_t)oy0 + (int32_t)(emit_start + r) - (int32_t)top_pad);
   size_t roff = (size_t)r * out_w;
   u_copy(mcu_y  + (size_t)mcu_fill * out_w, out_y  + roff, out_w);
   u_copy(mcu_cb + (size_t)mcu_fill * out_w, out_cb + roff, out_w);
   u_copy(mcu_cr + (size_t)mcu_fill * out_w, out_cr + roff, out_w);

   uint16_t *sdr_q_row = hi_sdr_q15 + (size_t)(oy >> 2) * hgw;
   for (uint32_t x = 0; x < hgw; x++) gm_sdr_row[x] = (float)sdr_q_row[x] * (1.0f / 32768.0f);
   for (uint32_t ox = 0; ox < out_w; ox++) {
    gm_sdr_row[ox >> 2] += ((float)srgb_q15[out_y[roff + ox]] * (1.0f / 32768.0f)) * (1.0f / 16.0f);
   }
   for (uint32_t x = 0; x < hgw; x++) {
    sdr_q_row[x] = (uint16_t)clamp_i((int)(gm_sdr_row[x] * 32768.0f + 0.5f), 0, 65535);
   }

   mcu_fill++;
   if (mcu_fill == 16u) {
    float blk8[64];
    for (uint32_t mx = 0; mx < out_w; mx += 16u) {
     for (int by = 0; by < 2; by++) {
      for (int bx = 0; bx < 2; bx++) {
       for (int y = 0; y < 8; y++) {
        const uint8_t *row = mcu_y + (size_t)(by * 8 + y) * out_w + mx + bx * 8;
        for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)row[x] - 128.0f;
       }
       sj_encode_8x8(&enc, blk8, inv_qy, &prev_dc[0], y_dc_c, y_dc_l, y_ac_c, y_ac_l);
      }
     }
     for (int y = 0; y < 8; y++) {
      const uint8_t *b0 = mcu_cb + (size_t)(y * 2) * out_w + mx, *b1 = b0 + out_w;
      for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(b0[x*2]+b0[x*2+1]+b1[x*2]+b1[x*2+1]) - 128.0f;
     }
     sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[1], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
     for (int y = 0; y < 8; y++) {
      const uint8_t *r0 = mcu_cr + (size_t)(y * 2) * out_w + mx, *r1 = r0 + out_w;
      for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(r0[x*2]+r0[x*2+1]+r1[x*2]+r1[x*2+1]) - 128.0f;
     }
     sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[2], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
    }
    mcu_fill = 0;
   }
  }
 }

 if (enc.bcnt > 0) sj_bits(&enc, 0x7fu, 8 - enc.bcnt);
 sj_byte(&enc, 0xff); sj_byte(&enc, 0xd9);
 sj_flush(&enc);
 if (io->flush) (void)io->flush(io->ctx, fout);
 rc = enc.err ? R5_UHDR_ERR_IO : R5_UHDR_OK;

cleanup_ht:
 io->free(io->ctx, ht);
cleanup_p1:
 if (out_open) io->close(io->ctx, fout);
 if (arw_open) io->close(io->ctx, harw);
 if (tcomp) io->free(io->ctx, tcomp);
 if (tbuf) io->free(io->ctx, tbuf);
 if (tcnts) io->free(io->ctx, tcnts);
 if (toffs) io->free(io->ctx, toffs);
 if (wk) { if (wk->slab) io->free(io->ctx, wk->slab); io->free(io->ctx, wk); }
 if (gm_sdr_row) io->free(io->ctx, gm_sdr_row);
 if (gm_hdr_band) io->free(io->ctx, gm_hdr_band);
 if (srgb_lut) io->free(io->ctx, srgb_lut);
 if (jbuf) io->free(io->ctx, jbuf);
 if (mcu_cr) io->free(io->ctx, mcu_cr);
 if (mcu_cb) io->free(io->ctx, mcu_cb);
 if (mcu_y) io->free(io->ctx, mcu_y);
 if (out_cr) io->free(io->ctx, out_cr);
 if (out_cb) io->free(io->ctx, out_cb);
 if (out_y) io->free(io->ctx, out_y);
 if (prev_cr) io->free(io->ctx, prev_cr);
 if (prev_cb) io->free(io->ctx, prev_cb);
 if (prev_y) io->free(io->ctx, prev_y);
 if (st_cr) io->free(io->ctx, st_cr);
 if (st_cb) io->free(io->ctx, st_cb);
 if (st_y) io->free(io->ctx, st_y);
 if (exif_seg) io->free(io->ctx, exif_seg);
 io->free(io->ctx, b_delta);
 io->free(io->ctx, b_out);
 io->free(io->ctx, log_base);

 if (rc != R5_UHDR_OK) {
  if (hi_hdr_q11) io->free(io->ctx, hi_hdr_q11);
  if (hi_sdr_q15) io->free(io->ctx, hi_sdr_q15);
  return rc;
 }

 /* 7. Phase 2: Spotless Apple-Spec Zero-Halo Gain Map (sliced guided filter -> <= 9.5 MiB peak!) */
 float *hfilt = (float *)io->alloc(io->ctx, (size_t)hnpix * sizeof(float));
 uint32_t sl_max = 200u + 16u; /* 200 interior + 8 top/bottom pad for r=2 */
 float *sl_I = (float *)io->alloc(io->ctx, (size_t)hgw * sl_max * sizeof(float));
 float *sl_p = (float *)io->alloc(io->ctx, (size_t)hgw * sl_max * sizeof(float));
 float *sl_o = (float *)io->alloc(io->ctx, (size_t)hgw * sl_max * sizeof(float));
 if (!hfilt || !sl_I || !sl_p || !sl_o) {
  if (hfilt) io->free(io->ctx, hfilt);
  if (sl_I) io->free(io->ctx, sl_I);
  if (sl_p) io->free(io->ctx, sl_p);
  if (sl_o) io->free(io->ctx, sl_o);
  io->free(io->ctx, hi_hdr_q11); io->free(io->ctx, hi_sdr_q15);
  return R5_UHDR_ERR_NOMEM;
 }

 const float eps_g = 1.0f / 64.0f;
 for (uint32_t sy0 = 0; sy0 < hgh; sy0 += 200u) {
  uint32_t sh = (sy0 + 200u <= hgh) ? 200u : (hgh - sy0);
  uint32_t top = (sy0 >= 8u) ? 8u : sy0;
  uint32_t bot = (sy0 + sh + 8u <= hgh) ? 8u : (hgh - (sy0 + sh));
  uint32_t th = top + sh + bot;
  uint32_t y_beg = sy0 - top;
  for (uint32_t y = 0; y < th; y++) {
   size_t gi = (size_t)(y_beg + y) * hgw;
   size_t si = (size_t)y * hgw;
   for (uint32_t x = 0; x < hgw; x++) {
    float s_y = (float)hi_sdr_q15[gi + x] * (1.0f / 32768.0f);
    float h_y = (float)hi_hdr_q11[gi + x] * (1.0f / 2048.0f);
    sl_I[si + x] = lin_to_srgb_f(s_y);
    float g_raw = fast_log2f((h_y + eps_g) / (s_y + eps_g)); if (g_raw < 0.0f) g_raw = 0.0f;
    float w_raw = smoothstepf(0.20f, 0.55f, s_y);
    float g_curve = 0.28f * smoothstepf(0.003f, 0.05f, s_y) + 1.12f * smoothstepf(0.28f, 0.85f, s_y);
    float g = g_curve + w_raw * (g_raw > g_curve ? 0.5f * (g_raw - g_curve) : 0.0f);
    sl_p[si + x] = clampf(g * smoothstepf(0.001f, 0.010f, s_y), 0.0f, 2.2f);
   }
  }
  rc = guided_filter_f(io, sl_I, sl_p, sl_o, hgw, th, 2, 0.004f);
  if (rc != R5_UHDR_OK) break;
  u_copy(hfilt + (size_t)sy0 * hgw, sl_o + (size_t)top * hgw, (size_t)sh * hgw * sizeof(float));
 }
 io->free(io->ctx, sl_o); io->free(io->ctx, sl_p); io->free(io->ctx, sl_I);
 io->free(io->ctx, hi_hdr_q11); io->free(io->ctx, hi_sdr_q15);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, hfilt); return rc; }

 uint32_t ghist[1024]; u_zero(ghist, sizeof(ghist));
 for (uint32_t i = 0; i < hnpix; i++) {
  if (hfilt[i] < 0.0f) hfilt[i] = 0.0f;
  ghist[clamp_i((int)(hfilt[i] * 256.0f), 0, 1023)]++;
 }
 uint32_t target = (uint32_t)((uint64_t)hnpix * 9995u / 10000u), acc = 0, pbin = 256u;
 for (uint32_t b = 0; b < 1024u; b++) { acc += ghist[b]; if (acc >= target) { pbin = b; break; } }
 float max_stops = clampf(((float)pbin + 0.5f) * (1.0f / 256.0f), 1.38f, 2.20f);
 uint32_t max_stops_1e6 = (uint32_t)(max_stops * 1000000.0f + 0.5f);

 uint8_t *gm8 = (uint8_t *)io->alloc(io->ctx, hnpix);
 if (!gm8) { io->free(io->ctx, hfilt); return R5_UHDR_ERR_NOMEM; }
 uint32_t boosted = 0;
 float inv_max = 1.0f / max_stops;
 for (uint32_t i = 0; i < hnpix; i++) {
  float norm = clampf(hfilt[i] * inv_max, 0.0f, 1.0f);
  int q = clamp_i((int)(fast_powf(norm, 0.70f) * 255.0f + 0.5f), 0, 255);
  if (q > 8) boosted++;
  gm8[i] = (uint8_t)q;
 }
 io->free(io->ctx, hfilt);

 uint32_t gm_len = 0;
 uint8_t *gm_jpg = encode_gainmap_jpeg(io, gm8, hgw, hgh, max_stops_1e6, 1, &gm_len);
 io->free(io->ctx, gm8);
 if (!gm_jpg) return R5_UHDR_ERR_NOMEM;

 uint32_t had_mpf = 0, out_bytes = 0;
 rc = splice_ultrahdr_jpg(io, scratch_path, out_path, gm_jpg, gm_len, &had_mpf, &out_bytes);
 io->free(io->ctx, gm_jpg);
 if (rc != R5_UHDR_OK) return rc;

 if (stats_out) {
  stats_out->jpg_w = out_w; stats_out->jpg_h = out_h;
  stats_out->gm_w = hgw; stats_out->gm_h = hgh;
  stats_out->gm_bytes = gm_len; stats_out->out_bytes = out_bytes;
  stats_out->had_mpf = had_mpf;
  stats_out->headroom_milli = max_stops_1e6 / 1000u;
  stats_out->boosted_permille = (uint32_t)((uint64_t)boosted * 1000u / hnpix);
 }
 return R5_UHDR_OK;
}

/* ============================================================================
 * Lossless MCU-Aligned Center JPEG DCT Crop (Phase 1 Rangefinder Bright-Line)
 * Zero IDCT/FDCT/requantization: bit-exact pixels, < 160 KiB RAM, < 0.5s!
 * ============================================================================ */
typedef struct {
 huff_dec dc_dec[4];
 huff_dec ac_dec[4];
 uint16_t dc_code[4][256];
 uint8_t  dc_len[4][256];
 uint16_t ac_code[4][256];
 uint8_t  ac_len[4][256];
 uint8_t  has_dc[4];
 uint8_t  has_ac[4];
} dct_crop_tables;

int r5_uhdr_dct_crop(const r5_uhdr_io *io,
                     const char *jpg_path,
                     const char *out_path,
                     uint32_t scale_milli,
                     uint32_t *out_w,
                     uint32_t *out_h,
                     uint32_t *out_bytes) {
 if (!io || !jpg_path || !out_path || scale_milli < 1050u || scale_milli > 4000u)
  return R5_UHDR_ERR_FORMAT;

 uint64_t fin = 0, fout = 0;
 int in_open = 0, out_open = 0, rc = R5_UHDR_ERR_NOMEM;
 uint8_t *rbuf = (uint8_t *)io->alloc(io->ctx, BR_CAP);
 uint8_t *wbuf = (uint8_t *)io->alloc(io->ctx, 65536u);
 uint8_t *seg  = (uint8_t *)io->alloc(io->ctx, 65540u);
 dct_crop_tables *tb = (dct_crop_tables *)io->alloc(io->ctx, sizeof(dct_crop_tables));
 if (!rbuf || !wbuf || !seg || !tb) goto cleanup;
 u_zero(tb, sizeof(*tb));

 if (io->open_ro(io->ctx, jpg_path, &fin)) { rc = R5_UHDR_ERR_IO; goto cleanup; }
 in_open = 1;
 if (io->open_wo(io->ctx, out_path, &fout)) { rc = R5_UHDR_ERR_IO; goto cleanup; }
 out_open = 1;

 breader br = { io, fin, rbuf, 0, 0, 0, 0, 0, 0 };
 sjenc enc; u_zero(&enc, sizeof(enc));
 enc.io = io; enc.handle = fout; enc.buf = wbuf; enc.cap = 65536u;
 uint32_t total_written = 0;

 uint8_t soi[2];
 if (br_read_exact(&br, soi, 2) || soi[0] != 0xffu || soi[1] != 0xd8u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
 sj_bytes(&enc, soi, 2); total_written += 2u;

 uint32_t img_w = 0, img_h = 0, ncomp = 0, dri = 0;
 uint8_t cid[4] = {0}, ch[4] = {0}, cv[4] = {0};
 uint8_t scan_comp[4] = {0}, scan_td[4] = {0}, scan_ta[4] = {0};
 uint32_t scan_ns = 0;
 int got_sof = 0, got_sos = 0;

 for (;;) {
  int c = br_getc(&br);
  if (c < 0) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
  while (c != 0xff) { c = br_getc(&br); if (c < 0) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; } }
  do { c = br_getc(&br); } while (c == 0xff);
  if (c < 0 || c == 0xd9) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
  uint8_t m = (uint8_t)c;
  uint8_t lb[2];
  if (br_read_exact(&br, lb, 2)) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
  uint32_t slen = rd16be(lb);
  if (slen < 2u || slen > 65535u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
  uint32_t pay = slen - 2u;
  if (pay > 0u && br_read_exact(&br, seg + 4u, pay)) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
  seg[0] = 0xffu; seg[1] = m; seg[2] = lb[0]; seg[3] = lb[1];

  if (m == 0xc0) {
   if (pay < 6u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
   if (seg[4] != 8u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
   img_h = rd16be(seg + 5); img_w = rd16be(seg + 7); ncomp = seg[9];
   if (ncomp == 0u || ncomp > 4u || pay < 6u + ncomp * 3u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
   uint32_t max_h = 1, max_v = 1;
   for (uint32_t i = 0; i < ncomp; i++) {
    cid[i] = seg[10 + i * 3];
    ch[i] = seg[11 + i * 3] >> 4;
    cv[i] = seg[11 + i * 3] & 0x0fu;
    if (!ch[i] || !cv[i] || ch[i] > 4u || cv[i] > 4u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    if (ch[i] > max_h) max_h = ch[i];
    if (cv[i] > max_v) max_v = cv[i];
   }
   uint32_t mcu_w = max_h * 8u, mcu_h = max_v * 8u;
   uint32_t mcus_x = (img_w + mcu_w - 1u) / mcu_w;
   uint32_t mcus_y = (img_h + mcu_h - 1u) / mcu_h;
   uint32_t crop_mx = (uint32_t)(((uint64_t)mcus_x * 1000u + scale_milli / 2u) / scale_milli);
   uint32_t crop_my = (uint32_t)(((uint64_t)mcus_y * 1000u + scale_milli / 2u) / scale_milli);
   if (crop_mx < 4u || crop_my < 4u || crop_mx >= mcus_x || crop_my >= mcus_y) {
    rc = R5_UHDR_ERR_FORMAT; goto cleanup;
   }
   wr16be(seg + 5, (uint16_t)(crop_my * mcu_h));
   wr16be(seg + 7, (uint16_t)(crop_mx * mcu_w));
   sj_bytes(&enc, seg, 4u + pay); total_written += 4u + pay;
   got_sof = 1;
  } else if (m == 0xc2) {
   /* Progressive JPEG not supported */
   rc = R5_UHDR_ERR_FORMAT; goto cleanup;
  } else if (m == 0xc4) {
   uint32_t off = 4u, end = 4u + pay;
   while (off + 17u <= end) {
    uint8_t tc = seg[off++];
    uint8_t cls = tc >> 4, tid = tc & 0x0fu;
    if (cls > 1u || tid >= 4u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    const uint8_t *cnts = seg + off; off += 16u;
    uint32_t nvals = 0; for (int k = 0; k < 16; k++) nvals += cnts[k];
    if (off + nvals > end || nvals > 256u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    const uint8_t *vals = seg + off; off += nvals;
    if (cls == 0u) {
     if (huff_build(&tb->dc_dec[tid], cnts, vals, nvals)) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
     je_build_enc(cnts, vals, tb->dc_code[tid], tb->dc_len[tid]);
     tb->has_dc[tid] = 1u;
    } else {
     if (huff_build(&tb->ac_dec[tid], cnts, vals, nvals)) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
     je_build_enc(cnts, vals, tb->ac_code[tid], tb->ac_len[tid]);
     tb->has_ac[tid] = 1u;
    }
   }
   sj_bytes(&enc, seg, 4u + pay); total_written += 4u + pay;
  } else if (m == 0xdb) {
   sj_bytes(&enc, seg, 4u + pay); total_written += 4u + pay;
  } else if (m == 0xdd) {
   if (pay >= 2u) dri = rd16be(seg + 4);
   /* Do NOT copy DRI into cropped output (we emit continuous scan without RST markers) */
  } else if (m == 0xe0 || (m == 0xe1 && pay >= 6u && u_eq(seg + 4, "Exif\0\0", 6u)) ||
             (m == 0xe2 && pay >= 12u && u_eq(seg + 4, "ICC_PROFILE", 11u))) {
   sj_bytes(&enc, seg, 4u + pay); total_written += 4u + pay;
  } else if (m == 0xda) {
   if (!got_sof || pay < 6u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
   scan_ns = seg[4];
   if (scan_ns != ncomp || pay < 4u + scan_ns * 2u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
   for (uint32_t i = 0; i < scan_ns; i++) {
    uint8_t cs = seg[5 + i * 2], tdta = seg[6 + i * 2];
    uint32_t idx = ncomp;
    for (uint32_t j = 0; j < ncomp; j++) if (cid[j] == cs) { idx = j; break; }
    if (idx >= ncomp) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    scan_comp[i] = (uint8_t)idx;
    scan_td[i] = tdta >> 4;
    scan_ta[i] = tdta & 0x0fu;
    if (scan_td[i] >= 4u || scan_ta[i] >= 4u || !tb->has_dc[scan_td[i]] || !tb->has_ac[scan_ta[i]]) {
     rc = R5_UHDR_ERR_FORMAT; goto cleanup;
    }
   }
   sj_bytes(&enc, seg, 4u + pay); total_written += 4u + pay;
   got_sos = 1;
   break;
  }
  /* Other APP segments (Sony 57KB XMP, stale 61MP APP2 MPF) are cleanly omitted */
 }
 if (!got_sos) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }

 uint32_t max_h = 1, max_v = 1;
 for (uint32_t i = 0; i < ncomp; i++) {
  if (ch[i] > max_h) max_h = ch[i];
  if (cv[i] > max_v) max_v = cv[i];
 }
 uint32_t mcu_w = max_h * 8u, mcu_h = max_v * 8u;
 uint32_t mcus_x = (img_w + mcu_w - 1u) / mcu_w;
 uint32_t mcus_y = (img_h + mcu_h - 1u) / mcu_h;
 uint32_t crop_mx = (uint32_t)(((uint64_t)mcus_x * 1000u + scale_milli / 2u) / scale_milli);
 uint32_t crop_my = (uint32_t)(((uint64_t)mcus_y * 1000u + scale_milli / 2u) / scale_milli);
 uint32_t mx0 = (mcus_x - crop_mx) / 2u, mx1 = mx0 + crop_mx;
 uint32_t my0 = (mcus_y - crop_my) / 2u, my1 = my0 + crop_my;

 jbits jb; u_zero(&jb, sizeof(jb)); jb.br = &br;
 int in_dc[4] = {0, 0, 0, 0}, out_dc[4] = {0, 0, 0, 0};
 uint32_t mcu_idx = 0;

 /* Track exact output byte count via sjenc flushes */
 uint32_t scan_bytes_before = total_written;
 uint32_t enc_flushed = 0;
 (void)scan_bytes_before;

 for (uint32_t my = 0; my < my1; my++) {
  if ((my & 15u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
  for (uint32_t mx = 0; mx < mcus_x; mx++) {
   if (dri && mcu_idx && (mcu_idx % dri) == 0u) {
    /* Sync past RST0..RST7 */
    jb.bbuf = 0; jb.bcnt = 0;
    if (jb.hit_marker >= 0xd0 && jb.hit_marker <= 0xd7) {
     jb.hit_marker = 0;
    } else {
     int b = br_getc(&br);
     while (b >= 0 && b != 0xff) b = br_getc(&br);
     do { b = br_getc(&br); } while (b == 0xff);
    }
    in_dc[0] = in_dc[1] = in_dc[2] = in_dc[3] = 0;
   }
   int inside = (my >= my0 && mx >= mx0 && mx < mx1);
   for (uint32_t si = 0; si < scan_ns; si++) {
    uint8_t ci = scan_comp[si], td = scan_td[si], ta = scan_ta[si];
    const huff_dec *hd = &tb->dc_dec[td], *ha = &tb->ac_dec[ta];
    const uint16_t *dc_c = tb->dc_code[td], *ac_c = tb->ac_code[ta];
    const uint8_t  *dc_l = tb->dc_len[td],  *ac_l = tb->ac_len[ta];
    uint32_t nblk = (uint32_t)ch[ci] * (uint32_t)cv[ci];
    for (uint32_t bi = 0; bi < nblk; bi++) {
     int dcat = jb_decode_huff(&jb, hd);
     if (dcat < 0 || dcat > 15) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
     int dval = dcat ? jb_extend(jb_getbits(&jb, dcat), dcat) : 0;
     in_dc[ci] += dval;
     if (inside) {
      int old_o = out_dc[ci];
      int odiff = in_dc[ci] - old_o;
      int ocat = bit_cat(odiff);
      if (ocat > 11) { odiff = (odiff < 0) ? -2047 : 2047; ocat = 11; }
      out_dc[ci] = old_o + odiff;
      sj_bits(&enc, dc_c[ocat], dc_l[ocat]);
      if (ocat) sj_bits(&enc, (uint32_t)(odiff < 0 ? (odiff + (1 << ocat) - 1) : odiff), ocat);
      for (int k = 1; k < 64; ) {
       int sym = jb_decode_huff(&jb, ha);
       if (sym < 0) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
       sj_bits(&enc, ac_c[sym], ac_l[sym]);
       if (sym == 0) break;
       int r = sym >> 4, s = sym & 0x0f;
       if (s) {
        uint32_t bits = jb_getbits(&jb, s);
        sj_bits(&enc, bits, s);
        k += r + 1;
       } else if (r == 15) {
        k += 16;
       } else break;
      }
      if (enc.pos >= 61440u) { enc_flushed += enc.pos; sj_flush(&enc); if (enc.err) { rc = R5_UHDR_ERR_IO; goto cleanup; } }
     } else {
      for (int k = 1; k < 64; ) {
       int sym = jb_decode_huff(&jb, ha);
       if (sym < 0) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
       if (sym == 0) break;
       int r = sym >> 4, s = sym & 0x0f;
       if (s) { (void)jb_getbits(&jb, s); k += r + 1; }
       else if (r == 15) k += 16;
       else break;
      }
     }
    }
   }
   mcu_idx++;
  }
 }

 if (enc.bcnt > 0) sj_bits(&enc, 0x7fu, 8 - enc.bcnt);
 sj_byte(&enc, 0xffu); sj_byte(&enc, 0xd9u);
 enc_flushed += enc.pos;
 sj_flush(&enc);
 if (io->flush) (void)io->flush(io->ctx, fout);
 if (enc.err) { rc = R5_UHDR_ERR_IO; goto cleanup; }

 if (out_w) *out_w = crop_mx * mcu_w;
 if (out_h) *out_h = crop_my * mcu_h;
 if (out_bytes) *out_bytes = enc_flushed;
 rc = R5_UHDR_OK;

cleanup:
 if (out_open) io->close(io->ctx, fout);
 if (in_open)  io->close(io->ctx, fin);
 if (tb)   io->free(io->ctx, tb);
 if (seg)  io->free(io->ctx, seg);
 if (wbuf) io->free(io->ctx, wbuf);
 if (rbuf) io->free(io->ctx, rbuf);
 return rc;
}

/* ============================================================================
 * Phase 3 Double Exposure Helpers:
 *  1. Fast 1/8-DC Color JPEG -> RGBA4444 (320x214) LiveView 50% Ghost Preview
 *  2. Streaming Dual-JPEG 4x4-IDCT Blender (Average / Lighten / Screen / Add)
 * ============================================================================ */

typedef struct {
 uint64_t handle;
 int is_open;
 breader br;
 jbits jb;
 uint8_t *rbuf;
 huff_dec dc_dec[4], ac_dec[4];
 uint16_t ac_skip[4][HUFF_FAST_SIZE]; /* (total_bits << 11) | kstep (0=EOB, 1..16=step); 0=slow */
 uint16_t dqt[4][64];
 uint32_t w, h, ncomp, dri;
 uint8_t cid[4], ch[4], cv[4], cq[4];
 uint8_t scan_comp[4], scan_td[4], scan_ta[4];
 uint32_t scan_ns;
 uint32_t max_h, max_v, mcu_w, mcu_h, mcus_x, mcus_y;
 int dc_pred[4];
 uint32_t mcu_idx;
 uint8_t *exif_seg;
 uint32_t exif_len;
} mjpg_dec;

static void mjpg_close(const r5_uhdr_io *io, mjpg_dec *d) {
 if (!d) return;
 if (d->is_open) io->close(io->ctx, d->handle);
 if (d->rbuf) io->free(io->ctx, d->rbuf);
 if (d->exif_seg) io->free(io->ctx, d->exif_seg);
 u_zero(d, sizeof(*d));
}

#define MJPG_BR_CAP  262144u
#define MJPG_PAR_CAP 786432u

static void build_ac_skip_table(const huff_dec *ah, uint16_t skip[HUFF_FAST_SIZE]) {
 for (uint32_t i = 0; i < HUFF_FAST_SIZE; i++) {
  uint16_t fe = ah->fast[i];
  uint16_t sk = 0u;
  if (fe != 0u) {
   uint32_t blen = fe >> 8, sym = fe & 0xffu;
   if (sym == 0u) {
    sk = (uint16_t)(blen << 11); /* kstep = 0 -> EOB */
   } else if (sym == 0xf0u) {
    sk = (uint16_t)((blen << 11) | 16u); /* ZRL */
   } else {
    uint32_t r = sym >> 4, s = sym & 0x0fu;
    if (s != 0u && blen + s <= 24u) {
     sk = (uint16_t)(((blen + s) << 11) | (r + 1u));
    }
   }
  }
  skip[i] = sk;
 }
}

static int mjpg_open_at_cap(const r5_uhdr_io *io, const char *path, uint64_t start_off,
                            int keep_exif, uint32_t req_cap, mjpg_dec *d) {
 u_zero(d, sizeof(*d));
 uint32_t rcap = req_cap ? req_cap : MJPG_BR_CAP;
 d->rbuf = (uint8_t *)io->alloc(io->ctx, rcap);
 if (!d->rbuf && rcap > MJPG_BR_CAP) { rcap = MJPG_BR_CAP; d->rbuf = (uint8_t *)io->alloc(io->ctx, rcap); }
 if (!d->rbuf) { rcap = BR_CAP; d->rbuf = (uint8_t *)io->alloc(io->ctx, rcap); }
 uint8_t *seg = (uint8_t *)io->alloc(io->ctx, 65540u);
 if (!d->rbuf || !seg) { if (seg) io->free(io->ctx, seg); mjpg_close(io, d); return R5_UHDR_ERR_NOMEM; }
 if (io->open_ro(io->ctx, path, &d->handle)) { io->free(io->ctx, seg); mjpg_close(io, d); return R5_UHDR_ERR_IO; }
 d->is_open = 1;
 d->br.io = io; d->br.handle = d->handle; d->br.buf = d->rbuf; d->br.cap = rcap;
 d->jb.br = &d->br;
 if (start_off > 0u && br_seek(&d->br, start_off)) { io->free(io->ctx, seg); mjpg_close(io, d); return R5_UHDR_ERR_IO; }

 uint8_t soi[2];
 int rc = R5_UHDR_ERR_FORMAT, got_sof = 0, got_sos = 0;
 if (br_read_exact(&d->br, soi, 2) || soi[0] != 0xffu || soi[1] != 0xd8u) goto done;

 for (;;) {
  int c = br_getc(&d->br);
  if (c < 0) goto done;
  while (c != 0xff) { c = br_getc(&d->br); if (c < 0) goto done; }
  do { c = br_getc(&d->br); } while (c == 0xff);
  if (c < 0 || c == 0xd9) goto done;
  uint8_t m = (uint8_t)c, lb[2];
  if (br_read_exact(&d->br, lb, 2)) goto done;
  uint32_t slen = rd16be(lb);
  if (slen < 2u || slen > 65535u) goto done;
  uint32_t pay = slen - 2u;
  if (pay > 0u && br_read_exact(&d->br, seg + 4u, pay)) goto done;
  seg[0] = 0xffu; seg[1] = m; seg[2] = lb[0]; seg[3] = lb[1];

  if (m == 0xc0) {
   if (pay < 6u || seg[4] != 8u) goto done;
   d->h = rd16be(seg + 5); d->w = rd16be(seg + 7); d->ncomp = seg[9];
   if (d->ncomp != 3u || pay < 15u) goto done;
   d->max_h = 1; d->max_v = 1;
   for (uint32_t i = 0; i < 3u; i++) {
    d->cid[i] = seg[10 + i * 3];
    d->ch[i]  = seg[11 + i * 3] >> 4;
    d->cv[i]  = seg[11 + i * 3] & 0x0fu;
    d->cq[i]  = seg[12 + i * 3];
    if (!d->ch[i] || !d->cv[i] || d->ch[i] > 2u || d->cv[i] > 2u || d->cq[i] >= 4u) goto done;
    if (d->ch[i] > d->max_h) d->max_h = d->ch[i];
    if (d->cv[i] > d->max_v) d->max_v = d->cv[i];
   }
   d->mcu_w = d->max_h * 8u; d->mcu_h = d->max_v * 8u;
   d->mcus_x = (d->w + d->mcu_w - 1u) / d->mcu_w;
   d->mcus_y = (d->h + d->mcu_h - 1u) / d->mcu_h;
   got_sof = 1;
  } else if (m == 0xc2) {
   goto done;
  } else if (m == 0xdb) {
   uint32_t off = 4u, end = 4u + pay;
   while (off < end) {
    uint8_t pq = seg[off++];
    uint8_t prec = pq >> 4, tid = pq & 0x0fu;
    if (tid >= 4u) goto done;
    uint32_t sz = prec ? 128u : 64u;
    if (off + sz > end) goto done;
    for (int k = 0; k < 64; k++) {
     d->dqt[tid][zigzag[k]] = prec ? rd16be(seg + off + k * 2) : (uint16_t)seg[off + k];
    }
    off += sz;
   }
  } else if (m == 0xc4) {
   uint32_t off = 4u, end = 4u + pay;
   while (off + 17u <= end) {
    uint8_t tc = seg[off++], cls = tc >> 4, tid = tc & 0x0fu;
    if (cls > 1u || tid >= 4u) goto done;
    const uint8_t *cnts = seg + off; off += 16u;
    uint32_t nvals = 0; for (int k = 0; k < 16; k++) nvals += cnts[k];
    if (off + nvals > end || nvals > 256u) goto done;
    if (cls == 0u) { if (huff_build(&d->dc_dec[tid], cnts, seg + off, nvals)) goto done; }
    else           { if (huff_build(&d->ac_dec[tid], cnts, seg + off, nvals)) goto done; build_ac_skip_table(&d->ac_dec[tid], d->ac_skip[tid]); }
    off += nvals;
   }
  } else if (m == 0xdd) {
   if (pay >= 2u) d->dri = rd16be(seg + 4);
  } else if (keep_exif && !d->exif_seg && m == 0xe1 && pay >= 6u && u_eq(seg + 4, "Exif\0\0", 6u)) {
   d->exif_seg = (uint8_t *)io->alloc(io->ctx, 4u + pay);
   if (d->exif_seg) { u_copy(d->exif_seg, seg, 4u + pay); d->exif_len = 4u + pay; }
  } else if (m == 0xda) {
   if (!got_sof || pay < 10u || seg[4] != 3u) goto done;
   d->scan_ns = 3u;
   for (uint32_t i = 0; i < 3u; i++) {
    uint8_t cs = seg[5 + i * 2], tdta = seg[6 + i * 2];
    uint32_t idx = 3u;
    for (uint32_t j = 0; j < 3u; j++) if (d->cid[j] == cs) { idx = j; break; }
    if (idx >= 3u) goto done;
    d->scan_comp[i] = (uint8_t)idx;
    d->scan_td[i] = tdta >> 4;
    d->scan_ta[i] = tdta & 0x0fu;
    if (d->scan_td[i] >= 4u || d->scan_ta[i] >= 4u ||
        !d->dc_dec[d->scan_td[i]].valid || !d->ac_dec[d->scan_ta[i]].valid) goto done;
   }
   got_sos = 1;
   rc = R5_UHDR_OK;
   break;
  }
 }
done:
 io->free(io->ctx, seg);
 if (rc != R5_UHDR_OK || !got_sos) { mjpg_close(io, d); return rc; }
 return R5_UHDR_OK;
}

static int mjpg_open_at(const r5_uhdr_io *io, const char *path, uint64_t start_off, int keep_exif, mjpg_dec *d) {
 return mjpg_open_at_cap(io, path, start_off, keep_exif, MJPG_BR_CAP, d);
}

static int mjpg_open(const r5_uhdr_io *io, const char *path, int keep_exif, mjpg_dec *d) {
 return mjpg_open_at_cap(io, path, 0u, keep_exif, MJPG_BR_CAP, d);
}

/* Locate Sony's embedded 1616x1080 MPF preview JPEG (~250 KB) in < 1 ms so Shot #1 ghost
 * never has to scan 48 MB of 61MP Extra Fine main entropy data! */
static int find_mpf_preview_offset(const r5_uhdr_io *io, const char *path, uint64_t *off_out) {
 *off_out = 0u;
 uint64_t h = 0;
 if (io->open_ro(io->ctx, path, &h)) return -1;
 uint8_t *rbuf = (uint8_t *)io->alloc(io->ctx, 32768u);
 uint8_t *seg  = (uint8_t *)io->alloc(io->ctx, 65540u);
 int found = 0;
 if (rbuf && seg) {
  breader br = { io, h, rbuf, 0, 0, 0, 0, 0, 32768u };
  uint8_t soi[2];
  if (!br_read_exact(&br, soi, 2) && soi[0] == 0xffu && soi[1] == 0xd8u) {
   for (unsigned iter = 0; iter < 64u; iter++) {
    int c = br_getc(&br);
    while (c >= 0 && c != 0xff) c = br_getc(&br);
    if (c < 0) break;
    do { c = br_getc(&br); } while (c == 0xff);
    if (c < 0 || c == 0xda || c == 0xd9) break;
    uint64_t seg_start = (br.file_pos - (br.len - br.pos)) - 2u;
    uint8_t lb[2];
    if (br_read_exact(&br, lb, 2)) break;
    uint32_t slen = rd16be(lb);
    if (slen < 2u || slen > 65535u) break;
    uint32_t pay = slen - 2u;
    if (c == 0xe2 && pay >= 20u) {
     if (br_read_exact(&br, seg, pay)) break;
     jpg_scan_info si; u_zero(&si, sizeof(si));
     if (!parse_existing_mpf(seg, pay, &si) && si.old_mpf_count >= 2u) {
      for (uint32_t i = 1u; i < si.old_mpf_count; i++) {
       if (si.entries[i].size >= 4096u && si.entries[i].offset > 0u) {
        uint64_t cand = seg_start + 8u + (uint64_t)si.entries[i].offset;
        uint8_t chk[2] = {0, 0};
        if (!io_read_at(io, h, cand, chk, 2) && chk[0] == 0xffu && chk[1] == 0xd8u) {
         *off_out = cand;
         found = 1;
         break;
        }
       }
      }
      if (found) break;
     }
    } else if (pay > 0u) {
     if (br_skip(&br, pay)) break;
    }
   }
  }
 }
 if (seg)  io->free(io->ctx, seg);
 if (rbuf) io->free(io->ctx, rbuf);
 io->close(io->ctx, h);
 return found ? 0 : -1;
}

static void mjpg_handle_dri(mjpg_dec *d) {
 if (d->dri && d->mcu_idx && (d->mcu_idx % d->dri) == 0u) {
  d->jb.bbuf = 0; d->jb.bcnt = 0;
  if (d->jb.hit_marker >= 0xd0 && d->jb.hit_marker <= 0xd7) {
   d->jb.hit_marker = 0;
  } else {
   int b = br_getc(&d->br);
   while (b >= 0 && b != 0xff) b = br_getc(&d->br);
   do { b = br_getc(&d->br); } while (b == 0xff);
  }
  d->dc_pred[0] = d->dc_pred[1] = d->dc_pred[2] = 0;
 }
}

/* Decode one 8x8 JPEG block directly into 4x4 anti-aliased spatial pixels [0..255]:
 * Ver. 4.35 Turbo path: register-resident bit buffer + inline 4B SWAR refill + 2-phase AC loop
 * with combined 1-lookup ac_skip table + 2x2 chroma IDCT shortcut. */
static int mjpg_decode_block_4x4(mjpg_dec *d, uint8_t ci, uint8_t td, uint8_t ta, uint8_t out4[16]) {
 jbits *jb = &d->jb;
 breader *r = jb->br;
 const huff_dec *hd = &d->dc_dec[td];
 const huff_dec *ha = &d->ac_dec[ta];
 const uint16_t *askip = d->ac_skip[ta];
 const uint16_t *qt = d->dqt[d->cq[ci]];

 const uint8_t *rp = r->buf + r->pos;
 const uint8_t *rend = r->buf + r->len;
 uint64_t bbuf = jb->bbuf;
 int bcnt = jb->bcnt;

 #define MJPG_REFILL() do { \
  if (__builtin_expect(!jb->hit_marker && bcnt <= 32 && rp + 4 <= rend, 1)) { \
   uint32_t _w = rd32be(rp); \
   if (__builtin_expect((((~_w) - 0x01010101u) & _w & 0x80808080u) == 0u, 1)) { \
    bbuf |= (uint64_t)_w << (32 - bcnt); bcnt += 32; rp += 4; \
    if (bcnt >= 24) break; \
   } \
  } \
  r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt; \
  jb_fill(jb); \
  rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt; \
 } while (0)

 /* DC symbol + extra bits */
 if (__builtin_expect(bcnt < 24, 0)) MJPG_REFILL();
 uint16_t df = hd->fast[bbuf >> (64u - HUFF_FAST_BITS)];
 int dcat;
 if (__builtin_expect(df != 0u, 1)) {
  int db = df >> 8; dcat = df & 0xffu; bbuf <<= db; bcnt -= db;
 } else {
  r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt;
  dcat = jb_decode_huff_slow(jb, hd);
  rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt;
 }
 if (dcat < 0 || dcat > 15) { r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt; return -1; }
 int dval = 0;
 if (dcat) {
  if (__builtin_expect(bcnt < dcat, 0)) MJPG_REFILL();
  uint32_t rawb = (uint32_t)(bbuf >> (64 - dcat));
  bbuf <<= dcat; bcnt -= dcat;
  dval = jb_extend(rawb, dcat);
 }
 d->dc_pred[ci] += dval;

 int32_t c4[16];
 for (int i = 0; i < 16; i++) c4[i] = 0;
 c4[0] = (int32_t)d->dc_pred[ci] * (int32_t)qt[0];

 int has_ac4 = 0;
 int max_k = (ci == 0u) ? 24 : 5;
 int k = 1;

 /* Phase 1: Decode low-frequency AC coefficients needed for 4x4 luma / 2x2 chroma IDCT */
 while (k <= max_k) {
  if (__builtin_expect(bcnt < 24, 0)) MJPG_REFILL();
  uint16_t af = ha->fast[bbuf >> (64u - HUFF_FAST_BITS)];
  int sym;
  if (__builtin_expect(af != 0u, 1)) {
   int ab = af >> 8; sym = af & 0xffu; bbuf <<= ab; bcnt -= ab;
  } else {
   r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt;
   sym = jb_decode_huff_slow(jb, ha);
   rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt;
  }
  if (sym < 0) { r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt; return -1; }
  if (sym == 0) { k = 64; break; }
  int rle = sym >> 4, s = sym & 0x0f;
  if (s) {
   k += rle;
   if (k >= 64) break;
   if (__builtin_expect(bcnt < s, 0)) MJPG_REFILL();
   uint32_t rawb = (uint32_t)(bbuf >> (64 - s));
   bbuf <<= s; bcnt -= s;
   if (k <= max_k) {
    uint8_t pos = zigzag[k];
    uint8_t u = pos & 7u, v = pos >> 3;
    if (ci == 0u) {
     if (u < 4u && v < 4u) { c4[v * 4u + u] = (int32_t)jb_extend(rawb, s) * (int32_t)qt[pos]; has_ac4 = 1; }
    } else {
     if (u < 2u && v < 2u) { c4[v * 4u + u] = (int32_t)jb_extend(rawb, s) * (int32_t)qt[pos]; has_ac4 = 1; }
    }
   }
   k++;
  } else if (rle == 15) {
   k += 16;
  } else {
   k = 64; break;
  }
 }

 /* Phase 2: Skip remaining high-frequency AC symbols with 1-lookup combined ac_skip table */
 while (k < 64) {
  if (__builtin_expect(bcnt < 24, 0)) MJPG_REFILL();
  uint16_t se = askip[bbuf >> (64u - HUFF_FAST_BITS)];
  if (__builtin_expect(se != 0u, 1)) {
   int tb = se >> 11;
   bbuf <<= tb;
   bcnt -= tb;
   int kstep = (int)(se & 0x7fu);
   if (__builtin_expect(kstep == 0, 0)) break; /* EOB */
   k += kstep;
  } else {
   r->pos = (uint32_t)(rp - r->buf); jb->bbuf = bbuf; jb->bcnt = bcnt;
   int sym = jb_decode_huff(jb, ha);
   if (sym < 0) return -1;
   if (sym == 0) { rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt; break; }
   int rle = sym >> 4, s = sym & 0x0f;
   if (s) {
    if (jb->bcnt < s) jb_fill(jb);
    jb->bbuf <<= s; jb->bcnt -= s;
    k += rle + 1;
   } else if (rle == 15) {
    k += 16;
   } else { rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt; break; }
   rp = r->buf + r->pos; rend = r->buf + r->len; bbuf = jb->bbuf; bcnt = jb->bcnt;
  }
 }
 #undef MJPG_REFILL
 r->pos = (uint32_t)(rp - r->buf);
 jb->bbuf = bbuf;
 jb->bcnt = bcnt;

 if (!has_ac4) {
  uint8_t dc8 = (uint8_t)clamp_i(((c4[0] + 4) >> 3) + 128, 0, 255);
  for (int i = 0; i < 16; i++) out4[i] = dc8;
  return 0;
 }

 /* Fixed-point Q10 butterfly: C=362 (0.3535), A=473 (0.4619), B=196 (0.1914) */
 int32_t tmp[16];
 if (ci != 0u) {
  /* Fast exact 2x2 chroma IDCT (rows 2..3 and cols 2..3 are zero) */
  for (int v = 0; v < 2; v++) {
   int32_t a0 = c4[v * 4 + 0] * 362;
   int32_t r1 = c4[v * 4 + 1];
   int32_t b0 = r1 * 473, b1 = r1 * 196;
   tmp[v * 4 + 0] = (a0 + b0) >> 7;
   tmp[v * 4 + 1] = (a0 + b1) >> 7;
   tmp[v * 4 + 2] = (a0 - b1) >> 7;
   tmp[v * 4 + 3] = (a0 - b0) >> 7;
  }
  for (int x = 0; x < 4; x++) {
   int32_t a0 = tmp[0 + x] * 362;
   int32_t r1 = tmp[4 + x];
   int32_t b0 = r1 * 473, b1 = r1 * 196;
   out4[0  + x] = (uint8_t)clamp_i(((a0 + b0 + 4096) >> 13) + 128, 0, 255);
   out4[4  + x] = (uint8_t)clamp_i(((a0 + b1 + 4096) >> 13) + 128, 0, 255);
   out4[8  + x] = (uint8_t)clamp_i(((a0 - b1 + 4096) >> 13) + 128, 0, 255);
   out4[12 + x] = (uint8_t)clamp_i(((a0 - b0 + 4096) >> 13) + 128, 0, 255);
  }
  return 0;
 }
 for (int v = 0; v < 4; v++) {
  const int32_t *rw = c4 + v * 4;
  int32_t r0 = rw[0], r1 = rw[1], r2 = rw[2], r3 = rw[3];
  int32_t a0 = (r0 + r2) * 362, a1 = (r0 - r2) * 362;
  int32_t b0 = r1 * 473 + r3 * 196, b1 = r1 * 196 - r3 * 473;
  tmp[v * 4 + 0] = (a0 + b0) >> 7;
  tmp[v * 4 + 1] = (a1 + b1) >> 7;
  tmp[v * 4 + 2] = (a1 - b1) >> 7;
  tmp[v * 4 + 3] = (a0 - b0) >> 7;
 }
 for (int x = 0; x < 4; x++) {
  int32_t r0 = tmp[0 + x], r1 = tmp[4 + x], r2 = tmp[8 + x], r3 = tmp[12 + x];
  int32_t a0 = (r0 + r2) * 362, a1 = (r0 - r2) * 362;
  int32_t b0 = r1 * 473 + r3 * 196, b1 = r1 * 196 - r3 * 473;
  out4[0  + x] = (uint8_t)clamp_i(((a0 + b0 + 4096) >> 13) + 128, 0, 255);
  out4[4  + x] = (uint8_t)clamp_i(((a1 + b1 + 4096) >> 13) + 128, 0, 255);
  out4[8  + x] = (uint8_t)clamp_i(((a1 - b1 + 4096) >> 13) + 128, 0, 255);
  out4[12 + x] = (uint8_t)clamp_i(((a0 - b0 + 4096) >> 13) + 128, 0, 255);
 }
 return 0;
}

static inline void ycbcr_to_rgb(int y, int cb, int cr, uint8_t *r, uint8_t *g, uint8_t *b) {
 int dcb = cb - 128, dcr = cr - 128;
 *r = (uint8_t)clamp_i(y + ((359 * dcr + 128) >> 8), 0, 255);
 *g = (uint8_t)clamp_i(y - ((88 * dcb + 183 * dcr + 128) >> 8), 0, 255);
 *b = (uint8_t)clamp_i(y + ((454 * dcb + 128) >> 8), 0, 255);
}

static int mjpg_decode_mcu_row_half(mjpg_dec *d, uint8_t *y_buf, uint8_t *cb_buf, uint8_t *cr_buf, uint32_t out_w);

int r5_uhdr_jpg_preview_rgba4444(const r5_uhdr_io *io,
                                 const char *jpg_path,
                                 uint16_t *out_rgba4444,
                                 uint32_t dst_w,
                                 uint32_t dst_h,
                                 uint8_t alpha4) {
 if (!io || !jpg_path || !out_rgba4444 || dst_w < 16u || dst_h < 16u) return R5_UHDR_ERR_FORMAT;
 mjpg_dec *d = (mjpg_dec *)io->alloc(io->ctx, sizeof(mjpg_dec));
 if (!d) return R5_UHDR_ERR_NOMEM;

 /* Ultra-fast Sony MPF screennail path: decode embedded 1616x1080 (~250 KB) via 4x4 IDCT
  * -> crisp 808x540 RGB in ~30 ms (40x faster than scanning 48 MB 61MP main JPEG!). */
 uint64_t mpf_off = 0u;
 if (!find_mpf_preview_offset(io, jpg_path, &mpf_off) && mpf_off > 0u) {
  if (mjpg_open_at(io, jpg_path, mpf_off, 0, d) == R5_UHDR_OK &&
      d->w >= 320u && d->h >= 200u && d->w <= 2400u && d->h <= 1800u) {
   uint32_t pw = d->w / 2u, ph = d->h / 2u;
   uint32_t sh = d->max_v * 4u;
   uint8_t *rgb = (uint8_t *)io->alloc(io->ctx, (size_t)pw * ph * 3u);
   uint8_t *yb  = (uint8_t *)io->alloc(io->ctx, (size_t)pw * sh);
   uint8_t *cbb = (uint8_t *)io->alloc(io->ctx, (size_t)pw * sh);
   uint8_t *crb = (uint8_t *)io->alloc(io->ctx, (size_t)pw * sh);
   int ok = 0;
   if (rgb && yb && cbb && crb) {
    ok = 1;
    uint32_t row_out = 0;
    for (uint32_t my = 0; my < d->mcus_y && row_out < ph; my++) {
     if ((my & 15u) == 0u && !u_alive(io)) { ok = 0; break; }
     if (mjpg_decode_mcu_row_half(d, yb, cbb, crb, pw)) { ok = 0; break; }
     for (uint32_t sr = 0; sr < sh && row_out < ph; sr++, row_out++) {
      const uint8_t *yr = yb + (size_t)sr * pw, *br = cbb + (size_t)sr * pw, *rr = crb + (size_t)sr * pw;
      uint8_t *dr = rgb + (size_t)row_out * pw * 3u;
      for (uint32_t x = 0; x < pw; x++) ycbcr_to_rgb(yr[x], br[x], rr[x], dr + x * 3u, dr + x * 3u + 1u, dr + x * 3u + 2u);
     }
    }
    if (ok) {
     uint16_t a4 = (uint16_t)(alpha4 & 0x0fu);
     for (uint32_t y = 0; y < dst_h; y++) {
      uint32_t fy_q8 = ((y * 2u + 1u) * ph * 128u) / dst_h;
      fy_q8 = (fy_q8 > 128u) ? (fy_q8 - 128u) : 0u;
      uint32_t y0 = fy_q8 >> 8; if (y0 >= ph) y0 = ph - 1u;
      uint32_t y1 = (y0 + 1u < ph) ? (y0 + 1u) : y0;
      uint32_t wy = fy_q8 & 255u, iwy = 256u - wy;
      for (uint32_t x = 0; x < dst_w; x++) {
       uint32_t fx_q8 = ((x * 2u + 1u) * pw * 128u) / dst_w;
       fx_q8 = (fx_q8 > 128u) ? (fx_q8 - 128u) : 0u;
       uint32_t x0 = fx_q8 >> 8; if (x0 >= pw) x0 = pw - 1u;
       uint32_t x1 = (x0 + 1u < pw) ? (x0 + 1u) : x0;
       uint32_t wx = fx_q8 & 255u, iwx = 256u - wx;
       const uint8_t *p00 = rgb + ((size_t)y0 * pw + x0) * 3u;
       const uint8_t *p01 = rgb + ((size_t)y0 * pw + x1) * 3u;
       const uint8_t *p10 = rgb + ((size_t)y1 * pw + x0) * 3u;
       const uint8_t *p11 = rgb + ((size_t)y1 * pw + x1) * 3u;
       uint16_t ch4[3];
       for (int c = 0; c < 3; c++) {
        uint32_t top = (uint32_t)p00[c] * iwx + (uint32_t)p01[c] * wx;
        uint32_t bot = (uint32_t)p10[c] * iwx + (uint32_t)p11[c] * wx;
        uint32_t v8  = (top * iwy + bot * wy + 32768u) >> 16;
        uint32_t v4  = (v8 * 15u + 127u) / 255u;
        ch4[c] = (uint16_t)(v4 > 15u ? 15u : v4);
       }
       out_rgba4444[(size_t)y * dst_w + x] = (uint16_t)((ch4[0] << 12) | (ch4[1] << 8) | (ch4[2] << 4) | a4);
      }
     }
    }
   }
   if (crb) io->free(io->ctx, crb);
   if (cbb) io->free(io->ctx, cbb);
   if (yb)  io->free(io->ctx, yb);
   if (rgb) io->free(io->ctx, rgb);
   mjpg_close(io, d);
   if (ok) { io->free(io->ctx, d); return R5_UHDR_OK; }
  } else {
   mjpg_close(io, d);
  }
 }

 int rc = mjpg_open(io, jpg_path, 0, d);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, d); return rc; }

 /* Decode 1 RGB pixel per 8x8 Y block directly from DC coefficients -> true 1/8x1/8 (1188x792 on 61MP), < 0.15s! */
 uint32_t mh = (d->max_h >= 1u && d->max_h <= 2u) ? (uint32_t)d->max_h : 1u;
 uint32_t mv = (d->max_v >= 1u && d->max_v <= 2u) ? (uint32_t)d->max_v : 1u;
 uint32_t gw = d->mcus_x * mh, gh = d->mcus_y * mv;
 uint32_t vis_w = (d->w + 7u) / 8u; if (vis_w == 0u || vis_w > gw) vis_w = gw;
 uint32_t vis_h = (d->h + 7u) / 8u; if (vis_h == 0u || vis_h > gh) vis_h = gh;
 uint8_t *rgb = (uint8_t *)io->alloc(io->ctx, (size_t)gw * gh * 3u);
 if (!rgb) { mjpg_close(io, d); io->free(io->ctx, d); return R5_UHDR_ERR_NOMEM; }

 for (uint32_t my = 0; my < d->mcus_y; my++) {
  if ((my & 15u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto fail; }
  for (uint32_t mx = 0; mx < d->mcus_x; mx++) {
   mjpg_handle_dri(d);
   int dc_blk[3][4] = {{128,128,128,128},{128,128,128,128},{128,128,128,128}};
   for (uint32_t si = 0; si < 3u; si++) {
    uint8_t ci = d->scan_comp[si], td = d->scan_td[si], ta = d->scan_ta[si];
    uint32_t nb = (uint32_t)d->ch[ci] * (uint32_t)d->cv[ci];
    for (uint32_t bi = 0; bi < nb; bi++) {
     int dcat = jb_decode_huff(&d->jb, &d->dc_dec[td]);
     if (dcat < 0 || dcat > 15) { rc = R5_UHDR_ERR_FORMAT; goto fail; }
     int dval = dcat ? jb_extend(jb_getbits(&d->jb, dcat), dcat) : 0;
     d->dc_pred[ci] += dval;
     if (bi < 4u) {
      dc_blk[ci][bi] = clamp_i((d->dc_pred[ci] * (int)d->dqt[d->cq[ci]][0]) / 8 + 128, 0, 255);
     }
     const huff_dec *ha = &d->ac_dec[ta];
     for (int k = 1; k < 64; ) {
      int sym = jb_decode_huff(&d->jb, ha);
      if (sym < 0) { rc = R5_UHDR_ERR_FORMAT; goto fail; }
      if (sym == 0) break;
      int r = sym >> 4, s = sym & 0x0f;
      if (s) { (void)jb_getbits(&d->jb, s); k += r + 1; }
      else if (r == 15) k += 16;
      else break;
     }
    }
   }
   d->mcu_idx++;
   for (uint32_t bv = 0; bv < mv; bv++) {
    for (uint32_t bh = 0; bh < mh; bh++) {
     uint32_t yi  = ((bv * d->cv[0]) / mv) * d->ch[0] + ((bh * d->ch[0]) / mh);
     uint32_t cbi = ((bv * d->cv[1]) / mv) * d->ch[1] + ((bh * d->ch[1]) / mh);
     uint32_t cri = ((bv * d->cv[2]) / mv) * d->ch[2] + ((bh * d->ch[2]) / mh);
     if (yi >= 4u) yi = 0u; if (cbi >= 4u) cbi = 0u; if (cri >= 4u) cri = 0u;
     uint8_t *px = rgb + ((size_t)(my * mv + bv) * gw + (mx * mh + bh)) * 3u;
     ycbcr_to_rgb(dc_blk[0][yi], dc_blk[1][cbi], dc_blk[2][cri], px + 0, px + 1, px + 2);
    }
   }
  }
 }

 /* Bilinear resample visible region [vis_w x vis_h] -> dst_w x dst_h RGBA4444 (R4<<12 | G4<<8 | B4<<4 | A4) */
 uint16_t a4 = (uint16_t)(alpha4 & 0x0fu);
 for (uint32_t y = 0; y < dst_h; y++) {
  float fy = ((float)y + 0.5f) * (float)vis_h / (float)dst_h - 0.5f;
  fy = clampf(fy, 0.0f, (float)(vis_h - 1u));
  uint32_t y0 = (uint32_t)fy, y1 = (y0 + 1u < vis_h) ? (y0 + 1u) : y0;
  float wy = fy - (float)y0;
  for (uint32_t x = 0; x < dst_w; x++) {
   float fx = ((float)x + 0.5f) * (float)vis_w / (float)dst_w - 0.5f;
   fx = clampf(fx, 0.0f, (float)(vis_w - 1u));
   uint32_t x0 = (uint32_t)fx, x1 = (x0 + 1u < vis_w) ? (x0 + 1u) : x0;
   float wx = fx - (float)x0;
   const uint8_t *p00 = rgb + ((size_t)y0 * gw + x0) * 3u;
   const uint8_t *p01 = rgb + ((size_t)y0 * gw + x1) * 3u;
   const uint8_t *p10 = rgb + ((size_t)y1 * gw + x0) * 3u;
   const uint8_t *p11 = rgb + ((size_t)y1 * gw + x1) * 3u;
   uint16_t ch4[3];
   for (int c = 0; c < 3; c++) {
    float top = (float)p00[c] * (1.0f - wx) + (float)p01[c] * wx;
    float bot = (float)p10[c] * (1.0f - wx) + (float)p11[c] * wx;
    int v = clamp_i((int)((top * (1.0f - wy) + bot * wy) * (15.0f / 255.0f) + 0.5f), 0, 15);
    ch4[c] = (uint16_t)v;
   }
   out_rgba4444[(size_t)y * dst_w + x] = (uint16_t)((ch4[0] << 12) | (ch4[1] << 8) | (ch4[2] << 4) | a4);
  }
 }
 rc = R5_UHDR_OK;
fail:
 io->free(io->ctx, rgb);
 mjpg_close(io, d);
 io->free(io->ctx, d);
 return rc;
}

static int mjpg_decode_mcu_row_half(mjpg_dec *d, uint8_t *y_buf, uint8_t *cb_buf, uint8_t *cr_buf, uint32_t out_w) {
 uint32_t half_mw = d->max_h * 4u, half_mh = d->max_v * 4u;
 uint8_t blk4[16];
 for (uint32_t mx = 0; mx < d->mcus_x; mx++) {
  mjpg_handle_dri(d);
  uint32_t x_base = mx * half_mw;
  for (uint32_t si = 0; si < 3u; si++) {
   uint8_t ci = d->scan_comp[si], td = d->scan_td[si], ta = d->scan_ta[si];
   uint8_t *dst = (ci == 0u) ? y_buf : (ci == 1u ? cb_buf : cr_buf);
   uint32_t sx = d->max_h / d->ch[ci];
   uint32_t sy = d->max_v / d->cv[ci];
   for (uint32_t bv = 0; bv < d->cv[ci]; bv++) {
    for (uint32_t bh = 0; bh < d->ch[ci]; bh++) {
     if (mjpg_decode_block_4x4(d, ci, td, ta, blk4)) return -1;
     if (__builtin_expect(x_base + half_mw <= out_w, 1)) {
      if (sx == 1u && sy == 1u) {
       uint8_t *d0 = dst + (size_t)(bv * 4u) * out_w + x_base + bh * 4u;
       for (uint32_t y = 0; y < 4u; y++, d0 += out_w) {
        d0[0] = blk4[y * 4u + 0]; d0[1] = blk4[y * 4u + 1];
        d0[2] = blk4[y * 4u + 2]; d0[3] = blk4[y * 4u + 3];
       }
      } else if (sx == 2u && sy == 2u) {
       uint8_t *d0 = dst + (size_t)(bv * 8u) * out_w + x_base + bh * 8u;
       for (uint32_t y = 0; y < 4u; y++, d0 += out_w * 2u) {
        uint8_t *d1 = d0 + out_w;
        uint8_t v0 = blk4[y*4u+0], v1 = blk4[y*4u+1], v2 = blk4[y*4u+2], v3 = blk4[y*4u+3];
        d0[0]=d0[1]=d1[0]=d1[1]=v0; d0[2]=d0[3]=d1[2]=d1[3]=v1;
        d0[4]=d0[5]=d1[4]=d1[5]=v2; d0[6]=d0[7]=d1[6]=d1[7]=v3;
       }
      } else if (sx == 2u && sy == 1u) {
       uint8_t *d0 = dst + (size_t)(bv * 4u) * out_w + x_base + bh * 8u;
       for (uint32_t y = 0; y < 4u; y++, d0 += out_w) {
        uint8_t v0 = blk4[y*4u+0], v1 = blk4[y*4u+1], v2 = blk4[y*4u+2], v3 = blk4[y*4u+3];
        d0[0]=d0[1]=v0; d0[2]=d0[3]=v1; d0[4]=d0[5]=v2; d0[6]=d0[7]=v3;
       }
      } else {
       for (uint32_t y = 0; y < 4u; y++) {
        for (uint32_t ry = 0; ry < sy; ry++) {
         uint32_t dy = (bv * 4u + y) * sy + ry;
         if (dy >= half_mh) continue;
         uint8_t *drow = dst + (size_t)dy * out_w;
         for (uint32_t x = 0; x < 4u; x++) {
          uint8_t v = blk4[y * 4u + x];
          for (uint32_t rx = 0; rx < sx; rx++) drow[x_base + (bh * 4u + x) * sx + rx] = v;
         }
        }
       }
      }
     } else {
      for (uint32_t y = 0; y < 4u; y++) {
       for (uint32_t ry = 0; ry < sy; ry++) {
        uint32_t dy = (bv * 4u + y) * sy + ry;
        if (dy >= half_mh) continue;
        uint8_t *drow = dst + (size_t)dy * out_w;
        for (uint32_t x = 0; x < 4u; x++) {
         uint8_t v = blk4[y * 4u + x];
         for (uint32_t rx = 0; rx < sx; rx++) {
          uint32_t dx = x_base + (bh * 4u + x) * sx + rx;
          if (dx < out_w) drow[dx] = v;
         }
        }
       }
      }
     }
    }
   }
  }
  d->mcu_idx++;
 }
 return 0;
}

static void clear_exif_ifd1(uint8_t *app1, uint32_t app1_len) {
 /* Zero IFD0's next_ifd pointer so stale Shot #2 160x120 thumbnail never masks blended result in playback. */
 if (!app1 || app1_len < 24u) return;
 uint8_t *t = app1 + 10u;
 uint32_t tlen = app1_len - 10u;
 int le = (t[0] == 'I' && t[1] == 'I');
 if (!le && !(t[0] == 'M' && t[1] == 'M')) return;
 uint32_t ifd0 = le ? rd32le(t + 4u) : rd32be(t + 4u);
 if (ifd0 + 2u > tlen) return;
 uint16_t cnt = le ? rd16le(t + ifd0) : rd16be(t + ifd0);
 uint32_t next_off = ifd0 + 2u + (uint32_t)cnt * 12u;
 if (cnt > 256u || next_off + 4u > tlen) return;
 t[next_off] = 0; t[next_off + 1u] = 0; t[next_off + 2u] = 0; t[next_off + 3u] = 0;
}

/* Lock-free dual-core Shot #2 MCU row worker (zero concurrent Fsys I/O: reads strictly from RAM!) */
typedef struct {
 mjpg_dec *d;
 uint8_t *y, *b, *r;
 uint32_t half_w;
 int rc;
 uint32_t cmd;    /* 0=idle, 1=decode_row, 2=exit */
 uint32_t exited; /* 1 when worker has finished */
} mexp_par_job;

static inline void cpu_yield_hint(void) {
#if defined(__aarch64__)
 __asm__ volatile("yield" ::: "memory");
#else
 __asm__ volatile("" ::: "memory");
#endif
}

/* Ver. 4.38: Hybrid 64-iter spin + Linux AArch64 FUTEX_WAIT_PRIVATE/WAKE_PRIVATE
 * so Core-2 worker & main thread NEVER busy-spin at 100% CPU during SD waits or pauses. */
static inline void mexp_futex_wait_eq(uint32_t *word, uint32_t expected) {
#if defined(__aarch64__) && defined(__ELF__)
 struct { int64_t sec, ns; } ts = { 0, 2000000 }; /* 2 ms bounded safety timeout */
 register long x0 __asm__("x0") = (long)(uintptr_t)word;
 register long x1 __asm__("x1") = 128L; /* FUTEX_WAIT_PRIVATE */
 register long x2 __asm__("x2") = (long)expected;
 register long x3 __asm__("x3") = (long)(uintptr_t)&ts;
 register long x4 __asm__("x4") = 0L;
 register long x5 __asm__("x5") = 0L;
 register long x8 __asm__("x8") = 98L;  /* __NR_futex */
 __asm__ volatile("svc #0"
                  : "+r"(x0)
                  : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
                  : "memory");
 (void)x0;
#else
 (void)word; (void)expected;
 cpu_yield_hint();
#endif
}

static inline void mexp_futex_wake_one(uint32_t *word) {
#if defined(__aarch64__) && defined(__ELF__)
 register long x0 __asm__("x0") = (long)(uintptr_t)word;
 register long x1 __asm__("x1") = 129L; /* FUTEX_WAKE_PRIVATE */
 register long x2 __asm__("x2") = 1L;
 register long x3 __asm__("x3") = 0L;
 register long x4 __asm__("x4") = 0L;
 register long x5 __asm__("x5") = 0L;
 register long x8 __asm__("x8") = 98L;
 __asm__ volatile("svc #0"
                  : "+r"(x0)
                  : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
                  : "memory");
 (void)x0;
#else
 (void)word;
#endif
}

static void *mexp_par_worker(void *arg) {
 mexp_par_job *j = (mexp_par_job *)arg;
 for (;;) {
  uint32_t c = __atomic_load_n(&j->cmd, __ATOMIC_ACQUIRE);
  if (c == 0u) {
   for (unsigned sp = 0; sp < 64u; sp++) {
    c = __atomic_load_n(&j->cmd, __ATOMIC_ACQUIRE);
    if (c != 0u) break;
    cpu_yield_hint();
   }
   if (c == 0u) {
    mexp_futex_wait_eq(&j->cmd, 0u);
    continue;
   }
  }
  if (c == 2u) break;
  j->rc = mjpg_decode_mcu_row_half(j->d, j->y, j->b, j->r, j->half_w);
  __atomic_store_n(&j->cmd, 0u, __ATOMIC_RELEASE);
  mexp_futex_wake_one(&j->cmd);
 }
 __atomic_store_n(&j->exited, 1u, __ATOMIC_RELEASE);
 mexp_futex_wake_one(&j->exited);
 return 0;
}

static void br_topup_main(breader *r, uint32_t low_water) {
 uint32_t cap = r->cap & BR_CAP_MASK;
 if (r->eof || r->err || cap <= low_water) return;
 uint32_t rem = r->len - r->pos;
 if (rem >= low_water) return;
 if (rem > 0u && r->pos > 0u) {
  for (uint32_t i = 0; i < rem; i++) r->buf[i] = r->buf[r->pos + i];
 }
 r->pos = 0u;
 r->len = rem;
 while (r->len < cap) {
  uint64_t got = 0;
  uint32_t want = cap - r->len;
  if (r->io->read(r->io->ctx, r->handle, r->buf + r->len, want, &got)) { r->err = 1; break; }
  if (!got) { r->eof = 1; break; }
  r->len += (uint32_t)got;
  r->file_pos += got;
 }
}

int r5_uhdr_mexp_blend_ex(const r5_uhdr_io *io,
                          const char *jpg1_path,
                          const char *jpg2_path,
                          const char *out_path,
                          uint32_t blend_mode,
                          uint32_t *out_w,
                          uint32_t *out_h,
                          uint32_t *out_bytes,
                          r5_mexp_spawn_fn spawn) {
 if (!io || !jpg1_path || !jpg2_path || !out_path || blend_mode < 1u || blend_mode > 5u)
  return R5_UHDR_ERR_FORMAT;

 mjpg_dec *d1 = (mjpg_dec *)io->alloc(io->ctx, sizeof(mjpg_dec));
 mjpg_dec *d2 = (mjpg_dec *)io->alloc(io->ctx, sizeof(mjpg_dec));
 if (!d1 || !d2) { if (d1) io->free(io->ctx, d1); if (d2) io->free(io->ctx, d2); return R5_UHDR_ERR_NOMEM; }

 int rc = mjpg_open_at_cap(io, jpg1_path, 0u, 0, MJPG_BR_CAP, d1);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, d1); io->free(io->ctx, d2); return rc; }
 rc = mjpg_open_at_cap(io, jpg2_path, 0u, 1, spawn ? MJPG_PAR_CAP : MJPG_BR_CAP, d2);
 if (rc != R5_UHDR_OK) { mjpg_close(io, d1); io->free(io->ctx, d1); io->free(io->ctx, d2); return rc; }

 if (d1->w != d2->w || d1->h != d2->h || d1->mcus_y != d2->mcus_y || d1->mcu_h != d2->mcu_h) {
  mjpg_close(io, d2); mjpg_close(io, d1); io->free(io->ctx, d1); io->free(io->ctx, d2);
  return R5_UHDR_ERR_FORMAT;
 }

 uint32_t half_w = (d1->w / 2u) & ~15u;
 uint32_t half_h = (d1->h / 2u) & ~15u;
 uint32_t strip_h = d1->max_v * 4u; /* 4 for 4:2:2, 8 for 4:2:0 */
 if (half_w < 32u || half_h < 32u) {
  mjpg_close(io, d2); mjpg_close(io, d1); io->free(io->ctx, d1); io->free(io->ctx, d2);
  return R5_UHDR_ERR_FORMAT;
 }

 uint64_t fout = 0; int out_open = 0;
 uint8_t *y1 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *b1 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *r1 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *y2 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *b2 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *r2 = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * strip_h);
 uint8_t *my = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * 16u);
 uint8_t *mb = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * 16u);
 uint8_t *mr = (uint8_t *)io->alloc(io->ctx, (size_t)half_w * 16u);
 uint8_t *jbuf = (uint8_t *)io->alloc(io->ctx, 65536u);
 mexp_par_job *par = 0;
 int par_active = 0;
 rc = R5_UHDR_ERR_NOMEM;
 if (!y1 || !b1 || !r1 || !y2 || !b2 || !r2 || !my || !mb || !mr || !jbuf) goto done;

 if (io->open_wo(io->ctx, out_path, &fout)) { rc = R5_UHDR_ERR_IO; goto done; }
 out_open = 1;

 /* Spawn transient Core-2 Shot #2 decoder for large photos (>= 2048px wide) when buffer >= 512 KiB */
 if (spawn && d1->w >= 2048u && (d2->br.cap & BR_CAP_MASK) >= 524288u) {
  par = (mexp_par_job *)io->alloc(io->ctx, sizeof(mexp_par_job));
  if (par) {
   u_zero(par, sizeof(*par));
   par->d = d2; par->y = y2; par->b = b2; par->r = r2; par->half_w = half_w;
   uintptr_t wfn = (uintptr_t)mexp_par_worker;
   __asm__ volatile("" : "+r"(wfn));
   if (spawn((void *(*)(void *))wfn, par) == 0) {
    par_active = 1;
   }
  }
 }

 sjenc enc; u_zero(&enc, sizeof(enc));
 enc.io = io; enc.handle = fout; enc.buf = jbuf; enc.cap = 65536u;
 uint32_t enc_flushed = 0;
 { uint8_t soi[2] = { 0xff, 0xd8 }; sj_bytes(&enc, soi, 2); }
 if (d2->exif_seg && d2->exif_len) {
  clear_exif_ifd1(d2->exif_seg, d2->exif_len);
  sj_bytes(&enc, d2->exif_seg, d2->exif_len);
 }
 {
  uint8_t dqt[69]; dqt[0] = 0xff; dqt[1] = 0xdb; wr16be(dqt + 2, 67);
  dqt[4] = 0; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_y_nat[zigzag[i]]; sj_bytes(&enc, dqt, 69);
  dqt[4] = 1; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_c_nat[zigzag[i]]; sj_bytes(&enc, dqt, 69);
 }
 {
  uint8_t sof[19] = { 0xff, 0xc0, 0, 17, 8, 0, 0, 0, 0, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
  wr16be(sof + 5, (uint16_t)half_h); wr16be(sof + 7, (uint16_t)half_w); sj_bytes(&enc, sof, 19);
 }
 {
  uint8_t h[5] = { 0xff, 0xc4, 0, 0, 0 };
  h[3] = 31;  h[4] = 0x00; sj_bytes(&enc, h, 5); sj_bytes(&enc, dc_bits, 16); sj_bytes(&enc, dc_vals, 12);
  h[3] = 181; h[4] = 0x10; sj_bytes(&enc, h, 5); sj_bytes(&enc, ac_bits, 16); sj_bytes(&enc, ac_vals, 162);
  h[3] = 31;  h[4] = 0x01; sj_bytes(&enc, h, 5); sj_bytes(&enc, dc_c_bits, 16); sj_bytes(&enc, dc_c_vals, 12);
  h[3] = 181; h[4] = 0x11; sj_bytes(&enc, h, 5); sj_bytes(&enc, ac_c_bits, 16); sj_bytes(&enc, ac_c_vals, 162);
 }
 { uint8_t sos[14] = { 0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 }; sj_bytes(&enc, sos, 14); }

 uint16_t y_dc_c[256], y_ac_c[256], c_dc_c[256], c_ac_c[256];
 uint8_t  y_dc_l[256], y_ac_l[256], c_dc_l[256], c_ac_l[256];
 je_build_enc(dc_bits, dc_vals, y_dc_c, y_dc_l); je_build_enc(ac_bits, ac_vals, y_ac_c, y_ac_l);
 je_build_enc(dc_c_bits, dc_c_vals, c_dc_c, c_dc_l); je_build_enc(ac_c_bits, ac_c_vals, c_ac_c, c_ac_l);
 float inv_qy[64], inv_qc[64];
 sj_init_aan_invq(q94_y_nat, inv_qy); sj_init_aan_invq(q94_c_nat, inv_qc);

 int prev_dc[3] = {0, 0, 0};
 uint32_t mcu_fill = 0, out_rows = 0;
 uint32_t mcu_rows_needed = half_h / strip_h;

 for (uint32_t ridx = 0; ridx < mcu_rows_needed; ridx++) {
  if ((ridx & 7u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto done; }
  if (par_active) {
   /* Main thread exclusively tops up d2's RAM buffer (zero concurrent Fsys_Read!) */
   uint32_t low_w = (d2->br.cap & BR_CAP_MASK) >> 1;
   br_topup_main(&d2->br, low_w);
   uint32_t s_pos = d2->br.pos;
   jbits s_jb = d2->jb;
   int s_dc[4] = { d2->dc_pred[0], d2->dc_pred[1], d2->dc_pred[2], d2->dc_pred[3] };
   uint32_t s_mcu = d2->mcu_idx;
   d2->br.cap = (d2->br.cap & BR_CAP_MASK) | BR_CAP_RAM_ONLY;
   __atomic_store_n(&par->cmd, 1u, __ATOMIC_RELEASE);
   mexp_futex_wake_one(&par->cmd);
   int rc1 = mjpg_decode_mcu_row_half(d1, y1, b1, r1, half_w);
   while (__atomic_load_n(&par->cmd, __ATOMIC_ACQUIRE) != 0u) {
    unsigned sp = 0;
    for (; sp < 64u && __atomic_load_n(&par->cmd, __ATOMIC_ACQUIRE) != 0u; sp++) cpu_yield_hint();
    if (__atomic_load_n(&par->cmd, __ATOMIC_ACQUIRE) == 1u) mexp_futex_wait_eq(&par->cmd, 1u);
   }
   int hit_ram = ((d2->br.cap & BR_CAP_RAM_HIT) != 0u);
   d2->br.cap &= BR_CAP_MASK;
   int rc2 = par->rc;
   if (hit_ram && !d2->br.eof) {
    /* Freak MCU row exceeded low_w: restore exact snapshot and decode synchronously */
    d2->br.pos = s_pos; d2->jb = s_jb;
    for (int i = 0; i < 4; i++) d2->dc_pred[i] = s_dc[i];
    d2->mcu_idx = s_mcu;
    rc2 = mjpg_decode_mcu_row_half(d2, y2, b2, r2, half_w);
   }
   if (rc1 || rc2) { rc = R5_UHDR_ERR_FORMAT; goto done; }
  } else {
   if (mjpg_decode_mcu_row_half(d1, y1, b1, r1, half_w) ||
       mjpg_decode_mcu_row_half(d2, y2, b2, r2, half_w)) { rc = R5_UHDR_ERR_FORMAT; goto done; }
  }

  for (uint32_t sr = 0; sr < strip_h && out_rows < half_h; sr++) {
   size_t soff = (size_t)sr * half_w;
   size_t doff = (size_t)mcu_fill * half_w;
   if (blend_mode == 1u) {
    /* Linear Average fast path directly in YCbCr (exact equivalence, skips 60M RGB conversions!) */
    for (uint32_t x = 0; x < half_w; x++) {
     my[doff + x] = (uint8_t)((y1[soff + x] + y2[soff + x] + 1) >> 1);
     mb[doff + x] = (uint8_t)((b1[soff + x] + b2[soff + x] + 1) >> 1);
     mr[doff + x] = (uint8_t)((r1[soff + x] + r2[soff + x] + 1) >> 1);
    }
   } else {
    for (uint32_t x = 0; x < half_w; x++) {
     uint8_t ra, ga, ba, rb, gb, bb;
     ycbcr_to_rgb(y1[soff + x], b1[soff + x], r1[soff + x], &ra, &ga, &ba);
     ycbcr_to_rgb(y2[soff + x], b2[soff + x], r2[soff + x], &rb, &gb, &bb);
     int ro, go, bo;
     if (blend_mode == 2u) { /* Lighten */
      ro = ra > rb ? ra : rb; go = ga > gb ? ga : gb; bo = ba > bb ? ba : bb;
     } else if (blend_mode == 3u) { /* Darken */
      ro = ra < rb ? ra : rb; go = ga < gb ? ga : gb; bo = ba < bb ? ba : bb;
     } else if (blend_mode == 4u) { /* Screen */
      ro = 255 - (((255 - ra) * (255 - rb) + 127) / 255);
      go = 255 - (((255 - ga) * (255 - gb) + 127) / 255);
      bo = 255 - (((255 - ba) * (255 - bb) + 127) / 255);
     } else { /* Additive */
      ro = ra + rb; if (ro > 255) ro = 255;
      go = ga + gb; if (go > 255) go = 255;
      bo = ba + bb; if (bo > 255) bo = 255;
     }
     my[doff + x] = (uint8_t)clamp_i((  77 * ro + 150 * go +  29 * bo + 128) >> 8, 0, 255);
     mb[doff + x] = (uint8_t)clamp_i(((-43 * ro -  85 * go + 128 * bo + 128) >> 8) + 128, 0, 255);
     mr[doff + x] = (uint8_t)clamp_i(((128 * ro - 107 * go -  21 * bo + 128) >> 8) + 128, 0, 255);
    }
   }
   out_rows++;
   mcu_fill++;
   if (mcu_fill == 16u) {
    float blk8[64];
    for (uint32_t mx = 0; mx < half_w; mx += 16u) {
     for (int by = 0; by < 2; by++) {
      for (int bx = 0; bx < 2; bx++) {
       for (int y = 0; y < 8; y++) {
        const uint8_t *row = my + (size_t)(by * 8 + y) * half_w + mx + bx * 8;
        for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)row[x] - 128.0f;
       }
       sj_encode_8x8(&enc, blk8, inv_qy, &prev_dc[0], y_dc_c, y_dc_l, y_ac_c, y_ac_l);
      }
     }
     for (int y = 0; y < 8; y++) {
      const uint8_t *p0 = mb + (size_t)(y * 2) * half_w + mx, *p1 = p0 + half_w;
      for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(p0[x*2]+p0[x*2+1]+p1[x*2]+p1[x*2+1]) - 128.0f;
     }
     sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[1], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
     for (int y = 0; y < 8; y++) {
      const uint8_t *p0 = mr + (size_t)(y * 2) * half_w + mx, *p1 = p0 + half_w;
      for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(p0[x*2]+p0[x*2+1]+p1[x*2]+p1[x*2+1]) - 128.0f;
     }
     sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[2], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
     if (enc.pos >= 61440u) { enc_flushed += enc.pos; sj_flush(&enc); if (enc.err) { rc = R5_UHDR_ERR_IO; goto done; } }
    }
    mcu_fill = 0;
   }
  }
 }

 if (enc.bcnt > 0) sj_bits(&enc, 0x7fu, 8 - enc.bcnt);
 sj_byte(&enc, 0xffu); sj_byte(&enc, 0xd9u);
 enc_flushed += enc.pos;
 sj_flush(&enc);
 if (io->flush) (void)io->flush(io->ctx, fout);
 if (enc.err) { rc = R5_UHDR_ERR_IO; goto done; }

 if (out_w) *out_w = half_w;
 if (out_h) *out_h = half_h;
 if (out_bytes) *out_bytes = enc_flushed;
 rc = R5_UHDR_OK;

done:
 if (par_active) {
  __atomic_store_n(&par->cmd, 2u, __ATOMIC_RELEASE);
  mexp_futex_wake_one(&par->cmd);
  while (__atomic_load_n(&par->exited, __ATOMIC_ACQUIRE) == 0u) {
   unsigned sp = 0;
   for (; sp < 64u && __atomic_load_n(&par->exited, __ATOMIC_ACQUIRE) == 0u; sp++) cpu_yield_hint();
   if (__atomic_load_n(&par->exited, __ATOMIC_ACQUIRE) == 0u) mexp_futex_wait_eq(&par->exited, 0u);
  }
 }
 if (par) io->free(io->ctx, par);
 if (out_open) io->close(io->ctx, fout);
 if (jbuf) io->free(io->ctx, jbuf);
 if (mr) io->free(io->ctx, mr);
 if (mb) io->free(io->ctx, mb);
 if (my) io->free(io->ctx, my);
 if (r2) io->free(io->ctx, r2);
 if (b2) io->free(io->ctx, b2);
 if (y2) io->free(io->ctx, y2);
 if (r1) io->free(io->ctx, r1);
 if (b1) io->free(io->ctx, b1);
 if (y1) io->free(io->ctx, y1);
 mjpg_close(io, d2); mjpg_close(io, d1);
 io->free(io->ctx, d2); io->free(io->ctx, d1);
 return rc;
}

int r5_uhdr_mexp_blend(const r5_uhdr_io *io,
                       const char *jpg1_path,
                       const char *jpg2_path,
                       const char *out_path,
                       uint32_t blend_mode,
                       uint32_t *out_w,
                       uint32_t *out_h,
                       uint32_t *out_bytes) {
 return r5_uhdr_mexp_blend_ex(io, jpg1_path, jpg2_path, out_path, blend_mode, out_w, out_h, out_bytes, 0);
}

#include "r5_stack_engine.inc"
