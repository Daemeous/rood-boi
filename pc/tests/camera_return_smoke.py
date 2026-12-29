#!/usr/bin/env python3
"""The view's return after an action: back to the player's zoom, never past it (pc/src/camera_stick.c, pc_camera_stick_place).

    python3 pc/tests/camera_return_smoke.py [--card pc/build/test-saves] [--out DIR] [--csv DIR]

Zone 9 room 18 (camera_stick_action_smoke's room), the right stick's zoom taken in to its closest, the Zombie put in front of
Ashley (present_steps.enemy_near). From an in-process mark, two lanes: an attack that leaves the enemies standing, and the same
attack on enemies at 1 HP (the kill). Per vsync the distance from the view drawn's eye (vs_view.viewMatrix) to the game camera's
look-at, the battle's modes and the stick's zoom. Checks, per lane:
  - the action ran (camera mode 11 reached, back in the field) and, for the kill, the target died;
  - from the action's close (camera mode 11) to RETURN vsyncs into the field the distance stays between the player's (just
    before the confirm) and the action's own at its close, within TOLERANCE: the return never passes beyond either end;
  - back in the field it ends at the player's distance (within TOLERANCE).
--csv writes each lane's per-vsync rows there."""
import argparse
import math
import os
import pathlib
import shutil
import struct
import sys

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402
import camera_stick_action_smoke as action_smoke  # noqa: E402

ROOM = action_smoke.ROOM
ZOOM_IN_VSYNCS = 60  # stick up held: the zoom's closest (camera_stick_zoom_min)
RETURN = 90  # vsyncs sampled back in the field
TOLERANCE = 24.0  # world units: the game's own camera wanders this much between its placements

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def sample(g):
    look = struct.unpack("<3i", g.data("vs_view.camera.lookAt", 12))
    eye = action_smoke.eye_of(g.data("vs_view.viewMatrix", 32))
    stick = g.call("camera_stick")
    return {"modes": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]),
            "distance": math.dist(eye, [c / 4096 for c in look]), "zoom": stick["zoom_target"],
            "zoom_applied": stick["zoom_applied"]}


def enemy_hp(g):
    return [g.value(f"vs_battle_actors[{i}]->stats.currentHP") for i in range(1, 16) if g.value(f"vs_battle_actors[{i}]")]


def lane(g, kill):
    """From the mark: (kill: every enemy at 1 HP) Circle into the sphere, Circle to strike; vsync by vsync to RETURN vsyncs
    back in the field. Returns (rows, the confirm's row, the close's row, the field's row)."""
    import present_steps as PS
    if kill:
        for i in range(1, 16):
            if g.value(f"vs_battle_actors[{i}]"):
                g.store(f"vs_battle_actors[{i}]->stats.currentHP", 1)
    g.call("input", buttons=["circle"], vsyncs=3)  # the targeting sphere
    g.run(30)
    rows = [sample(g)]
    g.store("randIndex", 0)  # the strike lands (present_steps' hit)
    g.call("input", buttons=["circle"], vsyncs=3)
    close = field = None
    for v in range(1, 2400):
        g.run(1)
        rows.append(sample(g))
        mode, camera = rows[-1]["modes"]
        if close is None and mode == 2 and camera == 11:
            close = v
        if close is not None and field is None and mode == 1:
            field = v
            # The enemies left standing go out of reach: their own next blow would frame the view again within the window.
            for i in range(1, 16):
                if g.value(f"vs_actors_actorRecords[{i}]"):
                    g.store(f"vs_actors_actorRecords[{i}]->instance.position.vz", 2080)
        if field is not None and v - field >= RETURN:
            break
    rows[-1]["enemy_hp"] = enemy_hp(g)
    rows[-1]["targets_left"] = PS.hp_of(g, 3)
    return rows, 0, close, field


def judge(name, rows, start, close, field, kill):
    ran = check(close is not None and field is not None, f"{name}: the action closed (camera mode 11) and the field came back")
    if not ran:
        return
    if kill:
        check(rows[-1]["targets_left"] in (None, 0), f"{name}: the Zombie died (HP {rows[-1]['targets_left']})")
    player = rows[start]["distance"]
    at_close = rows[close - 1]["distance"]  # the action's own view, the vsync before its close
    lo, hi = min(player, at_close) - TOLERANCE, max(player, at_close) + TOLERANCE
    window = [r["distance"] for r in rows[close:]]
    worst_out = max(window) - max(player, at_close)
    worst_in = min(player, at_close) - min(window)
    check(max(window) <= hi and min(window) >= lo,
          f"{name}: the return stays between the player's distance {player:.0f} and the action's {at_close:.0f} "
          f"(widest {max(window):.0f}, closest {min(window):.0f}: {max(worst_out, worst_in, 0):.0f} beyond, tolerance {TOLERANCE:.0f}; "
          f"stick zoom {rows[start]['zoom']:.2f})")
    if not check(all(r["modes"][0] == 1 for r in rows[field:]), f"{name}: no other action began in the window"):
        return
    end = rows[-1]["distance"]
    check(abs(end - player) <= TOLERANCE, f"{name}: back in the field at the player's distance ({end:.0f} against {player:.0f})")


def write_csv(path, rows, start, close, field):
    with open(path, "w") as f:
        f.write("vsync,exec_mode,camera_mode,distance,zoom,zoom_applied,phase\n")
        for i, r in enumerate(rows):
            phase = "before" if i <= start else "action" if close is None or i < close else "close" if field is None or i < field else "field"
            f.write(f"{i},{r['modes'][0]},{r['modes'][1]},{r['distance']:.2f},{r['zoom']:.4f},{r['zoom_applied']:.4f},{phase}\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--csv", help="a directory for each lane's per-vsync rows")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    action_smoke.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "camera_return").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    import present_steps as PS
    import effect_census as census
    from checkpoints import launch_at
    g = launch_at("save_room", card=action_smoke.card_copy(out), fast=True, log=out / "game.log", extra_env=action_smoke.env_of(out))
    try:
        census.warp(g, *ROOM, enemies=True)
        g.press("circle", 3, 30)  # the weapon drawn
        g.run(560)
        g.call("input", right_stick=[0, -1.0], vsyncs=ZOOM_IN_VSYNCS)  # stick up: zoom in
        g.run(ZOOM_IN_VSYNCS + 30)
        zoom = g.call("camera_stick")["zoom_target"]
        check(zoom < 0.8, f"the stick zoomed in (zoom {zoom:.2f})")
        PS.enemy_near(g)
        g.pause()
        g.mark()
        for name, kill in (("attack", False), ("kill", True)):
            rows, start, close, field = lane(g, kill)
            judge(name, rows, start, close, field, kill)
            if args.csv:
                pathlib.Path(args.csv).mkdir(parents=True, exist_ok=True)
                write_csv(pathlib.Path(args.csv) / f"{name}.csv", rows, start, close, field)
            g.rewind()
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "camera_return_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
