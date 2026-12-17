#!/usr/bin/env python3
"""The game's cutaway walls (facing masks) under the game camera: the native
room draws the room groups the mask keeps at every camera yaw, during L1/R1
turns and with frame interpolation on.

    python3 pc/tests/facing_cutaway_smoke.py [--card pc/save/card1.mcd] [--out DIR]

Vagrant Story leaves out the walls between its camera and the room: each
wall group's flags carry one bit per 45 degrees of camera yaw, the frame
sets the camera's left/front/right bits (BATTLE vs_field_drawRoomScene, from the yaw
at scratch 0x1F800058) and vs_render_drawRoomGeometry draws only the groups that have
all three (Native_Rendering.md "Seeing into rooms"). Continues from a copy
of the card (never the card itself; skipped without one) into its save room
(zone 9 room 17), then turns the camera through its eight yaws with R1 and
checks, at each:

- the facing mask the frame tested is the one the game's yaw gives;
- the groups drawn (RPC room_groups "drawn") are exactly those the mask and
  the room's hide flags keep, and the native list has one instance per drawn
  group;
- while the camera turns, every frame's mask belongs to that frame's yaw
  (or the one just before) and its drawn groups follow it;
- the editor's free camera, once turned off, leaves gameplay with the
  game's mask.

Then (unless --no-room13) it goes through the save room's door with the
door redirected (a RAM write to the room's door table) to zone 9 room 13,
the user's report: at yaw 0xE00 a wall right of Ashley is cut away by the
game's own mask (a wall the original hides too).

The cutaway angle (gameplay_walls_angle, Native_Rendering.md "Cutaway
angle"; default 45) narrows the mask's cut about head-on. Checked:

- offline, the model below (angle_cuts) at 45 is the game's mask for every
  flag byte and yaw, and cuts less as the angle falls (0: never);
- at each of the save room's eight yaws, at 45 the drawn groups are exactly
  the mask's (as above: the game's, byte for byte); at 30, 15 and 0 they
  are exactly the model's for the yaw the frame's bits came from (RPC
  room_groups "yaw", the view's), a superset of the mask's, and over the
  eight yaws 15 keeps strictly more groups than 45; the facing word itself
  never changes;
- turning with the angle at 15, every frame's drawn groups follow the
  model at that frame's yaw.

All of the above runs with gameplay_walls original (the default). Smart
walls (gameplay_walls smart, Native_Rendering.md "Smart walls") are
checked too:

- at each of the save room's yaws: no black shell group is drawn, every
  group the game's mask keeps still is;
- in room 13 (entered again with the Room Browser's warp, room_goto) at
  yaw 0xE00: groups the mask cuts that stand clear of the view are drawn
  (some with faces on screen), a group between the camera and Ashley is
  left out (and with gameplay_walls_see_through drawn see-through, on Vulkan), no black
  shell is drawn, and the drawn set and fades stay put over 30 frames
  while nothing moves;
- back to original, the mask decides alone again.

--out keeps the frames for looking (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import golden_frames as gf  # noqa: E402

FACING = "vs_view.firstPersonViewFacing"  # the facing mask (low byte), first-person view (bit 16)
YAW = "vs_view.camera.angles.vy"
GRAPHICS = {**gf.DEFAULTS, "scale": 2, "interpolate": True, "gameplay_walls": "original",
            "editor_hide_masks": True, "editor_game_cutaway": True, "editor_cutaway": True}


def default_card():
    path = ROOT / "pc/save/card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/save/card1.mcd"
    return path


def mask_for(yaw):
    """vs_field_drawRoomScene: the camera's left, front and right bits."""
    return ((1 << (((0x9C0 - yaw) & 0xFFF) >> 9)) | (1 << (((0x840 - yaw) & 0xFFF) >> 9))
            | (1 << (((0x900 - yaw) & 0xFFF) >> 9)))


def kept(flags, facing):
    """vs_render_drawRoomGeometry's group test, the alternate set aside (None: it depends on the call's mode)."""
    if flags & 0x1100:
        return False
    if flags & 0x8000:
        return None
    return bool(facing >> 16) or not ((flags ^ 255) & facing & 255)


def angle_cuts(flags, yaw, degrees):
    """gameplay_walls.c pc_gameplay_walls_angle_cuts: each run of k cut sectors starting at sector a is cut by the
    game for u = (0x900 - yaw) & 0xFFF in [512a - 192, 512(a + k) + 192): an arc about c = 256(2a + k) of half-width
    h = 256k + 192, narrowed to h * degrees / 45 (the same half-open ends)."""
    cut = ~flags & 255
    if cut == 255:
        return True
    n = min(max(degrees, 0.0), 45.0)
    u = (0x900 - yaw) & 0xFFF
    start = next(s for s in range(8) if not cut >> s & 1)
    s = 1
    while s <= 8:
        a = (start + s) & 7
        if not cut >> a & 1:
            s += 1
            continue
        k = 0
        while k < 8 and cut >> ((a + k) & 7) & 1:
            k += 1
        s += k
        c, h = 256 * (2 * a + k), 256 * k + 192
        d = (u - c) & 0xFFF
        d = d - 4096 if d >= 2048 else d
        if -h * n <= 45.0 * d < h * n:
            return True
    return False


def kept_at(flags, facing, yaw, degrees):
    """The group test with the cutaway angle (None: the alternate set, as kept())."""
    k = kept(flags, facing)
    if k is False and not flags & 0x1100 and yaw >= 0:
        return not angle_cuts(flags, yaw, degrees)
    return k


def model_checks():
    """The model at 45 is the game's mask (every flag byte, every 16th yaw), and cuts less as the angle falls."""
    bad = []
    for flags in range(256):
        for yaw in range(0, 4096, 16):
            game = bool((flags ^ 255) & mask_for(yaw))
            if flags != 255 and angle_cuts(flags, yaw, 45) != game:
                bad.append(("45", flags, yaw))
            prev = game
            for n in (40, 30, 15, 5, 0):
                now = game and angle_cuts(flags, yaw, n)
                if now > prev or (n == 0 and now and flags):
                    bad.append((n, flags, yaw))
                prev = now
    return bad


def mask_hides(flags, facing):
    """The facing mask leaves the group out (whatever its set)."""
    return not facing >> 16 and bool((flags ^ 255) & facing & 255)


def diff(a, b):
    d = np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2)
    return float(d.mean()), float((d > 48).mean())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the frames here")
    parser.add_argument("--no-room13", action="store_true", help="the save room only")
    args = parser.parse_args()
    bad = model_checks()
    if bad:
        print(f"FAIL: the cutaway angle's model: {bad[:8]}")
        return 1
    print("ok:   the cutaway angle's model: 45 is the game's mask (every flag byte and yaw), smaller cuts less, 0 never")
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "facing_cutaway"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))  # no per-room lights
    env = {"ROOD_WINDOW": gf.WINDOW, "ROOD_LIGHTS": str(lights), "ROOD_GI": "0", "ROOD_SCALE": "2"}
    os.environ.pop("ROOD_SETTINGS", None)
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def u32(name):
        return struct.unpack("<I", game.data(name, 4))[0]

    def yaw():
        return u32(YAW) & 0xFFF

    def where():
        s = game.state()
        return s["zone"], s["room"], s.get("player") or {}

    def groups():
        r = game.call("room_groups")
        return r["facing"], r["groups"]

    def mismatched(facing, gs):
        """Groups whose drawn state differs from the mask's verdict."""
        return [i for i, g in enumerate(gs) if kept(g["flags"], facing) is not None
                and g["drawn"] != int(kept(g["flags"], facing))]

    def frame(name):
        game.run(gf.SETTLE)
        image = gf.capture(game, out / f"{name}.png")
        if args.out:
            Image.fromarray(image).save(out / f"{name}.png")
        return image, groups(), game.call("render_stats")

    angle_kept = {}  # angle -> groups drawn over the save room's yaws

    def angle_yaw(name, fb, gb, y):
        """gameplay_walls_angle 30, 15, 0 at this yaw: exactly the model's groups, the mask's among them."""
        r = game.call("room_groups")
        check(r["yaw"] == y, f"{name}: the cutaway's yaw is the view's ({r['yaw']} vs {y:#05x})")
        angle_kept.setdefault(45, []).append(sum(g["drawn"] == 1 for g in gb))
        for n in (30, 15, 0):
            game.call("graphics", gameplay_walls_angle=n)
            game.run(gf.SETTLE)
            if n == 15 and args.out:
                Image.fromarray(gf.capture(game, out / f"{name}-angle15.png")).save(out / f"{name}-angle15.png")
            facing, gs = groups()
            off = [i for i, g in enumerate(gs) if kept_at(g["flags"], facing, y, n) is not None
                   and g["drawn"] != int(kept_at(g["flags"], facing, y, n))]
            lost = [i for i, g in enumerate(gs) if kept(g["flags"], facing) and g["drawn"] != 1]
            gained = [i for i, g in enumerate(gs) if kept(g["flags"], facing) is False and g["drawn"] == 1]
            check(facing == fb and not off and not lost,
                  f"{name} angle {n}: the model's groups (off {off}, mask's lost {lost}; {len(gained)} more drawn "
                  f"{gained}), facing {facing:#x}")
            angle_kept.setdefault(n, []).append(sum(g["drawn"] == 1 for g in gs))
        game.call("graphics", gameplay_walls_angle=45)
        game.run(gf.SETTLE)
        facing, gs = groups()
        check(facing == fb and [g["drawn"] for g in gs] == [g["drawn"] for g in gb],
              f"{name}: back to 45, the same groups as before")

    def check_yaw(name):
        """The facing mask the frame tested, the groups drawn, one instance per drawn group."""
        y = yaw()
        _, (fb, gb), sb = frame(f"{name}-native")
        db = [g["drawn"] for g in gb]
        check(fb & 0x100FF == mask_for(y),
              f"{name}: yaw {y:#05x} facing {fb:#x} (the game's bits {mask_for(y):#x})")
        check(not mismatched(fb, gb), f"{name}: drawn groups follow the mask ({sum(db)} drawn; off: {mismatched(fb, gb)})")
        check(sb["instances"] == sum(1 for g in gb if g["drawn"] == 1 and g["polygons"] > 0),
              f"{name}: one native instance per drawn group ({sb['instances']})")
        if name.startswith("save-"):
            angle_yaw(name, fb, gb, y)
        smart_basics(name)
        return fb, gb, y

    def smart_basics(name):
        """gameplay_walls smart: shells stay hidden and kept groups stay drawn."""
        game.call("graphics", gameplay_walls="smart")
        game.run(90)  # (fades after the turn settle first)
        facing, gs = groups()
        shells = [i for i, g in enumerate(gs) if g["black"] and g["drawn"] == 1 and mask_hides(g["flags"], facing)]
        lost = [i for i, g in enumerate(gs) if kept(g["flags"], facing) and g["drawn"] != 1]
        revealed = [i for i, g in enumerate(gs) if kept(g["flags"], facing) is False and g["drawn"] == 1]
        check(not shells and not lost and all("shown" in g for g in gs),
              f"{name} smart: no black shell drawn {shells}, kept groups drawn {lost}; revealed {revealed}")
        game.call("graphics", gameplay_walls="original")
        game.run(gf.SETTLE)

    def turn(name, button="r1", angle=45):
        """Turn 45 degrees, checking every frame's mask on the way (and its drawn groups at the cutaway angle)."""
        start = yaw()
        game.call("input", buttons=[button], vsyncs=4)
        previous, steady, bad, recent = start, 0, [], [start, start]
        for step in range(90):
            game.run(2)
            y = yaw()
            recent = recent[-2:] + [y]  # a frame lasts 2-4 vsyncs: its yaw was read up to two steps ago
            facing, gs = groups()
            if facing & 0xFF not in [mask_for(v) for v in recent] or facing >> 16:
                bad.append((step, y, facing))
            elif angle == 45 and mismatched(facing, gs):
                bad.append((step, y, facing, "drawn"))
            elif angle != 45:
                r = game.call("room_groups")
                if r["yaw"] < 0 or mask_for(r["yaw"]) != facing & 0xFF or any(
                        kept_at(g["flags"], facing, r["yaw"], angle) is not None
                        and g["drawn"] != int(kept_at(g["flags"], facing, r["yaw"], angle)) for g in r["groups"]):
                    bad.append((step, y, facing, r["yaw"], "angle"))
            steady = steady + 1 if y == previous else 0
            previous = y
            if y != start and steady >= 10:
                break
        check(not bad, f"{name}: turn {start:#05x} -> {yaw():#05x}, every frame's mask follows its yaw {bad[:4]}")
        game.run(30)
        return yaw() != start

    def warp(zone, room):
        reply = game.call("room_goto", zone=zone, room=room)
        if not reply.get("ok", True):
            return False
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        return where()[:2] == (zone, room)

    def smart_room13():
        """Smart walls in room 13 at yaw 0xE00, Ashley where the warp puts her."""
        if not warp(9, 13):
            check(False, "room 13 again through room_goto")
            return
        for _ in range(8):
            if abs(yaw() - 0xE00) < 4:
                break
            turn("room13-smart-turn")
        game.call("graphics", gameplay_walls="smart", gameplay_walls_see_through=False)
        game.run(gf.SETTLE * 3)
        image = gf.capture(game, out / "room13-smart.png")
        if args.out:
            Image.fromarray(image).save(out / "room13-smart.png")
        facing, gs = groups()
        cut = [i for i, g in enumerate(gs) if kept(g["flags"], facing) is False]
        revealed = [i for i in cut if gs[i]["drawn"] == 1]
        on_screen = [i for i in revealed if gs[i]["cells"][3] > 0 and gs[i]["shown"] == 1]
        in_way = [i for i in cut if gs[i]["occluding"] and gs[i]["cells"][0] > 0]
        shells = [i for i, g in enumerate(gs) if g["black"] and g["drawn"] == 1 and mask_hides(g["flags"], facing)]
        print(f"room 13 smart at yaw {yaw():#05x}: cut {cut}, drawn {revealed} (on screen {on_screen}), "
              f"in the way {in_way}")
        check(on_screen, f"room 13 smart: groups the mask cuts that stand clear are drawn {on_screen}")
        check(in_way and all(gs[i]["drawn"] != 1 for i in in_way),
              f"room 13 smart: groups between the camera and Ashley stay left out {in_way}")
        check(not shells, f"room 13 smart: no black shell drawn {shells}")
        game.run(90)  # the turn's last fades: clear for 10 frames, then 7 to fade in
        states = [[(g["drawn"], g.get("shown"), g.get("occluding")) for g in groups()[1]]]
        for _ in range(30):
            game.run(2)
            states.append([(g["drawn"], g.get("shown"), g.get("occluding")) for g in groups()[1]])
        changed = sorted({i for st in states[1:] for i in range(len(st)) if st[i] != states[0][i]})
        check(not changed, f"room 13 smart: still for 30 frames, nothing pops or fades {changed}")
        if os.environ.get("ROOD_RENDERER", "vulkan") == "vulkan":  # see-through cut walls are Vulkan only
            game.call("graphics", gameplay_walls_see_through=True)
            game.run(gf.SETTLE * 2)
            _, gs = groups()
            check(in_way and all(gs[i]["see"] == 1 and gs[i]["drawn"] != 1 for i in in_way),
                  f"room 13 smart, see-through: the groups in the way are drawn see-through {in_way}")
            image = gf.capture(game, out / "room13-see.png")
            if args.out:
                Image.fromarray(image).save(out / "room13-see.png")
        game.call("graphics", gameplay_walls="original", gameplay_walls_see_through=False)
        game.run(gf.SETTLE * 2)
        facing, gs = groups()
        check(not mismatched(facing, gs), "room 13: back to original, the mask decides alone")

    try:
        game.call("graphics", **GRAPHICS)
        zone, room, player = where()
        if (zone, room) != (9, 17) or not player:
            print(f"FAIL: not in the save room after Continue: zone {zone} room {room}")
            return 1
        _, gs = groups()
        masked = [i for i, g in enumerate(gs) if g["flags"] & 255 not in (0, 255)]
        print(f"save room: {len(gs)} groups, facing-masked {masked}")
        check(len(masked) >= 8, "the save room has facing-masked wall groups")

        yaws = set()
        for k in range(8):
            check_yaw(f"save-{k}")
            yaws.add(round(yaw() / 512) % 8)
            if k < 7 and not turn(f"save-turn-{k}"):
                turn(f"save-turn-{k}-again")
        check(len(yaws) == 8, f"the camera visited eight yaws ({sorted(yaws)})")
        totals = {n: sum(v) for n, v in angle_kept.items()}
        check(len(angle_kept.get(15, [])) == 8 and totals[15] > totals[45] and totals[0] >= totals[15]
              and all(a >= b for a, b in zip(angle_kept[15], angle_kept[45])),
              f"the cutaway angle: groups drawn over the eight yaws {totals} (15 keeps strictly more than 45)")
        game.call("graphics", gameplay_walls_angle=15)
        turn("save-turn-angle15", angle=15)
        game.call("graphics", gameplay_walls_angle=45)
        game.run(gf.SETTLE)

        # The editor's free camera off again: gameplay takes the game's mask.
        p = player
        game.call("editor_camera", x=p["x"], y=p["y"] - 1600, z=p["z"] - 900, yaw=0, pitch=-55)
        game.run(gf.SETTLE)
        free, _ = groups()
        game.call("editor_camera", off=1)
        game.run(gf.SETTLE)
        facing, gs = groups()
        check(facing & 0x100FF == mask_for(yaw()) and not mismatched(facing, gs),
              f"after the free camera ({free:#x}): the game's mask {facing:#x} decides again")

        if not args.no_room13:
            # Back to the yaw Continue starts with (the walk below is camera-relative).
            for _ in range(8):
                if abs(yaw() - 0x200) < 4:
                    break
                turn("save-turn-back")
            # The save room's door to room 12 (index 2) leads to room 13 instead.
            doors = "vs_battle_roomData.doorSection[0]"
            entry = bytearray(game.data(doors, 12, offset=2 * 12))
            if entry[1] != 12:
                check(False, f"the save room's third door leads to room 12 ({entry[1]})")
            else:
                entry[1] = 13
                u4, u6 = struct.unpack_from("<HH", entry, 4)
                struct.pack_into("<HH", entry, 4, (u4 & 0x80FF) | (5 << 8), (u6 & 0x83FF) | (8 << 10))  # cell 5, 8
                game.store_data(doors, bytes(entry), offset=2 * 12)
                game.call("graphics")
                game.hold("left", 12)
                game.run(5)
                game.hold("up", 33)
                game.run(5)
                for _ in range(12):
                    game.press("cross", vsyncs=3, settle=6)  # (leave battle mode)
                    game.hold(["up", "left"], 30)
                    game.run(5)
                    if where()[1] != 17:
                        break
                game.run(250)
                zone, room, player = where()
                if (zone, room) != (9, 13):
                    check(False, f"reached zone 9 room 13 through the redirected door (zone {zone} room {room})")
                else:
                    print(f"room 13: Ashley at {player['x']} {player['y']} {player['z']}")
                    for _ in range(8):
                        if yaw() == 0xE00 or abs(yaw() - 0xE00) < 4:
                            break
                        turn("room13-turn")
                    facing, gs, y = check_yaw("room13-e00")  # (hits on Ashley can nudge the camera after)
                    cut = [i for i, g in enumerate(gs) if kept(g["flags"], facing) is False and not g["flags"] & 0x1100]
                    check(mask_for(y) == 0x20 and facing == 0x20 and cut,
                          f"room 13 at yaw {y:#05x}: the game's own mask {facing:#x} cuts groups {cut}")
                    smart_room13()
    finally:
        game.close()
        shutil.rmtree(lights, ignore_errors=True)
    log = pathlib.Path(game.log).read_text(errors="replace")
    if "[crash]" in log or "[gl] shader" in log or "[vk] validation:" in log:
        print("FAIL: crash or shader error; see", game.log)
        return 1
    if failures:
        print(f"FAIL: {len(failures)} checks; frames in {out}")
        return 1
    print("PASS: the native room keeps the game's cutaway walls at every yaw; "
          "smart walls draw what stands clear")
    return 0


if __name__ == "__main__":
    sys.exit(main())
