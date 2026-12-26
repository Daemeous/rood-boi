#!/usr/bin/env python3
"""Material detail on the game's own actors (pc/docs/plans/2026-12-04-actor-materials.md): rooms that spawn each shipped pick, the game paused,
the newest frame redrawn with material_detail 0 and 1: counts of changed pixels inside the actor's screen box and outside it (no picture is kept),
and the GPU time per frame with each (ROOD_PERF=1).

    python3 pc/tests/actor_detail_game.py [--pick NAME ...] [--baseline GAME_BUILD_DIR]

--baseline: a main-built pc/build/boot64 (the BATTLE build); the same room's frame with the detail on must be the same as this build's frame with the
detail off, outside the actors' boxes, on every pick (the room, the weapons and the other actors are main's path)."""
import argparse
import json
import math
import os
import pathlib
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
os.environ.setdefault("ROOD_RENDERER", "vulkan")
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from dof_subject_smoke import actor_feet  # noqa: E402
from post_smoke import redrawn  # noqa: E402

# enemy id -> (zone, rooms to look in)
# pick -> (enemy id, zone, rooms to look in, camera distance: the golems are ten times larger)
SPAWNS = {"iron_golem": (129, 55, range(23), 2600), "damascus_golem": (131, 54, range(5), 2600), "stone_golem": (127, 16, range(1), 2600), "dullahan": (109, 11, range(1), 700)}
failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def goto(game, zone, room, enemies=True):
    game.call("editor_camera", off=1)
    game.call("room_goto", zone=zone, room=room, enemies=enemies, scripts=False)
    for _ in range(80):
        game.run(20)
        if game.call("room_goto", action="status")["phase"] in (0, 4):
            break
    game.run(90)
    return (game.state()["zone"], game.state()["room"]) == (zone, room)


def look_at(game, feet, distance, yaw=0):
    """The free camera at the actor's chest height `distance` away, looking at it: the actor is in the middle of the picture."""
    a = math.radians(yaw)
    game.call("editor_camera", x=feet[0] - math.sin(a) * distance, y=feet[1] - 110, z=feet[2] - math.cos(a) * distance, yaw=yaw, pitch=0)
    game.run(6)


def middle(shape, fraction):
    """The actor's band: the full height, the middle `fraction` of the width on each side of the centre (the camera looks straight at it)."""
    box = np.zeros(shape[:2], bool)
    half = int(shape[1] * fraction)
    box[:, shape[1] // 2 - half:shape[1] // 2 + half] = True
    return box


def slots_of(game, enemy):
    return [a["slot"] for a in game.call("battle_state")["actors"] if a.get("actor") and a["actor"]["subType"] == enemy and not a["actor"]["defeated"]]


def main():
    from PIL import Image  # noqa: F401
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pick", action="append")
    parser.add_argument("--baseline", type=pathlib.Path, help="the folder a run of main's game left (this script copied into main's tree, run there): the scenes without the enemies must match it")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="actor_game_")))
    args = parser.parse_args()
    tmp = args.out
    tmp.mkdir(parents=True, exist_ok=True)
    card = tmp / "c.mcd"
    save_copy(default_save(), card)
    (tmp / "s.cfg").write_text("aspect 4:3\nui_menus 0\n")
    env = {"ROOD_SETTINGS": str(tmp / "s.cfg"), "ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_PERF": "1"}
    results = {}
    for name in SPAWNS:
        if args.pick and name not in args.pick:
            continue
        save_copy(default_save(), card)  # (one game for each pick: a warped room does not take the next warp well)
        game = launch_at("save_room", card=card, fast=True, log=tmp / f"game-{name}.log", extra_env=env)
        try:
            pass_one(game, args, tmp, name, results)
        finally:
            game.close()
    (tmp / "result.json").write_text(json.dumps(results, indent=1, default=str))
    print(f"results: {tmp / 'result.json'}")
    print(("FAILED: " + "; ".join(failures)) if failures else "actor detail in the game: shown on each pick's actor, little elsewhere")
    return 1 if failures else 0


def pass_one(game, args, tmp, only, results):
    for name, (enemy, zone, rooms, distance) in SPAWNS.items():
        if name != only:
            continue
        found = None
        for room in rooms:
            if goto(game, zone, room) and slots_of(game, enemy):
                found = room
                break
        if found is None:
            check(False, f"{name}: no room of zone {zone} has the enemy")
            continue
        slots = slots_of(game, enemy)
        feet = actor_feet(game, slots[0])
        look_at(game, feet, distance)
        game.call("graphics", material_detail=0)
        off = redrawn(game, tmp / "a.png").astype(int)
        off2 = redrawn(game, tmp / "a.png").astype(int)
        game.call("graphics", material_detail=1)
        on = redrawn(game, tmp / "b.png").astype(int)
        box = middle(off.shape, 0.25)
        noise = np.abs(off2 - off).sum(axis=2) > 0
        # the room with no enemy, the same camera (the room, Ashley and his weapon only): the detail ON is main's frame
        at = feet
        if args.baseline and (args.baseline / f"{name}_feet.json").exists():
            at = json.loads((args.baseline / f"{name}_feet.json").read_text())
        (tmp / f"{name}_feet.json").write_text(json.dumps(list(feet)))
        goto(game, zone, found, enemies=False)
        game.call("graphics", material_detail=1)
        look_at(game, at, distance)
        empty = redrawn(game, tmp / "e.png").astype(int)
        np.save(tmp / f"{name}_empty_on.npy", empty.astype(np.int16))
        if args.baseline:
            ref = np.load(args.baseline / f"{name}_empty_on.npy")
            n = int((np.abs(empty - ref).sum(axis=2) > 0).sum())
            check(n <= 8, f"{name}: the room, Ashley and his weapon with the detail ON are main's frame ({n} pixels differ)")
        body = (np.abs(on - empty).sum(axis=2) > 0)  # (the actor's own pixels: what the room without it does not show)
        diff = (np.abs(on - off).sum(axis=2) > 0) & ~noise
        print(f"      raw: any change {int((np.abs(on - off).sum(axis=2) > 0).sum())}, noise {int(noise.sum())}, box {int(box.sum())} px", flush=True)
        inside, outside = int((diff & box).sum()), int((diff & ~box).sum())
        share = float((diff & body).sum()) / max(int(body.sum()), 1)
        print(f"      {name}: room {zone}.{found}, {len(slots)} actor(s); changed pixels inside the actor's box {inside} ({share:.3f} of the actor's {int(body.sum())} pixels), outside {outside}", flush=True)
        check(inside > 200, f"{name}: the detail shows on the game's actor ({inside} pixels)")
        check(outside <= 8, f"{name}: nothing changes outside the actor's band ({outside}; main's own frame shows none either)")
        goto(game, zone, found)
        look_at(game, actor_feet(game, slots_of(game, enemy)[0]), distance)
        cost = {}
        for mode in (0, 1, 0, 1):
            game.call("graphics", material_detail=mode)
            game.run(120)
            game.call("perf", reset=True)
            game.run(300)
            cost.setdefault(mode, []).append(game.call("perf"))
        results[name] = {"room": [zone, found], "inside": inside, "outside": outside, "share": share, "perf": cost}


if __name__ == "__main__":
    sys.exit(main())
