"""Ver. 4.18: 16 dedicated 70x60 (stride 80) RGBA4444 Fn tile icons for all custom R5 features.

Runtime IDs 0x02001E70..0x02001E7F occupy 16 verified contiguous free slots in Bank 0
(image_00_23_IPSX.uxc & image_00_32_IPSX.uxc), matching Sony native Fn icon dimensions
(70x60, stride 80, flags 0xC0000000) and monochrome white + outline + soft shadow style
so every icon stays crisp on both dark charcoal unselected tiles and orange focused tiles.
"""
import math
import struct

W, H, STRIDE = 70, 60, 80

# Contiguous free Bank-0 IDs verified free in both image_00_23_IPSX.uxc & image_00_32_IPSX.uxc
FN_CUSTOM_ICON_SPECS = (
    (0x02001E70, 'filter',  '自定义滤镜 (LUT)'),
    (0x02001E71, 'uhdr',    '机内 Ultra HDR (UHDR)'),
    (0x02001E72, 'mexp',    '多重曝光 (2x)'),
    (0x02001E73, 'rf',      '旁轴亮线模式'),
    (0x02001E74, 'fstack',  '智能景深合成 (FS)'),
    (0x02001E75, 'pxshift', '多帧高像素合成 (240M)'),
    (0x02001E76, 'spot',    '像素测光/色温表 (IRE)'),
    (0x02001E77, 'wfm',     '波形图显示'),
    (0x02001E78, 'dcal',    '屏幕校色 (CAL)'),
    (0x02001E79, 'lenswb',  '副厂矫正 (WB)'),
    (0x02001E7A, 'shutter',   '自定义快门音'),
    (0x02001E7B, 'focus',     '自定义对焦音 (AF)'),
    (0x02001E7C, 's1hires',   '半按高清取景 (HD60)'),
    (0x02001E7D, 'rawbit',    'RAW 色深模式 (14/12b)'),
    (0x02001E7E, 'burst',     '电子连拍加速 (Hi++)'),
    (0x02001E7F, 'desqueeze', '反挤压显示 (ANAM)'),
    (0x02001E84, 'rec_start', '自定义开始录像音 (REC▶)'),
    (0x02001E85, 'rec_stop',  '自定义停止录像音 (REC■)'),
    (0x02001E86, 'localsend', 'LocalSend 无线快传 (SEND)'),
)

FN_CUSTOM_ICON_IDS = tuple(spec[0] for spec in FN_CUSTOM_ICON_SPECS)

# Crisp 5x7 uppercase pixel font (scaled cleanly at 2x or 1x with bold thickening)
FONT_5X7 = {
    '0': ("01110", "10001", "10011", "10101", "11001", "10001", "01110"),
    '1': ("00100", "01100", "00100", "00100", "00100", "00100", "01110"),
    '2': ("01110", "10001", "00001", "00110", "01000", "10000", "11111"),
    '3': ("11110", "00001", "00001", "01110", "00001", "00001", "11110"),
    '4': ("00010", "00110", "01010", "10010", "11111", "00010", "00010"),
    ':': ("00000", "00100", "00100", "00000", "00100", "00100", "00000"),
    '+': ("00000", "00100", "00100", "11111", "00100", "00100", "00000"),
    'A': ("01110", "10001", "10001", "11111", "10001", "10001", "10001"),
    'B': ("11110", "10001", "10001", "11110", "10001", "10001", "11110"),
    'C': ("01110", "10001", "10000", "10000", "10000", "10001", "01110"),
    'D': ("11110", "10001", "10001", "10001", "10001", "10001", "11110"),
    'E': ("11111", "10000", "10000", "11110", "10000", "10000", "11111"),
    'F': ("11111", "10000", "10000", "11110", "10000", "10000", "10000"),
    'G': ("01110", "10001", "10000", "10111", "10001", "10001", "01110"),
    'H': ("10001", "10001", "10001", "11111", "10001", "10001", "10001"),
    'I': ("01110", "00100", "00100", "00100", "00100", "00100", "01110"),
    'L': ("10000", "10000", "10000", "10000", "10000", "10000", "11111"),
    'M': ("10001", "11011", "10101", "10101", "10001", "10001", "10001"),
    'N': ("10001", "11001", "10101", "10011", "10001", "10001", "10001"),
    'O': ("01110", "10001", "10001", "10001", "10001", "10001", "01110"),
    'Q': ("01110", "10001", "10001", "10001", "10101", "10010", "01101"),
    'R': ("11110", "10001", "10001", "11110", "10100", "10010", "10001"),
    'S': ("01111", "10000", "10000", "01110", "00001", "00001", "11110"),
    'T': ("11111", "00100", "00100", "00100", "00100", "00100", "00100"),
    'U': ("10001", "10001", "10001", "10001", "10001", "10001", "01110"),
    'W': ("10001", "10001", "10001", "10101", "10101", "11011", "10001"),
    'i': ("00100", "00000", "01100", "00100", "00100", "00100", "01110"),
    'x': ("00000", "00000", "10001", "01010", "00100", "01010", "10001"),
}

# Crisp narrow 4x7 font for compact 4-5 char labels like "UHDR", "240M", "14/12", "ANAM"
FONT_4X7 = {
    '0': ("0110", "1001", "1001", "1001", "1001", "1001", "0110"),
    '1': ("0100", "1100", "0100", "0100", "0100", "0100", "1110"),
    '2': ("0110", "1001", "0001", "0010", "0100", "1000", "1111"),
    '3': ("1110", "0001", "0001", "0110", "0001", "0001", "1110"),
    '4': ("0010", "0110", "1010", "1010", "1111", "0010", "0010"),
    '6': ("0110", "1000", "1000", "1110", "1001", "1001", "0110"),
    '/': ("0001", "0001", "0010", "0010", "0100", "1000", "1000"),
    '+': ("0000", "0100", "0100", "1110", "0100", "0100", "0000"),
    'A': ("0110", "1001", "1001", "1111", "1001", "1001", "1001"),
    'D': ("1110", "1001", "1001", "1001", "1001", "1001", "1110"),
    'G': ("0110", "1001", "1000", "1011", "1001", "1001", "0110"),
    'H': ("1001", "1001", "1001", "1111", "1001", "1001", "1001"),
    'I': ("1110", "0100", "0100", "0100", "0100", "0100", "1110"),
    'M': ("1001", "1111", "1111", "1001", "1001", "1001", "1001"),
    'N': ("1001", "1101", "1011", "1001", "1001", "1001", "1001"),
    'O': ("0110", "1001", "1001", "1001", "1001", "1001", "0110"),
    'R': ("1110", "1001", "1001", "1110", "1010", "1001", "1001"),
    'U': ("1001", "1001", "1001", "1001", "1001", "1001", "0110"),
    'i': ("0100", "0000", "0100", "0100", "0100", "0100", "0100"),
}


class Canvas:
    """70x60 layered drawing canvas: 0=empty, 1=secondary(silver), 2=primary(bright white)."""

    def __init__(self):
        self.px = [[0] * W for _ in range(H)]

    def plot(self, x, y, v=2):
        ix, iy = int(round(x)), int(round(y))
        if 0 <= ix < W and 0 <= iy < H and v >= self.px[iy][ix]:
            self.px[iy][ix] = v

    def set_raw(self, x, y, v):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = v

    def rect(self, x, y, w, h, v=2):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.plot(xx, yy, v)

    def clear_rect(self, x, y, w, h):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.set_raw(xx, yy, 0)

    def box(self, x, y, w, h, t=2, v=2, round_corners=False):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                on_border = (xx < x + t or xx >= x + w - t or yy < y + t or yy >= y + h - t)
                if not on_border:
                    continue
                if round_corners:
                    dx = 0 if x + 1 <= xx <= x + w - 2 else 1
                    dy = 0 if y + 1 <= yy <= y + h - 2 else 1
                    if dx and dy:
                        continue
                self.plot(xx, yy, v)

    def line(self, x0, y0, x1, y1, r=0.8, v=2):
        steps = max(1, int(math.hypot(x1 - x0, y1 - y0) * 3))
        for i in range(steps + 1):
            t = i / steps
            cx = x0 + (x1 - x0) * t
            cy = y0 + (y1 - y0) * t
            for dy in range(-2, 3):
                for dx in range(-2, 3):
                    if math.hypot(dx, dy) <= r:
                        self.plot(cx + dx, cy + dy, v)

    def circle(self, cx, cy, rad, thickness=2.0, v=2, start_deg=0.0, end_deg=360.0):
        inner = max(0.0, rad - thickness)
        for yy in range(max(0, int(cy - rad - 2)), min(H, int(cy + rad + 3))):
            for xx in range(max(0, int(cx - rad - 2)), min(W, int(cx + rad + 3))):
                d = math.hypot(xx - cx, yy - cy)
                if inner <= d <= rad:
                    if end_deg - start_deg < 359.9:
                        ang = math.degrees(math.atan2(yy - cy, xx - cx))
                        if ang < start_deg:
                            ang += 360.0
                        if not (start_deg <= ang <= end_deg):
                            continue
                    self.plot(xx, yy, v)

    def disk(self, cx, cy, rad, v=2):
        for yy in range(max(0, int(cy - rad - 1)), min(H, int(cy + rad + 2))):
            for xx in range(max(0, int(cx - rad - 1)), min(W, int(cx + rad + 2))):
                if math.hypot(xx - cx, yy - cy) <= rad:
                    self.plot(xx, yy, v)

    def text(self, s, x, y, scale=2, gap=2, v=2, narrow=False):
        font = FONT_4X7 if narrow else FONT_5X7
        cw = 4 if narrow else 5
        cx = x
        for ch in s:
            glyph = font[ch]
            for gy, row in enumerate(glyph):
                for gx, bit in enumerate(row):
                    if bit == '1':
                        self.rect(cx + gx * scale, y + gy * scale, scale, scale, v)
            cx += cw * scale + gap

    def text_width(self, s, scale=2, gap=2, narrow=False):
        cw = 4 if narrow else 5
        return len(s) * cw * scale + max(0, len(s) - 1) * gap

    def to_rgba4444(self, orientation='23'):
        primary = 0xEEEF if str(orientation) == '23' else 0xDDDF
        secondary = 0xAAAF if str(orientation) == '23' else 0x999F
        buf = [0] * (STRIDE * H)
        for y in range(H):
            for x in range(W):
                val = self.px[y][x]
                if val == 2:
                    buf[y * STRIDE + x] = primary
                elif val == 1:
                    buf[y * STRIDE + x] = secondary
                else:
                    d2 = 99
                    for dy in range(-2, 3):
                        ny = y + dy
                        if 0 <= ny < H:
                            row = self.px[ny]
                            for dx in range(-2, 3):
                                nx = x + dx
                                if 0 <= nx < W and row[nx]:
                                    v = dx * dx + dy * dy
                                    if v < d2:
                                        d2 = v
                    if d2 <= 2:
                        buf[y * STRIDE + x] = 0x000F
                    elif d2 <= 5:
                        buf[y * STRIDE + x] = 0x0007
        return struct.pack(f'<{STRIDE * H}H', *buf)


def draw_icon(key):
    c = Canvas()
    if key == 'filter':
        # 35mm film strip with top & bottom sprocket holes + crisp centered "LUT"
        c.box(8, 10, 54, 40, t=2, v=2, round_corners=True)
        c.rect(10, 18, 50, 1, v=1)
        c.rect(10, 41, 50, 1, v=1)
        for i in range(5):
            sx = 13 + i * 10
            c.rect(sx, 14, 5, 3, v=2)
            c.rect(sx, 43, 5, 3, v=2)
        tw = c.text_width('LUT', scale=2, gap=3)
        c.text('LUT', (W - tw) // 2, 23, scale=2, gap=3, v=2)

    elif key == 'uhdr':
        # Crisp rounded HDR pill with tall bold "UHDR" + highlight star
        c.box(6, 15, 58, 30, t=2, v=1, round_corners=True)
        # Top-right highlight sparkle above frame
        c.rect(57, 9, 2, 6, v=2)
        c.rect(55, 11, 6, 2, v=2)
        tw = c.text_width('UHDR', scale=2, gap=3, narrow=True)
        c.text('UHDR', (W - tw) // 2, 23, scale=2, gap=3, v=2, narrow=True)

    elif key == 'mexp':
        # Double overlapping exposure frames (rear silver + front bright with "2x")
        c.box(10, 11, 34, 24, t=2, v=1, round_corners=True)
        c.clear_rect(23, 21, 37, 28)
        c.box(24, 22, 36, 26, t=2, v=2, round_corners=True)
        tw = c.text_width('2x', scale=2, gap=2)
        c.text('2x', 24 + (36 - tw) // 2, 28, scale=2, gap=2, v=2)

    elif key == 'rf':
        # Leica rangefinder bright-line viewfinder brackets + center cross
        c.box(8, 11, 54, 38, t=2, v=1, round_corners=True)
        # Inner bright-line corners (4 crisp L-brackets)
        x0, y0, x1, y1, arm = 18, 19, 51, 40, 8
        # Top-left
        c.rect(x0, y0, arm, 2, v=2); c.rect(x0, y0, 2, arm, v=2)
        # Top-right
        c.rect(x1 - arm + 1, y0, arm, 2, v=2); c.rect(x1 - 1, y0, 2, arm, v=2)
        # Bottom-left
        c.rect(x0, y1 - 1, arm, 2, v=2); c.rect(x0, y1 - arm + 1, 2, arm, v=2)
        # Bottom-right
        c.rect(x1 - arm + 1, y1 - 1, arm, 2, v=2); c.rect(x1 - 1, y1 - arm + 1, 2, arm, v=2)
        # Center rangefinder patch crosshair
        c.rect(31, 29, 8, 2, v=2)
        c.rect(34, 26, 2, 8, v=2)

    elif key == 'fstack':
        # 3 stacked isometric focus planes on left + bold "FS" on right
        for idx, (oy, val) in enumerate(((12, 2), (22, 1), (32, 1))):
            c.line(10, oy + 7, 23, oy, r=1.0, v=val)
            c.line(23, oy, 36, oy + 7, r=1.0, v=val)
            c.line(36, oy + 7, 23, oy + 14, r=1.0, v=val)
            c.line(23, oy + 14, 10, oy + 7, r=1.0, v=val)
        c.text('FS', 40, 23, scale=2, gap=2, v=2)

    elif key == 'pxshift':
        # 2x2 pixel-shift quad indicator above bold "240M"
        for gy in (11, 16):
            for gx in (26, 31, 36, 41):
                c.rect(gx, gy, 3, 3, v=1 if (gx + gy) % 2 else 2)
        c.box(6, 22, 58, 24, t=2, v=1, round_corners=True)
        tw = c.text_width('240M', scale=2, gap=3, narrow=True)
        c.text('240M', (W - tw) // 2, 27, scale=2, gap=3, v=2, narrow=True)

    elif key == 'spot':
        # Precision spot meter reticle + "IRE" readout
        cx, cy = 22, 24
        c.circle(cx, cy, 10.5, thickness=2.1, v=2)
        c.rect(cx - 14, cy - 1, 6, 2, v=2)
        c.rect(cx + 9, cy - 1, 6, 2, v=2)
        c.rect(cx - 1, cy - 14, 2, 6, v=2)
        c.rect(cx - 1, cy + 9, 2, 6, v=2)
        c.rect(cx - 1, cy - 1, 3, 3, v=2)
        # Compact "IRE" badge on bottom-right
        c.box(34, 29, 30, 19, t=2, v=1, round_corners=True)
        c.text('IRE', 38, 35, scale=1, gap=2, v=2)
        # Thicken IRE slightly for extra legibility
        c.text('IRE', 39, 35, scale=1, gap=2, v=2)

    elif key == 'wfm':
        # Oscilloscope frame + 50% dashed graticule + crisp multi-peak waveform curve
        c.box(9, 12, 52, 36, t=2, v=2, round_corners=True)
        for gx in range(13, 57, 5):
            c.rect(gx, 29, 2, 1, v=1)
        # Luminous waveform trace across x=13..56
        pts = [
            (13, 41), (17, 38), (21, 22), (25, 34), (29, 18),
            (34, 31), (39, 25), (44, 17), (49, 35), (53, 28), (56, 39),
        ]
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            c.line(x0, y0, x1, y1, r=1.1, v=2)
        # Subtle secondary trace shadow for authentic waveform density
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            c.line(x0, min(44, y0 + 4), x1, min(44, y1 + 4), r=0.6, v=1)

    elif key == 'dcal':
        # Monitor frame + stand + bold "CAL" + 3 calibration color-bars at bottom
        c.box(10, 10, 50, 32, t=2, v=2, round_corners=True)
        c.rect(31, 42, 8, 4, v=1)
        c.rect(22, 46, 26, 3, v=2)
        tw = c.text_width('CAL', scale=2, gap=2)
        c.text('CAL', (W - tw) // 2, 16, scale=2, gap=2, v=2)
        # 3 calibration ticks inside monitor bottom
        c.rect(16, 34, 10, 3, v=2)
        c.rect(30, 34, 10, 3, v=1)
        c.rect(44, 34, 10, 3, v=2)

    elif key == 'lenswb':
        # Camera lens barrel rings on left + bold "WB" on right
        c.circle(21, 30, 13.0, thickness=2.4, v=2)
        c.circle(21, 30, 7.2, thickness=1.8, v=1)
        c.disk(21, 30, 2.2, v=2)
        c.text('WB', 38, 23, scale=2, gap=2, v=2)

    elif key == 'shutter':
        # Stylized camera shutter / speaker + crisp musical eighth note
        c.circle(23, 30, 12.5, thickness=2.2, v=2)
        c.circle(23, 30, 5.0, thickness=1.8, v=1)
        # 4 shutter blade ticks
        c.line(23, 19, 28, 26, r=0.8, v=2)
        c.line(34, 30, 27, 35, r=0.8, v=2)
        c.line(23, 41, 18, 34, r=0.8, v=2)
        c.line(12, 30, 19, 25, r=0.8, v=2)
        # Musical note on right (stem + flag + oval head)
        c.rect(46, 17, 3, 21, v=2)
        c.line(48, 17, 57, 21, r=1.4, v=2)
        c.line(48, 22, 56, 25, r=1.1, v=1)
        c.disk(44, 38, 4.2, v=2)

    elif key == 'focus':
        # AF focus brackets + "AF" + acoustic sound waves on right
        # Left & right focus brackets
        c.rect(9, 16, 7, 2, v=2); c.rect(9, 16, 2, 28, v=2); c.rect(9, 42, 7, 2, v=2)
        c.rect(38, 16, 7, 2, v=2); c.rect(43, 16, 2, 28, v=2); c.rect(38, 42, 7, 2, v=2)
        c.text('AF', 15, 23, scale=2, gap=2, v=2)
        # 2 crisp sound wave arcs on right
        c.circle(44, 30, 10.5, thickness=2.1, v=2, start_deg=-48.0, end_deg=48.0)
        c.circle(44, 30, 16.5, thickness=2.1, v=1, start_deg=-52.0, end_deg=52.0)

    elif key == 's1hires':
        # Viewfinder focus corners + crisp centered "HD60" badge (Half-Shutter High-Res LiveView)
        c.box(7, 10, 56, 40, t=2, v=1, round_corners=True)
        # Bright outer AF viewfinder corner ticks
        c.rect(11, 14, 7, 2, v=2); c.rect(11, 14, 2, 7, v=2)
        c.rect(52, 14, 7, 2, v=2); c.rect(57, 14, 2, 7, v=2)
        c.rect(11, 44, 7, 2, v=2); c.rect(11, 39, 2, 7, v=2)
        c.rect(52, 44, 7, 2, v=2); c.rect(57, 39, 2, 7, v=2)
        tw = c.text_width('HD60', scale=2, gap=3, narrow=True)
        c.text('HD60', (W - tw) // 2, 23, scale=2, gap=3, v=2, narrow=True)

    elif key == 'rawbit':
        # Rounded sensor bit-depth card with top "RAW" tag + bold "14/12"
        c.box(7, 10, 56, 40, t=2, v=1, round_corners=True)
        tw_r = c.text_width('RAW', scale=1, gap=2)
        c.text('RAW', (W - tw_r) // 2, 14, scale=1, gap=2, v=2)
        c.text('RAW', (W - tw_r) // 2 + 1, 14, scale=1, gap=2, v=2)
        c.rect(12, 23, 46, 1, v=1)
        tw = c.text_width('14/12', scale=2, gap=2, narrow=True)
        c.text('14/12', (W - tw) // 2, 28, scale=2, gap=2, v=2, narrow=True)

    elif key == 'burst':
        # Cascading high-speed electronic burst frames + bold "Hi++"
        c.box(16, 8, 46, 28, t=2, v=1, round_corners=True)
        c.clear_rect(11, 13, 48, 30)
        c.box(12, 14, 46, 28, t=2, v=1, round_corners=True)
        c.clear_rect(7, 19, 48, 32)
        c.box(8, 20, 46, 30, t=2, v=2, round_corners=True)
        tw = c.text_width('Hi++', scale=2, gap=2, narrow=True)
        c.text('Hi++', 8 + (46 - tw) // 2, 28, scale=2, gap=2, v=2, narrow=True)

    elif key == 'desqueeze':
        # Wide 2.39:1 cinemascope anamorphic frame with outward horizontal stretch arrows + "ANAM"
        c.box(6, 15, 58, 30, t=2, v=2, round_corners=True)
        # Left & right stretch arrows above/below bars
        c.line(13, 11, 22, 11, r=0.9, v=1); c.line(13, 11, 16, 8, r=0.8, v=1)
        c.line(56, 11, 47, 11, r=0.9, v=1); c.line(56, 11, 53, 8, r=0.8, v=1)
        c.line(13, 49, 22, 49, r=0.9, v=1); c.line(13, 49, 16, 52, r=0.8, v=1)
        c.line(56, 49, 47, 49, r=0.9, v=1); c.line(56, 49, 53, 52, r=0.8, v=1)
        tw = c.text_width('ANAM', scale=2, gap=3, narrow=True)
        c.text('ANAM', (W - tw) // 2, 23, scale=2, gap=3, v=2, narrow=True)

    elif key == 'rec_start':
        # Movie REC Start sound: bold REC dot on top-left + play triangle + acoustic wave arcs
        c.box(7, 11, 38, 38, t=2, v=1, round_corners=True)
        c.disk(17, 21, 4.2, v=2)
        # Filled right-pointing play/start triangle in bottom-right of frame
        for dy in range(-7, 8):
            span = max(0, 11 - int(abs(dy) * 1.45))
            for dx in range(span):
                c.plot(25 + dx, 34 + dy, 2)
        # 2 crisp sound wave arcs on right
        c.circle(45, 30, 10.5, thickness=2.1, v=2, start_deg=-48.0, end_deg=48.0)
        c.circle(45, 30, 16.5, thickness=2.1, v=1, start_deg=-52.0, end_deg=52.0)

    elif key == 'rec_stop':
        # Movie REC Stop sound: bold rounded frame + crisp solid stop square + acoustic wave arcs
        c.box(7, 11, 38, 38, t=2, v=1, round_corners=True)
        c.rect(18, 22, 16, 16, v=2)
        # 2 crisp sound wave arcs on right
        c.circle(45, 30, 10.5, thickness=2.1, v=2, start_deg=-48.0, end_deg=48.0)
        c.circle(45, 30, 16.5, thickness=2.1, v=1, start_deg=-52.0, end_deg=52.0)

    elif key == 'localsend':
        # Wireless LocalSend icon: Wi-Fi arcs on top + bold upward send arrow + "LS" badge
        c.circle(35, 30, 19.0, thickness=2.2, v=1, start_deg=-138.0, end_deg=-42.0)
        c.circle(35, 30, 13.0, thickness=2.2, v=2, start_deg=-134.0, end_deg=-46.0)
        # Upward send arrow shaft + chevron
        c.rect(33, 22, 4, 14, v=2)
        c.line(35, 20, 27, 27, r=1.2, v=2)
        c.line(35, 20, 43, 27, r=1.2, v=2)
        # Bottom rounded tray + bold "LS"
        c.box(13, 37, 44, 15, t=2, v=1, round_corners=True)
        tw = c.text_width('LS', scale=1, gap=3)
        c.text('LS', (W - tw) // 2, 41, scale=1, gap=3, v=2)
        c.text('LS', (W - tw) // 2 + 1, 41, scale=1, gap=3, v=2)

    else:
        raise ValueError(f'Unknown custom Fn icon key: {key}')
    return c


def custom_fn_icon_pixels(key, orientation='23'):
    return draw_icon(key).to_rgba4444(orientation)
