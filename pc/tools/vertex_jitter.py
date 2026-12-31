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


def camera_path(path, label=""):
    """How smoothly the presented camera moves through the world: its world position (-R^T t) per presented image, the cubic fit's
    residual over windows of 10 images as in analyze, and the share of windows that fit to a hundredth of a unit. The follow camera
    (rigid on Ashley while he walks, no dead zone) is a straight smooth path once it has caught up, and must be drawn as one
    (a whole-unit camera over a character drawn at its precise position wobbles by the fraction). Returns {"rms", "smooth"}."""
    positions = []
    for line in pathlib.Path(path).read_text().splitlines():
        f = line.split()
        if len(f) > 15 and f[0] == "#" and f[1] == "camera":
            positions.append(-np.array([float(x) for x in f[4:13]]).reshape(3, 3).T @ np.array([float(x) for x in f[13:16]]))
    p = np.array(positions)
    x = np.arange(WINDOW, dtype=float)
    windows = []
    for i in range(0, len(p) - WINDOW + 1, WINDOW // 2):
        windows.append(np.concatenate([p[i:i + WINDOW, a] - np.polyval(np.polyfit(x, p[i:i + WINDOW, a], 3), x) for a in range(3)]))
    rms = [float(np.sqrt(np.mean(w * w))) for w in windows]
    smooth = float(np.mean([r < 0.01 for r in rms])) if rms else 0.0
    total = float(np.sqrt(np.mean(np.concatenate(windows) ** 2))) if windows else 0.0
    print(f"{label}camera world path: cubic residual {total:.3f} units RMS, {smooth * 100:.0f}% of the windows smooth to 0.01 unit", flush=True)
    return {"rms": total, "smooth": smooth}


def evenness(path, label=""):
    """How evenly the characters' roots move from one game frame to the next. The root is the instance's first palette entry (the
    trace's "# origin" line, world position); the step is its ground distance (x, z) between consecutive game frames (images drawn at
    blend 1; the ones between are interpolated). Per root that moves: the coefficient of variation of its steps (std / mean: a walk at
    a constant speed has none) and the RMS of the steps' second differences over the mean step. Returns the largest over the roots that
    move at least 0.5 unit a frame: {"cv", "second", "roots"}."""
    blend, roots = 1.0, collections.defaultdict(list)
    for line in pathlib.Path(path).read_text().splitlines():
        f = line.split()
        if len(f) > 3 and f[0] == "#" and f[1] == "camera":
            blend = float(f[3])
        elif len(f) > 8 and f[0] == "#" and f[1] == "origin" and f[3] == "1" and blend == 1.0:
            roots[(f[4], f[5])].append((float(f[6]), float(f[8])))
    cvs, seconds = [], []
    for points in roots.values():
        if len(points) < 8:
            continue
        steps = np.linalg.norm(np.diff(np.array(points), axis=0), axis=1)
        if np.mean(steps) < 0.5:
            continue  # stands still (or too slow to have a pace)
        cvs.append(float(np.std(steps) / np.mean(steps)))
        second = np.diff(steps)
        seconds.append(float(np.sqrt(np.mean(second * second)) / np.mean(steps)))
    result = {"cv": max(cvs, default=0.0), "second": max(seconds, default=0.0), "roots": len(cvs)}
    print(f"{label}root step evenness over {result['roots']} moving roots: CV {result['cv']:.3f}, second difference / step {result['second']:.3f}", flush=True)
    return result


def actor_paths(game, frames, per_frame=2):
    """{actor slot: [(x, y, z, sub x, sub y, sub z)]} over `frames` samples of RPC state's actors, `per_frame` vsyncs apart: each actor's
    position in the game's whole units and the fraction of a unit it is drawn past them (the port's own record: the game never reads it)."""
    paths = collections.defaultdict(list)
    for _ in range(frames):
        game.run(per_frame)
        for actor in game.state()["actors"]:
            paths[actor["slot"]].append((actor["x"], actor["y"], actor["z"], *actor["sub"]))
    return paths


def path_residual(points):
    """RMS (units) of the cubic fit's residual over windows of WINDOW samples, for the x, y and z paths together."""
    parts = [residuals(np.array(points, dtype=float)[:, axis]) for axis in range(3)]
    both = np.concatenate(parts)
    return float(np.sqrt(np.mean(both * both))) if len(both) else 0.0


def actor_report(paths, label="", moved=6.0):
    """For every actor that moved at least `moved` units on the ground: how smoothly the game's whole-unit position moves and the position it is
    drawn at (whole + fraction): the RMS cubic-fit residual of each (units), the CV of the ground step per sample, and how far the drawn position
    is from the game's (worst |fraction| over every axis of every actor). Returns {"actors": [(slot, whole, drawn, whole cv, drawn cv)], "gap"}."""
    rows, gap = [], 0.0
    for slot, points in sorted(paths.items()):
        a = np.array(points, dtype=float)
        gap = max(gap, float(np.max(np.abs(a[:, 3:6]))) if len(a) else 0.0)
        if len(a) < WINDOW or np.hypot(np.ptp(a[:, 0]), np.ptp(a[:, 2])) < moved:
            continue
        drawn = a[:, :3] + a[:, 3:6]
        cvs = []
        for track in (a[:, :3], drawn):
            steps = np.hypot(np.diff(track[:, 0]), np.diff(track[:, 2]))
            cvs.append(float(np.std(steps) / np.mean(steps)) if np.mean(steps) > 0.25 else 0.0)
        moving = np.hypot(np.diff(a[:, 0]), np.diff(a[:, 2])) > 0
        followed = float(np.mean(np.any(np.abs(a[1:, 3:6][moving]) > 0, axis=1))) if moving.any() else 0.0
        rows.append({"slot": slot, "whole": path_residual(a[:, :3]), "drawn": path_residual(drawn), "whole_cv": cvs[0], "drawn_cv": cvs[1],
                     "followed": followed})
        print(f"{label}actor {slot}: position path jitter {rows[-1]['whole']:.3f} units RMS as the game has it, {rows[-1]['drawn']:.3f} drawn; "
              f"step CV {cvs[0]:.3f} -> {cvs[1]:.3f}; drawn past the game's position in {followed * 100:.0f}% of its moving samples", flush=True)
    print(f"{label}drawn at most {gap:.3f} unit from the game's position", flush=True)
    return {"actors": rows, "gap": gap}


def open_heading(game, travel, frames=24, per_frame=2):
    """The stick heading (degrees from forward, in 45s) along which Ashley walks the farthest without a wall in `frames` samples."""
    from analog_common import stick_at
    game.mark()
    best, best_heading = -1.0, 0
    for heading in range(0, 360, 45):
        game.rewind()
        before = game.state()["player"]
        game.call("input", vsyncs=frames * per_frame + 30, left_stick=stick_at(heading, travel))
        game.run(frames * per_frame + 30)
        after = game.state()["player"]
        walked = float(np.hypot(after["x"] - before["x"], after["z"] - before["z"]))
        if walked > best:
            best, best_heading = walked, heading
    game.rewind()
    return best_heading


def position_steps(game, travel, frames=24, per_frame=2):
    """Ashley walking with the stick `travel` of the way (a slow walk: little), along the most open heading: actor_report of his path."""
    from analog_common import stick_at
    heading = open_heading(game, travel, frames, per_frame)
    game.call("input", vsyncs=frames * per_frame + 20, left_stick=stick_at(heading, travel))
    game.run(8)
    return actor_report(actor_paths(game, frames, per_frame), f"walk at {travel}: ")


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
    from checkpoints import launch_at
    game = launch_at("title", extra_env={"ROOD_GI": "0", "ROOD_WINDOW": "960x720"}, fast=True)  # Start on the same vsync every run
    try:
        game.press("start")
        game.run(2400 - game.status()["vsync"])
        game.call("graphics", interpolate=True, **({"vertex_snap": snap} if snap is not None else {}))
        game.run(20)
        return trace(game, out, f"pan-snap{snap}", 64)
    finally:
        game.close()


# The walk's view: the game's far view (distance 0x900: Select toggles it with the near one, 0x600) turned to yaw 451, the view
# the walk's stated amounts were measured in. A save keeps both (the far view and a stick-turned yaw), so the walk sets them
# itself: screen paths scale with the distance, and the yaw sets what the room shows and the stick's heading.
WALK_DISTANCE, WALK_YAW = 0x900, 451


def walk_view(game):
    """Set the walk's view with the pad (Select, then right-stick taps read back until the yaw arrives); returns the camera's
    (game distance, yaw) afterwards."""
    def view():
        c = game.call("camera_stick")
        return c["game_distance"], c["yaw"]
    if view()[0] != WALK_DISTANCE:
        game.press("select")
        game.run(60)
    for _ in range(80):
        turn = ((WALK_YAW - view()[1] + 2048) & 4095) - 2048
        if not turn:
            break
        size = abs(turn)
        x = 1.0 if size > 40 else 0.5 if size > 10 else 0.3 if size > 2 else 0.25  # (a tap turns ~45, ~11, ~2, ~1)
        game.call("input", right_stick=[x if turn < 0 else -x, 0], vsyncs=1)
        game.run(31)  # (the turn eases out after the tap)
    return view()


def run_walk(out, snap, steps=True, view=None):
    """Ashley's walk in zone 48 room 21; `view` (a dict) is given the camera's view as it was set (walk_view)."""
    from analog_common import field_game, prepare, stick_at, warp
    from test_saves import default_save  # noqa: E402
    ready = prepare(str(default_save()), str(out), "vertex-jitter")
    if not ready:
        return None
    out, card = ready
    game = field_game(out, card)
    try:
        game.call("graphics", interpolate=True, **({"vertex_snap": snap} if snap is not None else {}))
        warp(game, 48, 21)
        game.call("settings", apply=["analog_move 1"])
        game.run(30)
        distance, yaw = walk_view(game)
        if view is not None:
            view.update(distance=distance, yaw=yaw)
        game.call("input", vsyncs=200, left_stick=stick_at(160, 0.5))
        game.run(24)
        path = trace(game, out, f"walk-snap{snap}", 64)
        for travel in (0.5, 0.3) if steps else ():
            position_steps(game, travel)
        return path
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
        evenness(args.file, "characters: ")
        return 0
    path = (run_pan if args.mode == "pan" else run_walk)(out, args.snap)
    if path:
        for kind, name in ((0, "room"), (1, "characters")):
            analyze(path, f"{args.mode} (vertex_snap {args.snap}) {name}: ", kind)
        evenness(path, f"{args.mode} (vertex_snap {args.snap}) characters: ")
        camera_path(path, f"{args.mode} (vertex_snap {args.snap}) ")
    return 0


if __name__ == "__main__":
    sys.exit(main())
