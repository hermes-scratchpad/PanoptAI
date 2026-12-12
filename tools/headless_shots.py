#!/usr/bin/env python3
"""Dummy-Treiber: startet PanoptAI headless und erzeugt Bild-Ausgaben.

Das Spiel läuft mit SDL_VIDEODRIVER=dummy (kein Fenster nötig). Der
SDL-Wrapper schreibt via SaveScreenshot() immer BMP; der Treiber
konvertiert BMP -> PNG (tools/bmp2png.py) für die Bildbetrachtung
(vision_analyze).

Steuerung über Umgebungsvariablen (siehe headless.c):
  PANOPTAI_FRAMES=<n>      nach n Frames sauber beenden
  PANOPTAI_SHOT=<pfad>     Bild schreiben; %d = Frame-Nr
  PANOPTAI_SHOT_AT=<liste> kommagetrennte Frame-Liste (Default: 1)
  PANOPTAI_WINDOW=WxH      Fenstergröße (Default 1280x720)

Programmdurchreichung an das Spiel:
  --software               SW-Renderer-Pipeline erzwingen
  --sw-threads N           SW-Renderer-Thread-Pool (0=aus, -1=halbe CPU-Zahl)

Usage:
  headless_shots.py [--game ./game] [--out shots] [--frames 1,60,300]
                    [--window 1280x720] [--timeout 120] [--software]
                    [--sw-threads N]
"""
import argparse
import os
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--game', default=str(HERE.parent / 'game'))
    ap.add_argument('--out', default=str(HERE.parent / 'shots'))
    ap.add_argument('--frames', default='1', help='kommagetrennte Frame-Nrn (1-basiert)')
    ap.add_argument('--window', default='1280x720')
    ap.add_argument('--timeout', type=int, default=120)
    ap.add_argument('--software', action='store_true',
                    help='--software an das Spiel durchreichen (SW-Renderer erzwingen)')
    ap.add_argument('--sw-threads', type=int, default=None,
                    help='--sw-threads N an das Spiel durchreichen')
    args = ap.parse_args()

    game = Path(args.game)
    if not game.exists():
        print(f"FEHLT: {game} – erst 'make' ausführen", file=sys.stderr)
        return 1

    outdir = Path(args.out)
    outdir.mkdir(parents=True, exist_ok=True)

    frames = [f.strip() for f in args.frames.split(',') if f.strip()]
    frame_nos = [int(f) for f in frames]
    max_frame = max(frame_nos)

    shot_tpl = str(outdir / 'frame_%d.bmp')

    env = dict(os.environ)
    env.update({
        'SDL_VIDEODRIVER': 'dummy',
        'SDL_AUDIODRIVER': 'dummy',
        'PANOPTAI_FRAMES': str(max_frame),
        'PANOPTAI_SHOT': shot_tpl,
        'PANOPTAI_SHOT_AT': ','.join(frames),
        'PANOPTAI_WINDOW': args.window,
    })

    game_args = [str(game)]
    if args.software:
        game_args.append('--software')
    if args.sw_threads is not None:
        game_args += ['--sw-threads', str(args.sw_threads)]

    print(f"Laufe headless: frames={frames} window={args.window} "
          f"software={args.software} sw-threads={args.sw_threads}")
    t0 = time.time()
    proc = subprocess.run(game_args, env=env, cwd=str(game.parent),
                          timeout=args.timeout,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          text=True)
    dt = time.time() - t0
    if proc.stderr.strip():
        for line in proc.stderr.strip().splitlines():
            print('  |', line)
    per_frame = dt / max_frame if max_frame else 0.0
    print(f"Ende nach {dt:.1f}s ({per_frame:.2f}s/Frame), Exit-Code {proc.returncode}")

    # Erfolg prüfen an tatsächlichen Dateien (nicht am Rückgabewert)
    ok = True
    produced = []
    for f in frame_nos:
        p = outdir / f'frame_{f}.bmp'
        if p.exists() and p.stat().st_size > 0:
            produced.append(p)
            print(f"  OK  frame {f}: {p} ({p.stat().st_size} Bytes)")
        else:
            ok = False
            print(f"  FEHLT frame {f}: {p}", file=sys.stderr)

    # BMP -> PNG für die Bildbetrachtung (vision_analyze)
    conv = HERE / 'bmp2png.py'
    for p in produced:
        png = p.with_suffix('.png')
        subprocess.run([sys.executable, str(conv), str(p), str(png)], check=True)
        print(f"  PNG {png} ({png.stat().st_size} Bytes)")

    return 0 if ok else 2


if __name__ == '__main__':
    sys.exit(main())