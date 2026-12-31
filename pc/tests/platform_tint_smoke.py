#!/usr/bin/env python3
"""A moving platform's frozen tint reaches every renderer, ray tracing and its global illumination included, and the room's
polygons are not written.

    python3 pc/tests/platform_tint_smoke.py [--card pc/build/test-saves] [--out DIR]

When the room's moving platforms freeze (vs_field_freezeMovingPlatforms: 180 ticks; at the end of the count the tint blinks
on and off, vs_field_updateMovingPlatforms), vs_field_setPlatformFreezeAppearance flips vs_field_isPlatformFreezeTintActive,
and each section 12 entry with swapsColorsWhenFrozen shows its scene object with red and green swapped. The game swapped the
bytes of the object's polygons for it; the native room re-decoded them, but the scene capture the path tracer and global
illumination read kept the old colours (it captures once per room). Now the flag is the tint: both read it
(pc/src/dev_state.c pc_room_block_tinted), and nothing writes the polygons.

Continues from a copy of the card into zone 9 room 5 (the Wine Cellar room whose platform, scene object 2, is in view from
the start; Room Browser warp, no scripts) and freezes the platforms by the game's own count (vs_field_platformFreezeFrames: below 30 the game blinks the tint), stepping a vsync at a
time until the tint is on. Checks:

- the scene capture (RPC scene_dump) has the platform's group with red and green swapped, then back when the tint is off;
- the room's polygons (the group's geometry block) are not written, and the tint is a change of the captured colours alone:
  the room is not captured again for it (RPC scene serial), so nothing built from the capture is rebuilt for a blink;
- a save state taken while tinted comes back tinted: rewound to a mark, the flag and the scene capture's colours; saved to a
  file and resumed by a new process, the flag, and a few vsyncs on the blink, the captured colours and, in the pictures
  (raster and path-traced, paused; Ashley stood on the platform, the free camera on it), the platform's pixels that the tint
  turns red, as the first run had them.

--out keeps the pictures."""
import argparse
import os
import pathlib
import struct
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402
import golden_frames as gf  # noqa: E402

ZONE, ROOM = 9, 5
ENTRY = 184  # sizeof(_mpdRoomSection12)
# The pictures of a save state: this many vsyncs on (a new process presents its first frames black; the field runs a game frame
# every 2 vsyncs and presents the one before; the blink is 4 vsyncs on, 4 off: the frame presented then is a tinted one).
LATER = 12
PLATFORM = "vs_battle_roomData.section12[0]"
GEOMETRY = "vs_battle_roomData.geometrySection[0]"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the pictures here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "platform_tint"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    lights = out / "lights"
    lights.mkdir(exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    os.environ.pop("ROOD_SETTINGS", None)
    env = {"ROOD_WINDOW": "640x480", "ROOD_SCALE": "1", "ROOD_GI": "1", "ROOD_LIGHTS": str(lights)}
    graphics = {**gf.DEFAULTS, "scale": 1, "filter": 0, "aa": False, "interpolate": False}
    saved = out / "frozen.snap"
    saved.unlink(missing_ok=True)
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)

    def pictures(name):
        """The frame on screen, paused, raster and path-traced."""
        shots = {}
        for gi in (False, True):
            game.call("graphics", gi=gi)
            image = gf.capture(game, out / "capture", advance=False)
            shots[gi] = image
            if args.out:
                Image.fromarray(image).save(out / f"{name}-{'traced' if gi else 'raster'}.png")
        return shots
    try:
        game.call("graphics", **graphics)
        game.call("room_goto", zone=ZONE, room=ROOM, enemies=False, scripts=False)
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(30)
        state = game.state()
        if (state["zone"], state["room"]) != (ZONE, ROOM):
            check(False, f"warped to zone {ZONE} room {ROOM} ({state['zone']}/{state['room']})")
            return 1
        word = struct.unpack("<I", game.data(PLATFORM, 4))[0]
        group, swaps = word & 0xFF, (word >> 12) & 3
        check(swaps != 0, f"the first platform swaps its colours when frozen (scene object {group})")
        block = struct.unpack("<I", game.data(GEOMETRY, 4, offset=4 + group * 0x40 + 0x1c))[0]
        tris, quads = struct.unpack("<2I", game.data(GEOMETRY, 8, offset=block))
        polygons = game.data(GEOMETRY, 8 + tris * 32 + quads * 40, offset=block)

        def colours(name):
            """The group's triangles' vertex colours in the scene capture (RPC scene_dump)."""
            path = out / f"{name}.obj"
            game.call("scene_dump", path=str(path))
            vertices, faces = [], []
            for line in path.read_text().splitlines():
                if line.startswith("v "):
                    vertices.append(tuple(round(float(x) * 255) for x in line.split()[4:7]))
                elif line.startswith("f ") and f" group {group} " in line:
                    faces.append(int(line.split()[1]) - 1)
            path.unlink()
            return [vertices[i + k] for i in faces for k in range(3)]

        # Ashley on the platform (as the game's movers place him: the place and its tile), the platforms held still
        # meanwhile, and the free camera on it.
        game.store_data("vs_field_areMovingPlatformsPaused", b"\x01")
        game.run(2)
        at = struct.unpack("<3i", game.data(GEOMETRY, 12, offset=4 + group * 0x40 + 4))
        for k, v in zip(("vx", "vy", "vz"), (at[0], at[1] - 40, at[2])):
            game.store(f"vs_actors_actorRecords[0]->instance.position.{k}", v)
        for k, v in zip(("currentTileX", "currentTileZ"), (at[0], at[2])):
            game.store(f"vs_actors_actorRecords[0]->instance.{k}", int(v / 128) & 255)
        game.run(30)
        game.store_data("vs_field_areMovingPlatformsPaused", b"\x00")
        camera = {"x": at[0], "y": at[1] - 500, "z": at[2] - 650, "yaw": 0, "pitch": -35}
        game.call("editor_camera", **camera)
        game.run(30)
        plain = colours("plain")
        check(len(plain) > 0 and any(c[0] != c[1] for c in plain),
              f"the platform's group is captured ({len(plain)} vertices, red and green differ on "
              f"{sum(c[0] != c[1] for c in plain)})")
        before = pictures("plain")
        serial = game.call("scene")["serial"]
        # The game's own count: below 30 vs_field_updateMovingPlatforms blinks the tint.
        game.store("vs_field_platformFreezeFrames", 24)
        for steps in range(1, 13):
            game.run(1)
            if game.value("vs_field_isPlatformFreezeTintActive"):
                break
        check(game.value("vs_field_isPlatformFreezeTintActive") == 1, f"the tint is on after {steps} vsyncs")
        tinted = colours("tinted")
        check(tinted == [(c[1], c[0], c[2]) for c in plain],
              "the scene capture (ray tracing, global illumination) has the frozen tint: red and green swapped")
        check(game.data(GEOMETRY, len(polygons), offset=block) == polygons, "the room's polygons are not written")
        check(game.call("scene")["serial"] == serial,
              f"the tint changes the captured colours alone: the room is not captured again (serial {serial})")
        # A save state while frozen (in the game: rewound to a mark; and in a file, resumed by a new process below). The
        # pictures are a game frame on: the one presented then is drawn from the state, not one left from before it.
        game.mark()
        game.call("snapshot", action="save", path=str(saved))
        game.run(LATER)
        later = game.value("vs_field_isPlatformFreezeTintActive"), colours("later")
        shots = pictures("marked")
        for _ in range(120):
            game.run(1)
            if not game.value("vs_field_isPlatformFreezeTintActive") and game.value("vs_field_platformFreezeFrames") <= 0:
                break
        check(not game.value("vs_field_isPlatformFreezeTintActive") and colours("after") == plain,
              "the tint goes when the count ends: the captured colours are the room's again")
        game.rewind()
        check(game.value("vs_field_isPlatformFreezeTintActive") == 1 and colours("restored") == tinted,
              "rewound to the mark taken while frozen, it is tinted again (the flag, the captured colours)")
    finally:
        game.close()
    if not saved.exists():
        check(False, "the save state was written")
    else:
        game = Game.launch(fast=True, log=out / "resumed.log", extra_env=env, snapshot=saved)
        try:
            game.call("graphics", **graphics)
            check(game.value("vs_field_isPlatformFreezeTintActive") == 1, "a save state taken while frozen, resumed by a new process, is frozen")
            game.call("editor_camera", **camera)
            game.run(LATER)
            check((game.value("vs_field_isPlatformFreezeTintActive"), colours("resumed")) == later,
                  f"{LATER} vsyncs on, the blink and the captured colours are the first run's")
            again = pictures("resumed")
        finally:
            game.close()
        for gi, name in ((False, "raster"), (True, "path-traced")):
            # The platform where the tint shows: its pixels whose red and green trade places (lighting that changes
            # between the pictures moves both together).
            balance = [a[..., 0].astype(int) - a[..., 1] for a in (before[gi], shots[gi], again[gi])]
            platform = (np.sign(balance[0]) != np.sign(balance[1])) & (np.abs(balance[0]) > 4) & (np.abs(balance[1]) > 4)
            kept = float((np.sign(balance[2][platform]) == np.sign(balance[1][platform])).mean()) if platform.any() else 0.0
            check(platform.sum() >= 200 and kept >= 0.95,
                  f"{name}: the tint is on screen ({int(platform.sum())} pixels of the platform's turn red), and "
                  f"{LATER} vsyncs on from the resumed state it still is ({kept:.0%} of them)")
    log = (out / "game.log").read_text(errors="replace")
    check("vkAllocateMemory failed" not in log and "[crash]" not in log, "no crash or graphics memory failure")
    if failures:
        print(f"FAIL: {len(failures)} checks")
        return 1
    print("PASS: the frozen tint reaches every renderer and survives a save state")
    return 0


if __name__ == "__main__":
    sys.exit(main())
