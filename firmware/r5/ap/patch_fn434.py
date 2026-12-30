"""Expose all 16 custom MIDs + native LUT Movie Fn items in Fn Menu Settings candidate groups.

Only group item counts, originally zero item slots, hidden R5 slot 0x0b1, and native
0x1f5/0x43c col16 flags change. No executable bytes or relocation entries are introduced.
"""
from pathlib import Path
import argparse
import hashlib
import json
import struct

GROUP_VA = 0x3E6F218
COUNT_VA = GROUP_VA + 8
CREATIVE_VA = 0x3E6F264
INSERT_VA = 0x3E6F3A4
COLOR_APPEND_MIDS = (
    0x635, # 自定义滤镜
    0x63B, # 机内 Ultra HDR
    0x63E, # 多重曝光(实时叠图)
    0x443, # 波形图显示
    0x641, # 屏幕校色
    0x642, # 半按高清取景
    0x638, # 副厂矫正
    0x64A, # 自定义快门音 (Still-only; 0x636 reserved for Sony MENU_ID_INVALID)
    0x639, # 自定义对焦音 (Still-only)
    0x645, # 自定义开始录像音 (Movie/S&Q-only)
    0x647, # 自定义停止录像音 (Movie/S&Q-only)
    0x649, # LocalSend 无线快传
)
STILL_ONLY_MIDS = frozenset((0x64A, 0x639))
MOVIE_ONLY_MIDS = frozenset((0x645, 0x647))

# Fn gid=22 (Zebra Display): append 0x63d (像素测光/色温表) right after 0x1fb
FN22_GROUP_VA = 0x3E6F8A4
FN22_COUNT_VA = FN22_GROUP_VA + 8
FN22_INSERT_VA = FN22_GROUP_VA + 12 + 2 * 64
SPOT_MID = 0x63D

# Fn gid=0 (Image Quality/Rec): replace hidden R5 slot[23] (0x0b1, right below 0x0af APS-C) with 0x63c (旁轴亮线模式)
FN0_GROUP_VA = 0x3E675A8
FN0_APSC_VA = 0x3E67B34
FN0_RF_VA = 0x3E67B74
RF_MID = 0x63C

# Fn gid=5 (Shooting -> Drive Mode): append 0x63f (智能景深合成), 0x640 (多帧高像素合成),
# 0x643 (RAW色深模式) & 0x644 (电子连拍加速) right after 0x13c
FN5_GROUP_VA = 0x3E68FD8
FN5_COUNT_VA = FN5_GROUP_VA + 8
FN5_INSERT_VA = 0x3E691A4
DRIVE_APPEND_MIDS = (
    0x63F, # 智能景深合成
    0x640, # 多帧高像素合成
    0x643, # RAW 色深模式
    0x644, # 电子连拍加速
)

# Native LUT Movie/PB Fn Settings col16 enable flags (0x1f5 SelectLUT & 0x43c DisplayLUT)
LUT_FN_COL16_FLAGS = (
    (0x3E6F324, 0x1F5, 49), # gid=21 SelectLUT col16 Movie=1
    (0x3E7FF74, 0x43C, 49), # DisplayLUT col16 Movie=1
    (0x3E80034, 0x43C, 50), # DisplayLUT col16 Playback=1
)

CREATIVE_FLAGS = bytes.fromhex(
    "010100010100010100010100010100010100010100010100000000010100"
    "010100010100010100010100010100010100010100010100010100010100"
)


def apply_fn_patch(raw, features=None):
    """Return patched bytes and source-bound ledger; strict preconditions."""
    raw = bytes(raw)
    assert raw[:6] == b"\x7fELF\x02\x01"
    en = (features['enabled'] if features else None)
    def has(fid):
        return True if en is None else bool(en.get(fid, False))
    mid_gate = {
        0x635: True,
        0x63B: has('ultra_hdr'),
        0x63E: has('multi_exposure'),
        0x443: has('waveform_v2'),
        0x641: has('dcal_lcd'),
        0x642: has('s1_hires_hd60'),
        0x638: has('lens_wb_cal'),
        0x64A: has('custom_audio_4ch'),
        0x639: has('custom_audio_4ch'),
        0x645: has('custom_audio_4ch'),
        0x647: has('custom_audio_4ch'),
        0x649: has('localsend_wifi'),
        0x63F: has('focus_stack'),
        0x640: has('pixel_shift_240m'),
        0x643: has('eshutter_burst_raw'),
        0x644: has('eshutter_burst_raw'),
    }
    color_mids = tuple(m for m in COLOR_APPEND_MIDS if mid_gate[m])
    drive_mids = tuple(m for m in DRIVE_APPEND_MIDS if mid_gate[m])
    # Color/Tone gid=21 (slots 6..13 are originally zero)
    assert struct.unpack_from("<III", raw, GROUP_VA) == (21, 0x0200604E, 6)
    assert struct.unpack_from("<I", raw, CREATIVE_VA)[0] == 0x1F2
    flags = raw[CREATIVE_VA + 4:CREATIVE_VA + 64]
    assert flags == CREATIVE_FLAGS and len(flags) == 60
    assert all(flags[i] == 0 for i in range(2, 60, 3)), "play must remain excluded"
    color_span = 64 * len(color_mids)
    assert raw[INSERT_VA:INSERT_VA + color_span] == bytes(color_span)
    old_group = raw[GROUP_VA:GROUP_VA + 0x68C]
    old_ids = [struct.unpack_from("<I", old_group, 12 + 64 * i)[0] for i in range(6)]
    assert old_ids == [0x1F1, 0x1F2, 0x1F3, 0x1F4, 0x1F5, 0x1F9]
    still_flags = bytes(flags[i] if (i % 3) == 0 else 0 for i in range(60))
    movie_flags = bytes(flags[i] if (i % 3) == 1 else 0 for i in range(60))
    out = bytearray(raw)
    spans = []
    if color_mids:
        struct.pack_into("<I", out, COUNT_VA, 6 + len(color_mids))
        for idx, mid in enumerate(color_mids):
            at = INSERT_VA + idx * 64
            mflags = still_flags if mid in STILL_ONLY_MIDS else (movie_flags if mid in MOVIE_ONLY_MIDS else flags)
            out[at:at + 64] = struct.pack("<I", mid) + mflags
        spans.append(dict(va=hex(COUNT_VA), file_offset=COUNT_VA,
                          before=raw[COUNT_VA:COUNT_VA + 4].hex(), after=out[COUNT_VA:COUNT_VA + 4].hex()))
        spans.append(dict(va=hex(INSERT_VA), file_offset=INSERT_VA,
                          before=raw[INSERT_VA:INSERT_VA + color_span].hex(), after=out[INSERT_VA:INSERT_VA + color_span].hex()))
    # Zebra Display gid=22 (slot 2 is originally zero)
    if has('spot_meter'):
        assert struct.unpack_from("<III", raw, FN22_GROUP_VA) == (22, 0x0200608B, 2)
        assert struct.unpack_from("<I", raw, FN22_INSERT_VA - 64)[0] == 0x1FB
        assert raw[FN22_INSERT_VA:FN22_INSERT_VA + 64] == bytes(64)
        struct.pack_into("<I", out, FN22_COUNT_VA, 3)
        out[FN22_INSERT_VA:FN22_INSERT_VA + 64] = struct.pack("<I", SPOT_MID) + flags
        spans.append(dict(va=hex(FN22_COUNT_VA), file_offset=FN22_COUNT_VA,
                          before=raw[FN22_COUNT_VA:FN22_COUNT_VA + 4].hex(), after=out[FN22_COUNT_VA:FN22_COUNT_VA + 4].hex()))
        spans.append(dict(va=hex(FN22_INSERT_VA), file_offset=FN22_INSERT_VA,
                          before=raw[FN22_INSERT_VA:FN22_INSERT_VA + 64].hex(), after=out[FN22_INSERT_VA:FN22_INSERT_VA + 64].hex()))
    # Fn gid=0 hidden R5 slot[23] (0x0b1)
    if has('rangefinder_crop'):
        assert struct.unpack_from("<III", raw, FN0_GROUP_VA) == (0, 0x0200606E, 26)
        assert struct.unpack_from("<I", raw, FN0_APSC_VA)[0] == 0x0AF
        assert struct.unpack_from("<I", raw, FN0_RF_VA)[0] == 0x0B1
        assert raw[FN0_RF_VA + 4 + 9:FN0_RF_VA + 4 + 12] == b"\x00\x00\x00"
        out[FN0_RF_VA:FN0_RF_VA + 64] = struct.pack("<I", RF_MID) + flags
        spans.append(dict(va=hex(FN0_RF_VA), file_offset=FN0_RF_VA,
                          before=raw[FN0_RF_VA:FN0_RF_VA + 64].hex(), after=out[FN0_RF_VA:FN0_RF_VA + 64].hex()))
    # Fn gid=5 (Drive Mode) slots 7..10 are zero
    if drive_mids:
        drive_span = 64 * len(drive_mids)
        assert struct.unpack_from("<III", raw, FN5_GROUP_VA) == (5, 0x0200603C, 7)
        assert struct.unpack_from("<I", raw, FN5_INSERT_VA - 64)[0] == 0x13C
        assert raw[FN5_INSERT_VA:FN5_INSERT_VA + drive_span] == bytes(drive_span)
        struct.pack_into("<I", out, FN5_COUNT_VA, 7 + len(drive_mids))
        for idx, mid in enumerate(drive_mids):
            at = FN5_INSERT_VA + idx * 64
            out[at:at + 64] = struct.pack("<I", mid) + flags
        spans.append(dict(va=hex(FN5_COUNT_VA), file_offset=FN5_COUNT_VA,
                          before=raw[FN5_COUNT_VA:FN5_COUNT_VA + 4].hex(), after=out[FN5_COUNT_VA:FN5_COUNT_VA + 4].hex()))
        spans.append(dict(va=hex(FN5_INSERT_VA), file_offset=FN5_INSERT_VA,
                          before=raw[FN5_INSERT_VA:FN5_INSERT_VA + drive_span].hex(), after=out[FN5_INSERT_VA:FN5_INSERT_VA + drive_span].hex()))
    # Native LUT Fn Settings col16 flags are originally 0
    lut_flags_applied = []
    if has('cinema_mlut'):
        for ea, exp_mid, foff in LUT_FN_COL16_FLAGS:
            assert struct.unpack_from("<I", raw, ea)[0] == exp_mid
            assert raw[ea + 4 + foff] == 0
            out[ea + 4 + foff] = 1
            at = ea + 4 + foff
            spans.append(dict(va=hex(at), file_offset=at, before="00", after="01"))
            lut_flags_applied.append(hex(at))
    assert out[CREATIVE_VA:CREATIVE_VA + 64] == raw[CREATIVE_VA:CREATIVE_VA + 64]
    appended = list(color_mids) + ([SPOT_MID] if has('spot_meter') else []) + list(drive_mids)
    ledger = dict(source_sha256=hashlib.sha256(raw).hexdigest(),
                  patched_sha256=hashlib.sha256(out).hexdigest(),
                  added_rx_bytes=0, added_bss_bytes=0,
                  changed_bytes=sum(a != b for a, b in zip(raw, out)),
                  native_builder="0x1bdd6f8", native_valid="0x1bd8d9c",
                  group_va=hex(GROUP_VA), original_ids=list(map(hex, old_ids)),
                  appended_mids=[hex(m) for m in appended],
                  lut_fn_col16_flags=lut_flags_applied,
                  fn0_replaced_mid=(hex(RF_MID) if has('rangefinder_crop') else None),
                  still_movie_flags_from="0x1f2",
                  play_enabled=False, patches=spans)
    return bytes(out), ledger


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--source", required=True, type=Path)
    p.add_argument("--output", required=True, type=Path)
    p.add_argument("--ledger", required=True, type=Path)
    a = p.parse_args()
    patched, ledger = apply_fn_patch(a.source.read_bytes())
    a.output.parent.mkdir(parents=True, exist_ok=True)
    a.output.write_bytes(patched)
    a.ledger.write_text(json.dumps(ledger, indent=2) + "\n")
    print(json.dumps({k: v for k, v in ledger.items() if k != "patches"}))


if __name__ == "__main__":
    main()
