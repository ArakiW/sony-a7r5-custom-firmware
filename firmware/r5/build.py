#!/usr/bin/env python3
"""Build R5 4.85 from immutable original inputs and the locked current source.

No camera, SD-card, USB, deployment or network operation exists here. Cross-platform
and cross-compiler AP/CP hash differences against validation.lock.json are allowed
by default (pass --strict-component-hashes to enforce exact reference matches).
Signing accepts any user-supplied 2048-bit RSA keypair.
"""
from pathlib import Path
import argparse
import importlib
import json
import os
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
SUPPORT = HERE / 'build_support'
sys.path[:0] = [str(SUPPORT), str(HERE)]
from stock_inputs import identity, load_inputs, save, sha
from freeze_sources import check
from validation465 import load_validation, match_components
from features import load_features_file


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--inputs', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--stage', choices=('components', 'all'), default='components')
    parser.add_argument('--version', default='4.47', help='Target FDAT version string (e.g. 4.47)')
    parser.add_argument('--features', type=Path, default=None, help='Optional modular feature selection JSON')
    parser.add_argument('--skip-host-checks', action='store_true', help='Skip 00-host-checks when running repeated modular builds')
    parser.add_argument('--e2fsck', type=Path)
    parser.add_argument('--reference-dat', type=Path, help='Compare independently regenerated package to this read-only DAT without writing a second copy')
    parser.add_argument('--a7cr-dat', type=Path, default=None, help='Original A7CR 2.01 BODYDATA.DAT (or set A7CR_DAT)')
    parser.add_argument('--donor-cache', type=Path, default=None, help='Extracted A7CR 2.01 donor cache dir (or set A7CR_DONOR_CACHE)')
    parser.add_argument('--strict-component-hashes', action='store_true', help='Require compiled AP/CP/AVCAM/MPR SHA256 to match author validation.lock.json exactly')
    args = parser.parse_args()
    assert __debug__, 'Do not disable integrity assertions with -O'
    import re
    vm = re.fullmatch(r'([0-9])\.([0-9]{2})', str(args.version).strip())
    if not vm:
        parser.error(f'--version must use format X.YY (e.g. 4.45 or 5.00), got {args.version!r}')
    if (int(vm.group(1)), int(vm.group(2))) <= (4, 0):
        parser.error(f'--version {args.version} must be strictly higher than base official firmware 4.00')
    args.version = f'{int(vm.group(1))}.{int(vm.group(2)):02d}'
    if args.reference_dat and args.stage != 'all':
        parser.error('--reference-dat requires --stage all')
    feat = load_features_file(args.features)
    is_full = feat['is_full_profile']
    drv = feat['derived']
    lock = check() if is_full else {}
    config_path = args.inputs.expanduser().resolve()
    paths = load_inputs(config_path, signing=args.stage == 'all')
    out = args.output.expanduser().resolve()
    if out.exists() or out == HERE or out.is_relative_to(HERE) or HERE.is_relative_to(out):
        parser.error('Output must be a new directory outside the source distribution')
    compiler = shutil.which('clang')
    assert compiler, 'clang is required'
    compiler_version = subprocess.run([compiler, '--version'], capture_output=True, text=True, check=True).stdout
    checker = None
    if args.e2fsck:
        checker = args.e2fsck.expanduser().resolve()
        assert checker.is_file(), 'Specified --e2fsck does not exist'
    else:
        found = shutil.which('e2fsck') or ('/opt/homebrew/opt/e2fsprogs/sbin/e2fsck' if Path('/opt/homebrew/opt/e2fsprogs/sbin/e2fsck').is_file() else None)
        if found:
            checker = Path(found)
        elif os.name != 'nt':
            raise AssertionError('e2fsck is required on macOS/Linux')
    required = ('elftools', 'capstone', 'Cryptodome')
    if args.stage == 'all':
        required += ('numpy',)
    packages = {name: importlib.import_module(name) for name in required}
    a7cr_dat = args.a7cr_dat or (Path(os.environ['A7CR_DAT']) if os.environ.get('A7CR_DAT') else paths.get('a7cr_dat'))
    donor_cache = args.donor_cache or (Path(os.environ['A7CR_DONOR_CACHE']) if os.environ.get('A7CR_DONOR_CACHE') else paths.get('donor_cache'))
    if drv['needs_a7cr_donor']:
        if not a7cr_dat or not donor_cache:
            parser.error('--a7cr-dat and --donor-cache are required when ai_auto_af is enabled (or set A7CR_DAT / A7CR_DONOR_CACHE)')
        a7cr_dat = Path(a7cr_dat).expanduser().resolve()
        donor_cache = Path(donor_cache).expanduser().resolve()
    validation = None
    if args.stage == 'all' and is_full:
        validation = load_validation(HERE / 'validation.lock.json')
    out.mkdir(parents=True)
    logs = out / 'logs'
    logs.mkdir()
    resolved_features_path = out / 'resolved-features.json'
    save(resolved_features_path, feat)
    feat_args = () if is_full else ('--features', resolved_features_path)
    env = os.environ.copy()
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    env['PYTHONUTF8'] = '1'
    env['PYTHONIOENCODING'] = 'utf-8'
    if env.get('PYTHONPATH'):
        env['PYTHONPATH'] = os.pathsep.join(str(Path(item or '.').resolve()) for item in env['PYTHONPATH'].split(os.pathsep))
    commands = []
    save(out / 'host-environment.json', dict(python=sys.version, executable=sys.executable,
        compiler=compiler, compiler_version=compiler_version,
        e2fsck=(str(checker) if checker else None), packages={name:dict(path=module.__file__, version=getattr(module, '__version__', None)) for name,module in packages.items()}))

    def run(label, script, *arguments):
        command = [sys.executable, '-X', 'utf8', '-B', str(script), *map(str, arguments)]
        log = logs / (label + '.log')
        started = time.monotonic()
        print(f'STAGE_START:{label}', flush=True)
        with log.open('w', encoding='utf-8') as stream:
            result = subprocess.run(command, cwd=HERE, env=env, stdout=stream, stderr=subprocess.STDOUT)
        secs = round(time.monotonic() - started, 3)
        commands.append(dict(stage=label, command=command, exit_code=result.returncode,
            seconds=secs, log=str(log.relative_to(out)), log_sha256=sha(log)))
        save(out / 'commands.json', commands)
        if result.returncode:
            print(log.read_text(encoding='utf-8', errors='replace')[-6000:], file=sys.stderr, flush=True)
            raise RuntimeError('Build stage failed: ' + label + '; see ' + str(log))
        print(f'STAGE_DONE:{label}:{secs}s', flush=True)

    ap, cp, retained = out / 'ap', out / 'cp', out / 'retained'
    if not args.skip_host_checks:
        run('00-host-checks', HERE / 'run_checks.py', '--output', out / 'host-checks')
    run('01-ap', HERE / 'ap/build_ap465.py', '--stock-ap', paths['stock_ap'], '--output', ap, *feat_args)
    run('02-cp', SUPPORT / 'build_cp465.py', '--stock-cp', paths['stock_cp'], '--output', cp, *feat_args)
    if drv['stage_02b_ap'] or drv['stage_02b_cp']:
        run('02b-waveform-v2', HERE / 'waveform/apply_waveform.py',
            '--stock-ap', paths['stock_ap'], '--stock-cp', paths['stock_cp'],
            '--ap', ap / 'appFw.so', '--cp', cp / 'cpapp-b.bin', '--output', out / 'waveform', *feat_args)
    if drv['stage_02c_af']:
        run('02c-af-port', HERE / 'af_port/apply_af.py',
            '--stock-ap', paths['stock_ap'], '--stock-cp', paths['stock_cp'],
            '--stock-n8', paths['stock_nflasha8'], '--a7cr-dat', a7cr_dat,
            '--donor-cache', donor_cache,
            '--ap', ap / 'appFw.so', '--cp', cp / 'cpapp-b.bin', '--output', out / 'af-port')
    run('03-retained-features', SUPPORT / 'build_nonfilter.py', '--inputs', config_path, '--output', retained, *feat_args)
    components = dict(AP=ap / 'appFw.so', CP=cp / 'cpapp-b.bin',
        AVCAM=retained / 'avcam/av-cam.bin', MPR=retained / 'mpr/libmpr.so')
    actual = {key:identity(path) for key,path in components.items()}
    component_hash_diffs = {}
    if validation:
        component_hash_diffs = match_components(validation, actual, strict=args.strict_component_hashes)
    partitions = out / 'partitions-build'
    part_args = ['--inputs', config_path, '--output', partitions,
        '--ap', components['AP'], '--cp', components['CP'],
        '--avcam', components['AVCAM'], '--mpr', components['MPR'], '--resources', retained / 'resources', *feat_args]
    if checker is not None:
        part_args += ['--e2fsck', checker]
    if drv['needs_a7cr_donor']:
        part_args += ['--donor-cache', donor_cache]
    run('04-partitions', SUPPORT / 'build_partitions.py', *part_args)
    package_path = None
    if args.stage == 'all':
        package_path = out / 'package'
        package_args = ['--inputs', config_path, '--build', partitions, '--output', package_path, '--version', args.version, *feat_args]
        if args.reference_dat:
            package_args += ['--reference-dat', args.reference_dat.expanduser().resolve()]
        if args.strict_component_hashes:
            package_args += ['--strict-component-hashes']
        run('05-package', SUPPORT / 'package_firmware.py', *package_args)
    if is_full:
        check()  # All build intermediates must remain outside the source tree.
    report = dict(passed=True, version=args.version, base_upstream='4.85', stage=args.stage,
        modular_profile=('full' if is_full else 'custom'),
        enabled_features=feat['enabled_ids'],
        thermal_budget=feat['budget'],
        source_lock_sha256=(sha(HERE / 'sources.lock.json') if is_full else None), source_files=len(lock),
        components={key:dict(path=str(path.relative_to(out)), **actual[key]) for key,path in components.items()},
        partition_manifest=str((partitions / 'build.json').relative_to(out)),
        package=(dict(path=str(args.reference_dat.expanduser().resolve()), reference_stream_compared=True, **identity(args.reference_dat)) if args.reference_dat else dict(path=str((package_path / 'BODYDATA.DAT').relative_to(out)), **identity(package_path / 'BODYDATA.DAT'))) if package_path else None,
        validation_receipt_sha256=sha(HERE / 'validation.lock.json') if validation else None,
        component_hash_diffs=component_hash_diffs,
        release_status=(validation.get('release_status', 'reviewed_offline') if validation else 'modular_custom_offline'),
        open_owner_boundaries=([k for k,v in validation['owner_handoff'].items() if not v['passed']] if validation else []),
        previous_custom_firmware_input=False, camera_io=False, device_acceptance_tested=False)
    save(out / 'build-result.json', report)
    print(json.dumps(report, ensure_ascii=False, indent=2), flush=True)


if __name__ == '__main__':
    main()
