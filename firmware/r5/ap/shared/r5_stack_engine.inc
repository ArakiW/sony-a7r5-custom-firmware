/* ============================================================================
 * Ver. 4.50 Computational Stacking Engines (Freestanding Pure-C11, -O2 NEON):
 *  1. Fast Sony MakerNote 0x202f (PixelShiftInfo) & 0xb04a (SequenceNumber) readers
 *  2. Auto Focus Stacking (r5_fstack_process):
 *     - Thumbnail Sobel-NCC focus-breathing alignment (scale + dx + dy, warm-started)
 *     - 48-byte JPEG stream-checkpoint O(1)-RAM strip-streaming (1 FD, <= 26 MiB)
 *     - True 3-level Burt-Adelson Laplacian Pyramid focus fusion (SML^4)
 *  3. Auto 4-Shot (61MP) / 16-Shot (240.8MP 19008x12672) Pixel Shift (r5_pxshift_process):
 *     - Exact Sony ILCE-7RM5 make_arq sub-pixel coordinate mapping
 *     - Resumable per-tile single-pass LJ92 + Uncompressed + ARW2 streaming (<= 10 MiB)
 *     - Built-in per-pixel G1/G2 & cross-group motion-ghost fallback to Frame 0
 *     - Simultaneous 240MP + 61MP supersampled Q94 4:2:0 JPEG emission
 * ============================================================================ */
#include "r5_stack_engine.h"

/* ---------------- Endian-Aware TIFF / Sony MakerNote Readers ---------------- */
static uint16_t t_rd16(const uint8_t *p, int le) {
 return le ? rd16le(p) : rd16be(p);
}
static uint32_t t_rd32(const uint8_t *p, int le) {
 return le ? rd32le(p) : rd32be(p);
}

static void parse_sony_makernote_io(const r5_uhdr_io *io, uint64_t h,
                                    uint64_t tiff_base, uint32_t mn_off, int le,
                                    uint32_t *group_id, uint8_t *shot_num,
                                    uint8_t *total_shots, uint16_t *seq_num) {
 uint8_t hdr[12];
 if (io_read_at(io, h, tiff_base + mn_off, hdr, 12)) return;
 uint32_t ifd_off = mn_off;
 if (u_eq(hdr, "SONY DSC ", 9u)) ifd_off += 12u;
 uint8_t cb[2];
 if (io_read_at(io, h, tiff_base + ifd_off, cb, 2)) return;
 uint16_t cnt = t_rd16(cb, le);
 if (cnt == 0u || cnt > 256u) return;
 uint8_t ent[12];
 for (uint16_t i = 0; i < cnt; i++) {
  if (io_read_at(io, h, tiff_base + ifd_off + 2u + (uint64_t)i * 12u, ent, 12)) return;
  uint16_t tag = t_rd16(ent, le);
  uint32_t n   = t_rd32(ent + 4, le);
  uint32_t val = t_rd32(ent + 8, le);
  if (tag == 0x202fu && n >= 6u) {
   uint8_t ps[6];
   if (!io_read_at(io, h, tiff_base + val, ps, 6)) {
    if (group_id)    *group_id    = t_rd32(ps, le);
    if (shot_num)    *shot_num    = ps[4];
    if (total_shots) *total_shots = ps[5];
   }
  } else if (tag == 0xb04au && n >= 1u) {
   if (seq_num) *seq_num = t_rd16(ent + 8, le);
  }
 }
}

int r5_arw_read_pixelshift_info(const r5_uhdr_io *io,
                                const char *arw_path,
                                r5_pxshift_meta *out) {
 if (!io || !arw_path || !out) return R5_UHDR_ERR_FORMAT;
 u_zero(out, sizeof(*out));
 out->orientation = 1u;

 uint64_t h = 0;
 if (io->open_ro(io->ctx, arw_path, &h)) return R5_UHDR_ERR_IO;

 uint8_t thdr[8];
 if (io_read_at(io, h, 0u, thdr, 8)) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }
 int le = (thdr[0] == 'I' && thdr[1] == 'I');
 if (!le && !(thdr[0] == 'M' && thdr[1] == 'M')) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }
 if (t_rd16(thdr + 2, le) != 42u) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }

 uint32_t ifd0 = t_rd32(thdr + 4, le);
 uint8_t cb[2];
 if (io_read_at(io, h, ifd0, cb, 2)) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }
 uint16_t cnt = t_rd16(cb, le);
 if (cnt > 256u) { io->close(io->ctx, h); return R5_UHDR_ERR_FORMAT; }

 uint32_t exif_off = 0, subifd_off = 0;
 uint8_t ent[12];
 for (uint16_t i = 0; i < cnt; i++) {
  if (io_read_at(io, h, (uint64_t)ifd0 + 2u + (uint64_t)i * 12u, ent, 12)) break;
  uint16_t tag = t_rd16(ent, le);
  uint32_t val = t_rd32(ent + 8, le);
  if (tag == 0x0112u) out->orientation = t_rd16(ent + 8, le);
  else if (tag == 0x8769u) exif_off = val;
  else if (tag == 0x014au) subifd_off = val;
 }

 if (subifd_off && le) {
  arw_info ai; u_zero(&ai, sizeof(ai));
  if (!arw_parse_ifd(io, h, subifd_off, &ai, 0)) {
   out->raw_w = ai.raw_w; out->raw_h = ai.raw_h; out->compression = ai.compression;
  }
 }

 if (exif_off) {
  if (!io_read_at(io, h, exif_off, cb, 2)) {
   uint16_t ecnt = t_rd16(cb, le);
   if (ecnt <= 256u) {
    for (uint16_t i = 0; i < ecnt; i++) {
     if (io_read_at(io, h, (uint64_t)exif_off + 2u + (uint64_t)i * 12u, ent, 12)) break;
     if (t_rd16(ent, le) == 0x927cu) {
      uint32_t mn_off = t_rd32(ent + 8, le);
      parse_sony_makernote_io(io, h, 0u, mn_off, le,
                              &out->group_id, &out->shot_num, &out->total_shots, &out->seq_num);
      break;
     }
    }
   }
  }
 }

 io->close(io->ctx, h);
 return R5_UHDR_OK;
}

static void parse_sony_makernote_mem(const uint8_t *tiff, uint32_t tlen,
                                     uint32_t mn_off, int le,
                                     uint8_t *is_ps, uint16_t *seq_num) {
 if (mn_off + 14u > tlen) return;
 uint32_t ifd_off = mn_off;
 if (u_eq(tiff + mn_off, "SONY DSC ", 9u)) ifd_off += 12u;
 if (ifd_off + 2u > tlen) return;
 uint16_t cnt = t_rd16(tiff + ifd_off, le);
 if (cnt == 0u || cnt > 256u || ifd_off + 2u + (uint32_t)cnt * 12u > tlen) return;
 for (uint16_t i = 0; i < cnt; i++) {
  const uint8_t *ent = tiff + ifd_off + 2u + (uint32_t)i * 12u;
  uint16_t tag = t_rd16(ent, le);
  uint32_t n   = t_rd32(ent + 4, le);
  uint32_t val = t_rd32(ent + 8, le);
  if (tag == 0x202fu && n >= 6u && val + 6u <= tlen) {
   uint32_t gid = t_rd32(tiff + val, le);
   if (gid != 0u && is_ps) *is_ps = 1u;
  } else if (tag == 0xb04au && n >= 1u) {
   if (seq_num) *seq_num = t_rd16(ent + 8, le);
  }
 }
}

int r5_jpg_read_stack_meta(const r5_uhdr_io *io,
                           const char *jpg_path,
                           r5_jpg_stack_meta *out) {
 if (!io || !jpg_path || !out) return R5_UHDR_ERR_FORMAT;
 u_zero(out, sizeof(*out));
 out->orientation = 1u;

 uint64_t h = 0;
 if (io->open_ro(io->ctx, jpg_path, &h)) return R5_UHDR_ERR_IO;
 uint8_t *rbuf = (uint8_t *)io->alloc(io->ctx, BR_CAP);
 uint8_t *seg  = (uint8_t *)io->alloc(io->ctx, 65540u);
 if (!rbuf || !seg) {
  if (seg) io->free(io->ctx, seg);
  if (rbuf) io->free(io->ctx, rbuf);
  io->close(io->ctx, h);
  return R5_UHDR_ERR_NOMEM;
 }

 breader br = { io, h, rbuf, 0, 0, 0, 0, 0, 0 };
 int rc = R5_UHDR_ERR_FORMAT;
 uint8_t soi[2];
 if (br_read_exact(&br, soi, 2) || soi[0] != 0xffu || soi[1] != 0xd8u) goto done;

 int got_sof = 0;
 for (;;) {
  int c = br_getc(&br);
  if (c < 0) break;
  while (c != 0xff) { c = br_getc(&br); if (c < 0) goto done; }
  do { c = br_getc(&br); } while (c == 0xff);
  if (c < 0 || c == 0xd9 || c == 0xda) break;
  uint8_t m = (uint8_t)c;
  uint8_t lb[2];
  if (br_read_exact(&br, lb, 2)) break;
  uint32_t slen = rd16be(lb);
  if (slen < 2u) break;
  uint32_t pay = slen - 2u;

  if (m == 0xc0 && pay >= 6u && pay <= 65535u) {
   if (br_read_exact(&br, seg, pay)) break;
   out->height = rd16be(seg + 1);
   out->width  = rd16be(seg + 3);
   got_sof = 1;
   break;
  } else if (m == 0xe1 && pay >= 14u && pay <= 65535u) {
   if (br_read_exact(&br, seg, pay)) break;
   if (u_eq(seg, "Exif\0\0", 6u)) {
    const uint8_t *tiff = seg + 6u;
    uint32_t tlen = pay - 6u;
    if (tlen >= 8u) {
     int le = (tiff[0] == 'I' && tiff[1] == 'I');
     if ((le || (tiff[0] == 'M' && tiff[1] == 'M')) && t_rd16(tiff + 2, le) == 42u) {
      uint32_t ifd0 = t_rd32(tiff + 4, le);
      if (ifd0 + 2u <= tlen) {
       uint16_t cnt = t_rd16(tiff + ifd0, le);
       uint32_t exif_off = 0;
       if (cnt <= 256u && ifd0 + 2u + (uint32_t)cnt * 12u <= tlen) {
        for (uint16_t i = 0; i < cnt; i++) {
         const uint8_t *e = tiff + ifd0 + 2u + (uint32_t)i * 12u;
         uint16_t tag = t_rd16(e, le);
         if (tag == 0x0112u) out->orientation = (uint8_t)t_rd16(e + 8, le);
         else if (tag == 0x8769u) exif_off = t_rd32(e + 8, le);
        }
       }
       if (exif_off && exif_off + 2u <= tlen) {
        uint16_t ecnt = t_rd16(tiff + exif_off, le);
        if (ecnt <= 256u && exif_off + 2u + (uint32_t)ecnt * 12u <= tlen) {
         for (uint16_t i = 0; i < ecnt; i++) {
          const uint8_t *e = tiff + exif_off + 2u + (uint32_t)i * 12u;
          if (t_rd16(e, le) == 0x927cu) {
           parse_sony_makernote_mem(tiff, tlen, t_rd32(e + 8, le), le,
                                    &out->is_pixelshift, &out->seq_num);
           break;
          }
         }
        }
       }
      }
     }
    }
   }
  } else {
   if (br_skip(&br, pay)) break;
  }
 }
 if (got_sof && out->width >= 64u && out->height >= 64u) rc = R5_UHDR_OK;

done:
 io->free(io->ctx, seg);
 io->free(io->ctx, rbuf);
 io->close(io->ctx, h);
 return rc;
}

/* ============================================================================
 * PART 1: Standalone In-Camera Auto Focus Stacking (r5_fstack_process)
 * ============================================================================ */

/* 48-byte resumable JPEG scan checkpoint for O(1)-RAM strip-streaming */
typedef struct {
 uint64_t file_pos;
 uint64_t bbuf;
 int      bcnt;
 int      hit_marker;
 int      dc_pred[3];
 uint32_t mcu_idx;
 uint32_t cur_my;
 uint8_t  valid;
} mjpg_ckpt;

static void mjpg_save_ckpt(const mjpg_dec *d, uint32_t cur_my, mjpg_ckpt *ck) {
 ck->file_pos   = d->br.file_pos - (uint64_t)(d->br.len - d->br.pos);
 ck->bbuf       = d->jb.bbuf;
 ck->bcnt       = d->jb.bcnt;
 ck->hit_marker = d->jb.hit_marker;
 ck->dc_pred[0] = d->dc_pred[0];
 ck->dc_pred[1] = d->dc_pred[1];
 ck->dc_pred[2] = d->dc_pred[2];
 ck->mcu_idx    = d->mcu_idx;
 ck->cur_my     = cur_my;
 ck->valid      = 1u;
}

static int mjpg_restore_ckpt(mjpg_dec *d, const mjpg_ckpt *ck) {
 if (!ck->valid) return -1;
 if (br_seek(&d->br, ck->file_pos)) return -1;
 d->jb.bbuf       = ck->bbuf;
 d->jb.bcnt       = ck->bcnt;
 d->jb.hit_marker = ck->hit_marker;
 d->dc_pred[0]    = ck->dc_pred[0];
 d->dc_pred[1]    = ck->dc_pred[1];
 d->dc_pred[2]    = ck->dc_pred[2];
 d->mcu_idx       = ck->mcu_idx;
 return 0;
}

/* Skip one MCU row without running IDCT (fast seek when breathing shifts down) */
static int mjpg_skip_mcu_row(mjpg_dec *d) {
 for (uint32_t mx = 0; mx < d->mcus_x; mx++) {
  mjpg_handle_dri(d);
  for (uint32_t si = 0; si < 3u; si++) {
   uint8_t ci = d->scan_comp[si], td = d->scan_td[si], ta = d->scan_ta[si];
   uint32_t nb = (uint32_t)d->ch[ci] * (uint32_t)d->cv[ci];
   const huff_dec *hd = &d->dc_dec[td], *ha = &d->ac_dec[ta];
   for (uint32_t bi = 0; bi < nb; bi++) {
    int dcat = jb_decode_huff(&d->jb, hd);
    if (dcat < 0 || dcat > 15) return -1;
    int dval = dcat ? jb_extend(jb_getbits(&d->jb, dcat), dcat) : 0;
    d->dc_pred[ci] += dval;
    for (int k = 1; k < 64; ) {
     int sym = jb_decode_huff(&d->jb, ha);
     if (sym < 0) return -1;
     if (sym == 0) break;
     int r = sym >> 4, s = sym & 0x0f;
     if (s) { (void)jb_getbits(&d->jb, s); k += r + 1; }
     else if (r == 15) k += 16;
     else break;
    }
   }
  }
  d->mcu_idx++;
 }
 return 0;
}

/* Full 8x8 IDCT block decode (uses exact transpose of dct8[8][8]) for 61MP Focus Stack */
static int mjpg_decode_block_8x8(mjpg_dec *d, uint8_t ci, uint8_t td, uint8_t ta, uint8_t out8[64]) {
 int dcat = jb_decode_huff(&d->jb, &d->dc_dec[td]);
 if (dcat < 0 || dcat > 15) return -1;
 int dval = dcat ? jb_extend(jb_getbits(&d->jb, dcat), dcat) : 0;
 d->dc_pred[ci] += dval;

 float c8[64];
 for (int i = 0; i < 64; i++) c8[i] = 0.0f;
 const uint16_t *qt = d->dqt[d->cq[ci]];
 c8[0] = (float)(d->dc_pred[ci] * (int)qt[0]);

 const huff_dec *ha = &d->ac_dec[ta];
 for (int k = 1; k < 64; ) {
  int sym = jb_decode_huff(&d->jb, ha);
  if (sym < 0) return -1;
  if (sym == 0) break;
  int r = sym >> 4, s = sym & 0x0f;
  if (s) {
   k += r;
   if (k >= 64) break;
   int av = jb_extend(jb_getbits(&d->jb, s), s);
   uint8_t pos = zigzag[k];
   c8[pos] = (float)(av * (int)qt[pos]);
   k++;
  } else if (r == 15) {
   k += 16;
  } else break;
 }

 float tmp[64];
 for (int v = 0; v < 8; v++) {
  const float *row = c8 + v * 8;
  for (int x = 0; x < 8; x++) {
   tmp[v * 8 + x] = row[0]*dct8[0][x] + row[1]*dct8[1][x] + row[2]*dct8[2][x] + row[3]*dct8[3][x] +
                    row[4]*dct8[4][x] + row[5]*dct8[5][x] + row[6]*dct8[6][x] + row[7]*dct8[7][x];
  }
 }
 for (int y = 0; y < 8; y++) {
  for (int x = 0; x < 8; x++) {
   float val = tmp[0*8+x]*dct8[0][y] + tmp[1*8+x]*dct8[1][y] + tmp[2*8+x]*dct8[2][y] + tmp[3*8+x]*dct8[3][y] +
               tmp[4*8+x]*dct8[4][y] + tmp[5*8+x]*dct8[5][y] + tmp[6*8+x]*dct8[6][y] + tmp[7*8+x]*dct8[7][y] + 128.5f;
   out8[y * 8 + x] = (uint8_t)clamp_i((int)val, 0, 255);
  }
 }
 return 0;
}

static int mjpg_decode_mcu_row_full(mjpg_dec *d, uint8_t *y_buf, uint8_t *cb_buf, uint8_t *cr_buf, uint32_t out_w) {
 uint32_t full_mw = d->max_h * 8u, full_mh = d->max_v * 8u;
 uint8_t blk8[64];
 for (uint32_t mx = 0; mx < d->mcus_x; mx++) {
  mjpg_handle_dri(d);
  uint32_t x_base = mx * full_mw;
  for (uint32_t si = 0; si < 3u; si++) {
   uint8_t ci = d->scan_comp[si], td = d->scan_td[si], ta = d->scan_ta[si];
   uint8_t *dst = (ci == 0u) ? y_buf : (ci == 1u ? cb_buf : cr_buf);
   uint32_t sx = d->max_h / d->ch[ci];
   uint32_t sy = d->max_v / d->cv[ci];
   for (uint32_t bv = 0; bv < d->cv[ci]; bv++) {
    for (uint32_t bh = 0; bh < d->ch[ci]; bh++) {
     if (mjpg_decode_block_8x8(d, ci, td, ta, blk8)) return -1;
     for (uint32_t y = 0; y < 8u; y++) {
      for (uint32_t ry = 0; ry < sy; ry++) {
       uint32_t dy = (bv * 8u + y) * sy + ry;
       if (dy >= full_mh) continue;
       uint8_t *drow = dst + (size_t)dy * out_w;
       for (uint32_t x = 0; x < 8u; x++) {
        uint8_t v = blk8[y * 8u + x];
        for (uint32_t rx = 0; rx < sx; rx++) {
         uint32_t dx = x_base + (bh * 8u + x) * sx + rx;
         if (dx < out_w) drow[dx] = v;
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

/* Fast in-memory baseline JPEG luma decoder for embedded EXIF IFD1 160x120 thumbnail (< 2ms!).
 * Automatically crops Sony's 4:3 letterbox bars to match (src_w x src_h) aspect ratio so Sobel
 * edges have zero artificial black-bar borders and sx_scale == sy_scale exactly. */
static int decode_mem_thumb_luma(const uint8_t *jb_data, uint32_t jb_len,
                                 uint32_t src_w, uint32_t src_h,
                                 const r5_uhdr_io *io, float **edge_out,
                                 uint32_t *tw_out, uint32_t *th_out) {
 if (jb_len < 64u || jb_data[0] != 0xffu || jb_data[1] != 0xd8u) return -1;
 uint16_t dqt[4][64]; u_zero(dqt, sizeof(dqt));
 huff_dec *dc_h = (huff_dec *)io->alloc(io->ctx, 4u * sizeof(huff_dec));
 huff_dec *ac_h = (huff_dec *)io->alloc(io->ctx, 4u * sizeof(huff_dec));
 if (!dc_h || !ac_h) { if (ac_h) io->free(io->ctx, ac_h); if (dc_h) io->free(io->ctx, dc_h); return -1; }
 u_zero(dc_h, 4u * sizeof(huff_dec)); u_zero(ac_h, 4u * sizeof(huff_dec));
 uint32_t tw = 0, th = 0, dri = 0, max_h = 1, max_v = 1;
 uint8_t cid[3] = {0}, ch[3] = {1,1,1}, cv[3] = {1,1,1}, cq[3] = {0};
 uint8_t sc_c[3] = {0,1,2}, sc_td[3] = {0}, sc_ta[3] = {0};
 uint32_t pos = 2u, sos_data = 0;
 int hdr_ok = 1;
 while (pos + 4u < jb_len && hdr_ok) {
  while (pos < jb_len && jb_data[pos] != 0xffu) pos++;
  while (pos < jb_len && jb_data[pos] == 0xffu) pos++;
  if (pos >= jb_len) break;
  uint8_t m = jb_data[pos++];
  if (m == 0xd9u || m == 0x00u) break;
  if (pos + 2u > jb_len) break;
  uint32_t slen = rd16be(jb_data + pos);
  if (slen < 2u || pos + slen > jb_len) break;
  const uint8_t *p = jb_data + pos + 2u;
  uint32_t pay = slen - 2u;
  pos += slen;
  if (m == 0xdbu) {
   uint32_t q = 0;
   while (q < pay) {
    uint8_t pq = p[q++]; uint8_t prec = pq >> 4, id = pq & 15u;
    uint32_t need = prec ? 128u : 64u;
    if (id >= 4u || q + need > pay) { hdr_ok = 0; break; }
    for (int k = 0; k < 64; k++) dqt[id][zigzag[k]] = prec ? rd16be(p + q + k * 2) : p[q + k];
    q += need;
   }
  } else if (m == 0xc4u) {
   uint32_t q = 0;
   while (q + 17u <= pay) {
    uint8_t tc = p[q] >> 4, ti = p[q] & 15u;
    uint32_t sum = 0; for (int i = 0; i < 16; i++) sum += p[q + 1u + i];
    if (ti >= 4u || q + 17u + sum > pay || huff_build(tc ? &ac_h[ti] : &dc_h[ti], p + q + 1u, p + q + 17u, sum)) {
     hdr_ok = 0; break;
    }
    q += 17u + sum;
   }
  } else if (m == 0xddu && pay >= 2u) {
   dri = rd16be(p);
  } else if (m == 0xc0u && pay >= 15u && p[5] == 3u) {
   th = rd16be(p + 1); tw = rd16be(p + 3);
   max_h = max_v = 1u;
   for (int i = 0; i < 3; i++) {
    cid[i] = p[6 + i * 3]; ch[i] = p[7 + i * 3] >> 4; cv[i] = p[7 + i * 3] & 15u; cq[i] = p[8 + i * 3];
    if (!ch[i] || !cv[i] || cq[i] >= 4u) { hdr_ok = 0; break; }
    if (ch[i] > max_h) max_h = ch[i];
    if (cv[i] > max_v) max_v = cv[i];
   }
  } else if (m == 0xdau && pay >= 10u && p[0] == 3u) {
   for (int i = 0; i < 3; i++) {
    uint8_t cs = p[1 + i * 2], tdta = p[2 + i * 2];
    uint8_t idx = 3u;
    for (uint8_t j = 0; j < 3u; j++) if (cid[j] == cs) { idx = j; break; }
    if (idx >= 3u) { hdr_ok = 0; break; }
    sc_c[i] = idx; sc_td[i] = tdta >> 4; sc_ta[i] = tdta & 15u;
    if (sc_td[i] >= 4u || sc_ta[i] >= 4u || !dc_h[sc_td[i]].valid || !ac_h[sc_ta[i]].valid) { hdr_ok = 0; break; }
   }
   sos_data = pos;
   break;
  }
 }
 if (!hdr_ok || !sos_data || tw < 64u || th < 48u || tw > 320u || th > 240u) {
  io->free(io->ctx, ac_h); io->free(io->ctx, dc_h); return -1;
 }

 /* Determine active (non-letterboxed) vertical band matching src_w:src_h */
 uint32_t act_h = th, bar_y = 0;
 if ((uint64_t)th * src_w > (uint64_t)tw * src_h + ((uint64_t)tw * src_h) / 25u) {
  uint32_t ah = (uint32_t)(((uint64_t)tw * src_h + src_w / 2u) / src_w);
  if (ah >= 40u && ah < th) { act_h = ah; bar_y = (th - act_h) / 2u; }
 }

 float *lum  = (float *)io->alloc(io->ctx, (size_t)tw * th * sizeof(float));
 float *edge = (float *)io->alloc(io->ctx, (size_t)tw * act_h * sizeof(float));
 if (!lum || !edge) {
  if (edge) io->free(io->ctx, edge);
  if (lum) io->free(io->ctx, lum);
  io->free(io->ctx, ac_h); io->free(io->ctx, dc_h);
  return -1;
 }
 u_zero(lum, (size_t)tw * th * sizeof(float));

 jbits jb; u_zero(&jb, sizeof(jb));
 jb.mem = jb_data + sos_data;
 jb.mem_len = jb_len - sos_data;
 uint32_t mcu_w = max_h * 8u, mcu_h = max_v * 8u;
 uint32_t mx_cnt = (tw + mcu_w - 1u) / mcu_w, my_cnt = (th + mcu_h - 1u) / mcu_h;
 int dc_p[3] = {0, 0, 0};
 uint32_t mcu_i = 0;
 int ok = 1;
 for (uint32_t my = 0; my < my_cnt && ok; my++) {
  for (uint32_t mx = 0; mx < mx_cnt && ok; mx++) {
   if (dri && mcu_i && (mcu_i % dri) == 0u) {
    jb.bbuf = 0; jb.bcnt = 0; jb.hit_marker = 0;
    dc_p[0] = dc_p[1] = dc_p[2] = 0;
   }
   for (int si = 0; si < 3 && ok; si++) {
    uint8_t ci = sc_c[si], td = sc_td[si], ta = sc_ta[si];
    uint32_t sx = max_h / ch[ci], sy = max_v / cv[ci];
    const uint16_t *qt = dqt[cq[ci]];
    const huff_dec *hd = &dc_h[td], *ha = &ac_h[ta];
    for (uint32_t bv = 0; bv < cv[ci] && ok; bv++) {
     for (uint32_t bh = 0; bh < ch[ci] && ok; bh++) {
      int dcat = jb_decode_huff(&jb, hd);
      if (dcat < 0 || dcat > 15) { ok = 0; break; }
      int dval = dcat ? jb_extend(jb_getbits(&jb, dcat), dcat) : 0;
      dc_p[ci] += dval;
      float c8[64];
      if (ci == 0u) { for (int i = 0; i < 64; i++) c8[i] = 0.0f; c8[0] = (float)(dc_p[0] * (int)qt[0]); }
      for (int k = 1; k < 64; ) {
       int sym = jb_decode_huff(&jb, ha);
       if (sym < 0) { ok = 0; break; }
       if (sym == 0) break;
       int r = sym >> 4, s = sym & 15;
       if (s) {
        k += r; if (k >= 64) break;
        int av = jb_extend(jb_getbits(&jb, s), s);
        if (ci == 0u) { uint8_t zp = zigzag[k]; c8[zp] = (float)(av * (int)qt[zp]); }
        k++;
       } else if (r == 15) k += 16;
       else break;
      }
      if (ci == 0u && ok) {
       float t8[64];
       for (int v = 0; v < 8; v++) {
        const float *rw = c8 + v * 8;
        for (int x = 0; x < 8; x++) {
         t8[v * 8 + x] = rw[0]*dct8[0][x] + rw[1]*dct8[1][x] + rw[2]*dct8[2][x] + rw[3]*dct8[3][x] +
                         rw[4]*dct8[4][x] + rw[5]*dct8[5][x] + rw[6]*dct8[6][x] + rw[7]*dct8[7][x];
        }
       }
       for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
         float v = clampf(t8[0*8+x]*dct8[0][y] + t8[1*8+x]*dct8[1][y] + t8[2*8+x]*dct8[2][y] + t8[3*8+x]*dct8[3][y] +
                          t8[4*8+x]*dct8[4][y] + t8[5*8+x]*dct8[5][y] + t8[6*8+x]*dct8[6][y] + t8[7*8+x]*dct8[7][y] + 128.0f,
                          0.0f, 255.0f);
         uint32_t py0 = my * mcu_h + (bv * 8u + (uint32_t)y) * sy;
         uint32_t px0 = mx * mcu_w + (bh * 8u + (uint32_t)x) * sx;
         for (uint32_t dy = 0; dy < sy && py0 + dy < th; dy++)
          for (uint32_t dx = 0; dx < sx && px0 + dx < tw; dx++)
           lum[(size_t)(py0 + dy) * tw + (px0 + dx)] = v;
        }
       }
      }
     }
    }
   }
   mcu_i++;
  }
 }
 io->free(io->ctx, ac_h); io->free(io->ctx, dc_h);
 if (!ok) { io->free(io->ctx, edge); io->free(io->ctx, lum); return -1; }

 u_zero(edge, (size_t)tw * act_h * sizeof(float));
 const float *act_lum = lum + (size_t)bar_y * tw;
 for (uint32_t y = 1u; y + 1u < act_h; y++) {
  const float *rm = act_lum + (size_t)(y - 1u) * tw, *r0 = rm + tw, *rp = r0 + tw;
  float *ed = edge + (size_t)y * tw;
  for (uint32_t x = 1u; x + 1u < tw; x++) {
   float gx = (rm[x+1] + 2.0f*r0[x+1] + rp[x+1]) - (rm[x-1] + 2.0f*r0[x-1] + rp[x-1]);
   float gy = (rp[x-1] + 2.0f*rp[x]   + rp[x+1]) - (rm[x-1] + 2.0f*rm[x]   + rm[x+1]);
   ed[x] = (gx < 0.0f ? -gx : gx) + (gy < 0.0f ? -gy : gy);
  }
 }
 io->free(io->ctx, lum);
 *edge_out = edge; *tw_out = tw; *th_out = act_h;
 return 0;
}

/* Decode fast Sobel edge-magnitude thumbnail: reads 8KB EXIF IFD1 thumbnail using breader
 * (skips large XMP/ICC/MPF segments via seek -> <50KB I/O instead of 35MB!),
 * falling back to full-file DC decode only for non-EXIF JPEGs. */
static int fstack_decode_edge_thumb(const r5_uhdr_io *io, const char *path,
                                    float **edge_out, uint32_t *tw_out, uint32_t *th_out,
                                    uint32_t *src_w_out, uint32_t *src_h_out) {
 /* Fast path: walk JPEG header markers via breader, grab IFD1 thumbnail + SOF0 in < 2ms */
 {
  uint64_t fh = 0;
  if (!io->open_ro(io->ctx, path, &fh)) {
   uint8_t *rbuf = (uint8_t *)io->alloc(io->ctx, BR_CAP);
   uint8_t *exif = 0;
   uint32_t exif_len = 0, sw = 0, sh = 0, thumb_off = 0, thumb_len = 0;
   if (rbuf) {
    breader br = { io, fh, rbuf, 0, 0, 0, 0, 0, 0 };
    uint8_t soi[2];
    if (!br_read_exact(&br, soi, 2) && soi[0] == 0xffu && soi[1] == 0xd8u) {
     for (uint32_t guard = 0; guard < 128u; guard++) {
      int c = br_getc(&br);
      if (c < 0) break;
      while (c != 0xff) { c = br_getc(&br); if (c < 0) goto fast_done; }
      do { c = br_getc(&br); } while (c == 0xff);
      if (c < 0 || c == 0xd9 || c == 0xda) break;
      uint8_t m = (uint8_t)c;
      uint8_t lb[2];
      if (br_read_exact(&br, lb, 2)) break;
      uint32_t slen = rd16be(lb);
      if (slen < 2u) break;
      uint32_t pay = slen - 2u;
      if (m == 0xc0u && pay >= 6u && pay <= 65535u) {
       uint8_t sof[6];
       if (br_read_exact(&br, sof, 6)) break;
       sh = rd16be(sof + 1); sw = rd16be(sof + 3);
       if (pay > 6u && br_skip(&br, pay - 6u)) break;
      } else if (m == 0xe1u && !exif && pay >= 22u && pay <= 65535u) {
       uint8_t tag6[6];
       if (br_read_exact(&br, tag6, 6)) break;
       if (u_eq(tag6, "Exif\0\0", 6u)) {
        exif = (uint8_t *)io->alloc(io->ctx, pay - 6u);
        if (!exif) break;
        if (br_read_exact(&br, exif, pay - 6u)) { io->free(io->ctx, exif); exif = 0; break; }
        exif_len = pay - 6u;
        const uint8_t *t = exif;
        uint32_t tlen = exif_len;
        int le = (t[0] == 'I' && t[1] == 'I');
        if ((le || (t[0] == 'M' && t[1] == 'M')) && t_rd16(t + 2, le) == 42u) {
         uint32_t ifd0 = t_rd32(t + 4, le);
         if (ifd0 + 2u < tlen) {
          uint16_t n0 = t_rd16(t + ifd0, le);
          uint32_t ifd1_ptr = ifd0 + 2u + (uint32_t)n0 * 12u;
          if (n0 <= 128u && ifd1_ptr + 4u <= tlen) {
           uint32_t ifd1 = t_rd32(t + ifd1_ptr, le);
           if (ifd1 && ifd1 + 2u < tlen) {
            uint16_t n1 = t_rd16(t + ifd1, le);
            uint32_t to = 0, tl = 0;
            for (uint16_t i = 0; i < n1 && i < 64u && ifd1 + 2u + (uint32_t)(i + 1u) * 12u <= tlen; i++) {
             const uint8_t *e = t + ifd1 + 2u + (uint32_t)i * 12u;
             uint16_t tag = t_rd16(e, le);
             if (tag == 0x0201u) to = t_rd32(e + 8, le);
             else if (tag == 0x0202u) tl = t_rd32(e + 8, le);
            }
            if (to && tl >= 512u && to + tl <= tlen) { thumb_off = to; thumb_len = tl; }
           }
          }
         }
        }
       } else {
        if (pay > 6u && br_skip(&br, pay - 6u)) break;
       }
      } else {
       if (br_skip(&br, pay)) break;
      }
      if (sw && sh && thumb_len) break;
     }
    }
   fast_done:
    io->free(io->ctx, rbuf);
   }
   io->close(io->ctx, fh);
   if (exif) {
    int ok = (sw >= 64u && sh >= 64u && thumb_len &&
              !decode_mem_thumb_luma(exif + thumb_off, thumb_len, sw, sh, io, edge_out, tw_out, th_out));
    io->free(io->ctx, exif);
    if (ok) { *src_w_out = sw; *src_h_out = sh; return R5_UHDR_OK; }
   }
  }
 }

 mjpg_dec *d = (mjpg_dec *)io->alloc(io->ctx, sizeof(mjpg_dec));
 if (!d) return R5_UHDR_ERR_NOMEM;
 int rc = mjpg_open(io, path, 0, d);
 if (rc != R5_UHDR_OK) { io->free(io->ctx, d); return rc; }

 uint32_t gw = d->mcus_x, gh = d->mcus_y;
 uint32_t ds = 1u;
 while ((gw / ds) > 240u || (gh / ds) > 160u) ds++;
 uint32_t tw = (gw + ds - 1u) / ds;
 uint32_t th = (gh + ds - 1u) / ds;
 if (tw < 16u || th < 16u) { mjpg_close(io, d); io->free(io->ctx, d); return R5_UHDR_ERR_FORMAT; }

 float *lum  = (float *)io->alloc(io->ctx, (size_t)tw * th * sizeof(float));
 float *edge = (float *)io->alloc(io->ctx, (size_t)tw * th * sizeof(float));
 uint16_t *cnt = (uint16_t *)io->alloc(io->ctx, (size_t)tw * th * sizeof(uint16_t));
 if (!lum || !edge || !cnt) {
  if (cnt) io->free(io->ctx, cnt);
  if (edge) io->free(io->ctx, edge);
  if (lum) io->free(io->ctx, lum);
  mjpg_close(io, d); io->free(io->ctx, d);
  return R5_UHDR_ERR_NOMEM;
 }
 u_zero(lum, (size_t)tw * th * sizeof(float));
 u_zero(cnt, (size_t)tw * th * sizeof(uint16_t));

 for (uint32_t my = 0; my < gh; my++) {
  if ((my & 15u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto fail; }
  uint32_t ty = my / ds;
  for (uint32_t mx = 0; mx < gw; mx++) {
   mjpg_handle_dri(d);
   int y_sum = 0, y_nb = 1;
   for (uint32_t si = 0; si < 3u; si++) {
    uint8_t ci = d->scan_comp[si], td = d->scan_td[si], ta = d->scan_ta[si];
    uint32_t nb = (uint32_t)d->ch[ci] * (uint32_t)d->cv[ci];
    if (ci == 0u) y_nb = (int)nb;
    const huff_dec *hd = &d->dc_dec[td], *ha = &d->ac_dec[ta];
    for (uint32_t bi = 0; bi < nb; bi++) {
     int dcat = jb_decode_huff(&d->jb, hd);
     if (dcat < 0 || dcat > 15) { rc = R5_UHDR_ERR_FORMAT; goto fail; }
     int dval = dcat ? jb_extend(jb_getbits(&d->jb, dcat), dcat) : 0;
     d->dc_pred[ci] += dval;
     if (ci == 0u) y_sum += d->dc_pred[ci] * (int)d->dqt[d->cq[0]][0];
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
   int yv = clamp_i((y_sum / (8 * y_nb)) + 128, 0, 255);
   size_t idx = (size_t)ty * tw + (mx / ds);
   lum[idx] += (float)yv;
   cnt[idx]++;
  }
 }

 size_t tn = (size_t)tw * th;
 for (size_t i = 0; i < tn; i++) lum[i] = cnt[i] ? (lum[i] / (float)cnt[i]) : 0.0f;
 u_zero(edge, tn * sizeof(float));
 for (uint32_t y = 1u; y + 1u < th; y++) {
  for (uint32_t x = 1u; x + 1u < tw; x++) {
   const float *rm = lum + (size_t)(y - 1u) * tw;
   const float *r0 = lum + (size_t)y * tw;
   const float *rp = lum + (size_t)(y + 1u) * tw;
   float gx = (rm[x+1] + 2.0f*r0[x+1] + rp[x+1]) - (rm[x-1] + 2.0f*r0[x-1] + rp[x-1]);
   float gy = (rp[x-1] + 2.0f*rp[x]   + rp[x+1]) - (rm[x-1] + 2.0f*rm[x]   + rm[x+1]);
   if (gx < 0.0f) gx = -gx;
   if (gy < 0.0f) gy = -gy;
   edge[(size_t)y * tw + x] = gx + gy;
  }
 }

 *edge_out = edge; edge = 0;
 *tw_out = tw; *th_out = th;
 *src_w_out = d->w; *src_h_out = d->h;
 rc = R5_UHDR_OK;

fail:
 io->free(io->ctx, cnt);
 io->free(io->ctx, lum);
 if (edge) io->free(io->ctx, edge);
 mjpg_close(io, d);
 io->free(io->ctx, d);
 return rc;
}

static float eval_thumb_ncc(const float *ref, const float *cur,
                            uint32_t tw, uint32_t th,
                            float scale, float dx, float dy) {
 uint32_t x0 = tw / 7u, x1 = tw - x0;
 uint32_t y0 = th / 7u, y1 = th - y0;
 float cx = 0.5f * (float)(tw - 1u), cy = 0.5f * (float)(th - 1u);
 float sa = 0.0f, sb = 0.0f, saa = 0.0f, sbb = 0.0f, sab = 0.0f;
 uint32_t n = 0;
 for (uint32_t y = y0; y < y1; y += 2u) {
  float sy = cy + ((float)y - cy) * scale + dy;
  if (sy < 1.0f || sy >= (float)(th - 2u)) continue;
  uint32_t iy = (uint32_t)sy;
  float fy = sy - (float)iy;
  const float *rref = ref + (size_t)y * tw;
  const float *c0 = cur + (size_t)iy * tw;
  const float *c1 = c0 + tw;
  for (uint32_t x = x0; x < x1; x += 2u) {
   float sx = cx + ((float)x - cx) * scale + dx;
   if (sx < 1.0f || sx >= (float)(tw - 2u)) continue;
   uint32_t ix = (uint32_t)sx;
   float fx = sx - (float)ix;
   float a = rref[x];
   float t = c0[ix] * (1.0f - fx) + c0[ix + 1u] * fx;
   float b0 = c1[ix] * (1.0f - fx) + c1[ix + 1u] * fx;
   float b = t * (1.0f - fy) + b0 * fy;
   sa += a; sb += b; saa += a * a; sbb += b * b; sab += a * b;
   n++;
  }
 }
 if (n < 64u) return -1.0f;
 float fn = (float)n;
 float va = saa - (sa * sa) / fn;
 float vb = sbb - (sb * sb) / fn;
 if (va < 1e-3f || vb < 1e-3f) return -1.0f;
 return (sab - (sa * sb) / fn) / fast_sqrtf(va * vb);
}

static void fstack_align_pair(const float *ref, const float *cur, uint32_t tw, uint32_t th,
                              float init_s, float init_dx, float init_dy,
                              float *out_s, float *out_dx, float *out_dy) {
 float best_s = init_s, best_dx = init_dx, best_dy = init_dy;
 float best_ncc = eval_thumb_ncc(ref, cur, tw, th, best_s, best_dx, best_dy);
 float id_ncc   = eval_thumb_ncc(ref, cur, tw, th, 1.0f, 0.0f, 0.0f);
 if (id_ncc > best_ncc) { best_s = 1.0f; best_dx = 0.0f; best_dy = 0.0f; best_ncc = id_ncc; }

 /* Coarse warm-started search (scale +-1.2%, shift +-3 thumb px) */
 float cs0 = best_s, cdx0 = best_dx, cdy0 = best_dy;
 for (int si = -3; si <= 3; si++) {
  float s = clampf(cs0 + (float)si * 0.004f, 0.93f, 1.07f);
  for (int dyi = -2; dyi <= 2; dyi++) {
   float dy = clampf(cdy0 + (float)dyi * 1.5f, -14.0f, 14.0f);
   for (int dxi = -2; dxi <= 2; dxi++) {
    float dx = clampf(cdx0 + (float)dxi * 1.5f, -14.0f, 14.0f);
    float sc = eval_thumb_ncc(ref, cur, tw, th, s, dx, dy);
    if (sc > best_ncc) { best_ncc = sc; best_s = s; best_dx = dx; best_dy = dy; }
   }
  }
 }
 /* Fine polish (scale +-0.3% step 0.001, shift +-0.75 step 0.375) */
 cs0 = best_s; cdx0 = best_dx; cdy0 = best_dy;
 for (int si = -3; si <= 3; si++) {
  float s = clampf(cs0 + (float)si * 0.001f, 0.93f, 1.07f);
  for (int dyi = -2; dyi <= 2; dyi++) {
   float dy = clampf(cdy0 + (float)dyi * 0.375f, -14.0f, 14.0f);
   for (int dxi = -2; dxi <= 2; dxi++) {
    float dx = clampf(cdx0 + (float)dxi * 0.375f, -14.0f, 14.0f);
    float sc = eval_thumb_ncc(ref, cur, tw, th, s, dx, dy);
    if (sc > best_ncc) { best_ncc = sc; best_s = s; best_dx = dx; best_dy = dy; }
   }
  }
 }
 /* Fall back to identity if feature correlation is too weak */
 if (best_ncc < 0.25f || best_ncc < id_ncc + 0.004f) {
  best_s = 1.0f; best_dx = 0.0f; best_dy = 0.0f;
 }
 *out_s = best_s; *out_dx = best_dx; *out_dy = best_dy;
}

static void pyr_down2_f(const float *src, float *dst, uint32_t sw, uint32_t sh) {
 uint32_t dw = sw >> 1, dh = sh >> 1;
 for (uint32_t y = 0; y < dh; y++) {
  const float *r0 = src + (size_t)(y * 2u) * sw;
  const float *r1 = r0 + sw;
  float *d = dst + (size_t)y * dw;
  for (uint32_t x = 0; x < dw; x++) {
   d[x] = 0.25f * (r0[x * 2u] + r0[x * 2u + 1u] + r1[x * 2u] + r1[x * 2u + 1u]);
  }
 }
}

static void pyr_up2_add_f(const float *lo, float *hi, uint32_t hw, uint32_t hh, float sign) {
 uint32_t lw = hw >> 1, lh = hh >> 1;
 for (uint32_t y = 0; y < hh; y++) {
  uint32_t y0 = (y == 0u) ? 0u : ((y - 1u) >> 1);
  uint32_t y1 = (y0 + 1u < lh) ? (y0 + 1u) : y0;
  float wy = (y == 0u || y + 1u == hh) ? 0.0f : ((y & 1u) ? 0.25f : 0.75f);
  float s0 = sign * (1.0f - wy), s1 = sign * wy;
  const float *r0 = lo + (size_t)y0 * lw;
  const float *r1 = lo + (size_t)y1 * lw;
  float *dst = hi + (size_t)y * hw;
  /* Edge x=0 */
  dst[0] += s0 * r0[0] + s1 * r1[0];
  /* Fast branchless interior pairs (2*k+1, 2*k+2) */
  for (uint32_t k = 0; k + 1u < lw; k++) {
   float a0 = r0[k], a1 = r0[k + 1u], b0 = r1[k], b1 = r1[k + 1u];
   float t0 = 0.75f * a0 + 0.25f * a1, t1 = 0.25f * a0 + 0.75f * a1;
   float u0 = 0.75f * b0 + 0.25f * b1, u1 = 0.25f * b0 + 0.75f * b1;
   dst[k * 2u + 1u] += s0 * t0 + s1 * u0;
   dst[k * 2u + 2u] += s0 * t1 + s1 * u1;
  }
  /* Edge x=hw-1 */
  dst[hw - 1u] += s0 * r0[lw - 1u] + s1 * r1[lw - 1u];
 }
}

int r5_fstack_process_ex(const r5_uhdr_io *io,
                         const char *const *paths,
                         uint32_t count,
                         int full_res,
                         uint32_t focus_strength,
                         const char *out_path,
                         r5_fstack_stats *stats_out) {
 if (!io || !paths || !out_path || count < 2u || count > R5_FSTACK_MAX_FRAMES)
  return R5_UHDR_ERR_FORMAT;
 if (focus_strength > 2u) focus_strength = 1u;
 if (stats_out) u_zero(stats_out, sizeof(*stats_out));

 /* Stage 1: Fast Thumbnail Sobel-NCC Breathing Alignment (warm-started from middle ref) */
 float *thumbs[R5_FSTACK_MAX_FRAMES];
 u_zero(thumbs, sizeof(thumbs));
 uint32_t tw = 0, th = 0, src_w = 0, src_h = 0;
 int rc = R5_UHDR_OK;
 for (uint32_t i = 0; i < count; i++) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; break; }
  uint32_t ctw = 0, cth = 0, cw = 0, ch = 0;
  rc = fstack_decode_edge_thumb(io, paths[i], &thumbs[i], &ctw, &cth, &cw, &ch);
  if (rc != R5_UHDR_OK) break;
  if (i == 0u) { tw = ctw; th = cth; src_w = cw; src_h = ch; }
  else if (cw != src_w || ch != src_h || ctw != tw || cth != th) {
   rc = R5_UHDR_ERR_FORMAT; break;
  }
 }
 if (rc != R5_UHDR_OK) {
  for (uint32_t i = 0; i < count; i++) if (thumbs[i]) io->free(io->ctx, thumbs[i]);
  return rc;
 }

 uint32_t out_w = full_res ? (src_w & ~15u) : ((src_w / 2u) & ~15u);
 uint32_t out_h = full_res ? (src_h & ~15u) : ((src_h / 2u) & ~15u);
 if (out_w < 64u || out_h < 64u) {
  for (uint32_t i = 0; i < count; i++) io->free(io->ctx, thumbs[i]);
  return R5_UHDR_ERR_FORMAT;
 }

 float al_s[R5_FSTACK_MAX_FRAMES], al_dx[R5_FSTACK_MAX_FRAMES], al_dy[R5_FSTACK_MAX_FRAMES];
 uint32_t ref = count / 2u;
 al_s[ref] = 1.0f; al_dx[ref] = 0.0f; al_dy[ref] = 0.0f;
 for (int i = (int)ref - 1; i >= 0; i--) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; break; }
  fstack_align_pair(thumbs[ref], thumbs[i], tw, th, al_s[i + 1], al_dx[i + 1], al_dy[i + 1],
                    &al_s[i], &al_dx[i], &al_dy[i]);
 }
 if (rc == R5_UHDR_OK) {
  for (uint32_t i = ref + 1u; i < count; i++) {
   if (!u_alive(io)) { rc = R5_UHDR_CANCELED; break; }
   fstack_align_pair(thumbs[ref], thumbs[i], tw, th, al_s[i - 1u], al_dx[i - 1u], al_dy[i - 1u],
                     &al_s[i], &al_dx[i], &al_dy[i]);
  }
 }
 for (uint32_t i = 0; i < count; i++) io->free(io->ctx, thumbs[i]);
 if (rc != R5_UHDR_OK) return rc;

 /* Scale thumbnail shifts to output pixels */
 float sx_scale = (float)out_w / (float)tw;
 float sy_scale = (float)out_h / (float)th;
 int32_t max_ppm = 0, max_spx = 0;
 for (uint32_t i = 0; i < count; i++) {
  al_dx[i] *= sx_scale;
  al_dy[i] *= sy_scale;
  float ds = al_s[i] - 1.0f; if (ds < 0.0f) ds = -ds;
  int32_t ppm = (int32_t)(ds * 1000000.0f + 0.5f);
  if (ppm > max_ppm) max_ppm = ppm;
  float ax = al_dx[i] < 0.0f ? -al_dx[i] : al_dx[i];
  float ay = al_dy[i] < 0.0f ? -al_dy[i] : al_dy[i];
  int32_t sp = (int32_t)((ax > ay ? ax : ay) + 0.5f);
  if (sp > max_spx) max_spx = sp;
 }

 /* Stage 2: Fast Strip-Streaming 3-Level Y Laplacian + Native 4:2:0 Chroma Fusion */
 uint32_t strip_h = full_res ? 64u : 128u;
 uint32_t pad     = 8u;
 uint32_t max_ch  = strip_h + 2u * pad; /* 80 (61MP) or 144 (15MP), multiple of 16 */
 uint32_t hw_c    = out_w >> 1;
 size_t n0 = (size_t)out_w * max_ch;
 size_t n1 = (size_t)hw_c * (max_ch >> 1);
 size_t n2 = (size_t)(out_w >> 2) * (max_ch >> 2);

 /* Keep up to 4 decoders persistently open across strips (<=5 FDs total: Sony RTOS Fsys_Open safe!) */
 #define FSTACK_KEEP_OPEN 4u
 int keep_open = (count <= FSTACK_KEEP_OPEN);
 uint32_t n_decs = keep_open ? count : 1u;
 mjpg_dec *decs = (mjpg_dec *)io->alloc(io->ctx, (size_t)n_decs * sizeof(mjpg_dec));
 if (!decs) return R5_UHDR_ERR_NOMEM;
 u_zero(decs, (size_t)n_decs * sizeof(mjpg_dec));
 uint8_t dec_open[FSTACK_KEEP_OPEN]; u_zero(dec_open, sizeof(dec_open));
 uint32_t dec_cur_my[FSTACK_KEEP_OPEN]; u_zero(dec_cur_my, sizeof(dec_cur_my));

 uint8_t *exif_seg = 0; uint32_t exif_len = 0;
 uint32_t src_mcu_out_h = 0;
 if (keep_open) {
  for (uint32_t i = 0; i < count; i++) {
   rc = mjpg_open(io, paths[i], (i == ref) ? 1 : 0, &decs[i]);
   if (rc != R5_UHDR_OK) {
    for (uint32_t j = 0; j < i; j++) mjpg_close(io, &decs[j]);
    if (exif_seg) io->free(io->ctx, exif_seg);
    io->free(io->ctx, decs);
    return rc;
   }
   dec_open[i] = 1u;
   if (i == ref) {
    src_mcu_out_h = full_res ? (decs[i].max_v * 8u) : (decs[i].max_v * 4u);
    exif_seg = decs[i].exif_seg; exif_len = decs[i].exif_len;
    decs[i].exif_seg = 0; decs[i].exif_len = 0;
   }
  }
 } else {
  rc = mjpg_open(io, paths[ref], 1, &decs[0]);
  if (rc != R5_UHDR_OK) { io->free(io->ctx, decs); return rc; }
  src_mcu_out_h = full_res ? (decs[0].max_v * 8u) : (decs[0].max_v * 4u);
  exif_seg = decs[0].exif_seg; exif_len = decs[0].exif_len;
  decs[0].exif_seg = 0; decs[0].exif_len = 0;
  mjpg_close(io, &decs[0]);
 }

 /* Compact accumulators: Y full 3-level Laplacian + Cb/Cr native 4:2:0 half-res 2-level (<16MB!) */
 float *acc0_y = 0, *acc0_w = 0;
 float *acc1_y = 0, *acc1_cb = 0, *acc1_cr = 0, *acc1_w = 0;
 float *acc2_y = 0, *acc2_cb = 0, *acc2_cr = 0, *acc2_w = 0;
 float *g0_y = 0, *g1_y = 0, *g2_y = 0;
 float *c1_cb = 0, *c1_cr = 0, *c2_cb = 0, *c2_cr = 0;
 float *w0 = 0, *w1 = 0, *w2 = 0, *tmp = 0;
 uint8_t *band_y = 0, *band_cb = 0, *band_cr = 0;
 uint8_t *mcu_y = 0, *mcu_cb_h = 0, *mcu_cr_h = 0, *jbuf = 0;
 uint32_t band_cap_h = (uint32_t)((float)max_ch * 1.15f) + 32u + src_mcu_out_h;
 uint64_t fout = 0; int out_open = 0;
 mjpg_ckpt ckpts[R5_FSTACK_MAX_FRAMES];
 u_zero(ckpts, sizeof(ckpts));

 rc = R5_UHDR_ERR_NOMEM;
 acc0_y  = (float *)io->alloc(io->ctx, n0 * sizeof(float));
 acc0_w  = (float *)io->alloc(io->ctx, n0 * sizeof(float));
 acc1_y  = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 acc1_cb = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 acc1_cr = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 acc1_w  = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 acc2_y  = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 acc2_cb = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 acc2_cr = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 acc2_w  = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 g0_y    = (float *)io->alloc(io->ctx, n0 * sizeof(float));
 g1_y    = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 g2_y    = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 c1_cb   = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 c1_cr   = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 c2_cb   = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 c2_cr   = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 w0      = (float *)io->alloc(io->ctx, n0 * sizeof(float));
 w1      = (float *)io->alloc(io->ctx, n1 * sizeof(float));
 w2      = (float *)io->alloc(io->ctx, n2 * sizeof(float));
 tmp     = (float *)io->alloc(io->ctx, n0 * sizeof(float));
 band_y  = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * band_cap_h);
 band_cb = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * band_cap_h);
 band_cr = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * band_cap_h);
 mcu_y   = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 mcu_cb_h = (uint8_t *)io->alloc(io->ctx, (size_t)hw_c * 8u);
 mcu_cr_h = (uint8_t *)io->alloc(io->ctx, (size_t)hw_c * 8u);
 jbuf    = (uint8_t *)io->alloc(io->ctx, 65536u);
 if (!acc0_y || !acc0_w || !acc1_y || !acc1_cb || !acc1_cr || !acc1_w ||
     !acc2_y || !acc2_cb || !acc2_cr || !acc2_w || !g0_y || !g1_y || !g2_y ||
     !c1_cb || !c1_cr || !c2_cb || !c2_cr || !w0 || !w1 || !w2 || !tmp ||
     !band_y || !band_cb || !band_cr || !mcu_y || !mcu_cb_h || !mcu_cr_h || !jbuf) goto cleanup;

 if (io->open_wo(io->ctx, out_path, &fout)) { rc = R5_UHDR_ERR_IO; goto cleanup; }
 out_open = 1;

 sjenc enc; u_zero(&enc, sizeof(enc));
 enc.io = io; enc.handle = fout; enc.buf = jbuf; enc.cap = 65536u;
 uint32_t enc_flushed = 0;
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
 enc_flushed += enc.pos; sj_flush(&enc);

 uint16_t y_dc_c[256], y_ac_c[256], c_dc_c[256], c_ac_c[256];
 uint8_t  y_dc_l[256], y_ac_l[256], c_dc_l[256], c_ac_l[256];
 je_build_enc(dc_bits, dc_vals, y_dc_c, y_dc_l); je_build_enc(ac_bits, ac_vals, y_ac_c, y_ac_l);
 je_build_enc(dc_c_bits, dc_c_vals, c_dc_c, c_dc_l); je_build_enc(ac_c_bits, ac_c_vals, c_ac_c, c_ac_l);
 float inv_qy[64], inv_qc[64];
 sj_init_aan_invq(q94_y_nat, inv_qy); sj_init_aan_invq(q94_c_nat, inv_qc);
 int prev_dc[3] = {0, 0, 0};

 float cx_out = 0.5f * (float)(out_w - 1u), cy_out = 0.5f * (float)(out_h - 1u);

 /* Process strip-by-strip across entire image height */
 for (uint32_t oy0 = 0; oy0 < out_h; oy0 += strip_h) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
  uint32_t oy1 = (oy0 + strip_h <= out_h) ? (oy0 + strip_h) : out_h;
  uint32_t top_p = (oy0 >= pad) ? pad : oy0;
  uint32_t bot_p = (oy1 + pad <= out_h) ? pad : (out_h - oy1);
  uint32_t py0 = oy0 - top_p;
  uint32_t ch = (top_p + (oy1 - oy0) + bot_p);
  uint32_t ch4 = (ch + 3u) & ~3u;
  if (ch4 > max_ch) ch4 = max_ch;
  uint32_t ch2 = ch4 >> 1;
  size_t cn0 = (size_t)out_w * ch4;
  size_t cn1 = (size_t)hw_c * ch2;
  size_t cn2 = (size_t)(out_w >> 2) * (ch4 >> 2);

  u_zero(acc0_y, cn0 * sizeof(float));  u_zero(acc0_w, cn0 * sizeof(float));
  u_zero(acc1_y, cn1 * sizeof(float));  u_zero(acc1_cb, cn1 * sizeof(float));
  u_zero(acc1_cr, cn1 * sizeof(float)); u_zero(acc1_w, cn1 * sizeof(float));
  u_zero(acc2_y, cn2 * sizeof(float));  u_zero(acc2_cb, cn2 * sizeof(float));
  u_zero(acc2_cr, cn2 * sizeof(float)); u_zero(acc2_w, cn2 * sizeof(float));

  for (uint32_t fi = 0; fi < count; fi++) {
   if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
   float sf = al_s[fi], dxf = al_dx[fi], dyf = al_dy[fi];
   float sy_top_f = cy_out + ((float)py0 - cy_out) * sf + dyf;
   float sy_bot_f = cy_out + ((float)(py0 + ch4 - 1u) - cy_out) * sf + dyf;
   int32_t sy_min = (int32_t)sy_top_f - 2; if (sy_min < 0) sy_min = 0;
   int32_t sy_max = (int32_t)sy_bot_f + 2; if (sy_max >= (int32_t)out_h) sy_max = (int32_t)out_h - 1;
   uint32_t my_beg = (uint32_t)sy_min / src_mcu_out_h;
   uint32_t my_end = (uint32_t)sy_max / src_mcu_out_h;
   if ((my_end - my_beg + 1u) * src_mcu_out_h > band_cap_h) {
    my_end = my_beg + (band_cap_h / src_mcu_out_h) - 1u;
   }

   uint32_t next_oy0 = oy0 + strip_h;
   uint32_t save_my = 0xffffffffu;
   if (next_oy0 < out_h) {
    uint32_t npy0 = (next_oy0 >= pad) ? (next_oy0 - pad) : 0u;
    float nsy = cy_out + ((float)npy0 - cy_out) * sf + dyf;
    int32_t nmin = (int32_t)nsy - 2; if (nmin < 0) nmin = 0;
    save_my = (uint32_t)nmin / src_mcu_out_h;
   }

   mjpg_dec *dec = keep_open ? &decs[fi] : &decs[0];
   uint32_t cur_my = 0;
   if (keep_open) {
    cur_my = dec_cur_my[fi];
    if (cur_my > my_beg) {
     if (ckpts[fi].valid && ckpts[fi].cur_my <= my_beg && !mjpg_restore_ckpt(dec, &ckpts[fi])) {
      cur_my = ckpts[fi].cur_my;
     } else {
      mjpg_close(io, dec); dec_open[fi] = 0u;
      rc = mjpg_open(io, paths[fi], 0, dec);
      if (rc != R5_UHDR_OK) goto cleanup;
      dec_open[fi] = 1u; cur_my = 0u;
     }
    }
   } else {
    rc = mjpg_open(io, paths[fi], 0, dec);
    if (rc != R5_UHDR_OK) goto cleanup;
    if (ckpts[fi].valid && ckpts[fi].cur_my <= my_beg) {
     if (!mjpg_restore_ckpt(dec, &ckpts[fi])) cur_my = ckpts[fi].cur_my;
    }
   }
   while (cur_my < my_beg && cur_my < dec->mcus_y) {
    if (cur_my == save_my) mjpg_save_ckpt(dec, cur_my, &ckpts[fi]);
    if (mjpg_skip_mcu_row(dec)) { if (!keep_open) mjpg_close(io, dec); rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    cur_my++;
   }
   uint32_t band_y0 = cur_my * src_mcu_out_h;
   uint32_t band_h_got = 0;
   while (cur_my <= my_end && cur_my < dec->mcus_y) {
    if (cur_my == save_my) mjpg_save_ckpt(dec, cur_my, &ckpts[fi]);
    size_t dst_off = (size_t)band_h_got * out_w;
    int dr = full_res
     ? mjpg_decode_mcu_row_full(dec, band_y + dst_off, band_cb + dst_off, band_cr + dst_off, out_w)
     : mjpg_decode_mcu_row_half(dec, band_y + dst_off, band_cb + dst_off, band_cr + dst_off, out_w);
    if (dr) { if (!keep_open) mjpg_close(io, dec); rc = R5_UHDR_ERR_FORMAT; goto cleanup; }
    band_h_got += src_mcu_out_h;
    cur_my++;
   }
   if (cur_my == save_my) mjpg_save_ckpt(dec, cur_my, &ckpts[fi]);
   if (keep_open) dec_cur_my[fi] = cur_my;
   else mjpg_close(io, dec);
   if (band_h_got == 0u) { rc = R5_UHDR_ERR_FORMAT; goto cleanup; }

   /* Warp aligned Y into full-res g0_y AND Cb/Cr directly into native 4:2:0 half-res c1_cb/c1_cr! */
   int ident = (sf == 1.0f && dxf == 0.0f && dyf == 0.0f);
   for (uint32_t y = 0; y < ch4; y++) {
    uint32_t oy = py0 + y;
    if (oy >= out_h) oy = out_h - 1u;
    size_t roff = (size_t)y * out_w;
    if (ident) {
     uint32_t sy_i = (oy >= band_y0) ? (oy - band_y0) : 0u;
     if (sy_i >= band_h_got) sy_i = band_h_got - 1u;
     const uint8_t *ry0 = band_y + (size_t)sy_i * out_w;
     for (uint32_t x = 0; x < out_w; x++) g0_y[roff + x] = (float)ry0[x];
    } else {
     float sy = cy_out + ((float)oy - cy_out) * sf + dyf - (float)band_y0;
     if (sy < 0.0f) sy = 0.0f; else if (sy > (float)(band_h_got - 1u)) sy = (float)(band_h_got - 1u);
     uint32_t y0 = (uint32_t)sy, y1 = (y0 + 1u < band_h_got) ? (y0 + 1u) : y0;
     float wy = sy - (float)y0;
     const uint8_t *ry0 = band_y + (size_t)y0 * out_w, *ry1 = band_y + (size_t)y1 * out_w;
     float sx = cx_out + (0.0f - cx_out) * sf + dxf;
     for (uint32_t x = 0; x < out_w; x++, sx += sf) {
      float cx_cl = sx;
      if (cx_cl < 0.0f) cx_cl = 0.0f; else if (cx_cl > (float)(out_w - 1u)) cx_cl = (float)(out_w - 1u);
      uint32_t x0 = (uint32_t)cx_cl, x1 = (x0 + 1u < out_w) ? (x0 + 1u) : x0;
      float wx = cx_cl - (float)x0;
      float top = (float)ry0[x0] * (1.0f - wx) + (float)ry0[x1] * wx;
      float bot = (float)ry1[x0] * (1.0f - wx) + (float)ry1[x1] * wx;
      g0_y[roff + x] = top * (1.0f - wy) + bot * wy;
     }
    }
   }
   for (uint32_t yc = 0; yc < ch2; yc++) {
    uint32_t oy = py0 + yc * 2u;
    if (oy + 1u >= out_h) oy = out_h - 1u;
    size_t coff = (size_t)yc * hw_c;
    if (ident) {
     uint32_t s0 = (oy >= band_y0) ? (oy - band_y0) : 0u;
     if (s0 >= band_h_got) s0 = band_h_got - 1u;
     uint32_t s1 = (s0 + 1u < band_h_got) ? (s0 + 1u) : s0;
     const uint8_t *b0 = band_cb + (size_t)s0 * out_w, *b1 = band_cb + (size_t)s1 * out_w;
     const uint8_t *r0 = band_cr + (size_t)s0 * out_w, *r1 = band_cr + (size_t)s1 * out_w;
     for (uint32_t xc = 0; xc < hw_c; xc++) {
      uint32_t x2 = xc * 2u;
      c1_cb[coff + xc] = 0.25f * (float)(b0[x2] + b0[x2+1u] + b1[x2] + b1[x2+1u]) - 128.0f;
      c1_cr[coff + xc] = 0.25f * (float)(r0[x2] + r0[x2+1u] + r1[x2] + r1[x2+1u]) - 128.0f;
     }
    } else {
     float sy = cy_out + ((float)oy + 0.5f - cy_out) * sf + dyf - (float)band_y0;
     if (sy < 0.0f) sy = 0.0f; else if (sy > (float)(band_h_got - 1u)) sy = (float)(band_h_got - 1u);
     uint32_t y0 = (uint32_t)sy, y1 = (y0 + 1u < band_h_got) ? (y0 + 1u) : y0;
     float wy = sy - (float)y0;
     const uint8_t *rb0 = band_cb + (size_t)y0 * out_w, *rb1 = band_cb + (size_t)y1 * out_w;
     const uint8_t *rr0 = band_cr + (size_t)y0 * out_w, *rr1 = band_cr + (size_t)y1 * out_w;
     float sx = cx_out + (0.5f - cx_out) * sf + dxf;
     float sx_step = 2.0f * sf;
     for (uint32_t xc = 0; xc < hw_c; xc++, sx += sx_step) {
      float cx_cl = sx;
      if (cx_cl < 0.0f) cx_cl = 0.0f; else if (cx_cl > (float)(out_w - 1u)) cx_cl = (float)(out_w - 1u);
      uint32_t x0 = (uint32_t)cx_cl, x1 = (x0 + 1u < out_w) ? (x0 + 1u) : x0;
      float wx = cx_cl - (float)x0;
      float w00 = (1.0f - wx) * (1.0f - wy), w01 = wx * (1.0f - wy);
      float w10 = (1.0f - wx) * wy,          w11 = wx * wy;
      c1_cb[coff + xc] = (w00*rb0[x0] + w01*rb0[x1] + w10*rb1[x0] + w11*rb1[x1]) - 128.0f;
      c1_cr[coff + xc] = (w00*rr0[x0] + w01*rr0[x1] + w10*rr1[x0] + w11*rr1[x1]) - 128.0f;
     }
    }
   }

   /* Compute Modified Laplacian (SML) sharpness map with adjustable depth/transition range:
    *   strength 0 (柔和景深): r=3, W0 = (SML + 1.0)^2 (wide anti-halo blend for portraits/foliage)
    *   strength 1 (标准景深): r=2, W0 = (SML + 0.5)^4 (balanced default)
    *   strength 2 (锐利微距): r=1, W0 = (SML + 0.25)^6 (tight winner-take-all micro-contrast) */
   for (uint32_t y = 0; y < ch4; y++) {
    uint32_t ym = (y > 0u) ? y - 1u : 0u;
    uint32_t yp = (y + 1u < ch4) ? y + 1u : ch4 - 1u;
    const float *rm = g0_y + (size_t)ym * out_w;
    const float *r0 = g0_y + (size_t)y  * out_w;
    const float *rp = g0_y + (size_t)yp * out_w;
    float *wd = w0 + (size_t)y * out_w;
    wd[0] = 0.0f;
    for (uint32_t x = 1u; x + 1u < out_w; x++) {
     float c = 2.0f * r0[x];
     float lx = c - r0[x - 1u] - r0[x + 1u]; if (lx < 0.0f) lx = -lx;
     float ly = c - rm[x]      - rp[x];      if (ly < 0.0f) ly = -ly;
     wd[x] = lx + ly;
    }
    wd[out_w - 1u] = wd[out_w - 2u];
   }
   int blur_r = (focus_strength == 0u) ? 3 : ((focus_strength == 2u) ? 1 : 2);
   box_blur(w0, tmp, out_w, ch4, blur_r);
   if (focus_strength == 0u) {
    for (size_t i = 0; i < cn0; i++) {
     float s = w0[i] + 1.0f;
     w0[i] = s * s;
    }
   } else if (focus_strength == 2u) {
    for (size_t i = 0; i < cn0; i++) {
     float s = w0[i] + 0.25f;
     float s2 = s * s;
     w0[i] = s2 * s2 * s2;
    }
   } else {
    for (size_t i = 0; i < cn0; i++) {
     float s = w0[i] + 0.5f;
     float s2 = s * s;
     w0[i] = s2 * s2;
    }
   }

   /* 3-level Gaussian weight pyramid (W0 -> W1 -> W2) */
   pyr_down2_f(w0, w1, out_w, ch4);
   box_blur(w1, tmp, hw_c, ch2, 2);
   pyr_down2_f(w1, w2, hw_c, ch2);
   box_blur(w2, tmp, hw_c >> 1, ch2 >> 1, 2);

   /* 3-level Laplacian pyramid on Luma Y */
   pyr_down2_f(g0_y, g1_y, out_w, ch4);
   pyr_down2_f(g1_y, g2_y, hw_c, ch2);
   pyr_up2_add_f(g1_y, g0_y, out_w, ch4, -1.0f);
   pyr_up2_add_f(g2_y, g1_y, hw_c, ch2, -1.0f);
   for (size_t i = 0; i < cn0; i++) { acc0_y[i] += w0[i] * g0_y[i]; acc0_w[i] += w0[i]; }
   for (size_t i = 0; i < cn1; i++) { acc1_y[i] += w1[i] * g1_y[i]; acc1_w[i] += w1[i]; }
   for (size_t i = 0; i < cn2; i++) { acc2_y[i] += w2[i] * g2_y[i]; acc2_w[i] += w2[i]; }

   /* 2-level Laplacian pyramid on native 4:2:0 half-res Chroma Cb & Cr */
   pyr_down2_f(c1_cb, c2_cb, hw_c, ch2);
   pyr_down2_f(c1_cr, c2_cr, hw_c, ch2);
   pyr_up2_add_f(c2_cb, c1_cb, hw_c, ch2, -1.0f);
   pyr_up2_add_f(c2_cr, c1_cr, hw_c, ch2, -1.0f);
   for (size_t i = 0; i < cn1; i++) {
    acc1_cb[i] += w1[i] * c1_cb[i];
    acc1_cr[i] += w1[i] * c1_cr[i];
   }
   for (size_t i = 0; i < cn2; i++) {
    acc2_cb[i] += w2[i] * c2_cb[i];
    acc2_cr[i] += w2[i] * c2_cr[i];
   }
  }

  /* Normalize & collapse Y (3-level) and Cb/Cr (2-level) pyramids */
  for (size_t i = 0; i < cn2; i++) {
   float inv = (acc2_w[i] > 1e-9f) ? (1.0f / acc2_w[i]) : 0.0f;
   acc2_y[i] *= inv; acc2_cb[i] *= inv; acc2_cr[i] *= inv;
  }
  for (size_t i = 0; i < cn1; i++) {
   float inv = (acc1_w[i] > 1e-9f) ? (1.0f / acc1_w[i]) : 0.0f;
   acc1_y[i] *= inv; acc1_cb[i] *= inv; acc1_cr[i] *= inv;
  }
  for (size_t i = 0; i < cn0; i++) {
   acc0_y[i] = (acc0_w[i] > 1e-9f) ? (acc0_y[i] / acc0_w[i]) : 0.0f;
  }
  pyr_up2_add_f(acc2_y,  acc1_y,  hw_c, ch2, +1.0f);
  pyr_up2_add_f(acc1_y,  acc0_y,  out_w, ch4, +1.0f);
  pyr_up2_add_f(acc2_cb, acc1_cb, hw_c, ch2, +1.0f);
  pyr_up2_add_f(acc2_cr, acc1_cr, hw_c, ch2, +1.0f);

  /* Emit clean interior rows [top_p .. top_p + (oy1 - oy0)) in 16-row JPEG MCU bands */
  uint32_t emit_h = oy1 - oy0;
  for (uint32_t r0 = 0; r0 < emit_h; r0 += 16u) {
   uint32_t bh = (r0 + 16u <= emit_h) ? 16u : (emit_h - r0);
   for (uint32_t y = 0; y < 16u; y++) {
    uint32_t sy = top_p + r0 + (y < bh ? y : (bh - 1u));
    const float *sy_row = acc0_y + (size_t)sy * out_w;
    uint8_t *dy_row = mcu_y + (size_t)y * out_w;
    for (uint32_t x = 0; x < out_w; x++) dy_row[x] = (uint8_t)clamp_i((int)(sy_row[x] + 0.5f), 0, 255);
   }
   for (uint32_t yc = 0; yc < 8u; yc++) {
    uint32_t sy = (top_p + r0) >> 1;
    uint32_t cy_i = sy + (yc * 2u < bh ? yc : ((bh - 1u) >> 1));
    const float *sb = acc1_cb + (size_t)cy_i * hw_c;
    const float *sr = acc1_cr + (size_t)cy_i * hw_c;
    uint8_t *db = mcu_cb_h + (size_t)yc * hw_c;
    uint8_t *dr = mcu_cr_h + (size_t)yc * hw_c;
    for (uint32_t x = 0; x < hw_c; x++) {
     db[x] = (uint8_t)clamp_i((int)(sb[x] + 128.5f), 0, 255);
     dr[x] = (uint8_t)clamp_i((int)(sr[x] + 128.5f), 0, 255);
    }
   }
   for (uint32_t mx = 0; mx < out_w; mx += 16u) {
    float blk8[64];
    for (int by = 0; by < 2; by++) {
     for (int bx = 0; bx < 2; bx++) {
      for (int y = 0; y < 8; y++) {
       const uint8_t *row = mcu_y + (size_t)(by * 8 + y) * out_w + mx + bx * 8;
       for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)row[x] - 128.0f;
      }
      sj_encode_8x8(&enc, blk8, inv_qy, &prev_dc[0], y_dc_c, y_dc_l, y_ac_c, y_ac_l);
     }
    }
    uint32_t mxc = mx >> 1;
    for (int y = 0; y < 8; y++) {
     const uint8_t *p0 = mcu_cb_h + (size_t)y * hw_c + mxc;
     for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)p0[x] - 128.0f;
    }
    sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[1], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
    for (int y = 0; y < 8; y++) {
     const uint8_t *p0 = mcu_cr_h + (size_t)y * hw_c + mxc;
     for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)p0[x] - 128.0f;
    }
    sj_encode_8x8(&enc, blk8, inv_qc, &prev_dc[2], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
    if (enc.pos >= 61440u) { enc_flushed += enc.pos; sj_flush(&enc); if (enc.err) { rc = R5_UHDR_ERR_IO; goto cleanup; } }
   }
  }
 }

 if (enc.bcnt > 0) sj_bits(&enc, 0x7fu, 8 - enc.bcnt);
 sj_byte(&enc, 0xffu); sj_byte(&enc, 0xd9u);
 enc_flushed += enc.pos;
 sj_flush(&enc);
 if (io->flush) (void)io->flush(io->ctx, fout);
 if (enc.err) { rc = R5_UHDR_ERR_IO; goto cleanup; }

 if (stats_out) {
  stats_out->frame_count   = count;
  stats_out->out_w         = out_w;
  stats_out->out_h         = out_h;
  stats_out->out_bytes     = enc_flushed;
  stats_out->max_scale_ppm = max_ppm;
  stats_out->max_shift_px  = max_spx;
 }
 rc = R5_UHDR_OK;

cleanup:
 if (out_open) io->close(io->ctx, fout);
 if (keep_open) {
  for (uint32_t i = 0; i < count; i++) if (dec_open[i]) mjpg_close(io, &decs[i]);
 }
 if (jbuf) io->free(io->ctx, jbuf);
 if (mcu_cr_h) io->free(io->ctx, mcu_cr_h);
 if (mcu_cb_h) io->free(io->ctx, mcu_cb_h);
 if (mcu_y) io->free(io->ctx, mcu_y);
 if (band_cr) io->free(io->ctx, band_cr);
 if (band_cb) io->free(io->ctx, band_cb);
 if (band_y) io->free(io->ctx, band_y);
 if (tmp) io->free(io->ctx, tmp);
 if (w2) io->free(io->ctx, w2);
 if (w1) io->free(io->ctx, w1);
 if (w0) io->free(io->ctx, w0);
 if (c2_cr) io->free(io->ctx, c2_cr);
 if (c2_cb) io->free(io->ctx, c2_cb);
 if (c1_cr) io->free(io->ctx, c1_cr);
 if (c1_cb) io->free(io->ctx, c1_cb);
 if (g2_y) io->free(io->ctx, g2_y);
 if (g1_y) io->free(io->ctx, g1_y);
 if (g0_y) io->free(io->ctx, g0_y);
 if (acc2_w) io->free(io->ctx, acc2_w);
 if (acc2_cr) io->free(io->ctx, acc2_cr);
 if (acc2_cb) io->free(io->ctx, acc2_cb);
 if (acc2_y) io->free(io->ctx, acc2_y);
 if (acc1_w) io->free(io->ctx, acc1_w);
 if (acc1_cr) io->free(io->ctx, acc1_cr);
 if (acc1_cb) io->free(io->ctx, acc1_cb);
 if (acc1_y) io->free(io->ctx, acc1_y);
 if (acc0_w) io->free(io->ctx, acc0_w);
 if (acc0_y) io->free(io->ctx, acc0_y);
 if (exif_seg) io->free(io->ctx, exif_seg);
 io->free(io->ctx, decs);
 return rc;
}

int r5_fstack_process(const r5_uhdr_io *io,
                      const char *const *paths,
                      uint32_t count,
                      int full_res,
                      const char *out_path,
                      r5_fstack_stats *stats_out) {
 return r5_fstack_process_ex(io, paths, count, full_res, 1u, out_path, stats_out);
}

/* ============================================================================
 * PART 2: Ultra-Low-RAM Strip-Streaming 4-Shot (61MP) / 16-Shot (240.8MP)
 *         Pixel Shift Multi-Shooting Synthesis (r5_pxshift_process)
 * ============================================================================ */

#define PS_MAX_TX      32u
#define PS_RING_MAX_H  100u /* Adaptive 100/68/36-row ring (96/64/32-row strips -> 3x fewer Fsys_Open!) */
#define PS_READ_BATCH  16u  /* 16-row ARW2 scratch (~150 KiB); comp=1 reads directly into ring! */
#define PS_CHUNK_SZ    8192u

/* Compact resumable LJ92 tile state (~240 bytes -> 16*20 = ~77 KiB total!) */
typedef struct {
 uint32_t file_pos;
 uint32_t file_end;
 uint64_t bbuf;
 int      bcnt;
 int32_t  row_first[4];
 uint32_t cur_y;
 uint16_t sw, sh;
 uint8_t  ncomp, prec, comp_ht[4];
 uint8_t  dht_cnts[4][16];
 uint8_t  dht_vals[4][24];
 uint8_t  dht_nv[4];
 uint8_t  valid;
} lj92_tile_st;

typedef struct {
 uint64_t handle;
 int      open;
 arw_info info;
 uint32_t *toffs, *tcnts;
 uint32_t tx_cnt, ty_cnt;
 int32_t  cur_ty;
 lj92_tile_st tiles[PS_MAX_TX];
 uint16_t sony_lut[2048];
 uint16_t *ring;       /* [ring_h * raw_w] circular raw row ring */
 int32_t  ring_ry[PS_RING_MAX_H];
} ps_arw_src;

static int lj92_tile_init_header(const r5_uhdr_io *io, uint64_t h,
                                 uint32_t tile_off, uint32_t tile_len,
                                 uint32_t tw, uint32_t th, lj92_tile_st *st) {
 u_zero(st, sizeof(*st));
 uint8_t hdr[512];
 uint32_t hlen = tile_len < sizeof(hdr) ? tile_len : (uint32_t)sizeof(hdr);
 if (hlen < 16u || io_read_at(io, h, tile_off, hdr, hlen)) return -1;
 if (hdr[0] != 0xffu || hdr[1] != 0xd8u) return -1;

 uint32_t pos = 2u;
 uint8_t comp_id[4] = {0};
 uint32_t sos_data = 0;
 while (pos + 4u <= hlen) {
  if (hdr[pos] != 0xffu) { pos++; continue; }
  while (pos < hlen && hdr[pos] == 0xffu) pos++;
  if (pos >= hlen) return -1;
  uint8_t m = hdr[pos++];
  if (m == 0xd9u) return -1;
  if (m == 0x00u || (m >= 0xd0u && m <= 0xd8u)) continue;
  if (pos + 2u > hlen) return -1;
  uint32_t slen = rd16be(hdr + pos); pos += 2u;
  if (slen < 2u || pos + slen - 2u > hlen) return -1;
  const uint8_t *p = hdr + pos;
  uint32_t pay = slen - 2u;
  pos += pay;

  if (m == 0xc4u) {
   uint32_t q = 0;
   while (q < pay) {
    if (q + 17u > pay) return -1;
    uint32_t tid = p[q++] & 15u;
    if (tid > 3u) return -1;
    uint32_t nv = 0;
    for (int i = 0; i < 16; i++) { st->dht_cnts[tid][i] = p[q + i]; nv += p[q + i]; }
    q += 16u;
    if (nv > 24u || q + nv > pay) return -1;
    for (uint32_t i = 0; i < nv; i++) st->dht_vals[tid][i] = p[q + i];
    st->dht_nv[tid] = (uint8_t)nv;
    q += nv;
   }
  } else if (m == 0xc3u) {
   if (pay < 6u) return -1;
   st->prec  = p[0];
   st->sh    = rd16be(p + 1);
   st->sw    = rd16be(p + 3);
   st->ncomp = p[5];
   if (st->prec < 8u || st->prec > 16u || !st->sw || !st->sh ||
       (st->ncomp != 1u && st->ncomp != 2u && st->ncomp != 4u)) return -1;
   if (pay != 6u + (uint32_t)st->ncomp * 3u) return -1;
   for (uint32_t i = 0; i < st->ncomp; i++) comp_id[i] = p[6u + i * 3u];
  } else if (m == 0xdau) {
   if (!st->ncomp || pay != 4u + (uint32_t)st->ncomp * 2u || p[0] != st->ncomp) return -1;
   for (uint32_t i = 0; i < st->ncomp; i++) {
    uint8_t cid = p[1u + i * 2u], td = p[2u + i * 2u] >> 4;
    uint32_t ci = 0;
    for (ci = 0; ci < st->ncomp; ci++) if (comp_id[ci] == cid) break;
    if (ci >= st->ncomp || td > 3u || !st->dht_nv[td]) return -1;
    st->comp_ht[ci] = td;
   }
   if (p[1u + (uint32_t)st->ncomp * 2u] != 1u) return -1;
   sos_data = pos;
   break;
  }
 }
 if (!sos_data) return -1;
 if (st->ncomp == 1u && (st->sw != tw || st->sh != th)) return -1;
 if (st->ncomp == 2u && (st->sw * 2u != tw || st->sh != th)) return -1;
 if (st->ncomp == 4u && (st->sw * 2u != tw || st->sh * 2u != th)) return -1;

 st->file_pos = tile_off + sos_data;
 st->file_end = tile_off + tile_len;
 int32_t init_p = 1 << (st->prec - 1u);
 for (int c = 0; c < 4; c++) st->row_first[c] = init_p;
 st->cur_y = 0u;
 st->valid = 1u;
 return 0;
}

/* Advance resumable LJ92 tile by `n_bayer_rows` (must be even when ncomp==4) */
static int lj92_tile_advance_rows(const r5_uhdr_io *io, uint64_t h, lj92_tile_st *st,
                                  huff_dec ht[4], uint8_t *cbuf,
                                  uint16_t *ring, uint32_t ring_h, uint32_t raw_w,
                                  uint32_t tile_x0, uint32_t tile_y0,
                                  uint32_t bayer_y_start, uint32_t n_bayer_rows) {
 if (!st->valid) return -1;
 for (int t = 0; t < 4; t++) {
  if (st->dht_nv[t]) {
   if (huff_build(&ht[t], st->dht_cnts[t], st->dht_vals[t], st->dht_nv[t])) return -1;
  } else {
   ht[t].valid = 0;
  }
 }

 uint32_t step_y = (st->ncomp == 4u) ? 2u : 1u;
 uint32_t target_sy = (bayer_y_start + n_bayer_rows - tile_y0 + step_y - 1u) / step_y;
 if (target_sy > st->sh) target_sy = st->sh;
 if (st->cur_y >= target_sy) return 0;

 /* Buffered bitstream reader over [st->file_pos .. st->file_end) */
 uint32_t fpos = st->file_pos, fend = st->file_end;
 uint32_t cpos = 0, clen = 0;
 uint64_t bbuf = st->bbuf;
 int bcnt = st->bcnt;

 #define LJ_FILL() do { \
  while (bcnt <= 56) { \
   if (cpos >= clen) { \
    if (fpos >= fend) { bcnt += 8; continue; } \
    uint32_t want = fend - fpos; if (want > PS_CHUNK_SZ) want = PS_CHUNK_SZ; \
    if (io_read_at(io, h, fpos, cbuf, want)) return -1; \
    fpos += want; cpos = 0; clen = want; \
   } \
   uint8_t b = cbuf[cpos++]; \
   if (b == 0xffu) { \
    if (cpos >= clen) { \
     if (fpos >= fend) { b = 0; } else { \
      uint32_t want = fend - fpos; if (want > PS_CHUNK_SZ) want = PS_CHUNK_SZ; \
      if (io_read_at(io, h, fpos, cbuf, want)) return -1; \
      fpos += want; cpos = 0; clen = want; \
     } \
    } \
    uint8_t b2 = (cpos < clen) ? cbuf[cpos++] : 0; \
    if (b2 != 0x00u) { b = 0; } \
   } \
   bbuf |= ((uint64_t)b) << (56 - bcnt); \
   bcnt += 8; \
  } \
 } while (0)

 #define LJ_DEC(hd_ptr, out_sym) do { \
  if (bcnt < 16) LJ_FILL(); \
  uint16_t _fe = (hd_ptr)->fast[(uint32_t)(bbuf >> 54)]; \
  if (_fe) { (out_sym) = _fe & 0xff; int _fl = _fe >> 8; bbuf <<= _fl; bcnt -= _fl; } \
  else { \
   uint32_t _code = 0; int _s = -1; \
   for (int _l = 1; _l <= 16; _l++) { \
    if (bcnt < 1) LJ_FILL(); \
    _code = (_code << 1) | (uint32_t)(bbuf >> 63); bbuf <<= 1; bcnt--; \
    if ((int32_t)_code <= (hd_ptr)->maxcode[_l]) { \
     int _idx = (int)_code + (hd_ptr)->valoffset[_l]; \
     if (_idx >= 0 && _idx < 256) _s = (hd_ptr)->vals[_idx]; \
     break; \
    } \
   } \
   (out_sym) = _s; \
  } \
 } while (0)

 for (; st->cur_y < target_sy; st->cur_y++) {
  uint32_t by0 = tile_y0 + st->cur_y * step_y;
  uint16_t *r0 = ring + (size_t)(by0 % ring_h) * raw_w + tile_x0;
  uint16_t *r1 = (step_y == 2u) ? (ring + (size_t)((by0 + 1u) % ring_h) * raw_w + tile_x0) : 0;
  if (st->ncomp == 4u) {
   int32_t c0 = st->row_first[0], c1 = st->row_first[1], c2 = st->row_first[2], c3 = st->row_first[3];
   const huff_dec *h0 = &ht[st->comp_ht[0]], *h1 = &ht[st->comp_ht[1]];
   const huff_dec *h2 = &ht[st->comp_ht[2]], *h3 = &ht[st->comp_ht[3]];
   for (uint32_t x = 0; x < st->sw; x++) {
    int s, diff;
    if (bcnt < 32) LJ_FILL();
    LJ_DEC(h0, s); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { bbuf <<= s; bcnt -= s; }
    c0 = (c0 + diff) & 0xffff; if (tile_x0 + x * 2u < raw_w) r0[x * 2u] = (uint16_t)c0;

    if (bcnt < 32) LJ_FILL();
    LJ_DEC(h1, s); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { bbuf <<= s; bcnt -= s; }
    c1 = (c1 + diff) & 0xffff; if (tile_x0 + x * 2u + 1u < raw_w) r0[x * 2u + 1u] = (uint16_t)c1;

    if (bcnt < 32) LJ_FILL();
    LJ_DEC(h2, s); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { bbuf <<= s; bcnt -= s; }
    c2 = (c2 + diff) & 0xffff; if (tile_x0 + x * 2u < raw_w) r1[x * 2u] = (uint16_t)c2;

    if (bcnt < 32) LJ_FILL();
    LJ_DEC(h3, s); if (s < 0 || s > 16) return -1;
    diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(bbuf >> (64 - s)), s)) : 0;
    if (s && s < 16) { bbuf <<= s; bcnt -= s; }
    c3 = (c3 + diff) & 0xffff; if (tile_x0 + x * 2u + 1u < raw_w) r1[x * 2u + 1u] = (uint16_t)c3;

    if (x == 0u) { st->row_first[0] = c0; st->row_first[1] = c1; st->row_first[2] = c2; st->row_first[3] = c3; }
   }
  } else {
   int32_t cur[2] = { st->row_first[0], st->row_first[1] };
   for (uint32_t x = 0; x < st->sw; x++) {
    for (uint32_t c = 0; c < st->ncomp; c++) {
     int s;
     if (bcnt < 32) LJ_FILL();
     LJ_DEC(&ht[st->comp_ht[c]], s); if (s < 0 || s > 16) return -1;
     int diff = s ? ((s == 16) ? 32768 : jb_extend((uint32_t)(bbuf >> (64 - s)), s)) : 0;
     if (s && s < 16) { bbuf <<= s; bcnt -= s; }
     cur[c] = (cur[c] + diff) & 0xffff;
     if (x == 0u) st->row_first[c] = cur[c];
     uint32_t dx = x * st->ncomp + c;
     if (tile_x0 + dx < raw_w) r0[dx] = (uint16_t)cur[c];
    }
   }
  }
 }
 #undef LJ_DEC
 #undef LJ_FILL

 /* Save exact unread byte position back into tile state */
 st->file_pos = fpos - (clen - cpos);
 st->bbuf = bbuf;
 st->bcnt = bcnt;
 return 0;
}

static int ps_src_ensure_rows(const r5_uhdr_io *io, ps_arw_src *src, const char *path,
                              uint32_t ring_h, uint32_t y_beg, uint32_t y_end,
                              huff_dec ht[4], uint8_t *cbuf, uint8_t *raw_row_buf) {
 if (y_end >= src->info.raw_h) y_end = src->info.raw_h - 1u;
 int need = 0;
 for (uint32_t y = y_beg; y <= y_end; y++) {
  if (src->ring_ry[y % ring_h] != (int32_t)y) { need = 1; break; }
 }
 if (!need) return 0;

 int temp_open = 0;
 if (!src->open) {
  if (io->open_ro(io->ctx, path, &src->handle)) return -1;
  temp_open = 1;
 }
 int ret = 0;
 if (src->info.compression == 7u) {
  for (uint32_t y = y_beg; y <= y_end; ) {
   uint32_t slot = y % ring_h;
   if (src->ring_ry[slot] == (int32_t)y) { y++; continue; }
   uint32_t ty = y / src->info.tile_h;
   uint32_t tile_y0 = ty * src->info.tile_h;
   uint32_t tile_y1 = tile_y0 + src->info.tile_h;
   if (tile_y1 > src->info.raw_h) tile_y1 = src->info.raw_h;
   if ((int32_t)ty != src->cur_ty) {
    for (uint32_t tx = 0; tx < src->tx_cnt; tx++) {
     uint32_t idx = ty * src->tx_cnt + tx;
     if (lj92_tile_init_header(io, src->handle, src->toffs[idx], src->tcnts[idx],
                               src->info.tile_w, src->info.tile_h, &src->tiles[tx])) {
      ret = -1; goto out_close;
     }
    }
    src->cur_ty = (int32_t)ty;
   }
   uint32_t batch_end = y_end + 1u;
   if (batch_end > tile_y1) batch_end = tile_y1;
   /* Keep even count when ncomp == 4 */
   uint32_t n_rows = batch_end - y;
   if ((src->tiles[0].ncomp == 4u) && (n_rows & 1u) && (y + n_rows < tile_y1)) n_rows++;
   if (n_rows > ring_h) n_rows = ring_h & ~1u;
   for (uint32_t tx = 0; tx < src->tx_cnt; tx++) {
    if (lj92_tile_advance_rows(io, src->handle, &src->tiles[tx], ht, cbuf,
                               src->ring, ring_h, src->info.raw_w,
                               tx * src->info.tile_w, tile_y0, y, n_rows)) {
     ret = -1; goto out_close;
    }
   }
   for (uint32_t k = 0; k < n_rows; k++) src->ring_ry[(y + k) % ring_h] = (int32_t)(y + k);
   y += n_rows;
  }
 } else if (src->info.compression == 1u) {
  uint32_t raw_w = src->info.raw_w;
  uint32_t stride = raw_w * 2u;
  /* Zero-copy direct-to-ring contiguous reads (at most 2 seeks per strip across ring wrap!) */
  for (uint32_t y = y_beg; y <= y_end; ) {
   uint32_t slot = y % ring_h;
   if (src->ring_ry[slot] == (int32_t)y) { y++; continue; }
   uint32_t max_run = ring_h - slot;
   uint32_t y1 = y;
   while (y1 < y_end && (y1 - y + 1u) < max_run &&
          src->ring_ry[(y1 + 1u) % ring_h] != (int32_t)(y1 + 1u)) y1++;
   uint32_t nbatch = y1 - y + 1u;
   uint16_t *dst = src->ring + (size_t)slot * raw_w;
   if (io_read_at(io, src->handle, (uint64_t)src->info.strip_off + (uint64_t)y * stride,
                  dst, nbatch * stride)) {
    ret = -1; goto out_close;
   }
   size_t n_px = (size_t)nbatch * raw_w;
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
   for (size_t i = 0; i < n_px; i++) dst[i] &= 0x3fffu;
#else
   const uint8_t *rb = (const uint8_t *)dst;
   for (size_t i = 0; i < n_px; i++) dst[i] = rd16le(rb + i * 2u) & 0x3fffu;
#endif
   for (uint32_t b = 0; b < nbatch; b++) src->ring_ry[slot + b] = (int32_t)(y + b);
   y = y1 + 1u;
  }
 } else {
  uint32_t stride = src->info.raw_w;
  /* 16-row batched ARW2 reads (chunked at 64 KiB inside io_read_at) */
  for (uint32_t y = y_beg; y <= y_end; ) {
   if (src->ring_ry[y % ring_h] == (int32_t)y) { y++; continue; }
   uint32_t y1 = y;
   while (y1 < y_end && (y1 - y + 1u) < PS_READ_BATCH &&
          src->ring_ry[(y1 + 1u) % ring_h] != (int32_t)(y1 + 1u)) y1++;
   uint32_t nbatch = y1 - y + 1u;
   if (io_read_at(io, src->handle, (uint64_t)src->info.strip_off + (uint64_t)y * stride,
                  raw_row_buf, nbatch * stride)) {
    ret = -1; goto out_close;
   }
   for (uint32_t b = 0; b < nbatch; b++) {
    uint32_t ry = y + b;
    uint32_t slot = ry % ring_h;
    uint16_t *dst = src->ring + (size_t)slot * src->info.raw_w;
    decode_arw2_row(raw_row_buf + (size_t)b * stride, dst, src->info.raw_w, src->sony_lut);
    src->ring_ry[slot] = (int32_t)ry;
   }
   y = y1 + 1u;
  }
 }
out_close:
 if (temp_open) io->close(io->ctx, src->handle);
 return ret;
}

static void ps_write_jpeg_headers(sjenc *enc, uint32_t w, uint32_t h, uint16_t orient, const char *desc) {
 uint8_t soi[2] = { 0xff, 0xd8 }; sj_bytes(enc, soi, 2);
 /* Clean minimal APP1 EXIF with ImageDescription + Make/Model/Orientation/Software */
 uint8_t app1[166]; u_zero(app1, sizeof(app1));
 app1[0] = 0xff; app1[1] = 0xe1; wr16be(app1 + 2, 164);
 u_copy(app1 + 4, "Exif\0\0", 6);
 uint8_t *t = app1 + 10; /* TIFF base (156 bytes) */
 t[0] = 'I'; t[1] = 'I'; t[2] = 42; t[3] = 0; t[4] = 8;
 /* 5 IFD0 tags (ascending): ImageDescription (0x10e), Make (0x10f), Model (0x110), Orientation (0x112), Software (0x131) */
 t[8] = 5;
 uint32_t dlen = 0;
 if (desc) { while (dlen < 47u && desc[dlen]) { t[108u + dlen] = (uint8_t)desc[dlen]; dlen++; } }
 t[108u + dlen] = 0; dlen++;
 /* Tag 0: ImageDescription @ +108 (or inline if <= 4 bytes per TIFF spec) */
 t[10] = 0x0e; t[11] = 0x01; t[12] = 2; t[14] = (uint8_t)dlen;
 if (dlen > 4u) t[18] = 108;
 else for (uint32_t k = 0; k < dlen; k++) t[18u + k] = t[108u + k];
 /* Tag 1: Make "SONY" @ +74 (5 bytes) */
 t[22] = 0x0f; t[23] = 0x01; t[24] = 2; t[26] = 5; t[30] = 74;
 /* Tag 2: Model "ILCE-7RM5" @ +80 (10 bytes) */
 t[34] = 0x10; t[35] = 0x01; t[36] = 2; t[38] = 10; t[42] = 80;
 /* Tag 3: Orientation (inline short) */
 t[46] = 0x12; t[47] = 0x01; t[48] = 3; t[50] = 1; t[54] = (uint8_t)(orient >= 1u && orient <= 8u ? orient : 1u);
 /* Tag 4: Software "R5-PXSHIFT-4.19" @ +92 (16 bytes) */
 t[58] = 0x31; t[59] = 0x01; t[60] = 2; t[62] = 16; t[66] = 92;
 u_copy(t + 74, "SONY", 5);
 u_copy(t + 80, "ILCE-7RM5", 10);
 u_copy(t + 92, "R5-PXSHIFT-4.19", 16);
 sj_bytes(enc, app1, 166);
 {
  uint8_t dqt[69]; dqt[0] = 0xff; dqt[1] = 0xdb; wr16be(dqt + 2, 67);
  dqt[4] = 0; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_y_nat[zigzag[i]]; sj_bytes(enc, dqt, 69);
  dqt[4] = 1; for (int i = 0; i < 64; i++) dqt[5 + i] = q94_c_nat[zigzag[i]]; sj_bytes(enc, dqt, 69);
 }
 {
  uint8_t sof[19] = { 0xff, 0xc0, 0, 17, 8, 0, 0, 0, 0, 3, 1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1 };
  wr16be(sof + 5, (uint16_t)h); wr16be(sof + 7, (uint16_t)w); sj_bytes(enc, sof, 19);
 }
 {
  uint8_t h5[5] = { 0xff, 0xc4, 0, 0, 0 };
  h5[3] = 31;  h5[4] = 0x00; sj_bytes(enc, h5, 5); sj_bytes(enc, dc_bits, 16); sj_bytes(enc, dc_vals, 12);
  h5[3] = 181; h5[4] = 0x10; sj_bytes(enc, h5, 5); sj_bytes(enc, ac_bits, 16); sj_bytes(enc, ac_vals, 162);
  h5[3] = 31;  h5[4] = 0x01; sj_bytes(enc, h5, 5); sj_bytes(enc, dc_c_bits, 16); sj_bytes(enc, dc_c_vals, 12);
  h5[3] = 181; h5[4] = 0x11; sj_bytes(enc, h5, 5); sj_bytes(enc, ac_c_bits, 16); sj_bytes(enc, ac_c_vals, 162);
 }
 { uint8_t sos[14] = { 0xff, 0xda, 0, 12, 3, 1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0 }; sj_bytes(enc, sos, 14); }
}

static void ps_emit_mcu_band(sjenc *enc, uint32_t *flushed,
                             const uint8_t *my, const uint8_t *mb, const uint8_t *mr,
                             uint32_t w, const float inv_qy[64], const float inv_qc[64],
                             int prev_dc[3],
                             const uint16_t y_dc_c[256], const uint8_t y_dc_l[256],
                             const uint16_t y_ac_c[256], const uint8_t y_ac_l[256],
                             const uint16_t c_dc_c[256], const uint8_t c_dc_l[256],
                             const uint16_t c_ac_c[256], const uint8_t c_ac_l[256]) {
 float blk8[64];
 for (uint32_t mx = 0; mx < w; mx += 16u) {
  for (int by = 0; by < 2; by++) {
   for (int bx = 0; bx < 2; bx++) {
    for (int y = 0; y < 8; y++) {
     const uint8_t *row = my + (size_t)(by * 8 + y) * w + mx + bx * 8;
     for (int x = 0; x < 8; x++) blk8[y * 8 + x] = (float)row[x] - 128.0f;
    }
    sj_encode_8x8(enc, blk8, inv_qy, &prev_dc[0], y_dc_c, y_dc_l, y_ac_c, y_ac_l);
   }
  }
  for (int y = 0; y < 8; y++) {
   const uint8_t *p0 = mb + (size_t)(y * 2) * w + mx, *p1 = p0 + w;
   for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(p0[x*2]+p0[x*2+1]+p1[x*2]+p1[x*2+1]) - 128.0f;
  }
  sj_encode_8x8(enc, blk8, inv_qc, &prev_dc[1], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
  for (int y = 0; y < 8; y++) {
   const uint8_t *p0 = mr + (size_t)(y * 2) * w + mx, *p1 = p0 + w;
   for (int x = 0; x < 8; x++) blk8[y * 8 + x] = 0.25f * (float)(p0[x*2]+p0[x*2+1]+p1[x*2]+p1[x*2+1]) - 128.0f;
  }
  sj_encode_8x8(enc, blk8, inv_qc, &prev_dc[2], c_dc_c, c_dc_l, c_ac_c, c_ac_l);
  if (enc->pos >= 61440u) { *flushed += enc->pos; sj_flush(enc); if (enc->err) return; }
 }
}

static inline __attribute__((always_inline)) int ps_srgb_lookup(const uint8_t *lut, float v4096) {
 if (__builtin_expect(v4096 <= 0.0f, 0)) return 0;
 if (__builtin_expect(v4096 < 8192.5f, 1)) return lut[(int)(v4096 + 0.5f)];
 if (v4096 < 8724.0f)  return 251;
 if (v4096 < 10895.0f) return 252;
 if (v4096 < 17285.0f) return 253;
 if (v4096 < 43418.0f) return 254;
 return 255;
}

/* Pass 1: Demosaic Frame-0 bilinear + 3x3 same-channel Green spread (zero color bias,
 * catches Nyquist/diagonal/step edges so static high-freq detail never false-triggers motion!) */
static __attribute__((noinline)) void ps_demosaic_f0_row(
  const uint16_t * restrict q0m, const uint16_t * restrict q00, const uint16_t * restrict q0p,
  uint32_t base_w, uint32_t pr, float blk0, float blk1, float blk3,
  float * restrict f0_g, float * restrict f0_rg, float * restrict f0_bg, float * restrict f0_sp) {
 #define PS_MM5(a, b, c, d, e) do { \
  uint16_t _lo = (a), _hi = (a); \
  if ((b) < _lo) _lo = (b); else if ((b) > _hi) _hi = (b); \
  if ((c) < _lo) _lo = (c); else if ((c) > _hi) _hi = (c); \
  if ((d) < _lo) _lo = (d); else if ((d) > _hi) _hi = (d); \
  if ((e) < _lo) _lo = (e); else if ((e) > _hi) _hi = (e); \
  sp = (float)(_hi - _lo); \
 } while (0)
 #define PS_MM4(a, b, c, d) do { \
  uint16_t _lo = (a), _hi = (a); \
  if ((b) < _lo) _lo = (b); else if ((b) > _hi) _hi = (b); \
  if ((c) < _lo) _lo = (c); else if ((c) > _hi) _hi = (c); \
  if ((d) < _lo) _lo = (d); else if ((d) > _hi) _hi = (d); \
  sp = (float)(_hi - _lo); \
 } while (0)

 if (!pr) {
  for (uint32_t dx = 0; dx < base_w; dx += 2u) {
   float sp;
   /* Even dx: Gr site (5 Green sites in 3x3: center + 4 corners) */
   float r = 0.5f * (float)(q00[dx] + q00[dx + 2u]) - blk0;
   float g = (float)q00[dx + 1u] - blk1;
   float b = 0.5f * (float)(q0m[dx + 1u] + q0p[dx + 1u]) - blk3;
   if (r < 0.0f) r = 0.0f; if (g < 0.0f) g = 0.0f; if (b < 0.0f) b = 0.0f;
   PS_MM5(q00[dx + 1u], q0m[dx], q0m[dx + 2u], q0p[dx], q0p[dx + 2u]);
   f0_g[dx] = g; f0_rg[dx] = r - g; f0_bg[dx] = b - g; f0_sp[dx] = sp;
   /* Odd dx+1: R site (4 orthogonal Green sites in 3x3) */
   uint32_t dx1 = dx + 1u;
   r = (float)q00[dx1 + 1u] - blk0;
   g = 0.25f * (float)(q00[dx1] + q00[dx1 + 2u] + q0m[dx1 + 1u] + q0p[dx1 + 1u]) - blk1;
   b = 0.25f * (float)(q0m[dx1] + q0m[dx1 + 2u] + q0p[dx1] + q0p[dx1 + 2u]) - blk3;
   if (r < 0.0f) r = 0.0f; if (g < 0.0f) g = 0.0f; if (b < 0.0f) b = 0.0f;
   PS_MM4(q00[dx1], q00[dx1 + 2u], q0m[dx1 + 1u], q0p[dx1 + 1u]);
   f0_g[dx1] = g; f0_rg[dx1] = r - g; f0_bg[dx1] = b - g; f0_sp[dx1] = sp;
  }
 } else {
  for (uint32_t dx = 0; dx < base_w; dx += 2u) {
   float sp;
   /* Even dx: B site (4 orthogonal Green sites in 3x3) */
   float r = 0.25f * (float)(q0m[dx] + q0m[dx + 2u] + q0p[dx] + q0p[dx + 2u]) - blk0;
   float g = 0.25f * (float)(q00[dx] + q00[dx + 2u] + q0m[dx + 1u] + q0p[dx + 1u]) - blk1;
   float b = (float)q00[dx + 1u] - blk3;
   if (r < 0.0f) r = 0.0f; if (g < 0.0f) g = 0.0f; if (b < 0.0f) b = 0.0f;
   PS_MM4(q00[dx], q00[dx + 2u], q0m[dx + 1u], q0p[dx + 1u]);
   f0_g[dx] = g; f0_rg[dx] = r - g; f0_bg[dx] = b - g; f0_sp[dx] = sp;
   /* Odd dx+1: Gb site (5 Green sites in 3x3: center + 4 corners) */
   uint32_t dx1 = dx + 1u;
   r = 0.5f * (float)(q0m[dx1 + 1u] + q0p[dx1 + 1u]) - blk0;
   g = (float)q00[dx1 + 1u] - blk1;
   b = 0.5f * (float)(q00[dx1] + q00[dx1 + 2u]) - blk3;
   if (r < 0.0f) r = 0.0f; if (g < 0.0f) g = 0.0f; if (b < 0.0f) b = 0.0f;
   PS_MM5(q00[dx1 + 1u], q0m[dx1], q0m[dx1 + 2u], q0p[dx1], q0p[dx1 + 2u]);
   f0_g[dx1] = g; f0_rg[dx1] = r - g; f0_bg[dx1] = b - g; f0_sp[dx1] = sp;
  }
 }
 #undef PS_MM5
 #undef PS_MM4
}

/* Pass 2: Synthesize ONE Pixel-Shift group row with 4-wide NEON SIMD & zero-division static fast path */
static __attribute__((noinline)) void ps_synth_group_row(
  const uint16_t * restrict p0, const uint16_t * restrict p1,
  const uint16_t * restrict p2, const uint16_t * restrict p3,
  const float * restrict f0_g, const float * restrict f0_rg, const float * restrict f0_bg,
  const float * restrict f0_sp,
  uint32_t base_w, uint32_t out_stride,
  const float blk[4], const float MS[3][3], const uint8_t * restrict srgb_lut,
  uint8_t * restrict dy, uint8_t * restrict db, uint8_t * restrict dr_out,
  uint64_t *motion_px) {
 const float b0 = blk[0], b1 = blk[1], b2 = blk[2], b3 = blk[3];
 const float m00 = MS[0][0], m01 = MS[0][1], m02 = MS[0][2];
 const float m10 = MS[1][0], m11 = MS[1][1], m12 = MS[1][2];
 const float m20 = MS[2][0], m21 = MS[2][1], m22 = MS[2][2];
 uint64_t mpx = 0;

#if defined(__clang__)
 typedef float ps_f4 __attribute__((ext_vector_type(4)));
 typedef int32_t ps_i4 __attribute__((ext_vector_type(4)));
 const ps_f4 vz = (ps_f4)(0.0f);
 const ps_f4 vb0 = (ps_f4)(b0), vb1 = (ps_f4)(b1), vb2 = (ps_f4)(b2), vb3 = (ps_f4)(b3);
 const ps_f4 vm00 = (ps_f4)(m00), vm01 = (ps_f4)(m01), vm02 = (ps_f4)(m02);
 const ps_f4 vm10 = (ps_f4)(m10), vm11 = (ps_f4)(m11), vm12 = (ps_f4)(m12);
 const ps_f4 vm20 = (ps_f4)(m20), vm21 = (ps_f4)(m21), vm22 = (ps_f4)(m22);
 const ps_f4 vhalf = (ps_f4)(0.5f);
 const ps_f4 v140 = (ps_f4)(140.0f), v220 = (ps_f4)(220.0f), v260 = (ps_f4)(260.0f);
 const ps_f4 vt18 = (ps_f4)(0.18f), vt16 = (ps_f4)(0.16f), vt38 = (ps_f4)(0.38f);
 const ps_f4 vsp_k = (ps_f4)(1.65f);
 const ps_f4 vhi = (ps_f4)(8192.5f);
 float prev_psG = -1.0f;

 for (uint32_t dx = 0; dx < base_w; dx += 4u) {
  ps_f4 ps_R  = (ps_f4){ (float)p0[dx], (float)p1[dx+1u], (float)p0[dx+2u], (float)p1[dx+3u] } - vb0;
  ps_f4 ps_Gr = (ps_f4){ (float)p1[dx], (float)p0[dx+1u], (float)p1[dx+2u], (float)p0[dx+3u] } - vb1;
  ps_f4 ps_Gb = (ps_f4){ (float)p2[dx], (float)p3[dx+1u], (float)p2[dx+2u], (float)p3[dx+3u] } - vb2;
  ps_f4 ps_B  = (ps_f4){ (float)p3[dx], (float)p2[dx+1u], (float)p3[dx+2u], (float)p2[dx+3u] } - vb3;
  ps_R  = ps_R  > vz ? ps_R  : vz;
  ps_Gr = ps_Gr > vz ? ps_Gr : vz;
  ps_Gb = ps_Gb > vz ? ps_Gb : vz;
  ps_B  = ps_B  > vz ? ps_B  : vz;

  ps_f4 ps_G = (ps_Gr + ps_Gb) * vhalf;
  ps_f4 fg  = (ps_f4){ f0_g[dx],  f0_g[dx+1u],  f0_g[dx+2u],  f0_g[dx+3u] };
  ps_f4 frg = (ps_f4){ f0_rg[dx], f0_rg[dx+1u], f0_rg[dx+2u], f0_rg[dx+3u] };
  ps_f4 fbg = (ps_f4){ f0_bg[dx], f0_bg[dx+1u], f0_bg[dx+2u], f0_bg[dx+3u] };
  ps_f4 fsp = (ps_f4){ f0_sp[dx], f0_sp[dx+1u], f0_sp[dx+2u], f0_sp[dx+3u] };

  ps_f4 gd = ps_Gr - ps_Gb; gd = gd < vz ? -gd : gd;
  ps_f4 g_den = ps_G + v140;
  /* Compute static true-Green horizontal gradient ONLY from motion-free sites (gd <= 0.18*g_den) */
  ps_f4 g_cln = (gd > vt18 * g_den) ? fg : ps_G;
  float g0_s = g_cln[0], g1_s = g_cln[1], g2_s = g_cln[2], g3_s = g_cln[3];
  float d0 = (prev_psG >= 0.0f) ? (g0_s > prev_psG ? g0_s - prev_psG : prev_psG - g0_s) : 0.0f;
  float d1 = g1_s > g0_s ? g1_s - g0_s : g0_s - g1_s;
  float d2 = g2_s > g1_s ? g2_s - g1_s : g1_s - g2_s;
  float d3 = g3_s > g2_s ? g3_s - g2_s : g2_s - g3_s;
  prev_psG = g3_s;
  ps_f4 ps_gg = (ps_f4){ d0 > d1 ? d0 : d1, d1 > d2 ? d1 : d2, d2 > d3 ? d2 : d3, d2 > d3 ? d2 : d3 };
  fsp = fsp > ps_gg ? fsp : ps_gg;

  ps_f4 cd_r = (ps_R - ps_G) - frg; cd_r = cd_r < vz ? -cd_r : cd_r;
  ps_f4 cd_b = (ps_B - ps_G) - fbg; cd_b = cd_b < vz ? -cd_b : cd_b;
  ps_f4 cd_m = cd_r > cd_b ? cd_r : cd_b;
  ps_f4 dg0 = ps_G - fg; dg0 = dg0 < vz ? -dg0 : dg0;

  /* Same-site Green diff (gd) is 100% immune to static Nyquist aliasing;
   * Frame-0 bilinear diff (cd_m/dg0) allows local 3x3 Green spread so static fine detail keeps true RGB! */
  ps_f4 sum_g = ps_G + fg;
  ps_f4 sp_allow = fsp * vsp_k;
  ps_f4 cd_eff = cd_m - sp_allow;
  ps_f4 dg_eff = dg0 - sp_allow;
  ps_i4 m_any = (gd > vt18 * g_den) | (cd_eff > vt16 * (sum_g + v220)) | (dg_eff > vt38 * (sum_g + v260));
  if (__builtin_expect((m_any[0] | m_any[1] | m_any[2] | m_any[3]) != 0, 0)) {
   for (int j = 0; j < 4; j++) {
    if (!m_any[j]) continue;
    float sg = sum_g[j];
    float mot = smoothstepf(0.18f, 0.38f, gd[j] / g_den[j]);
    if (cd_eff[j] > 0.0f) {
     float mot_c = smoothstepf(0.16f, 0.34f, cd_eff[j] / (sg + 220.0f));
     if (mot_c > mot) mot = mot_c;
    }
    if (dg_eff[j] > 0.0f) {
     float mot_l = smoothstepf(0.38f, 0.65f, dg_eff[j] / (sg + 260.0f));
     if (mot_l > mot) mot = mot_l;
    }
    if (mot > 0.25f) mpx++;
    if (mot > 0.01f) {
     float fg_j = fg[j];
     ps_R[j] += mot * ((frg[j] + fg_j) - ps_R[j]);
     ps_G[j] += mot * (fg_j - ps_G[j]);
     ps_B[j] += mot * ((fbg[j] + fg_j) - ps_B[j]);
    }
   }
  }

  ps_f4 R = vm00 * ps_R + vm01 * ps_G + vm02 * ps_B;
  ps_f4 G = vm10 * ps_R + vm11 * ps_G + vm12 * ps_B;
  ps_f4 B = vm20 * ps_R + vm21 * ps_G + vm22 * ps_B;
  ps_i4 hi = (R >= vhi) | (G >= vhi) | (B >= vhi);
  ps_i4 sr8, sg8, sb8;
  if (__builtin_expect((hi[0] | hi[1] | hi[2] | hi[3]) == 0, 1)) {
   R = (R > vz ? R : vz) + vhalf;
   G = (G > vz ? G : vz) + vhalf;
   B = (B > vz ? B : vz) + vhalf;
   ps_i4 ir = __builtin_convertvector(R, ps_i4);
   ps_i4 ig = __builtin_convertvector(G, ps_i4);
   ps_i4 ib = __builtin_convertvector(B, ps_i4);
   sr8 = (ps_i4){ srgb_lut[ir[0]], srgb_lut[ir[1]], srgb_lut[ir[2]], srgb_lut[ir[3]] };
   sg8 = (ps_i4){ srgb_lut[ig[0]], srgb_lut[ig[1]], srgb_lut[ig[2]], srgb_lut[ig[3]] };
   sb8 = (ps_i4){ srgb_lut[ib[0]], srgb_lut[ib[1]], srgb_lut[ib[2]], srgb_lut[ib[3]] };
  } else {
   sr8 = (ps_i4){ ps_srgb_lookup(srgb_lut, R[0]), ps_srgb_lookup(srgb_lut, R[1]),
                  ps_srgb_lookup(srgb_lut, R[2]), ps_srgb_lookup(srgb_lut, R[3]) };
   sg8 = (ps_i4){ ps_srgb_lookup(srgb_lut, G[0]), ps_srgb_lookup(srgb_lut, G[1]),
                  ps_srgb_lookup(srgb_lut, G[2]), ps_srgb_lookup(srgb_lut, G[3]) };
   sb8 = (ps_i4){ ps_srgb_lookup(srgb_lut, B[0]), ps_srgb_lookup(srgb_lut, B[1]),
                  ps_srgb_lookup(srgb_lut, B[2]), ps_srgb_lookup(srgb_lut, B[3]) };
  }
  ps_i4 vy = ( 77 * sr8 + 150 * sg8 +  29 * sb8 + 128) >> 8;
  ps_i4 vb = ((-43 * sr8 -  85 * sg8 + 128 * sb8 + 128) >> 8) + 128;
  ps_i4 vr = ((128 * sr8 - 107 * sg8 -  21 * sb8 + 128) >> 8) + 128;
  dy[0] = (uint8_t)vy[0]; dy[out_stride] = (uint8_t)vy[1];
  dy[out_stride*2u] = (uint8_t)vy[2]; dy[out_stride*3u] = (uint8_t)vy[3];
  db[0] = (uint8_t)vb[0]; db[out_stride] = (uint8_t)vb[1];
  db[out_stride*2u] = (uint8_t)vb[2]; db[out_stride*3u] = (uint8_t)vb[3];
  dr_out[0] = (uint8_t)vr[0]; dr_out[out_stride] = (uint8_t)vr[1];
  dr_out[out_stride*2u] = (uint8_t)vr[2]; dr_out[out_stride*3u] = (uint8_t)vr[3];
  dy += out_stride * 4u; db += out_stride * 4u; dr_out += out_stride * 4u;
 }
#else
 float prev_psG = -1.0f;
 #define PS_DO_PX(vR, vGr, vGb, vB, idx) do { \
  float ps_R  = (float)(vR)  - b0; if (ps_R  < 0.0f) ps_R  = 0.0f; \
  float ps_Gr = (float)(vGr) - b1; if (ps_Gr < 0.0f) ps_Gr = 0.0f; \
  float ps_Gb = (float)(vGb) - b2; if (ps_Gb < 0.0f) ps_Gb = 0.0f; \
  float ps_B  = (float)(vB)  - b3; if (ps_B  < 0.0f) ps_B  = 0.0f; \
  float ps_G = 0.5f * (ps_Gr + ps_Gb); \
  float gd = ps_Gr - ps_Gb; if (gd < 0.0f) gd = -gd; \
  float g_den = ps_G + 140.0f; \
  float fg = f0_g[idx], frg = f0_rg[idx], fbg = f0_bg[idx]; \
  float g_cln = (gd > 0.18f * g_den) ? fg : ps_G; \
  float ps_gg = (prev_psG >= 0.0f) ? (g_cln > prev_psG ? g_cln - prev_psG : prev_psG - g_cln) : 0.0f; \
  prev_psG = g_cln; \
  float sp_m = f0_sp[idx] > ps_gg ? f0_sp[idx] : ps_gg; \
  float sp_allow = 1.65f * sp_m; \
  float cd_r = (ps_R - ps_G) - frg; if (cd_r < 0.0f) cd_r = -cd_r; \
  float cd_b = (ps_B - ps_G) - fbg; if (cd_b < 0.0f) cd_b = -cd_b; \
  float cd_m = cd_r > cd_b ? cd_r : cd_b; \
  float dg0 = ps_G - fg; if (dg0 < 0.0f) dg0 = -dg0; \
  float cd_eff = cd_m - sp_allow, dg_eff = dg0 - sp_allow; \
  float sum_g = ps_G + fg; \
  if (__builtin_expect(gd > 0.18f * g_den || \
                       cd_eff > 0.16f * (sum_g + 220.0f) || \
                       dg_eff > 0.38f * (sum_g + 260.0f), 0)) { \
   float mot = smoothstepf(0.18f, 0.38f, gd / g_den); \
   if (cd_eff > 0.0f) { float mot_c = smoothstepf(0.16f, 0.34f, cd_eff / (sum_g + 220.0f)); if (mot_c > mot) mot = mot_c; } \
   if (dg_eff > 0.0f) { float mot_l = smoothstepf(0.38f, 0.65f, dg_eff / (sum_g + 260.0f)); if (mot_l > mot) mot = mot_l; } \
   if (mot > 0.25f) mpx++; \
   if (mot > 0.01f) { \
    ps_R += mot * ((frg + fg) - ps_R); \
    ps_G += mot * (fg - ps_G); \
    ps_B += mot * ((fbg + fg) - ps_B); \
   } \
  } \
  float R = m00*ps_R + m01*ps_G + m02*ps_B; \
  float G = m10*ps_R + m11*ps_G + m12*ps_B; \
  float B = m20*ps_R + m21*ps_G + m22*ps_B; \
  int sr8 = ps_srgb_lookup(srgb_lut, R); \
  int sg8 = ps_srgb_lookup(srgb_lut, G); \
  int sb8 = ps_srgb_lookup(srgb_lut, B); \
  *dy     = (uint8_t)(( 77 * sr8 + 150 * sg8 +  29 * sb8 + 128) >> 8); \
  *db     = (uint8_t)(((-43 * sr8 -  85 * sg8 + 128 * sb8 + 128) >> 8) + 128); \
  *dr_out = (uint8_t)(((128 * sr8 - 107 * sg8 -  21 * sb8 + 128) >> 8) + 128); \
  dy += out_stride; db += out_stride; dr_out += out_stride; \
 } while (0)

 for (uint32_t dx = 0; dx < base_w; dx += 2u) {
  PS_DO_PX(p0[dx],      p1[dx],      p2[dx],      p3[dx],      dx);
  uint32_t dx1 = dx + 1u;
  PS_DO_PX(p1[dx1],     p0[dx1],     p3[dx1],     p2[dx1],     dx1);
 }
 #undef PS_DO_PX
#endif
 *motion_px += mpx;
}

/* Edge-directed 4-neighbor gradient fill for missing checkerboard sites in 8-shot Quincunx / 12-shot 3-group */
static __attribute__((noinline)) void ps_fill_missing_subrow(
  uint8_t * restrict cy, uint8_t * restrict cb, uint8_t * restrict cr,
  const uint8_t * restrict ty, const uint8_t * restrict tb, const uint8_t * restrict tr,
  const uint8_t * restrict by, const uint8_t * restrict bb, const uint8_t * restrict br,
  uint32_t full_w, uint32_t miss_parity) {
 for (uint32_t x = miss_parity; x < full_w; x += 2u) {
  uint32_t xl = (x > 0u) ? (x - 1u) : 1u;
  uint32_t xr = (x + 1u < full_w) ? (x + 1u) : (x - 1u);
  int lY = cy[xl], rY = cy[xr], tY = ty[x], bY = by[x];
  int dh = lY - rY; if (dh < 0) dh = -dh;
  int dv = tY - bY; if (dv < 0) dv = -dv;
  if (dh + 4 < dv) {
   cy[x] = (uint8_t)((lY + rY + 1) >> 1);
   cb[x] = (uint8_t)((cb[xl] + cb[xr] + 1) >> 1);
   cr[x] = (uint8_t)((cr[xl] + cr[xr] + 1) >> 1);
  } else if (dv + 4 < dh) {
   cy[x] = (uint8_t)((tY + bY + 1) >> 1);
   cb[x] = (uint8_t)((tb[x] + bb[x] + 1) >> 1);
   cr[x] = (uint8_t)((tr[x] + br[x] + 1) >> 1);
  } else {
   cy[x] = (uint8_t)((lY + rY + tY + bY + 2) >> 2);
   cb[x] = (uint8_t)((cb[xl] + cb[xr] + tb[x] + bb[x] + 2) >> 2);
   cr[x] = (uint8_t)((cr[xl] + cr[xr] + tr[x] + br[x] + 2) >> 2);
  }
 }
}

/* Fast integer Q8 bilinear streaming resampler from 2x virtual grid to exact 120MP/180MP row */
static __attribute__((noinline)) void ps_resample_plane(
  const uint8_t * restrict s0, const uint8_t * restrict s1,
  uint8_t * restrict dst, uint32_t out_w,
  const uint16_t * restrict rx_idx, const uint8_t * restrict rx_w, uint32_t wy) {
 uint32_t wy0 = 256u - wy, wy1 = wy;
 for (uint32_t ox = 0; ox < out_w; ox++) {
  uint32_t x0 = rx_idx[ox], wx1 = rx_w[ox], wx0 = 256u - wx1;
  uint32_t v0 = (uint32_t)s0[x0] * wx0 + (uint32_t)s0[x0 + 1u] * wx1;
  uint32_t v1 = (uint32_t)s1[x0] * wx0 + (uint32_t)s1[x0 + 1u] * wx1;
  dst[ox] = (uint8_t)((v0 * wy0 + v1 * wy1 + 32768u) >> 16);
 }
}

int r5_pxshift_process(const r5_uhdr_io *io,
                       const char *const *paths,
                       uint32_t count,
                       const char *out_full_path,
                       const char *out_61_path,
                       r5_pxshift_stats *stats_out) {
 if (!io || !paths || (count != 4u && count != 8u && count != 12u && count != 16u) ||
     (!out_full_path && !out_61_path))
  return R5_UHDR_ERR_FORMAT;
 if (stats_out) u_zero(stats_out, sizeof(*stats_out));

 int use_grid2 = (count > 4u);
 int use_resamp = (count == 8u || count == 12u);
 uint32_t factor = use_grid2 ? 2u : 1u;

 /* Open and parse all 4, 8, 12, or 16 ARW files */
 ps_arw_src *srcs = (ps_arw_src *)io->alloc(io->ctx, count * sizeof(ps_arw_src));
 if (!srcs) return R5_UHDR_ERR_NOMEM;
 u_zero(srcs, count * sizeof(ps_arw_src));

 int rc = R5_UHDR_OK;
 uint32_t err_stage = 0, err_idx = 0;
 int keep_arw_open = (count <= 4u); /* <=5 FDs for 4-shot; 8/12/16-shot open 1 ARW per strip (<=3 FDs) */
 uint16_t orient = 1u;
 for (uint32_t k = 0; k < count; k++) {
  srcs[k].cur_ty = -1;
  for (uint32_t r = 0; r < PS_RING_MAX_H; r++) srcs[k].ring_ry[r] = -1;
  if (io->open_ro(io->ctx, paths[k], &srcs[k].handle)) { rc = R5_UHDR_ERR_IO; err_stage = 1u; err_idx = k; break; }
  srcs[k].open = 1;

  uint8_t thdr[8];
  if (io_read_at(io, srcs[k].handle, 0u, thdr, 8) ||
      thdr[0] != 'I' || thdr[1] != 'I' || rd16le(thdr + 2) != 42u) {
   rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break;
  }
  uint32_t ifd0 = rd32le(thdr + 4), subifd = 0;
  if (arw_parse_ifd(io, srcs[k].handle, ifd0, &srcs[k].info, &subifd)) {
   rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break;
  }
  if (k == 0u) {
   r5_pxshift_meta pm;
   if (!r5_arw_read_pixelshift_info(io, paths[0], &pm)) orient = pm.orientation;
  }
  if (subifd && arw_parse_ifd(io, srcs[k].handle, subifd, &srcs[k].info, 0)) {
   rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break;
  }
  arw_info *ai = &srcs[k].info;
  if (ai->raw_w < 64u || ai->raw_h < 64u ||
      (ai->compression != 7u && ai->compression != 1u && ai->compression != 32767u)) {
   rc = R5_UHDR_SKIP_UNSUPPORTED_RAW; err_stage = 2u; err_idx = k; break;
  }
  if (k > 0u && (ai->raw_w != srcs[0].info.raw_w || ai->raw_h != srcs[0].info.raw_h ||
                 ai->compression != srcs[0].info.compression)) {
   rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break;
  }
  if (ai->compression == 7u) {
   if (!ai->tile_w || !ai->tile_h || !ai->tile_offs_cnt) { rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break; }
   srcs[k].tx_cnt = (ai->raw_w + ai->tile_w - 1u) / ai->tile_w;
   srcs[k].ty_cnt = (ai->raw_h + ai->tile_h - 1u) / ai->tile_h;
   if (srcs[k].tx_cnt > PS_MAX_TX || srcs[k].tx_cnt * srcs[k].ty_cnt > ai->tile_offs_cnt) {
    rc = R5_UHDR_ERR_FORMAT; err_stage = 2u; err_idx = k; break;
   }
   uint32_t nt = ai->tile_offs_cnt;
   srcs[k].toffs = (uint32_t *)io->alloc(io->ctx, nt * 4u);
   srcs[k].tcnts = (uint32_t *)io->alloc(io->ctx, nt * 4u);
   if (!srcs[k].toffs || !srcs[k].tcnts) { rc = R5_UHDR_ERR_NOMEM; err_stage = 2u; err_idx = k; break; }
   if (io_read_at(io, srcs[k].handle, ai->tile_offs_off, srcs[k].toffs, nt * 4u) ||
       io_read_at(io, srcs[k].handle, ai->tile_cnts_off, srcs[k].tcnts, nt * 4u)) {
    rc = R5_UHDR_ERR_IO; err_stage = 2u; err_idx = k; break;
   }
   for (uint32_t i = 0; i < nt; i++) {
    srcs[k].toffs[i] = rd32le((const uint8_t *)&srcs[k].toffs[i]);
    srcs[k].tcnts[i] = rd32le((const uint8_t *)&srcs[k].tcnts[i]);
   }
  } else if (ai->compression == 32767u) {
   build_sony_lut(ai->curve, srcs[k].sony_lut);
  }
  if (!keep_arw_open) { io->close(io->ctx, srcs[k].handle); srcs[k].open = 0; }
 }

 const arw_info *i0 = &srcs[0].info;
 /* Adaptive ring height for 8/12/16-shot: 100 rows (96-row strips, 3x fewer Fsys_Open!)
  * with automatic graceful fallback to 68 -> 36 rows if heap is tight. */
 uint32_t ring_h = use_grid2 ? 100u : 36u;
 if (rc == R5_UHDR_OK) {
  static const uint32_t ring_try[3] = { 100u, 68u, 36u };
  int ok_ring = 0;
  for (int ti = use_grid2 ? 0 : 2; ti < 3; ti++) {
   ring_h = ring_try[ti];
   ok_ring = 1;
   for (uint32_t k = 0; k < count; k++) {
    srcs[k].ring = (uint16_t *)io->alloc(io->ctx, (size_t)ring_h * i0->raw_w * sizeof(uint16_t));
    if (!srcs[k].ring) { ok_ring = 0; break; }
   }
   if (ok_ring) break;
   for (uint32_t k = 0; k < count; k++) {
    if (srcs[k].ring) { io->free(io->ctx, srcs[k].ring); srcs[k].ring = 0; }
   }
  }
  if (!ok_ring) { rc = R5_UHDR_ERR_NOMEM; err_stage = 2u; err_idx = 0u; }
 }

 uint32_t eff_x = (i0->crop_w ? i0->crop_x : 0u) & ~1u;
 uint32_t eff_y = (i0->crop_h ? i0->crop_y : 0u) & ~1u;
 uint32_t base_w = (i0->crop_w ? i0->crop_w : i0->raw_w) & ~15u;
 uint32_t base_h = (i0->crop_h ? i0->crop_h : i0->raw_h) & ~15u;
 /* Inset by 2 raw pixels so (r - r_off, c - c_off) and Frame-0 3x3 demosaic never go OOB */
 if (eff_x < 2u) eff_x = 2u;
 if (eff_y < 2u) eff_y = 2u;
 while (eff_x + base_w + 2u > i0->raw_w && base_w >= 32u) base_w -= 16u;
 while (eff_y + base_h + 2u > i0->raw_h && base_h >= 32u) base_h -= 16u;

 uint32_t grid_w = base_w * factor;
 uint32_t grid_h = base_h * factor;
 uint32_t out_w = grid_w, out_h = grid_h;
 if (count == 8u) {
  out_w = ((uint32_t)((float)base_w * 1.41421356f + 8.0f)) & ~15u;
  out_h = ((uint32_t)((float)base_h * 1.41421356f + 8.0f)) & ~15u;
  if (out_w < 32u) out_w = 32u; if (out_h < 32u) out_h = 32u;
 } else if (count == 12u) {
  out_w = ((uint32_t)((float)base_w * 1.73205081f + 8.0f)) & ~15u;
  out_h = ((uint32_t)((float)base_h * 1.73205081f + 8.0f)) & ~15u;
  if (out_w < 32u) out_w = 32u; if (out_h < 32u) out_h = 32u;
 }
 if (rc == R5_UHDR_OK && (base_w < 32u || base_h < 32u || grid_w > 65520u || grid_h > 65520u)) {
  rc = R5_UHDR_ERR_FORMAT;
 }

 /* Build exact Sony ILCE-7RM5 make_arq lookup for 4, 8 (g0+g3), 12 (g0+g1+g3), or 16 (g0..g3) */
 uint8_t grp_shot[4][4];
 uint8_t active_grps[4];
 uint32_t ng_active = 1u;
 u_zero(grp_shot, sizeof(grp_shot));
 static const uint8_t roff_tbl[4] = { 1u, 0u, 0u, 1u };
 static const uint8_t coff_tbl[4] = { 1u, 1u, 0u, 0u };
 static const uint8_t grp_map_8[2]  = { 0u, 3u };
 static const uint8_t grp_map_12[3] = { 0u, 1u, 3u };
 if (count == 4u)       { active_grps[0] = 0u; ng_active = 1u; }
 else if (count == 8u)  { active_grps[0] = 0u; active_grps[1] = 3u; ng_active = 2u; }
 else if (count == 12u) { active_grps[0] = 0u; active_grps[1] = 1u; active_grps[2] = 3u; ng_active = 3u; }
 else                   { active_grps[0] = 0u; active_grps[1] = 1u; active_grps[2] = 2u; active_grps[3] = 3u; ng_active = 4u; }
 for (uint32_t sn = 0; sn < count; sn++) {
  uint32_t ii = (sn & 3u) ^ 1u;
  uint32_t gg = (count == 16u) ? ((sn >> 2) ^ 1u)
              : (count == 12u) ? grp_map_12[sn >> 2]
              : (count == 8u)  ? grp_map_8[sn >> 2]
              : 0u;
  uint32_t rc_code = (roff_tbl[ii] << 1) | coff_tbl[ii];
  grp_shot[gg][rc_code] = (uint8_t)sn;
 }

 huff_dec *ht = 0;
 uint8_t *cbuf = 0, *raw_row_buf = 0, *srgb_lut = 0;
 float *f0_buf = 0;
 uint8_t *my_f = 0, *mb_f = 0, *mr_f = 0, *jbuf_f = 0;
 uint8_t *my_p = 0, *mb_p = 0, *mr_p = 0, *jbuf_p = 0;
 uint8_t *sr_y = 0, *sr_b = 0, *sr_r = 0, *rx_w = 0;
 uint16_t *rx_idx = 0;
 uint64_t ff_h = 0, fp_h = 0;
 int ff_open = 0, fp_open = 0;
 int want_full = (out_full_path != 0);
 int want_prev = (out_61_path != 0 && use_grid2);

 if (rc != R5_UHDR_OK) goto cleanup;
 rc = R5_UHDR_ERR_NOMEM;
 if (i0->compression == 7u) {
  ht = (huff_dec *)io->alloc(io->ctx, 4u * sizeof(huff_dec));
  cbuf = (uint8_t *)io->alloc(io->ctx, PS_CHUNK_SZ);
 } else if (i0->compression == 32767u) {
  raw_row_buf = (uint8_t *)io->alloc(io->ctx, (size_t)PS_READ_BATCH * i0->raw_w);
 }
 srgb_lut = (uint8_t *)io->alloc(io->ctx, 8193u);
 f0_buf = (float *)io->alloc(io->ctx, (size_t)base_w * 4u * sizeof(float));
 my_f = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 mb_f = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 mr_f = (uint8_t *)io->alloc(io->ctx, (size_t)out_w * 16u);
 if (use_resamp) {
  sr_y = (uint8_t *)io->alloc(io->ctx, (size_t)grid_w * 4u);
  sr_b = (uint8_t *)io->alloc(io->ctx, (size_t)grid_w * 4u);
  sr_r = (uint8_t *)io->alloc(io->ctx, (size_t)grid_w * 4u);
  rx_idx = (uint16_t *)io->alloc(io->ctx, (size_t)out_w * sizeof(uint16_t));
  rx_w   = (uint8_t *)io->alloc(io->ctx, (size_t)out_w);
 }
 if (want_full) jbuf_f = (uint8_t *)io->alloc(io->ctx, 65536u);
 if (want_prev) {
  my_p = (uint8_t *)io->alloc(io->ctx, (size_t)base_w * 16u);
  mb_p = (uint8_t *)io->alloc(io->ctx, (size_t)base_w * 16u);
  mr_p = (uint8_t *)io->alloc(io->ctx, (size_t)base_w * 16u);
  jbuf_p = (uint8_t *)io->alloc(io->ctx, 65536u);
 }
 if ((i0->compression == 7u && (!ht || !cbuf)) ||
     (i0->compression == 32767u && !raw_row_buf) ||
     !srgb_lut || !f0_buf || !my_f || !mb_f || !mr_f ||
     (use_resamp && (!sr_y || !sr_b || !sr_r || !rx_idx || !rx_w)) ||
     (want_full && !jbuf_f) || (want_prev && (!my_p || !mb_p || !mr_p || !jbuf_p))) goto cleanup;
 float *f0_g_arr = f0_buf, *f0_rg_arr = f0_buf + base_w, *f0_bg_arr = f0_buf + (size_t)base_w * 2u, *f0_sp_arr = f0_buf + (size_t)base_w * 3u;

 if (use_resamp) {
  for (uint32_t ox = 0; ox < out_w; ox++) {
   uint64_t num = (uint64_t)ox * (uint64_t)(grid_w - 1u) * 256u;
   uint32_t sx_q8 = (uint32_t)(num / (out_w - 1u));
   uint32_t x0 = sx_q8 >> 8;
   if (x0 + 1u >= grid_w) { rx_idx[ox] = (uint16_t)(grid_w - 2u); rx_w[ox] = 255u; }
   else { rx_idx[ox] = (uint16_t)x0; rx_w[ox] = (uint8_t)(sx_q8 & 255u); }
  }
 }

 /* Pre-bake filmic highlight knee (>0.78) + sRGB gamma + subtle Sony S-curve over [0.0 .. 2.0] */
 for (int i = 0; i <= 8192; i++) {
  float x = (float)i * (1.0f / 4096.0f);
  if (x > 0.78f) x = 0.78f + 0.22f * ((x - 0.78f) / ((x - 0.78f) + 0.22f));
  float s = lin_to_srgb_f(x);
  s = s + 0.04f * s * (1.0f - s) * (2.0f * s - 1.0f);
  srgb_lut[i] = (uint8_t)clamp_i((int)(s * 255.0f + 0.5f), 0, 255);
 }

 float blk[4] = { 512.0f, 512.0f, 512.0f, 512.0f };
 if (i0->has_black) for (int c = 0; c < 4; c++) blk[c] = (float)i0->black[c];
 float wht = i0->white ? (float)i0->white : 16383.0f;
 float inv_rng = 1.0f / (wht > blk[0] + 1.0f ? (wht - blk[0]) : 15871.0f);
 float wr = i0->has_wb ? i0->wb[0] : 2.0f;
 float wg = i0->has_wb ? i0->wb[1] : 1.0f;
 float wb = i0->has_wb ? i0->wb[3] : 1.5f;
 float wn = (wg > 0.01f) ? (1.0f / wg) : 1.0f;
 wr *= wn; wg *= wn; wb *= wn;

 /* Fast exposure auto-anchor from Frame 0 middle band (< 20 ms!) */
 float exp_gain = 1.35f;
 {
  uint32_t mid_y = eff_y + (base_h / 2u);
  if (mid_y + 2u < i0->raw_h &&
      !ps_src_ensure_rows(io, &srcs[0], paths[0], ring_h, mid_y, mid_y + 1u, ht, cbuf, raw_row_buf)) {
   const uint16_t *r0 = srcs[0].ring + (size_t)(mid_y % ring_h) * i0->raw_w;
   const uint16_t *r1 = srcs[0].ring + (size_t)((mid_y + 1u) % ring_h) * i0->raw_w;
   uint32_t hist[256]; u_zero(hist, sizeof(hist));
   uint32_t cnt_h = 0;
   for (uint32_t x = eff_x; x + 2u < eff_x + base_w; x += 4u) {
    float g = 0.5f * ((float)r0[x + 1u] + (float)r1[x]) - blk[1];
    if (g < 0.0f) g = 0.0f;
    float gn = g * inv_rng;
    int bin = clamp_i((int)(gn * 255.0f), 0, 255);
    hist[bin]++; cnt_h++;
   }
   if (cnt_h >= 32u) {
    uint32_t acc = 0, p92 = 64u, target = (cnt_h * 92u) / 100u;
    for (uint32_t b = 0; b < 256u; b++) { acc += hist[b]; if (acc >= target) { p92 = b; break; } }
    float v92 = ((float)p92 + 1.0f) / 255.0f;
    exp_gain = clampf(0.62f / (v92 > 0.05f ? v92 : 0.05f), 0.75f, 2.80f);
   }
   /* Reset Frame 0 tile state cleanly before streaming from top */
   srcs[0].cur_ty = -1;
   for (uint32_t r = 0; r < ring_h; r++) srcs[0].ring_ry[r] = -1;
  }
 }

 sjenc enc_f, enc_p; u_zero(&enc_f, sizeof(enc_f)); u_zero(&enc_p, sizeof(enc_p));
 uint32_t flush_f = 0, flush_p = 0;
 int pdc_f[3] = {0, 0, 0}, pdc_p[3] = {0, 0, 0};

 const char *desc_full = (count == 4u)  ? "61MP 4-Shot True-RGB Color Supersample"
                       : (count == 8u)  ? "120MP 8-Shot Quincunx Super-Res"
                       : (count == 12u) ? "180MP 12-Shot 3-Group Super-Res"
                                        : "240.8MP 16-Shot Full Pixel Shift";
 const char *desc_prev = (count == 8u)  ? "61MP 8-Shot Color Supersample"
                       : (count == 12u) ? "61MP 12-Shot Color Supersample"
                                        : "61MP 16-Shot Dual Color+Spatial Supersample";

 if (want_full) {
  if (io->open_wo(io->ctx, out_full_path, &ff_h)) { rc = R5_UHDR_ERR_IO; err_stage = 3u; err_idx = 0u; goto cleanup; }
  ff_open = 1;
  enc_f.io = io; enc_f.handle = ff_h; enc_f.buf = jbuf_f; enc_f.cap = 65536u;
  ps_write_jpeg_headers(&enc_f, out_w, out_h, orient, desc_full);
  flush_f += enc_f.pos; sj_flush(&enc_f);
 }
 if (want_prev) {
  if (io->open_wo(io->ctx, out_61_path, &fp_h)) { rc = R5_UHDR_ERR_IO; err_stage = 3u; err_idx = 1u; goto cleanup; }
  fp_open = 1;
  enc_p.io = io; enc_p.handle = fp_h; enc_p.buf = jbuf_p; enc_p.cap = 65536u;
  ps_write_jpeg_headers(&enc_p, base_w, base_h, orient, desc_prev);
  flush_p += enc_p.pos; sj_flush(&enc_p);
 }

 uint16_t y_dc_c[256], y_ac_c[256], c_dc_c[256], c_ac_c[256];
 uint8_t  y_dc_l[256], y_ac_l[256], c_dc_l[256], c_ac_l[256];
 je_build_enc(dc_bits, dc_vals, y_dc_c, y_dc_l); je_build_enc(ac_bits, ac_vals, y_ac_c, y_ac_l);
 je_build_enc(dc_c_bits, dc_c_vals, c_dc_c, c_dc_l); je_build_enc(ac_c_bits, ac_c_vals, c_ac_c, c_ac_l);
 float inv_qy[64], inv_qc[64];
 sj_init_aan_invq(q94_y_nat, inv_qy); sj_init_aan_invq(q94_c_nat, inv_qc);

 static const float M[3][3] = {
  { +1.522197f, -0.339775f, -0.182423f },
  { -0.168875f, +1.632612f, -0.463737f },
  { -0.012806f, -0.417928f, +1.430735f }
 };
 float k_r = 4096.0f * inv_rng * wr * exp_gain;
 float k_g = 4096.0f * inv_rng * wg * exp_gain;
 float k_b = 4096.0f * inv_rng * wb * exp_gain;
 float MS[3][3] = {
  { M[0][0] * k_r, M[0][1] * k_g, M[0][2] * k_b },
  { M[1][0] * k_r, M[1][1] * k_g, M[1][2] * k_b },
  { M[2][0] * k_r, M[2][1] * k_g, M[2][2] * k_b }
 };
 float blk0 = blk[0], blk1 = blk[1], blk3 = blk[3];

 /* Stream `raw_step` (= ring_h - 4) raw rows per strip: nb+3 < ring_h NEVER wraps ring! */
 uint32_t raw_step = ring_h - 4u;
 uint32_t full_fill = 0, prev_fill = 0, next_oy = 0;
 uint64_t total_px = 0, motion_px = 0;

 #define PS_FEED_2X_ROW(r2_idx) do { \
  while (next_oy < out_h) { \
   uint64_t _num = (uint64_t)next_oy * (uint64_t)(grid_h - 1u) * 256u; \
   uint32_t _sy = (uint32_t)(_num / (out_h - 1u)); \
   uint32_t _y0 = _sy >> 8, _wy = _sy & 255u; \
   uint32_t _y1 = (_wy && _y0 + 1u < grid_h) ? (_y0 + 1u) : _y0; \
   if (_y1 > (r2_idx)) break; \
   if (want_full) { \
    ps_resample_plane(sr_y + (size_t)(_y0 & 3u) * grid_w, sr_y + (size_t)(_y1 & 3u) * grid_w, \
                      my_f + (size_t)full_fill * out_w, out_w, rx_idx, rx_w, _wy); \
    ps_resample_plane(sr_b + (size_t)(_y0 & 3u) * grid_w, sr_b + (size_t)(_y1 & 3u) * grid_w, \
                      mb_f + (size_t)full_fill * out_w, out_w, rx_idx, rx_w, _wy); \
    ps_resample_plane(sr_r + (size_t)(_y0 & 3u) * grid_w, sr_r + (size_t)(_y1 & 3u) * grid_w, \
                      mr_f + (size_t)full_fill * out_w, out_w, rx_idx, rx_w, _wy); \
   } \
   full_fill++; next_oy++; \
   if (full_fill == 16u) { \
    if (want_full) { \
     ps_emit_mcu_band(&enc_f, &flush_f, my_f, mb_f, mr_f, out_w, \
                      inv_qy, inv_qc, pdc_f, \
                      y_dc_c, y_dc_l, y_ac_c, y_ac_l, c_dc_c, c_dc_l, c_ac_c, c_ac_l); \
     if (enc_f.err) { rc = R5_UHDR_ERR_IO; err_stage = 5u; err_idx = by; goto cleanup; } \
    } \
    full_fill = 0u; \
   } \
  } \
 } while (0)

 for (uint32_t by = 0; by < base_h; by += raw_step) {
  if (!u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
  uint32_t nb = (by + raw_step <= base_h) ? raw_step : (base_h - by);
  uint32_t ry_beg = eff_y + by - 1u;
  uint32_t ry_end = eff_y + by + nb + 1u;
  for (uint32_t k = 0; k < count; k++) {
   if (ps_src_ensure_rows(io, &srcs[k], paths[k], ring_h, ry_beg, ry_end, ht, cbuf, raw_row_buf)) {
    rc = R5_UHDR_ERR_IO; err_stage = 4u; err_idx = (by << 8) | k; goto cleanup;
   }
  }

  /* Synthesize `nb` raw rows into 16-row MCU bands, emitting full + preview as each band fills */
  for (uint32_t dr = 0; dr < nb; dr++) {
   if ((dr & 7u) == 0u && !u_alive(io)) { rc = R5_UHDR_CANCELED; goto cleanup; }
   uint32_t g_dr = by + dr;
   uint32_t r_raw = eff_y + g_dr;
   uint32_t pr = r_raw & 1u;
   /* Pass 1: Demosaic Frame-0 bilinear once for this raw row (L2-resident, zero spills) */
   const uint16_t *q0m = srcs[0].ring + (size_t)((r_raw - 1u) % ring_h) * i0->raw_w + (eff_x - 2u);
   const uint16_t *q00 = srcs[0].ring + (size_t)(r_raw % ring_h) * i0->raw_w + (eff_x - 2u);
   const uint16_t *q0p = srcs[0].ring + (size_t)((r_raw + 1u) % ring_h) * i0->raw_w + (eff_x - 2u);
   ps_demosaic_f0_row(q0m, q00, q0p, base_w, pr, blk0, blk1, blk3, f0_g_arr, f0_rg_arr, f0_bg_arr, f0_sp_arr);

   /* Pass 2: Synthesize each active Pixel-Shift group row independently (zero spills, 4-wide NEON!) */
   uint32_t rc_0 = (pr << 1), rc_1 = (pr << 1) | 1u;
   uint32_t rc_2 = ((pr ^ 1u) << 1), rc_3 = ((pr ^ 1u) << 1) | 1u;
   uint32_t r_same = (r_raw - pr) % ring_h;
   uint32_t r_flip = (r_raw - (pr ^ 1u)) % ring_h;

   uint32_t s_ev = (g_dr * 2u) & 3u, s_od = (g_dr * 2u + 1u) & 3u;
   uint8_t *dy_ev = use_resamp ? (sr_y + (size_t)s_ev * grid_w) : (my_f + (size_t)full_fill * out_w);
   uint8_t *db_ev = use_resamp ? (sr_b + (size_t)s_ev * grid_w) : (mb_f + (size_t)full_fill * out_w);
   uint8_t *dr_ev = use_resamp ? (sr_r + (size_t)s_ev * grid_w) : (mr_f + (size_t)full_fill * out_w);
   uint8_t *dy_od = use_resamp ? (sr_y + (size_t)s_od * grid_w) : (dy_ev + out_w);
   uint8_t *db_od = use_resamp ? (sr_b + (size_t)s_od * grid_w) : (db_ev + out_w);
   uint8_t *dr_od = use_resamp ? (sr_r + (size_t)s_od * grid_w) : (dr_ev + out_w);

   for (uint32_t gi = 0; gi < ng_active; gi++) {
    uint32_t g = active_grps[gi];
    uint32_t rs = use_grid2 ? (g >> 1) : 0u;
    uint32_t cs = use_grid2 ? (g & 1u) : 0u;
    uint8_t *ty = (rs ? dy_od : dy_ev) + cs;
    uint8_t *tb = (rs ? db_od : db_ev) + cs;
    uint8_t *tr = (rs ? dr_od : dr_ev) + cs;
    const uint16_t *p0 = srcs[grp_shot[g][rc_0]].ring + (size_t)r_same * i0->raw_w + eff_x;
    const uint16_t *p1 = srcs[grp_shot[g][rc_1]].ring + (size_t)r_same * i0->raw_w + (eff_x - 1u);
    const uint16_t *p2 = srcs[grp_shot[g][rc_2]].ring + (size_t)r_flip * i0->raw_w + eff_x;
    const uint16_t *p3 = srcs[grp_shot[g][rc_3]].ring + (size_t)r_flip * i0->raw_w + (eff_x - 1u);
    ps_synth_group_row(p0, p1, p2, p3, f0_g_arr, f0_rg_arr, f0_bg_arr, f0_sp_arr,
                       base_w, factor, blk, MS, srgb_lut,
                       ty, tb, tr, &motion_px);
   }
   total_px += (uint64_t)base_w * ng_active;

   /* Simultaneous 61MP supersampled preview (for 8/12/16-shot) from optically sampled groups */
   if (want_prev) {
    uint8_t *py = my_p + (size_t)prev_fill * base_w;
    uint8_t *pb = mb_p + (size_t)prev_fill * base_w;
    uint8_t *pr_o = mr_p + (size_t)prev_fill * base_w;
    if (count == 8u) {
     for (uint32_t x = 0; x < base_w; x++) {
      py[x]   = (uint8_t)((dy_ev[x*2u] + dy_od[x*2u+1u] + 1u) >> 1);
      pb[x]   = (uint8_t)((db_ev[x*2u] + db_od[x*2u+1u] + 1u) >> 1);
      pr_o[x] = (uint8_t)((dr_ev[x*2u] + dr_od[x*2u+1u] + 1u) >> 1);
     }
    } else if (count == 12u) {
     for (uint32_t x = 0; x < base_w; x++) {
      py[x]   = (uint8_t)(((uint32_t)(dy_ev[x*2u] + dy_ev[x*2u+1u] + dy_od[x*2u+1u]) * 21846u + 32768u) >> 16);
      pb[x]   = (uint8_t)(((uint32_t)(db_ev[x*2u] + db_ev[x*2u+1u] + db_od[x*2u+1u]) * 21846u + 32768u) >> 16);
      pr_o[x] = (uint8_t)(((uint32_t)(dr_ev[x*2u] + dr_ev[x*2u+1u] + dr_od[x*2u+1u]) * 21846u + 32768u) >> 16);
     }
    } else {
     for (uint32_t x = 0; x < base_w; x++) {
      py[x]   = (uint8_t)((dy_ev[x*2u] + dy_ev[x*2u+1u] + dy_od[x*2u] + dy_od[x*2u+1u] + 2u) >> 2);
      pb[x]   = (uint8_t)((db_ev[x*2u] + db_ev[x*2u+1u] + db_od[x*2u] + db_od[x*2u+1u] + 2u) >> 2);
      pr_o[x] = (uint8_t)((dr_ev[x*2u] + dr_ev[x*2u+1u] + dr_od[x*2u] + dr_od[x*2u+1u] + 2u) >> 2);
     }
    }
    prev_fill++;
    if (prev_fill == 16u) {
     ps_emit_mcu_band(&enc_p, &flush_p, my_p, mb_p, mr_p, base_w,
                      inv_qy, inv_qc, pdc_p,
                      y_dc_c, y_dc_l, y_ac_c, y_ac_l, c_dc_c, c_dc_l, c_ac_c, c_ac_l);
     if (enc_p.err) { rc = R5_UHDR_ERR_IO; err_stage = 5u; err_idx = by; goto cleanup; }
     prev_fill = 0;
    }
   }

   if (use_resamp) {
    if (g_dr == 0u) {
     if (count == 8u) {
      ps_fill_missing_subrow(dy_ev, db_ev, dr_ev, dy_od, db_od, dr_od, dy_od, db_od, dr_od, grid_w, 1u);
     }
     PS_FEED_2X_ROW(0u);
    } else {
     uint32_t s_pev = (g_dr * 2u - 2u) & 3u, s_pod = (g_dr * 2u - 1u) & 3u;
     uint8_t *py_ev = sr_y + (size_t)s_pev * grid_w, *pb_ev = sr_b + (size_t)s_pev * grid_w, *pr_ev = sr_r + (size_t)s_pev * grid_w;
     uint8_t *py_od = sr_y + (size_t)s_pod * grid_w, *pb_od = sr_b + (size_t)s_pod * grid_w, *pr_od = sr_r + (size_t)s_pod * grid_w;
     /* Finish previous odd row (missing even cols: g2) using top=prev_even, bot=cur_even */
     ps_fill_missing_subrow(py_od, pb_od, pr_od, py_ev, pb_ev, pr_ev, dy_ev, db_ev, dr_ev, grid_w, 0u);
     PS_FEED_2X_ROW(g_dr * 2u - 1u);
     /* Finish current even row (for 8-shot only: missing odd cols g1) using top=prev_odd, bot=cur_odd */
     if (count == 8u) {
      ps_fill_missing_subrow(dy_ev, db_ev, dr_ev, py_od, pb_od, pr_od, dy_od, db_od, dr_od, grid_w, 1u);
     }
     PS_FEED_2X_ROW(g_dr * 2u);
    }
   } else {
    full_fill += factor;
    /* Emit 16-row MCU band to full 240MP / 61MP JPEG once full_fill reaches 16 */
    if (full_fill >= 16u) {
     if (want_full) {
      ps_emit_mcu_band(&enc_f, &flush_f, my_f, mb_f, mr_f, out_w,
                       inv_qy, inv_qc, pdc_f,
                       y_dc_c, y_dc_l, y_ac_c, y_ac_l, c_dc_c, c_dc_l, c_ac_c, c_ac_l);
      if (enc_f.err) { rc = R5_UHDR_ERR_IO; err_stage = 5u; err_idx = by; goto cleanup; }
     }
     full_fill = 0u;
    }
   }
  }
 }

 /* Drain final odd row (grid_h - 1) for 8-shot / 12-shot streaming resampler */
 if (use_resamp) {
  uint32_t by = base_h;
  uint32_t s_ev = (grid_h - 2u) & 3u, s_od = (grid_h - 1u) & 3u;
  uint8_t *dy_ev = sr_y + (size_t)s_ev * grid_w, *db_ev = sr_b + (size_t)s_ev * grid_w, *dr_ev = sr_r + (size_t)s_ev * grid_w;
  uint8_t *dy_od = sr_y + (size_t)s_od * grid_w, *db_od = sr_b + (size_t)s_od * grid_w, *dr_od = sr_r + (size_t)s_od * grid_w;
  ps_fill_missing_subrow(dy_od, db_od, dr_od, dy_ev, db_ev, dr_ev, dy_ev, db_ev, dr_ev, grid_w, 0u);
  PS_FEED_2X_ROW(grid_h - 1u);
 }
 #undef PS_FEED_2X_ROW

 if (want_full) {
  if (enc_f.bcnt > 0) sj_bits(&enc_f, 0x7fu, 8 - enc_f.bcnt);
  sj_byte(&enc_f, 0xffu); sj_byte(&enc_f, 0xd9u);
  flush_f += enc_f.pos; sj_flush(&enc_f);
  if (io->flush) (void)io->flush(io->ctx, ff_h);
  if (enc_f.err) { rc = R5_UHDR_ERR_IO; err_stage = 6u; err_idx = 0u; goto cleanup; }
 }
 if (want_prev) {
  if (enc_p.bcnt > 0) sj_bits(&enc_p, 0x7fu, 8 - enc_p.bcnt);
  sj_byte(&enc_p, 0xffu); sj_byte(&enc_p, 0xd9u);
  flush_p += enc_p.pos; sj_flush(&enc_p);
  if (io->flush) (void)io->flush(io->ctx, fp_h);
  if (enc_p.err) { rc = R5_UHDR_ERR_IO; err_stage = 6u; err_idx = 1u; goto cleanup; }
 }

 if (stats_out) {
  stats_out->shot_count      = count;
  stats_out->compression     = i0->compression;
  stats_out->out_w           = want_full ? out_w : base_w;
  stats_out->out_h           = want_full ? out_h : base_h;
  stats_out->out_bytes       = flush_f;
  stats_out->preview_bytes   = flush_p;
  stats_out->motion_permille = total_px ? (uint32_t)((motion_px * 1000ULL) / total_px) : 0u;
 }
 rc = R5_UHDR_OK;

cleanup:
 if (rc != R5_UHDR_OK && stats_out) {
  stats_out->out_w = err_stage;
  stats_out->out_h = err_idx;
 }
 if (fp_open) io->close(io->ctx, fp_h);
 if (ff_open) io->close(io->ctx, ff_h);
 if (jbuf_p) io->free(io->ctx, jbuf_p);
 if (mr_p) io->free(io->ctx, mr_p);
 if (mb_p) io->free(io->ctx, mb_p);
 if (my_p) io->free(io->ctx, my_p);
 if (jbuf_f) io->free(io->ctx, jbuf_f);
 if (rx_w) io->free(io->ctx, rx_w);
 if (rx_idx) io->free(io->ctx, rx_idx);
 if (sr_r) io->free(io->ctx, sr_r);
 if (sr_b) io->free(io->ctx, sr_b);
 if (sr_y) io->free(io->ctx, sr_y);
 if (mr_f) io->free(io->ctx, mr_f);
 if (mb_f) io->free(io->ctx, mb_f);
 if (my_f) io->free(io->ctx, my_f);
 if (f0_buf) io->free(io->ctx, f0_buf);
 if (srgb_lut) io->free(io->ctx, srgb_lut);
 if (raw_row_buf) io->free(io->ctx, raw_row_buf);
 if (cbuf) io->free(io->ctx, cbuf);
 if (ht) io->free(io->ctx, ht);
 for (uint32_t k = 0; k < count; k++) {
  if (srcs[k].ring) io->free(io->ctx, srcs[k].ring);
  if (srcs[k].tcnts) io->free(io->ctx, srcs[k].tcnts);
  if (srcs[k].toffs) io->free(io->ctx, srcs[k].toffs);
  if (srcs[k].open) io->close(io->ctx, srcs[k].handle);
 }
 io->free(io->ctx, srcs);
 return rc;
}
