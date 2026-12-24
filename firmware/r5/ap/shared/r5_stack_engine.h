#ifndef R5_STACK_ENGINE_H
#define R5_STACK_ENGINE_H
#include "r5_uhdr_engine.h"

#define R5_FSTACK_MAX_FRAMES  48u
#define R5_PXSHIFT_MAX_FRAMES 16u

typedef struct {
 uint32_t group_id;     /* Sony MakerNote 0x202f bytes 0..3 (0 = non-PixelShift) */
 uint8_t  shot_num;     /* 1..4 or 1..16 */
 uint8_t  total_shots;  /* 4 or 16 */
 uint16_t seq_num;      /* MakerNote 0xb04a SequenceNumber */
 uint16_t compression;  /* 1=uncomp, 7=LJ92 lossless, 32767=ARW2 */
 uint16_t orientation;  /* IFD0 0x0112 Orientation (1..8, default 1) */
 uint32_t raw_w, raw_h;
} r5_pxshift_meta;

typedef struct {
 uint32_t width, height;
 uint16_t seq_num;      /* MakerNote 0xb04a SequenceNumber */
 uint8_t  is_pixelshift;/* 1 if MakerNote 0x202f group_id != 0 */
 uint8_t  orientation;
} r5_jpg_stack_meta;

typedef struct {
 uint32_t frame_count;
 uint32_t out_w, out_h;
 uint32_t out_bytes;
 int32_t  max_scale_ppm; /* Max |scale - 1.0| * 1e6 detected across burst */
 int32_t  max_shift_px;  /* Max |dx| or |dy| in output pixels */
} r5_fstack_stats;

typedef struct {
 uint32_t shot_count;     /* 4 or 16 */
 uint32_t compression;
 uint32_t out_w, out_h;   /* 9504x6336 (4-shot) or 19008x12672 (16-shot) */
 uint32_t out_bytes;
 uint32_t preview_bytes;  /* 61MP supersampled preview JPG bytes (0 if not written) */
 uint32_t motion_permille;/* Fraction of pixels blended to Frame 0 due to motion * 1000 */
} r5_pxshift_stats;

/* Fast (< 1 ms) Sony ARW MakerNote 0x202f (PixelShiftInfo) + 0xb04a reader */
int r5_arw_read_pixelshift_info(const r5_uhdr_io *io,
                                const char *arw_path,
                                r5_pxshift_meta *out);

/* Fast (< 1 ms) Sony JPEG dimensions + MakerNote 0x202f / 0xb04a reader */
int r5_jpg_read_stack_meta(const r5_uhdr_io *io,
                           const char *jpg_path,
                           r5_jpg_stack_meta *out);

/* Standalone In-Camera Auto Focus Stacking (Nikon-style single workflow):
 *  - Fast thumbnail Sobel-NCC breathing alignment (scale + dx + dy, warm-started)
 *  - 48-byte JPEG stream-checkpoint O(1)-RAM strip-streaming (1 open FD, <= 24 MiB RAM!)
 *  - True 3-level Burt-Adelson Laplacian Pyramid focus fusion with selectable depth/sharpness:
 *      focus_strength = 0 (Soft/Wide SML^2, r=3, anti-halo),
 *      focus_strength = 1 (Balanced SML^4, r=2, default),
 *      focus_strength = 2 (Sharp Macro SML^6, r=1, tightest micro-contrast).
 *  - full_res == 0 -> 15MP (1/2 anti-aliased 4x4 IDCT, ultra-fast); full_res != 0 -> 61MP */
int r5_fstack_process_ex(const r5_uhdr_io *io,
                         const char *const *paths,
                         uint32_t count,
                         int full_res,
                         uint32_t focus_strength,
                         const char *out_path,
                         r5_fstack_stats *stats_out);

int r5_fstack_process(const r5_uhdr_io *io,
                      const char *const *paths,
                      uint32_t count,
                      int full_res,
                      const char *out_path,
                      r5_fstack_stats *stats_out);

/* Standalone In-Camera 4-Shot (61MP True-Color) / 16-Shot (240.8MP 19008x12672) Pixel Shift:
 *  - Exact Sony ILCE-7RM5 sub-pixel coordinate grid (make_arq verified)
 *  - Resumable per-tile single-pass LJ92 + Uncompressed + ARW2 streaming (<= 10 MiB RAM!)
 *  - Built-in per-pixel motion-ghost detection (G1/G2 & cross-group fallback to Frame 0)
 *  - Calibrated IMX455 D65->sRGB CCM + adaptive exposure + filmic tone curve + Q94 4:2:0 JPEG
 *  - out_full_path: optional 240MP/61MP output (NULL if only 61MP supersampled preview wanted)
 *  - out_61_path:   optional 61MP supersampled preview output (for 16-shot, NULL to skip) */
int r5_pxshift_process(const r5_uhdr_io *io,
                       const char *const *paths,
                       uint32_t count,
                       const char *out_full_path,
                       const char *out_61_path,
                       r5_pxshift_stats *stats_out);

#endif
