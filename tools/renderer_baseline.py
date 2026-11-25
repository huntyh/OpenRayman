#!/usr/bin/env python3
"""Capture or compare renderer baselines (requires Pillow)."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
EXE = ROOT / 'build' / 'windows-release' / 'bin' / 'openrayman.exe'
SIZES = ('1600x1200', '1920x1080')
# None means the scripted game camera. The extra waterfall view exercises transparent water.
SCENES = [
    ('menu', 'Menu', None, 3),
    ('jail10', 'Jail_10', None, 8.7),
    ('jail20', 'Jail_20', None, 15),
    ('learn10_hud', 'Learn_10', None, 1),
    ('learn10_waterfall', 'Learn_10', '-93.7,223.0,2.3,700.0,0.1', 2),
    ('learn30', 'Learn_30', None, 1),
    ('learn31', 'Learn_31', None, 1),
    ('bast20', 'Bast_20', None, 1),
    ('water10', 'Water_10', None, 1),
    ('whale00', 'Whale_00', None, 1),
    ('mapmonde', 'Mapmonde', None, 1),
]


def default_output():
    preferred = Path(r'H:\r2export\renderer_baseline')
    try:
        preferred.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryFile(dir=preferred):
            pass
        return preferred
    except OSError:
        return ROOT / '.codex-scratch' / 'baseline'


def shots():
    return [dict(name=name, level=level, camera=camera, time=when, size=size,
                 visual_improvements=visual,
                 image=f'{name}_{size}_visual{visual}.bmp')
            for name, level, camera, when in SCENES
            for size in SIZES for visual in (0, 1)]


def sdr_shots():
    # Let the opening finish before moving Rayman close enough to wake the Lums.
    # Use the scripted camera for the intro clouds, main menu and animated title logo.
    enter = ['--keys', 'Enter:240-246']
    scenes = [
        ('learn10_waterfall_tablet', 'Learn_10', '-92.7,223.0,3.5,345.5,-23.5', 12, '1280x720', []),
        ('learn10_lum_river', 'Learn_10', '-100,280.4,-12.6,169,-2.1', 12.3, '1280x720',
         ['--place', '-100,280.4,-13.4,0@12']),
        ('learn10_lum_bank', 'Learn_10', '-106,254.7,-7.1,180,-4', 12.3, '1280x720',
         ['--place', '-106,254.7,-8.6,0@12']),
        ('jail10_clouds', 'Jail_10', None, 8.7, '1280x720', []),
        ('menu_4x3', 'Menu', None, 6, '960x720', enter),
        ('menu_wide', 'Menu', None, 6, '1280x720', enter),
        ('jail10_title_4x3', 'Jail_10', None, 72, '960x720', []),
        ('jail10_title_wide', 'Jail_10', None, 72, '1280x720', []),
        ('loading', None, None, 0.6, '1280x720', []),
    ]
    return [
        dict(name=name, level=level, camera=camera, time=when, size=size, extra=extra,
             visual_improvements=0, renderer=renderer, samples=samples,
             image=f'{renderer}-{name}-msaa{samples}.bmp')
        for name, level, camera, when, size, extra in scenes
        for renderer in ('gl', 'vulkan')
        for samples in ((0, 2) if level else (0,))
    ]


def capture(shot, out, exe, game, scratch):
    backend = shot.get('renderer')
    target = out / shot['image'] if out else None
    if target and not backend:
        target.unlink(missing_ok=True)
    args = [str(exe), '--game', str(game), '--time', str(shot['time']),
            '--window-size', shot['size'], '--screenshot', '-' if backend else str(target)]
    if shot['level']:
        args += ['--level', shot['level']]
    args += shot.get('extra', [])
    if backend:
        args += ['--renderer', backend, '--antialiasing', str(shot['samples']),
                 '--vsync', 'off', '--fps-limit', '0', '--lighting', 'on',
                 '--luminosity', '0.5', '--edge-clamp', 'on']
        if not shot['level']:
            args += ['--texture', '0']
    if shot['camera'] is not None:
        args += ['--camera', shot['camera']]
    # Saved options, language and previous progress must not change the frame.
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('OPENRAYMAN_')}
    env.pop('SDL_BMP_SAVE_LEGACY_FORMAT', None)
    if not shot['level']:
        env.update(OPENRAYMAN_LOADING_PREVIEW='VigLoadLearn01',
                   OPENRAYMAN_LOADING_PREVIEW_TIME=str(shot['time']))
    with tempfile.TemporaryDirectory(prefix='baseline-save-', dir=scratch) as save:
        env.update(OPENRAYMAN_SAVE_DIR=save, OPENRAYMAN_GAME_DIR=str(game),
                   OPENRAYMAN_VISUAL_IMPROVEMENTS=str(shot['visual_improvements']))
        run = subprocess.run(args, env=env, capture_output=True, timeout=1800)
    log = run.stderr.decode(errors='replace')
    if not backend:
        log += '\n' + run.stdout.decode(errors='replace')
    has_capture = run.stdout.startswith(b'BM') if backend else target.is_file()
    if run.returncode or not has_capture:
        raise RuntimeError(f"{shot['image']}: engine failed ({run.returncode}):\n{log[-4000:]}")
    if backend and target:
        target.write_bytes(run.stdout)
    bmp = io.BytesIO(run.stdout) if backend else target
    with Image.open(bmp) as picture:
        expected = tuple(map(int, shot['size'].split('x')))
        if picture.size != expected:
            raise RuntimeError(f"{shot['image']}: expected {expected}, got {picture.size}")
        if backend and picture.mode != 'RGBA':
            raise RuntimeError(f"{shot['image']}: screenshot lost its alpha channel")
        digest = hashlib.sha256(picture.convert('RGBA' if backend else 'RGB').tobytes()).hexdigest()
    device_log = r'Vulkan 1\.1' if backend == 'vulkan' else 'OpenGL'
    match = re.search(rf'{device_log}:\s*([^\r\n]+)', log)
    renderer = match.group(1).strip() if match else None
    if backend:
        if not renderer or (backend == 'vulkan' and ('Vulkan vsync' not in log or 'OpenGL:' in log)):
            raise RuntimeError(f"{shot['image']}: expected {backend}:\n{log[-4000:]}")
        if shot['samples'] > 0:
            # Report effective samples, including any driver fallback.
            sample_log = (r'MSAA: requested 2x, using (\d+) samples' if backend == 'gl'
                          else r'Vulkan scene MSAA: (\d+)x')
            effective = re.search(sample_log, log)
            if not effective:
                raise RuntimeError(f"{shot['image']}: effective MSAA is unknown:\n{log[-4000:]}")
            renderer += f", MSAA {effective.group(1)}x"
    return digest, renderer


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, help='image and manifest directory')
    parser.add_argument('--manifest', type=Path, help='Write results to this file')
    parser.add_argument('--sdr', action='store_true',
                        help='Capture the Vulkan and GL RGBA8 scenes for the HDR work')
    parser.add_argument('--check', type=Path, help='re-render the shots in this manifest')
    parser.add_argument('--exe', type=Path, default=EXE)
    parser.add_argument('--game', type=Path, default=Path(os.environ.get('OPENRAYMAN_GAME_DIR', r'F:\Games\Rayman 2')))
    args = parser.parse_args()
    if args.sdr:
        out = args.output.resolve() if args.output else None
        if out and (out == ROOT or ROOT in out.parents):
            parser.error('Keep SDR screenshots outside the worktree')
        if not out and not args.manifest:
            parser.error('Specify --manifest or --output for SDR results')
    else:
        out = (args.output or default_output()).resolve()
    if out:
        out.mkdir(parents=True, exist_ok=True)
    manifest_path = (args.manifest or out / 'manifest.json').resolve()
    if args.check and manifest_path == args.check.resolve():
        parser.error('Choose a different results path to preserve the reference manifest')
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    version = 2 if args.sdr else 1
    if args.check:
        manifest = json.loads(args.check.read_text(encoding='utf-8'))
        if manifest.get('version') != version:
            raise ValueError('unsupported manifest version')
        entries = manifest['shots']
        if args.check.resolve().parent == out:
            raise ValueError('choose a different --output directory to preserve the reference images')
    else:
        entries = sdr_shots() if args.sdr else shots()
    renderer_key = 'device' if args.sdr else 'opengl'
    results = []
    differences = 0
    for shot in entries:
        digest, renderer = capture(shot, out, args.exe.resolve(), args.game.resolve(), manifest_path.parent)
        changed = args.check and (digest != shot['sha256'] or renderer != shot.get(renderer_key))
        differences += bool(changed)
        print(f"{'DIFF' if changed else 'OK  '} {shot['image']} {digest}" +
              (f" (reference {shot['sha256']}, {shot.get(renderer_key)} -> {renderer})" if changed else ''), flush=True)
        results.append({**shot, 'sha256': digest, renderer_key: renderer})
    manifest_path.write_text(json.dumps({'version': version, 'shots': results}, indent=2) + '\n', encoding='utf-8')
    print(f'{len(results)} shots, {differences} differences; {manifest_path}')
    return 1 if differences else 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired, RuntimeError) as exc:
        print(f'baseline: {exc}', file=sys.stderr)
        sys.exit(2)
