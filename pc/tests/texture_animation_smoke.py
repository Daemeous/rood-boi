#!/usr/bin/env python3
"""Room texture animations are animated materials on the native room (the
user's report: the save point's sigil on the floor stood still).

    python3 pc/tests/texture_animation_smoke.py [--card pc/save/card1.mcd] [--out DIR]

Continues from a copy of the card (never the card itself; skipped without
one) into its save room (zone 9 room 17). The room's texture effects
(BATTLE 2842C.c, room section 0xC) scroll the UVs of the save point's
polygons (vs_field_scrollRoomTextureCoordinates: the sigil and its light column). The native room
draws them as animated materials (room_effects.c): its meshes keep the base
UVs and each frame's draw list carries the offsets the game wrote, so no
mesh is rewritten.

Two runs of the same session (the same inputs on the same vsync phase;
frames are matched by the effects' offsets and the camera):

- A: animated materials (the default);
- B: ROOD_UV_EFFECTS=0, the meshes re-decoded whenever the game rewrites the
  polygons (the behaviour before animated materials).

Checks:

- A models the effects (RPC uv_effects), they move, and no mesh is rewritten
  (render_stats mesh_updates stays; uv_effects counts the table);
- B rewrites meshes (the fallback still works);
- a box around the save point's ring below Ashley's feet (the sigil
  animating, nothing else moving) is pixel-identical in A and B on
  matched frames whose picture is the newest game frame (when no frames
  match, as when a run's camera came to rest elsewhere: the 32-bit build
  does not replay sessions exactly, the comparison is skipped with a note);
- a picture present_ui drew again from an older game frame (the frame on
  screen while the newer one is drawn: RPC present_dump_scene; the one
  after the checkpoint, where the UI has records) is drawn in A with that
  frame's own offsets. B cannot draw it (its meshes hold the newest
  frame's UVs), so such pictures are not compared;
- overrides: freeze holds the drawn offset while the game's moves; speed 2
  moves it twice as far;
- frame interpolation (present_rate 2; RPC uv_effects "drawn": the first
  effect's offset per draw): with interpolation off (the game-frame
  pictures) whole texels only; with it, between them on in-between images
  and whole texels on game frames; never backwards across the scroll's
  wrap;
- the ray-traced scene follows (uv_effects scene_uv_serial grows; with gi
  on, rt_uv_updates: triangle records rewritten for the path tracer).

--out keeps frames for looking (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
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

FRAMES = 16  # captured frames per run (every game frame: 2 vsyncs apart)
WINDOW = "640x480"  # 320x240 at scale 1, nearest
# Around the save point's ring below Ashley's feet (window pixels).
RING = (slice(314, 336), slice(230, 360))
GRAPHICS = {**gf.DEFAULTS, "scale": 1, "filter": 0, "aa": False, "interpolate": False}


def default_card():
    path = ROOT / "pc/save/card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/save/card1.mcd"
    return path


def changed(a, b):
    return np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=-1) > 0


class Run:
    """One session into the save room; frames keyed by the effects' offsets
    (the 18 effects' positions cycle over hundreds of frames) and the camera
    the picture was drawn with."""

    def __init__(self, name, args, out, env):
        self.name, self.out = name, out / name
        self.out.mkdir(parents=True, exist_ok=True)
        card = self.out / "card1.mcd"
        shutil.copyfile(args.card, card)
        self.lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=self.out))  # no per-room lights
        full_env = {"ROOD_WINDOW": WINDOW, "ROOD_LIGHTS": str(self.lights), "ROOD_GI": "0", "ROOD_SCALE": "1", **env}
        os.environ.pop("ROOD_SETTINGS", None)
        self.game = launch_at("save_room", card=card, fast=True, log=self.out / "game.log", extra_env=full_env)
        self.keep = args.out is not None

    def enter(self):
        game = self.game
        # The checkpoint pressed Continue on a fixed phase of the vsync count
        # (the game draws every 2-4 vsyncs; golden_frames.py).
        game.call("graphics", **GRAPHICS)
        state = game.state()
        return state.get("player") and (state.get("zone"), state.get("room")) == (9, 17), state

    def capture(self):
        """FRAMES game frames whose picture is the newest game frame as [(offsets, image)], render_stats before/after,
        and the pictures drawn again from an older frame as [(the offsets drawn, that frame's offsets, the newest's)]."""
        game = self.game
        frames, older = [], []
        before = game.call("render_stats")
        for i in range(FRAMES + 8):
            if len(frames) == FRAMES:
                break
            on_screen = tuple(game.call("uv_effects")["effects"][0]["game_offset"])  # (the newest frame so far; clears the drawn trace)
            image = gf.capture(game, self.out / "frame")
            uv = game.call("uv_effects")
            scene = game.call("present_dump_scene")
            if scene["redrawn"] and scene["redrawn"] != scene["newest"]:
                older.append(([tuple(int(v) for v in row[1:]) for row in uv["drawn"]], on_screen,
                              tuple(uv["effects"][0]["game_offset"])))
                game.run(2)
                continue
            effects = uv["effects"]
            camera = game.call("scene").get("camera") or {}
            pose = tuple(round(v, 3) for row in camera.get("rotation", []) for v in row) + tuple(
                round(v) for v in camera.get("translation", []))
            key = (tuple(tuple(e["game_offset"]) for e in effects), pose)
            # (the effects step every few frames: the frames of one step in order)
            frames.append(((*key, sum(k[:2] == key for k, _ in frames)), image))
            if self.keep:
                Image.fromarray(image).save(self.out / f"frame-{i:02d}.png")
            game.run(2)
        after = game.call("render_stats")
        return frames, older, before, after

    def close(self):
        self.game.close()
        shutil.rmtree(self.lights, ignore_errors=True)
        log = pathlib.Path(self.game.log).read_text(errors="replace")
        return not ("[crash]" in log or "[gl] shader" in log or "[vk] validation:" in log)


def compare(name, frames_a, frames_x, check):
    """The box around the ring on matched frames (same offsets and camera)."""
    other = dict(frames_x)
    matched = [(image, other[key]) for key, image in frames_a if key in other]
    differing = [int(changed(x[RING], y[RING]).sum()) for x, y in matched]
    size = (RING[0].stop - RING[0].start) * (RING[1].stop - RING[1].start)
    print(f"{name}: {len(matched)} matched frames; pixels differing around the ring {differing} of {size}")
    if not matched:
        print(f"note: {name}: no frame matched (this build does not replay sessions exactly); not compared")
    else:
        check(max(differing) == 0, f"{name}: the save point's ring is pixel-identical on {len(matched)} frames")


def interpolation(game, check):
    """RPC uv_effects "drawn" (the first effect's offset per draw) with frame interpolation off (the game frames' own offsets) and on."""
    period = game.call("uv_effects")["effects"][0]["period"][1]
    drawn = {}
    for interp in (False, True):
        game.call("graphics", interpolate=interp, present_rate=2)
        game.run(4)
        game.call("uv_effects")  # (clears the trace)
        game.run(80)  # past a wrap of the first effect (every 18 steps of 4 vsyncs)
        rows = game.call("uv_effects")["drawn"]
        # The in-between images in order (a game frame is drawn live, t 1,
        # before the in-betweens leading to it are presented).
        between = [row for row in rows if row[0] < 1]
        steps, wraps = [], 0
        for (_, _, a), (_, _, b) in zip(between, between[1:]):
            d = b - a
            if period and d < -period / 2:
                d += period  # the scroll wrapped
                wraps += 1
            steps.append(round(d, 3))
        drawn[interp] = (rows, steps, wraps)
        print(f"interpolate {int(interp)}: v drawn {[round(v, 2) for _, _, v in rows[:40]]}... ({wraps} wraps)")
    game.call("graphics", interpolate=False, present_rate=1)

    def fractional(rows):
        return [abs(v - round(v)) > 1e-3 for _, _, v in rows]

    rows0, _, _ = drawn[False]
    rows1, steps1, wraps1 = drawn[True]
    check(len(rows0) >= 8 and not any(fractional(rows0)), "interpolation off: whole texels only (the game frames' own offsets)")
    live = [f for (t, _, _), f in zip(rows1, fractional(rows1)) if t >= 1]
    check(any(fractional(rows1)) and live and not any(live),
          "interpolation on: in-between draws between texels, game frames on whole texels")
    backwards = [d for d in steps1 if d < -1e-3 or d > 1.01]
    check(not backwards and steps1 and wraps1,
          f"in-between offsets never run backwards or jump across the wrap ({wraps1} wraps; {backwards})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the frames here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "texture_animation"
    out.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    # ---- A: animated materials, with the overrides, interpolation and RT checks ----
    a = Run("animated", args, out, {})
    try:
        entered, state = a.enter()
        if not entered:
            print(f"FAIL: not in the save room (zone 9 room 17) after Continue: {state}")
            a.close()
            return 1
        game = a.game
        effects = game.call("uv_effects")["effects"]
        modelled = [e for e in effects if e["modelled"]]
        print(f"zone 9 room 17: {len(effects)} UV effects, {len(modelled)} modelled "
              f"(types {sorted(set(e['type'] for e in effects))})")
        check(len(modelled) >= 1 and len(modelled) == len(effects), "the save room's UV effects are animated materials")
        frames_a, older, before, after = a.capture()
        for drawn, frame, newest in older:
            check(drawn and all(d == frame for d in drawn) and frame != newest,
                  f"a picture drawn again from the frame on screen has that frame's offsets ({frame}; drawn {drawn}; the newest {newest})")
        check(len(frames_a) == FRAMES, f"{len(frames_a)} pictures of the newest game frame ({len(older)} of an older one)")
        moving = len(set(o for o, _ in frames_a))
        check(moving >= FRAMES // 4, f"the effects move ({moving} distinct offsets in {FRAMES} frames)")
        updates = after["mesh_updates"] - before["mesh_updates"]
        check(updates == 0, f"no native mesh is rewritten ({updates} mesh updates)")
        check(after["uv_effects"] == len(effects), f"the room list carries the effects' table ({after['uv_effects']})")
        # Overrides (effect 1): freeze holds the drawn offset; speed 2 doubles the motion.
        game.call("uv_effects", effect=1, freeze=True)
        game.run(2)
        held = game.call("uv_effects")["effects"][0]
        game.run(12)
        later = game.call("uv_effects")["effects"][0]
        check(later["offset"] == held["offset"] and later["game_offset"] != held["game_offset"],
              f"freeze holds the drawn offset ({held['offset']} -> {later['offset']}) while the game's moves "
              f"({held['game_offset']} -> {later['game_offset']})")
        game.call("uv_effects", effect=1, speed=2, freeze=False)
        game.run(2)
        start = game.call("uv_effects")["effects"][0]
        drawn = game_moved = 0
        for _ in range(8):
            game.run(2)
            e = game.call("uv_effects")["effects"][0]
            drawn += abs(e["shift"][1])
            game_moved += 1 if e["game_offset"] != start["game_offset"] else 0
            start = e
        check(drawn > 0 and game_moved > 0 and abs(drawn - 2 * game_moved) <= 2,
              f"speed 2 moves the drawn offset twice as far ({drawn:g} texels over {game_moved} game steps)")
        game.call("uv_effects", effect=1, speed=1, freeze=False)
        game.run(2)
        e = game.call("uv_effects")["effects"][0]
        check(e["offset"] == e["game_offset"], "without overrides the drawn offset is the game's")

        # Frame interpolation.
        interpolation(game, check)

        # The ray-traced scene follows the drawn UVs.
        game.call("graphics", gi=True)
        game.run(4)
        rt0 = game.call("uv_effects")
        game.run(12)
        rt1 = game.call("uv_effects")
        check(rt1["scene_uv_serial"] > rt0["scene_uv_serial"],
              f"the scene capture's UVs follow ({rt0['scene_uv_serial']} -> {rt1['scene_uv_serial']})")
        if rt1["rt_uv_updates"] == 0:
            print("note: the path tracer did not run (no GI here); its triangle records are not checked")
        else:
            check(rt1["rt_uv_updates"] > rt0["rt_uv_updates"],
                  f"the path tracer's triangle UVs follow ({rt0['rt_uv_updates']} -> {rt1['rt_uv_updates']} records)")
        game.call("graphics", gi=False)
    finally:
        clean = a.close()
    check(clean, "A: no crash or shader error")

    # ---- B: the legacy path (meshes re-decoded) ----
    b = Run("redecode", args, out, {"ROOD_UV_EFFECTS": "0"})
    try:
        entered, _ = b.enter()
        frames_b, _, before, after = b.capture() if entered else ([], [], {}, {})
        updates = after.get("mesh_updates", 0) - before.get("mesh_updates", 0)
        check(entered and updates > 0, f"with ROOD_UV_EFFECTS=0 the meshes are re-decoded ({updates} updates)")
    finally:
        check(b.close(), "B: no crash or shader error")

    compare("animated materials vs re-decoded meshes", frames_a, frames_b, check)
    if failures:
        print(f"FAIL: {len(failures)} checks; frames in {out}" if args.out else f"FAIL: {len(failures)} checks")
        return 1
    print("PASS: room texture animations are exact animated materials on the native room")
    return 0


if __name__ == "__main__":
    sys.exit(main())
