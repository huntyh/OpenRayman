#!/usr/bin/env python3
"""Capture or compare decoded RGB renderer baselines (requires Pillow)."""
import argparse
import hashlib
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


def capture(shot, out, exe, game):
    target = out / shot['image']
    target.unlink(missing_ok=True)
    args = [str(exe), '--game', str(game), '--level', shot['level'],
            '--time', str(shot['time']), '--window-size', shot['size'],
            '--screenshot', str(target)]
    if shot['camera'] is not None:
        args += ['--camera', shot['camera']]
    # Saved options, language and previous progress must not change the frame.
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith('OPENRAYMAN_')}
    with tempfile.TemporaryDirectory(prefix='baseline-save-', dir=out) as save:
        env.update(OPENRAYMAN_SAVE_DIR=save, OPENRAYMAN_GAME_DIR=str(game),
                   OPENRAYMAN_VISUAL_IMPROVEMENTS=str(shot['visual_improvements']))
        run = subprocess.run(args, env=env, capture_output=True, text=True,
                             errors='replace', timeout=1800)
    log = run.stdout + '\n' + run.stderr
    if run.returncode or not target.is_file():
        raise RuntimeError(f"{shot['image']}: engine failed ({run.returncode}):\n{log[-4000:]}")
    with Image.open(target) as picture:
        rgb = picture.convert('RGB')
        expected = tuple(map(int, shot['size'].split('x')))
        if rgb.size != expected:
            raise RuntimeError(f"{shot['image']}: expected {expected}, got {rgb.size}")
        digest = hashlib.sha256(rgb.tobytes()).hexdigest()
    match = re.search(r'OpenGL:\s*([^\r\n]+)', log)
    return digest, match.group(1).strip() if match else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, help='image and manifest directory')
    parser.add_argument('--check', type=Path, help='re-render the shots in this manifest')
    parser.add_argument('--exe', type=Path, default=EXE)
    parser.add_argument('--game', type=Path, default=Path(os.environ.get('OPENRAYMAN_GAME_DIR', r'F:\Games\Rayman 2')))
    args = parser.parse_args()
    out = (args.output or default_output()).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if args.check:
        manifest = json.loads(args.check.read_text(encoding='utf-8'))
        if manifest.get('version') != 1:
            raise ValueError('unsupported manifest version')
        entries = manifest['shots']
        if args.check.resolve().parent == out:
            raise ValueError('choose a different --output directory to preserve the reference images')
    else:
        entries = shots()
    results = []
    differences = 0
    for shot in entries:
        digest, renderer = capture(shot, out, args.exe.resolve(), args.game.resolve())
        changed = args.check and (digest != shot['sha256'] or renderer != shot.get('opengl'))
        differences += bool(changed)
        print(f"{'DIFF' if changed else 'OK  '} {shot['image']} {digest}" +
              (f" (reference {shot['sha256']}, GL {shot.get('opengl')} -> {renderer})" if changed else ''), flush=True)
        results.append({**shot, 'sha256': digest, 'opengl': renderer})
    (out / 'manifest.json').write_text(json.dumps({'version': 1, 'shots': results}, indent=2) + '\n', encoding='utf-8')
    print(f'{len(results)} shots, {differences} differences; {out / "manifest.json"}')
    return 1 if differences else 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, KeyError, subprocess.TimeoutExpired, RuntimeError) as exc:
        print(f'baseline: {exc}', file=sys.stderr)
        sys.exit(2)
