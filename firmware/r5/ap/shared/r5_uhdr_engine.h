#ifndef R5_UHDR_ENGINE_H
#define R5_UHDR_ENGINE_H
#include <stdint.h>
#include <stddef.h>

enum {
 R5_UHDR_OK = 0,
 R5_UHDR_ALREADY_HDR = 1,
 R5_UHDR_SKIP_UNSUPPORTED_RAW = 2,
 R5_UHDR_SKIP_LOW_CORR = 3,
 R5_UHDR_CANCELED = 4,
 R5_UHDR_ERR_IO = -1,
 R5_UHDR_ERR_FORMAT = -2,
 R5_UHDR_ERR_NOMEM = -3
};

typedef struct {
 void *ctx;
 int (*open_ro)(void *ctx, const char *path, uint64_t *handle);
 int (*open_wo)(void *ctx, const char *path, uint64_t *handle);
 int (*read)(void *ctx, uint64_t handle, void *buf, uint64_t len, uint64_t *got);
 int (*write)(void *ctx, uint64_t handle, const void *buf, uint64_t len);
 int (*seek)(void *ctx, uint64_t handle, int64_t offset);
 int (*flush)(void *ctx, uint64_t handle);
 int (*close)(void *ctx, uint64_t handle);
 void *(*alloc)(void *ctx, size_t bytes);
 void (*free)(void *ctx, void *ptr);
 int (*alive)(void *ctx);
} r5_uhdr_io;

typedef struct {
 uint32_t raw_w, raw_h, raw_comp;
 uint32_t jpg_w, jpg_h, gm_w, gm_h;
 uint32_t gm_bytes, out_bytes, had_mpf;
 int32_t  corr_milli;       /* Pearson correlation * 1000 */
 uint32_t headroom_milli;   /* Applied max_stops * 1000 */
 uint32_t boosted_permille; /* Boosted highlight area * 1000 */
} r5_uhdr_stats;

/* Process one (ARW, base SDR JPG) pair into a lossless ISO 21496-1 + XMP Ultra HDR JPG.
 * max_stops_cap_milli: e.g. 1500 (Natural +1.5EV), 2000 (Standard +2.0EV), 3000 (Strong +3.0EV).
 * Uses < 4 MiB RAM, zero external codec/math libraries, preserves original JPG scan & Sony MPF preview. */
int r5_uhdr_process(const r5_uhdr_io *io,
                    const char *arw_path,
                    const char *jpg_path,
                    const char *out_path,
                    uint32_t max_stops_cap_milli,
                    r5_uhdr_stats *stats_out);

/* Process one (ARW, base SDR JPG) pair into a 15MP smartphone-style Night/HDR Ultra HDR JPG:
 *  - Co-sited 14-bit bilinear demosaic (half-res 4752x3168 for 61MP A7R V)
 *  - Guided-filter local tone mapping + ARRI/Apple filmic black toe
 *  - Dark-shadow-only 3-Scale Symmetric Patch-NLM (0% blur on bright/midtone/text, liquid-glass shadows)
 *  - Tiled 448x160 L2-cache-friendly execution (<= 15 MiB peak heap, zero libm/stdio)
 *  - Spotless Apple-spec ISO 21496-1 Gain Map (Gamma=0.70, Offset=1/65536, zero halo)
 * scratch_path: temporary intermediate SDR JPEG path on the same volume (caller removes on error). */
int r5_uhdr_process_hdr15(const r5_uhdr_io *io,
                          const char *arw_path,
                          const char *jpg_path,
                          const char *scratch_path,
                          const char *out_path,
                          r5_uhdr_stats *stats_out);

/* Lossless MCU-aligned center JPEG DCT crop (no IDCT/FDCT/requantization -> 0 generation loss!).
 * scale_milli: 1250 (1.25x), 1500 (1.5x APS-C -> 6336x4224 = 26.8MP from 61MP), 2000 (2.0x -> 15MP).
 * Preserves EXIF, DQT, DHT verbatim; uses < 160 KiB RAM and < 0.5s on A7R V ARM64. */
int r5_uhdr_dct_crop(const r5_uhdr_io *io,
                     const char *jpg_path,
                     const char *out_path,
                     uint32_t scale_milli,
                     uint32_t *out_w,
                     uint32_t *out_h,
                     uint32_t *out_bytes);

/* Fast 1/8-Y-block DC RGB decode + bilinear resize to Sony RGBA4444 (fmt=7) for Phase 3 LiveView ghost.
 * alpha4: 0..15 (e.g. 8 = ~53% translucent). Uses < 3.0 MiB RAM and < 0.15s. */
int r5_uhdr_jpg_preview_rgba4444(const r5_uhdr_io *io,
                                 const char *jpg_path,
                                 uint16_t *out_rgba4444,
                                 uint32_t dst_w,
                                 uint32_t dst_h,
                                 uint8_t alpha4);

/* Streaming 2-shot Double Exposure JPEG blender (1=Average, 2=Lighten, 3=Darken, 4=Screen, 5=Additive).
 * Decodes 61MP JPEGs via anti-aliased 4x4 DCT half-size IDCT -> crisp 15MP (4752x3168) Q94 JPEG
 * (or full-res for <= 4800px wide), preserving Shot #2 EXIF (with stale IFD1 thumb cleared), using <= 3.0 MiB RAM. */
typedef int (*r5_mexp_spawn_fn)(void *(*entry)(void *), void *arg);

int r5_uhdr_mexp_blend_ex(const r5_uhdr_io *io,
                          const char *jpg1_path,
                          const char *jpg2_path,
                          const char *out_path,
                          uint32_t blend_mode,
                          uint32_t *out_w,
                          uint32_t *out_h,
                          uint32_t *out_bytes,
                          r5_mexp_spawn_fn spawn);

int r5_uhdr_mexp_blend(const r5_uhdr_io *io,
                       const char *jpg1_path,
                       const char *jpg2_path,
                       const char *out_path,
                       uint32_t blend_mode,
                       uint32_t *out_w,
                       uint32_t *out_h,
                       uint32_t *out_bytes);

#endif
