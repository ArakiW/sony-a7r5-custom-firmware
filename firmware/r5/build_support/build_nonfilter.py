#!/usr/bin/env python3
"""Rebuild the retained AVCAM/MPR/aspect resources from original inputs."""
from pathlib import Path
import argparse
import importlib.util
import json
import subprocess
import sys
import tarfile

HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(HERE / 'lib'), str(HERE / 'vendor'), str(HERE.parent)]
from a7r5dat.ext2_patch import reader
from a7r5dat.fat import FatImage
from stock_inputs import load_inputs, save, sha
from features import load_features_file


def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inputs', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--features', type=Path, default=None)
    args = parser.parse_args()
    assert __debug__
    feat = load_features_file(args.features)
    qol_on = bool(feat['enabled']['qol_unlocks'])
    config = load_inputs(args.inputs)
    out = args.output.resolve()
    if out.exists():
        parser.error('Output must be a new directory')
    out.mkdir(parents=True)
    with tarfile.open(config['original_tar'], 'r:') as archive:
        raw = archive.extractfile('0700_part_image/dev/nflasha3').read()
    avcam = FatImage(raw).read('/av-cam.bin')
    del raw
    av = module('owner_submit465_avcam', HERE / 'nonfilter/avcam_patch.py')
    av_report = av.patch_avcam(avcam, out / 'avcam')
    assert av_report['passed'] and av_report['reverse_exact']
    fs = reader(config['stock_nflasha15'].read_bytes())
    mpr = fs.read_inode(fs.walk('/lib/libmpr.so'))
    mp = module('owner_submit465_mpr', HERE / 'nonfilter/mpr_patch.py')
    mp_report = mp.patch_mpr(mpr, out / 'mpr', media_rate_bypass=qol_on)
    assert mp_report['passed']
    inputs = out / 'resource-inputs'
    inputs.mkdir()
    manifest = json.loads((HERE / 'resources/inputs.json').read_text(encoding='utf-8'))
    for row in manifest['resource_files']:
        raw = fs.read_inode(fs.walk('/share/app/' + row['name']))
        target = inputs / row['name']
        target.write_bytes(raw)
        assert len(raw) == row['bytes'] and sha(target) == row['sha256']
    del fs
    command = [sys.executable, '-B', str(HERE / 'resources/build_resources.py'),
        '--input-root', str(inputs), '--output', str(out / 'resources')]
    compiled = subprocess.run(command, capture_output=True, text=True)
    (out / 'resources.log').write_text(compiled.stdout + compiled.stderr, encoding='utf-8', newline='\n')
    assert compiled.returncode == 0, compiled.stdout + compiled.stderr
    resource_sha = sha(out / 'resources/manifest.json')
    assert resource_sha == '02dca4cf9e475280242aa3b346f8bc6e93dbecf94326478915fd2920a5a314bc', resource_sha
    report = dict(passed=True, version='4.85', camera_io=False,
        AVCAM=av_report['sha256'], MPR=mp_report['sha256'],
        resource_manifest_sha256=resource_sha,
        previous_custom_firmware_input=False)
    save(out / 'build.json', report)
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
