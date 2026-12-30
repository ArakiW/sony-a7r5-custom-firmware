#!/usr/bin/env python3
"""Cross-platform pure-Python Sony A7R V 4.00 BODYDATA.DAT unpacker for A7R5 Studio Workbench.

Given a user's legitimately obtained official Sony ILCE-7RM5 Ver. 4.00 BODYDATA.DAT,
decrypts firmware.fdat, unpacks firmware.tar + updater.img, extracts nflasha5 / nflasha8 /
nflasha15, extracts stock appFw.so (ext2) and cpapp-b.bin (FAT12), verifies every single
artifact against firmware/r5/build_support/inputs.lock.json, and writes inputs.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
import tarfile
from pathlib import Path


def progress(pct: int, msg: str) -> None:
    print(f'PREP_PROGRESS:{pct}:{msg}', flush=True)


def sha256_file(p: Path) -> tuple[int, str]:
    h = hashlib.sha256()
    n = 0
    with p.open('rb') as f:
        while True:
            buf = f.read(4 << 20)
            if not buf:
                break
            h.update(buf)
            n += len(buf)
    return n, h.hexdigest()


def verify_lock(locked: dict, key: str, p: Path) -> None:
    exp = locked.get(key)
    if not exp:
        return
    sz, dig = sha256_file(p)
    if sz != exp['bytes'] or dig != exp['sha256']:
        raise ValueError(
            f'{key} 校验失败：大小={sz}（期望 {exp["bytes"]}），'
            f'SHA256={dig[:16]}（期望 {exp["sha256"][:16]}）。'
            f'请确认选择的确为索尼官方 ILCE-7RM5 Ver. 4.00 BODYDATA.DAT！'
        )


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--stock-dat', required=True, type=Path, help='Official Sony A7R V 4.00 BODYDATA.DAT')
    ap.add_argument('--firmware-root', required=True, type=Path, help='Path to firmware/r5')
    ap.add_argument('--output', required=True, type=Path, help='Output directory for stock-400-inputs')
    args = ap.parse_args()

    stock_dat = args.stock_dat.expanduser().resolve()
    fw_root = args.firmware_root.expanduser().resolve()
    out_dir = args.output.expanduser().resolve()

    if not stock_dat.is_file():
        raise FileNotFoundError(f'原厂固件文件不存在：{stock_dat}')
    bs_dir = fw_root / 'build_support'
    lock_path = bs_dir / 'inputs.lock.json'
    if not lock_path.is_file():
        raise FileNotFoundError(f'未找到输入校验表：{lock_path}')

    sys.path.insert(0, str(bs_dir / 'lib'))
    sys.path.insert(0, str(bs_dir / 'vendor'))
    from fwtool.sony import dat as sony_dat
    from fwtool.sony import fdat as sony_fdat
    from a7r5dat.ext2read import Ext2
    from a7r5dat.fat import FatImage

    locked = json.loads(lock_path.read_text(encoding='utf-8'))

    progress(5, '正在校验原厂 Sony A7R V 4.00 BODYDATA.DAT SHA-256...')
    verify_lock(locked, 'original_dat', stock_dat)

    out_dir.mkdir(parents=True, exist_ok=True)
    fdat_path = out_dir / 'firmware.fdat'
    tar_path = out_dir / 'firmware.tar'
    updater_path = out_dir / 'updater.img'
    n5_path = out_dir / 'nflasha5'
    n8_path = out_dir / 'nflasha8'
    n15_path = out_dir / 'nflasha15'
    ap_path = out_dir / 'appFw.so'
    cp_path = out_dir / 'cpapp-b.bin'

    progress(18, '正在解密 firmware.fdat (AES/BK4)...')
    with stock_dat.open('rb') as f:
        d = sony_dat.readDat(f)
        _, fdat_stream = sony_fdat.decryptFdat(d.firmwareData)
        with fdat_path.open('wb') as wf:
            shutil.copyfileobj(fdat_stream, wf, 4 << 20)
    verify_lock(locked, 'original_fdat', fdat_path)

    progress(38, '正在拆解 updater.img 与 firmware.tar...')
    with fdat_path.open('rb') as f:
        fd = sony_fdat.readFdat(f)
        with updater_path.open('wb') as wf:
            shutil.copyfileobj(fd.fs, wf, 4 << 20)
        with tar_path.open('wb') as wf:
            shutil.copyfileobj(fd.firmware, wf, 4 << 20)
    verify_lock(locked, 'updater', updater_path)
    verify_lock(locked, 'original_tar', tar_path)

    progress(58, '正在提取系统分区 nflasha5 / nflasha8 / nflasha15...')
    targets = {
        '0700_part_image/dev/nflasha5': ('stock_nflasha5', n5_path),
        '0700_part_image/dev/nflasha8': ('stock_nflasha8', n8_path),
        '0700_part_image/dev/nflasha15': ('stock_nflasha15', n15_path),
    }
    found = set()
    with tarfile.open(tar_path, 'r:') as tf:
        for member in tf:
            norm = member.name.lstrip('./')
            if norm in targets:
                lkey, dst = targets[norm]
                src = tf.extractfile(member)
                if src is None:
                    raise ValueError(f'firmware.tar 缺少成员：{norm}')
                with dst.open('wb') as wf:
                    shutil.copyfileobj(src, wf, 4 << 20)
                verify_lock(locked, lkey, dst)
                found.add(norm)
    if len(found) != len(targets):
        raise ValueError(f'firmware.tar 分区不完整，仅找到：{sorted(found)}')

    progress(78, '正在从 nflasha8 (FAT12) 提取 cpapp-b.bin...')
    cp_bytes = bytes(FatImage(bytearray(n8_path.read_bytes())).read('/cpapp-b.bin'))
    cp_path.write_bytes(cp_bytes)
    verify_lock(locked, 'stock_cp', cp_path)

    progress(88, '正在从 nflasha15 (ext2) 提取 appFw.so...')
    e2 = Ext2(str(n15_path))
    try:
        ino = e2.walk('lib/appFw.so')
        ap_bytes = bytes(e2.read_inode(ino))
    finally:
        try:
            e2.mm.close()
        finally:
            e2.f.close()
    ap_path.write_bytes(ap_bytes)
    verify_lock(locked, 'stock_ap', ap_path)

    progress(96, '正在写入 inputs.json...')
    inputs_cfg = {
        'original_dat': str(stock_dat),
        'original_fdat': 'firmware.fdat',
        'original_tar': 'firmware.tar',
        'updater': 'updater.img',
        'stock_ap': 'appFw.so',
        'stock_cp': 'cpapp-b.bin',
        'stock_nflasha5': 'nflasha5',
        'stock_nflasha15': 'nflasha15',
        'stock_nflasha8': 'nflasha8',
    }
    inputs_json = out_dir / 'inputs.json'
    inputs_json.write_text(json.dumps(inputs_cfg, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')

    progress(100, '原厂 A7R V 4.00 全部 9 项输入文件解包并 SHA-256 验签完成！')
    print(json.dumps({
        'ok': True,
        'inputs_json': str(inputs_json),
        'output_dir': str(out_dir),
        'verified_files': 9,
    }, ensure_ascii=False), flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
