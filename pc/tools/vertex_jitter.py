#!/usr/bin/env python3
"""Measure vertex jitter: how far the screen position of a vertex deviates from a smooth path.

    python3 pc/tools/vertex_jitter.py pan  [--out DIR]    the opening's camera pan (New Game, zone 1 room 0)
    python3 pc/tools/vertex_jitter.py walk [--out DIR]    Ashley walking in the save room (needs the memory card)
    python3 pc/tools/vertex_jitter.py analyze FILE        a vertex_trace file

RPC vertex_trace (render.c render_vertex_trace) writes, for every presented image, a few vertices of each
instance shown: the view-space position through the presented camera and the instance's palette as drawn,
unsnapped ("raw") and floored to whole units (the classic path), and the screen positions of both. A
vertex's path is its screen position over the presented images. Reported, in screen pixels at the game's
native 320 x 240 (a pixel is 4 of the 4x internal ones):

- offset: floored - raw (what snapping moves a vertex by)
- jitter: the residual of a cubic fit over a window of 10 presented images (a smooth path has none beyond
  the fit's order); RMS and worst, for the raw path and the floored one, and the median over paths of each
  path's own RMS ("typical": one character's pop in the pose does not move it)"""
import argparse
import collections
import math
import pathlib
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))

WINDOW = 10


def load(path):
    """{(mesh, occurrence, polygon, corner, objects): [(raw sx, sy, floored sx, sy, vsync)]} in file order."""
    series = collections.defaultdict(list)
    for line in pathlib.Path(path).read_text().splitlines():
        if line.startswith("#") or not line.strip():
            continue
        f = line.split()
        vsync, mesh, occ, poly, corner, objects = (int(x) for x in f[:6])
        rx, ry, rz, fx, fy, fz, asx, asy, bsx, bsy = (float(x) for x in f[6:16])
        series[(mesh, occ, poly, corner, objects)].append((asx, asy, bsx, bsy, vsync))
    return series


def residuals(values):
    """Cubic fit residuals over sliding windows of WINDOW samples (each window's worst, RMS)."""
    out = []
    x = np.arange(WINDOW, dtype=float)
    for i in range(0, len(values) - WINDOW + 1, WINDOW // 2):
        w = values[i:i + WINDOW]
        c = np.polyfit(x, w, 3)
        out.append(w - np.polyval(c, x))
    return np.concatenate(out) if out else np.zeros(0)


def analyze(path, label="", objects=None):
    """objects: None every path, 0 the room's, 1 the characters' and props'."""
    series = {k: v for k, v in load(path).items() if objects is None or k[4] == objects}
    stats = {"raw": [], "floored": [], "offset": []}
    per_path = {"raw": [], "floored": []}  # each path's own RMS residual (the median of them is not moved by one path that pops)
    used = 0
    for key, rows in series.items():
        a = np.array(rows)
        if len(a) < WINDOW:
            continue
        # presents that repeat a position exactly twice in a row (extra presents of one game frame) stay: they are part of the path
        moved = np.hypot(np.ptp(a[:, 0]), np.ptp(a[:, 1]))
        if moved < 0.5:
            continue  # a vertex that does not move on screen has no path to be smooth
        used += 1
        for name, cols in (("raw", (0, 1)), ("floored", (2, 3))):
            parts = [residuals(a[:, c]) for c in cols]
            stats[name].extend(parts)
            both = np.concatenate(parts)
            per_path[name].append(float(np.sqrt(np.mean(both * both))) if len(both) else 0.0)
        stats["offset"].append(np.hypot(a[:, 2] - a[:, 0], a[:, 3] - a[:, 1]))
    def summary(parts):
        v = np.concatenate(parts) if parts else np.zeros(1)
        return float(np.sqrt(np.mean(v * v))), float(np.max(np.abs(v)))
    r, f, o = summary(stats["raw"]), summary(stats["floored"]), summary(stats["offset"])
    typical = {k: float(np.median(v)) if v else 0.0 for k, v in per_path.items()}
    text = (f"{label}{len(series)} vertex paths, {used} moving; "
            f"jitter RMS/worst px: raw {r[0]:.3f}/{r[1]:.3f}, floored {f[0]:.3f}/{f[1]:.3f}; "
            f"typical path (median RMS): raw {typical['raw']:.3f}, floored {typical['floored']:.3f}; "
            f"floored - raw offset RMS/worst {o[0]:.3f}/{o[1]:.3f}")
    print(text, flush=True)
    return {"raw": r, "floored": f, "offset": o, "paths": used, "typical": typical}


def trace(game, out, name, frames, step=1):
    path = out / f"{name}-vertex-trace.txt"
    path.unlink(missing_ok=True)
    game.call("vertex_trace", path=str(path), count=frames)
    game.run(frames * step)
    for _ in range(20):
        if game.call("vertex_trace")["remaining"] <= 0:
            break
        game.run(2)
    return path


def run_pan(out, snap):
    from rood_rpc import Game
    game = Game.launch(extra_env={"ROOD_GI": "0", "ROOD_WINDOW": "960x720"}, fast=True)
    try:
        game.wait_title()
        game.press("start")
        game.run(2400 - game.status()["vsync"])
        game.call("graphics", interpolate=True, **({"vertex_snap": snap} if snap is not None else {}))
        game.run(20)
        return trace(game, out, f"pan-snap{snap}", 64)
    finally:
        game.close()


def run_walk(out, snap):
    from analog_common import field_game, prepare, stick_at, warp
    from weapon_slots_smoke import default_card
    ready = prepare(str(default_card()), str(out), "vertex-jitter")
    if not ready:
        return None
    out, card = ready
    game = field_game(out, card)
    try:
        game.call("graphics", interpolate=True, **({"vertex_snap": snap} if snap is not None else {}))
        warp(game, 48, 21)
        game.call("settings", apply=["analog_move 1"])
        game.run(30)
        game.call("input", vsyncs=200, left_stick=stick_at(160, 0.5))
        game.run(24)
        return trace(game, out, f"walk-snap{snap}", 64)
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["pan", "walk", "analyze"])
    parser.add_argument("file", nargs="?")
    parser.add_argument("--out", help="output directory (default pc/build/tests/vertex_jitter_tool)")
    parser.add_argument("--snap", type=int, default=None, help="vertex_snap setting (omitted: the build's default)")
    args = parser.parse_args()
    from rood_rpc import OUT
    out = pathlib.Path(args.out) if args.out else OUT / "vertex_jitter_tool"
    out.mkdir(parents=True, exist_ok=True)
    if args.mode == "analyze":
        for kind, name in ((0, "room"), (1, "characters")):
            analyze(args.file, f"{name}: ", kind)
        return 0
    path = (run_pan if args.mode == "pan" else run_walk)(out, args.snap)
    if path:
        for kind, name in ((0, "room"), (1, "characters")):
            analyze(path, f"{args.mode} (vertex_snap {args.snap}) {name}: ", kind)
    return 0


if __name__ == "__main__":
    sys.exit(main())
