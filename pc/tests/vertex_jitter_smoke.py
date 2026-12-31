#!/usr/bin/env python3
"""Vertex positions move smoothly: nothing is snapped to whole units while the camera and characters move.

    python3 pc/tests/vertex_jitter_smoke.py [--out DIR]

New Game, the opening's first room during its camera pan (zone 1 room 0, vsyncs ~2420-2750), frame interpolation on. RPC
vertex_trace writes, for 64 presented images, the camera and a few vertices' view and screen positions of the room's
groups and the characters (render.c render_vertex_trace). The same stretch is traced twice from one mark, with
vertex_snap 1 (the PS1's: view positions floored to whole units, the game's whole-unit camera and group translations)
and vertex_snap 0 (smooth). A vertex's path is its screen position over the presented images; its jitter is the RMS of
a cubic fit's residual over windows of 10 images (pc/tools/vertex_jitter.py). Checks:

- the control: with vertex_snap 1 the path as drawn (the floored position) is off the unsnapped one by whole units
  (0.3 pixels RMS at 320 x 240) and the camera's translation moves by whole units
- smooth: the camera's translation is no longer whole units, the room's and the characters' paths jitter less than
  half as much as the snapped ones did, and by a stated amount (0.08 pixels RMS for the characters, 0.04 for the room, at 320 x 240; the pan starts from the title
  checkpoint's vsync, so every run measures the same frames)
- Ashley walking (vertex_jitter.py walk), in the far view at yaw 451 that the walk sets with the pad: the follow camera's world path is smooth once it has caught up, and the characters' and the
  room's screen paths stay under stated amounts
- the room's group origins are exact integers with the identity rotation (so coincident vertices of two groups
  transform alike: no seams); with vertex_snap 1 they are derived from the game's truncated matrices (a few are not)"""
import argparse
import pathlib
import sys

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import vertex_jitter as vj  # noqa: E402

PAN_START = 2400
FRAMES = 64
# An actor's eased moves across the room: the first actor to start moving after ACTOR_SEARCH is seen moved at vsync 2958 (2994
# before the disc loads were immediate: the same positions 36 vsyncs later). Traced from ACTOR_INTO vsyncs after that (the samples
# start 2 later): the end of that move, the actor's pause and the start of its next move, the frames this suite measured before. Found,
# not a fixed vsync: what the opening waits on before it (loads, scenes) sets when it comes.
ACTOR_SEARCH, ACTOR_INTO, ACTOR_FRAMES = 2800, 26, 24


def first_move(game, after, limit=600):
    """The vsync at which the first actor to move after vsync `after` is first seen moved (2 vsyncs a sample)."""
    game.run(after - game.status()["vsync"])
    still = {a["slot"]: (a["x"], a["z"]) for a in game.state()["actors"]}
    for _ in range(limit // 2):
        game.run(2)
        for a in game.state()["actors"]:
            if still.get(a["slot"], (a["x"], a["z"])) != (a["x"], a["z"]):
                return game.status()["vsync"]
            still[a["slot"]] = (a["x"], a["z"])
    return None


def camera_steps(path):
    """The camera translation of each presented image (from the trace), its second differences' RMS, and the share of
    the game frames' own translations (blend t 1; the images between are interpolated) that are whole numbers."""
    rows = [line.split() for line in pathlib.Path(path).read_text().splitlines() if line.startswith("# camera")]
    t = np.array([[float(x) for x in r[-3:]] for r in rows])
    frames = np.array([float(r[3]) == 1.0 for r in rows])
    whole = float(np.mean(np.abs(t[frames] - np.round(t[frames])) < 1e-3))
    second = np.diff(t, n=2, axis=0)
    return float(np.sqrt(np.mean(second * second))), whole


def origins(path):
    """The room groups' world origins (translation x y z, rotation diagonal) of every presented image."""
    out = []
    for line in pathlib.Path(path).read_text().splitlines():
        f = line.split()
        if len(f) >= 14 and f[:2] == ["#", "origin"] and f[3] == "0":
            out.append([float(x) for x in f[6:15]])
    return np.array(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "vertex_jitter"
    out.mkdir(parents=True, exist_ok=True)
    failures = []
    moves = {}

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    # from the title checkpoint (a fixed vsync): Start is pressed on the same vsync every run, so the pan is the same stretch of frames
    game = launch_at("title", extra_env={"ROOD_GI": "0"}, fast=True, log=out / "game.log")
    try:
        game.press("start")
        game.run(PAN_START - game.status()["vsync"])
        state = game.state()
        check((state["zone"], state["room"]) == (1, 0), f"the opening's first room ({state['zone']}, {state['room']})")
        check(game.call("graphics")["vertex_snap"] is False, "smooth is the default (vertex_snap 0)")
        game.call("graphics", interpolate=True)
        game.run(20)
        game.mark()
        traces = {}
        for snap in (1, 0):
            game.rewind()
            game.call("graphics", vertex_snap=snap)
            game.run(4)
            path = out / f"pan-snap{snap}.txt"
            path.unlink(missing_ok=True)
            game.call("vertex_trace", path=str(path), count=FRAMES)
            game.run(FRAMES + 4)
            for _ in range(20):
                if game.call("vertex_trace")["remaining"] <= 0:
                    break
                game.run(2)
            traces[snap] = path
        game.rewind()
        moved = first_move(game, ACTOR_SEARCH)
        check(moved is not None, f"an actor starts moving after vsync {ACTOR_SEARCH} (vsync {moved})")
        for snap in (1, 0) if moved else ():  # the actors' own positions: the game's whole units, and the position they are drawn at
            game.rewind()
            game.call("graphics", vertex_snap=snap)
            game.run(moved + ACTOR_INTO - game.status()["vsync"])
            moves[snap] = vj.actor_report(vj.actor_paths(game, ACTOR_FRAMES), f"vertex_snap {snap}: ")
    finally:
        game.close()
    log = pathlib.Path(game.log).read_text(errors="replace")
    check("[crash]" not in log, "no crash")

    stats = {}
    for snap, path in traces.items():
        for kind, name in ((0, "room"), (1, "characters")):
            stats[snap, name] = vj.analyze(path, f"vertex_snap {snap} {name}: ", kind)
    for snap, path in traces.items():
        step, whole = camera_steps(path)
        stats[snap, "camera"] = (step, whole)
        print(f"vertex_snap {snap}: camera translation second difference RMS {step:.3f} units, {whole * 100:.0f}% whole numbers", flush=True)

    snapped, smooth = stats[1, "characters"], stats[0, "characters"]
    check(snapped["offset"][0] > 0.2, f"control: snapping moves a character vertex by {snapped['offset'][0]:.2f} pixels RMS")
    check(stats[1, "camera"][1] > 0.9, f"control: the game's camera translation is whole units ({stats[1, 'camera'][1] * 100:.0f}% of its frames)")
    check(stats[0, "camera"][1] < 0.2, f"smooth: the camera translation is not ({stats[0, 'camera'][1] * 100:.0f}% whole)")
    check(stats[0, "camera"][0] < 0.5 * stats[1, "camera"][0],
          f"smooth: the camera's second differences fall from {stats[1, 'camera'][0]:.2f} to {stats[0, 'camera'][0]:.2f} units")
    for name in ("characters", "room"):
        before, after = stats[1, name]["typical"]["floored"], stats[0, name]["typical"]["raw"]
        check(after < 0.8 * before, f"smooth: {name} vertex paths jitter {before:.3f} -> {after:.3f} pixels RMS for the typical path (under 80%)")
        bar = {"characters": 0.08, "room": 0.04}[name]  # 0.068 and 0.032 measured, the same every run
        check(after < bar, f"smooth: {name} jitter {after:.3f} pixels RMS for the typical path stays under {bar}")

    # Ashley walking in the save room (vertex_jitter.py walk): the follow camera is rigid on his once it has caught up, and is drawn
    # where he is drawn (his fraction of a unit past his whole-unit position), so its path through the world is a straight smooth one
    # and a character's screen path keeps only its own animation's jitter
    views = {snap: {} for snap in (1, 0)}
    walks = {snap: vj.run_walk(out / f"walk{snap}", snap, steps=False, view=views[snap]) for snap in (1, 0)}
    for snap, view in views.items():
        if view:
            check((view["distance"], view["yaw"]) == (vj.WALK_DISTANCE, vj.WALK_YAW),
                  f"walk, vertex_snap {snap}: the far view at yaw {vj.WALK_YAW} (distance {view['distance']}, yaw {view['yaw']})")
    if not all(walks.values()):
        print("skip: no memory card for the walk", flush=True)
    else:
        walk = {snap: vj.camera_path(path, f"walk, vertex_snap {snap}: ") for snap, path in walks.items()}
        check(walk[1]["smooth"] < 0.1, f"control: the game's whole-unit camera is not a smooth path ({walk[1]['smooth'] * 100:.0f}% of its windows)")
        check(walk[0]["smooth"] > 0.7, f"smooth: the follow camera's path is smooth to 0.01 unit in {walk[0]['smooth'] * 100:.0f}% of its windows (over 70%)")
        check(walk[0]["rms"] < 0.6 * walk[1]["rms"], f"smooth: its cubic residual falls from {walk[1]['rms']:.3f} to {walk[0]['rms']:.3f} units")
        for name, kind, bar in (("characters", 1, 0.072), ("room", 0, 0.026)):
            typical = vj.analyze(walks[0], f"walk vertex_snap 0 {name}: ", kind)["typical"]["raw"]
            check(typical < bar, f"smooth: walking, {name} jitter {typical:.3f} pixels RMS for the typical path stays under {bar}")

    # the actors' positions: an eased move is truncated to whole units at every game frame, so the position the game has steps unevenly; the
    # port draws the actor where a uniform move would have it, within a unit of the game's position (which, collision and saves read, stays
    # whole). The move here is fast, so the game's own steps are close to even and the drawn path only has to be no worse (the slow
    # walk, where the whole units jitter, is actor_subunit_smoke's)
    if not moves:
        print(f"FAIL: vertex positions smooth ({len(failures)} failed)")
        return 1
    check(moves[1]["gap"] == 0.0, "control: with vertex_snap 1 the actors are drawn at the game's positions")
    movers = moves[0]["actors"]
    check(len(movers) > 0 and len(moves[1]["actors"]) == len(movers), f"smooth: {len(movers)} actor(s) move across the room")
    check(moves[0]["gap"] < 1.0, f"smooth: no actor is drawn a unit or more from the game's position ({moves[0]['gap']:.3f})")
    for row in movers:
        check(row["followed"] > 0.5, f"smooth: actor {row['slot']}'s eased move is followed ({row['followed'] * 100:.0f}% of its moving samples)")
        # (a fast move's residual is the game's own jump, 15 units: a hundredth of it is rounding, not a worse path)
        check(row["drawn"] <= 1.01 * row["whole"], f"smooth: actor {row['slot']}'s drawn path jitters {row['drawn']:.3f} units RMS, the game's {row['whole']:.3f} (no worse)")

    smooth_origins, snapped_origins = origins(traces[0]), origins(traces[1])
    check(len(smooth_origins) > 0 and len(snapped_origins) > 0, f"room group origins traced ({len(smooth_origins)}, {len(snapped_origins)})")

    def unrotated(o):  # groups with no angles (a rotated one, a platform, is placed by its own matrix)
        return o[np.all(np.abs(o[:, 3:6] - 1) < 1e-3, axis=1) & np.all(np.abs(o[:, 6:9]) < 1e-3, axis=1)]

    def off_grid(o):
        u = unrotated(o)
        return float(np.mean(np.abs(u[:, :3] - np.round(u[:, :3])) > 1e-3)), len(u)

    smooth_off, count = off_grid(smooth_origins)
    check(count > 0.5 * len(smooth_origins) and smooth_off == 0, f"smooth: {count} of {len(smooth_origins)} room groups are unrotated, all at integer world coordinates")
    snapped_off, count = off_grid(snapped_origins)
    check(snapped_off > 0.05, f"control: derived from the game's truncated matrices, {snapped_off * 100:.0f}% of the unrotated groups are off the integers")
    print(f"{'PASS' if not failures else 'FAIL'}: vertex positions smooth ({len(failures)} failed)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
