#!/usr/bin/env python3
"""Unpack official Sony A7R V v4.00 BODYDATA.DAT into verified build inputs and inputs.json.

Only operates offline on a user-supplied official v4.00 BODYDATA.DAT.
Every extracted file is checked against build_support/inputs.lock.json.
"""
from pathlib import Path
import argparse
import io
import json
import shutil
import sys
import tarfile

import numpy as np
from Cryptodome.Cipher import AES

HERE = Path(__file__).resolve().parent
SUPPORT = HERE / 'build_support'
sys.path[:0] = [str(SUPPORT), str(SUPPORT / 'lib')]

from stock_inputs import identity, save
from signature import inspect
from fwtool.sony import constants
from fwtool.sony.fdat import FdatHeader, FdatFileSystemHeader
from ext2read import Ext2
from fat_reader import Fat12

CHUNK = 4 << 20


def decrypt_fdat(dat_path: Path, fdat_path: Path) -> None:
    layout = inspect(dat_path)
    body_size = layout['signed_size'] - 16
    with dat_path.open('rb') as src:
        src.seek(layout['signature_offset'] - 16)
        iv = src.read(16)
        src.seek(layout['signed_offset'])
        ecb = AES.new(constants.key_aes, AES.MODE_ECB)
        cbc = AES.new(constants.key_cxd90057_k8, AES.MODE_CBC, iv)
        done = 0
        with fdat_path.open('wb') as dst:
            while done < body_size:
                encoded = src.read(min(CHUNK, body_size - done))
                if not encoded or len(encoded) % 1024 != 0:
                    raise ValueError('Invalid encrypted FDAT extent')
                decoded = (ecb.decrypt(encoded[:512]) + cbc.decrypt(encoded[512:])) if done == 0 else cbc.decrypt(encoded)
                words = np.frombuffer(decoded, dtype='<u2').reshape(-1, 512)
                if not bool(np.all((words[:, 1:].sum(axis=1, dtype=np.uint64) & 0xFFFF) == words[:, 0])):
                    raise ValueError('Encrypted FDAT block checksum mismatch')
                sizes = words[:, 1] & 0x7FFF
                raw_blocks = np.frombuffer(decoded, dtype=np.uint8).reshape(-1, 1024)
                if bool(np.all(sizes == 1020)):
                    dst.write(raw_blocks[:, 4:].tobytes())
                else:
                    for i, sz in enumerate(sizes):
                        dst.write(raw_blocks[i, 4:4 + int(sz)].tobytes())
                done += len(encoded)


def extract_fat_file(img_path: Path, filename: str, out_path: Path) -> None:
    fat = Fat12(img_path)
    try:
        _, first_cluster, size = fat.find(filename)
        buf = bytearray()
        for c in fat.chain(first_cluster):
            off = fat.cluster_offset(c)
            buf.extend(fat.mm[off:off + fat.cluster_size])
        out_path.write_bytes(bytes(buf[:size]))
    finally:
        fat.mm.close()
        fat.f.close()


def extract_ext2_file(img_path: Path, rel_path: str, out_path: Path) -> None:
    fs = Ext2(str(img_path))
    try:
        ino = fs.walk(rel_path)
        out_path.write_bytes(fs.read_inode(ino))
    finally:
        fs.mm.close()
        fs.f.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stock-dat', type=Path, required=True, help='Official Sony A7R V v4.00 BODYDATA.DAT')
    parser.add_argument('--output', type=Path, required=True, help='Output directory for unpacked files and inputs.json')
    parser.add_argument('--keys-dir', type=Path, default=None, help='Directory containing research-public.pem & research-signing-private.pem (e.g. ../a7r5-rea/a7r5-dat-tool/keys)')
    args = parser.parse_args()

    locked = json.loads((SUPPORT / 'inputs.lock.json').read_text())
    stock_dat = args.stock_dat.expanduser().resolve()
    if not stock_dat.is_file() or identity(stock_dat) != locked['original_dat']:
        raise ValueError(f'Stock DAT mismatch (expected official Sony A7R V v4.00 SHA-256 {locked["original_dat"]["sha256"]})')

    out = args.output.expanduser().resolve()
    if out == HERE or out.is_relative_to(HERE) or HERE.is_relative_to(out):
        parser.error('Output directory must be outside the firmware/r5 source tree')
    out.mkdir(parents=True, exist_ok=True)

    fdat_path = out / 'firmware.fdat'
    tar_path = out / 'firmware.tar'
    updater_path = out / 'updater.img'
    n5_path = out / 'nflasha5'
    n8_path = out / 'nflasha8'
    n15_path = out / 'nflasha15'
    ap_path = out / 'appFw.so'
    cp_path = out / 'cpapp-b.bin'

    if not fdat_path.is_file() or identity(fdat_path) != locked['original_fdat']:
        print('Decrypting FDAT from stock 4.00 BODYDATA.DAT...', flush=True)
        decrypt_fdat(stock_dat, fdat_path)

    print('Extracting updater.img and firmware.tar...', flush=True)
    with fdat_path.open('rb') as f:
        hdr_bytes = f.read(512)
        head = FdatHeader.unpack(io.BytesIO(hdr_bytes))
        oldfs = FdatFileSystemHeader.unpack(head.fileSystemHeaders, 0)
        f.seek(oldfs.offset)
        updater_path.write_bytes(f.read(oldfs.size))
        f.seek(head.firmwareOffset)
        left = head.firmwareSize
        with tar_path.open('wb') as tf:
            while left > 0:
                chunk = f.read(min(CHUNK, left))
                if not chunk:
                    raise ValueError('Truncated firmware.tar inside FDAT')
                tf.write(chunk)
                left -= len(chunk)

    print('Extracting nflasha5, nflasha8, nflasha15 from firmware.tar...', flush=True)
    want_partitions = {'nflasha5': n5_path, 'nflasha8': n8_path, 'nflasha15': n15_path}
    found = set()
    with tarfile.open(tar_path, 'r') as tf:
        for member in tf:
            base = Path(member.name).name
            if base in want_partitions and member.isfile():
                with tf.extractfile(member) as src, want_partitions[base].open('wb') as dst:
                    shutil.copyfileobj(src, dst, CHUNK)
                found.add(base)
    if found != set(want_partitions):
        raise ValueError(f'Missing partitions in firmware.tar: {sorted(set(want_partitions) - found)}')

    print('Extracting appFw.so from nflasha15 and cpapp-b.bin from nflasha8...', flush=True)
    extract_ext2_file(n15_path, 'lib/appFw.so', ap_path)
    extract_fat_file(n8_path, 'CPAPP-B.BIN', cp_path)

    extracted = {
        'original_dat': stock_dat,
        'original_fdat': fdat_path,
        'original_tar': tar_path,
        'updater': updater_path,
        'stock_ap': ap_path,
        'stock_cp': cp_path,
        'stock_nflasha5': n5_path,
        'stock_nflasha15': n15_path,
        'stock_nflasha8': n8_path,
    }
    for key, path in extracted.items():
        if identity(path) != locked[key]:
            raise ValueError(f'Extracted file SHA-256 mismatch for {key}: {path}')

    inputs_cfg = {k: str(v) for k, v in extracted.items()}
    if args.keys_dir:
        kdir = args.keys_dir.expanduser().resolve()
        pub = kdir / 'research-public.pem'
        priv = kdir / 'research-signing-private.pem'
        sony = kdir / 'sony-original-public.pem'
        inputs_cfg['public_key'] = str(pub)
        inputs_cfg['private_key'] = str(priv)
        if sony.is_file():
            inputs_cfg['sony_public_key'] = str(sony)
    else:
        inputs_cfg['public_key'] = '/path/to/a7r5-rea/a7r5-dat-tool/keys/research-public.pem'
        inputs_cfg['private_key'] = '/path/to/a7r5-rea/a7r5-dat-tool/keys/research-signing-private.pem'

    inputs_json = out / 'inputs.json'
    save(inputs_json, inputs_cfg)
    print(json.dumps({'passed': True, 'inputs_json': str(inputs_json), 'verified_files': len(extracted)}, indent=2))


if __name__ == '__main__':
    main()
