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
- each picture is the game frame on screen (RPC present_dump_scene
  "shown": with the buffers alternating, the one before the newest while
  the newest is drawn into the other buffer). The minimap's shape records
  make present_ui draw that frame again under the UI on every present; a
  picture so drawn is of that frame, and in A its first animated material
  is drawn with that frame's own offsets (RPC uv_effects "drawn" rows
  tagged with the recording drawn again, against the rows of the game's
  own draws of that recording), not the newest frame's: some of
  the pictures checked must be of frames whose offsets differ from the
  newest's, so a redraw that took the newest frame's UVs fails;
- a box around the save point's ring below Ashley's feet (the sigil
  animating, nothing else moving) is pixel-identical in A and B on
  matched frames (the same offsets and camera). B's meshes hold the UVs
  the game wrote last (its offsets at the capture, past the frame on
  screen's), so B draws the frame on screen again with them: a B picture
  drawn again is matched by the offsets its meshes hold, not by its
  frame's (when no
  frames match, as when a run's camera came to rest elsewhere: the 32-bit
  build does not replay sessions exactly, the comparison is skipped with a
  note);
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
        """FRAMES pictures of the game frame on screen as [(key, image, scene)]: the key is that frame's effects' offsets and camera (with
        the picture's place among those of one key), the scene is present_dump_scene's with "redraw" (the first effect's offsets
        present_ui drew the frame again with, [] when it was not drawn again), "now" (the game's offsets and camera at the capture: what
        B's meshes hold) and "newer" (the newest frame's offsets differ from it). Also the first effect's offsets
        each recording was drawn with as the game drew it ({seq: {(u, v)}}) and render_stats before/after.

        RPC uv_effects "drawn" rows are [t, u, v, the recording, 1 if drawn again for the screen]; the game's
        offsets read when it stops are the ones its next draws take, so they belong to the recording of the next draw traced (read
        every vsync, so that each recording's first draw follows a read)."""
        game = self.game
        frames = []
        history, live = {}, {}  # recording seq -> (the effects' offsets, the camera); {(u, v)} as drawn
        pending, again = None, []  # (the rows drawn again since the last capture)

        def read():
            """The draws traced since the last read; the game's state now goes to the next recording drawn."""
            nonlocal pending
            uv = game.call("uv_effects")
            camera = game.call("scene").get("camera") or {}
            pose = tuple(round(v, 3) for row in camera.get("rotation", []) for v in row) + tuple(
                round(v) for v in camera.get("translation", []))
            game_draws = [row for row in uv["drawn"] if row[0] >= 1 and not row[4]]
            if pending and game_draws:
                history.setdefault(int(game_draws[0][3]), pending)
            for t, u, v, seq, _ in game_draws:
                live.setdefault(int(seq), set()).add((int(u), int(v)))
            again.extend(row for row in uv["drawn"] if row[4])
            pending = (tuple(tuple(e["game_offset"]) for e in uv["effects"]), pose)
            return uv

        before = game.call("render_stats")
        read()
        for i in range(FRAMES * 3):
            if len(frames) == FRAMES:
                break
            image = gf.capture(game, self.out / "frame")
            read()  # (the capture's draws: a paused game's presents show the picture present_ui made at the first after a step)
            redraws = list(again)
            again.clear()
            scene = game.call("present_dump_scene")
            now = pending  # (the game's state at the capture: what B's meshes hold)
            # (a vsync at a time, so that each recording's draws come after a read of the state they took)
            game.run(1)
            read()
            game.run(1)
            read()
            shown = scene["shown"]
            if shown not in history:  # (the first)
                continue
            key = history[shown]
            scene["redraw"] = [(int(row[1]), int(row[2])) for row in redraws if int(row[3]) == shown]
            scene["now"] = now
            newest = live.get(scene["newest"])
            scene["newer"] = bool(newest) and newest != live.get(shown)
            frames.append((key, image, scene))
            if self.keep:
                Image.fromarray(image).save(self.out / f"frame-{i:02d}.png")
        after = game.call("render_stats")
        return frames, live, before, after

    def close(self):
        self.game.close()
        shutil.rmtree(self.lights, ignore_errors=True)
        log = pathlib.Path(self.game.log).read_text(errors="replace")
        return not ("[crash]" in log or "[gl] shader" in log or "[vk] validation:" in log)


def compare(name, frames_a, frames_x, check):
    """The box around the ring on matched frames (same offsets and camera). A key two of frames_x's pictures share is not
    compared: they are of different moments (B's pictures drawn again are keyed by the offsets their meshes hold, which stay while
    the picture changes at the box's top)."""
    keys = [key for key, _, _ in frames_x]
    other = {key: image for key, image, _ in frames_x if keys.count(key) == 1}
    matched = [(image, other[key]) for key, image, _ in frames_a if key in other]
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
        for (_, _, a, *_), (_, _, b, *_) in zip(between, between[1:]):
            d = b - a
            if period and d < -period / 2:
                d += period  # the scroll wrapped
                wraps += 1
            steps.append(round(d, 3))
        drawn[interp] = (rows, steps, wraps)
        print(f"interpolate {int(interp)}: v drawn {[round(row[2], 2) for row in rows[:40]]}... ({wraps} wraps)")
    game.call("graphics", interpolate=False, present_rate=1)

    def fractional(rows):
        return [abs(row[2] - round(row[2])) > 1e-3 for row in rows]

    rows0, _, _ = drawn[False]
    rows1, steps1, wraps1 = drawn[True]
    check(len(rows0) >= 8 and not any(fractional(rows0)), "interpolation off: whole texels only (the game frames' own offsets)")
    live = [f for row, f in zip(rows1, fractional(rows1)) if row[0] >= 1]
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
        frames_a, live, before, after = a.capture()
        check(len(frames_a) == FRAMES, f"{len(frames_a)} pictures of the game frame on screen")
        # The offsets each frame was drawn with as the game drew it: one per recording, and the game's offsets read while it was made.
        drawn_live = {seq: next(iter(v)) for seq, v in live.items() if len(v) == 1}
        check(len(drawn_live) == len(live), f"each recording's draws have one offset ({[s for s, v in live.items() if len(v) > 1]})")
        known = [(key[0][0], drawn_live[scene["shown"]]) for key, _, scene in frames_a if scene["shown"] in drawn_live]
        check(len(known) == FRAMES and all(tuple(a) == b for a, b in known),
              f"the frame on screen's offsets are the ones the game drew it with ({len(known)} frames; "
              f"{[(a, b) for a, b in known if tuple(a) != b]})")
        redrawn = [(key, scene) for key, _, scene in frames_a if scene["redrawn"]]
        check(all(scene["redrawn"] == scene["shown"] for _, scene in redrawn),
              f"a picture drawn again is of the frame on screen ({[(s['redrawn'], s['shown']) for _, s in redrawn if s['redrawn'] != s['shown']]})")
        traced = [(key, scene) for key, scene in redrawn if scene["redraw"]]
        wrong = [(scene["shown"], drawn_live.get(scene["shown"]), scene["redraw"]) for key, scene in traced
                 if any(d != drawn_live.get(scene["shown"]) for d in scene["redraw"])]
        differing = [scene["shown"] for _, scene in traced if scene["newer"]]
        print(f"{len(redrawn)} pictures drawn again ({len(traced)} traced; {len(differing)} of a frame whose offsets "
              f"are not the newest's)")
        check(not wrong, f"a frame drawn again for the screen has that frame's own offsets, not the newest's ({wrong})")
        check(len(traced) >= FRAMES // 2 and differing,
              f"the redraws checked include frames whose offsets differ from the newest's ({len(differing)} of {len(traced)})")
        moving = len(set(key[0] for key, _, _ in frames_a))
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
        frames_b, _, before, after = b.capture() if entered else ([], {}, {}, {})
        updates = after.get("mesh_updates", 0) - before.get("mesh_updates", 0)
        check(entered and updates > 0, f"with ROOD_UV_EFFECTS=0 the meshes are re-decoded ({updates} updates)")
        # B's meshes hold the UVs the game wrote last: its offsets at the capture, already stepped for the frame it makes next, a step
        # or more past the frame on screen's. present_ui draws the frame on screen again with them, so no B picture is its frame's
        # own. The ring's box has nothing else moving: a B picture drawn again is keyed by the offsets its meshes hold and compared
        # with A's picture of the frame drawn with those.
        frames_b = [(f[2]["now"] if f[2]["redrawn"] else f[0], f[1], f[2]) for f in frames_b]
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
