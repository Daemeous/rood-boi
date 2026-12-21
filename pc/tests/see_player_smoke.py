#!/usr/bin/env python3
"""Seeing Ashley through walls (gameplay_walls hole, see_player.h; Native_Rendering.md "Seeing Ashley through walls"; Vulkan).

    python3 pc/tests/see_player_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

Continues from a copy of the card (never the card itself; skipped without one), 960 x 720 at 4:3, no
anti-aliasing, occlusion off. Checked:

- the defaults (Walls Classic, see_player auto, its numbers) and that the game's own camera, which asks for nothing, gets no hole
  (strength 0: the room list is built as before; golden_frames checks the picture bit for bit); a camera's
  request (RPC see_player camera, as third_person.c makes it) gives the hole for its game frame and lapses two game
  frames later;
- a wall between the camera and Ashley: Town Center (zone 32 room 5), the camera at yaw 0x400, with the game's own
  cut narrowed to nothing (RPC graphics gameplay_walls_reference, gameplay_walls_angle 0), so the cut wall stands
  in front of him. About his feet-to-head line the picture with it off is the wall's; on (soft, and dither) it is
  what the game's own cut shows there (gameplay_walls_angle 45: him); far from him nothing changes but what
  changes anyway (the room's animated trigger arrow);
- the floor stays: under a wide hole that reaches past him (radius 220, see_player_stop -100: the wall behind him
  is cut too) the floor beside his feet is drawn, and only with the floor cutoff far below his feet
  (see_player_floor -1000) it stays too, since he stands in front of its plane (see_player_behind); with
  see_player_behind 300 the wall in front of him stays;
- never the void: no frame with it on has a pixel of the void's flat black (every channel <= 2) where the frame
  with it off has none (the trigger arrow's animation apart), even with everything in the tube cut
  (see_player_behind -200): the hole only shows what the room draws behind what it cuts; nor near black (every
  channel <= 8: the wall's black shells, or a surface lit as the void) where the frame with it off is lit;
- a cut is lit where it stands: under a light of its own in front of the wall, a cut that keeps 97% of the wall's
  opacity shows the wall as it is with it off (not the wall lit as what is behind it);
- at the Undercity save point (zone 51 room 1) a beam hides his legs: his pixels it hides, found with occlusion's
  silhouette in pure magenta (only pixels of him behind a room surface take it), are many with it off and almost
  none on (soft, and dither); the beam opens around him while the wall behind him is never cut.

--out keeps the frames (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys

import numpy as np
from PIL import Image, ImageFilter

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402

SETTINGS = ("ui_menus 0\nwidescreen 0\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 0\n"
            "aa off\nocclusion off\npost_dof 0\n")
DEFAULTS = {"see_player": "auto", "see_player_style": "soft", "see_player_radius": 90, "see_player_taper": 0.75, "see_player_behind": 8,
            "see_player_softness": 0.4,
            "see_player_opacity": 0, "see_player_height": 100, "see_player_floor": 16, "see_player_stop": 40,
            "see_player_dither_scale": 1, "see_player_dither_noise": 0}
MAGENTA = {"occlusion": "silhouette", "occlusion_style": "dither", "occlusion_silhouette_ashley": 1.0,
           "occlusion_silhouette_rim": 0.0, "occlusion_silhouette_brightness": 1.0, "occlusion_tint_ashley": [1, 0, 1]}
BEAM = (704, 0, 960)  # behind the beam at zone 51 room 1's save point (occlusion_smoke.py)
YAW = "vs_view.camera.angles.vy"


def default_card():
    path = ROOT / "pc/build/test-card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/build/test-card1.mcd"
    return path


def changed(a, b, tol=24):
    return np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2) > tol


def magenta(image):
    img = image.astype(np.int32)
    return (img[..., 0] > 120) & (img[..., 2] > 120) & (img[..., 1] < 0.5 * np.minimum(img[..., 0], img[..., 2]))


def void(image):
    """The void's flat black: every channel <= 2 of 255 (nothing drawn; pc/tools/third_person_play.py VOID_PX)."""
    return image.max(axis=2) <= 2


def near_black(image, off):
    """Near black with it on (every channel <= 8: the black shells, or a surface lit as if nothing were there) where
    the frame with it off is lit (a channel above 24)."""
    return (image.max(axis=2) <= 8) & (off.max(axis=2) > 24)


def box(shape, x0, y0, x1, y1):
    m = np.zeros(shape[:2], bool)
    m[max(0, int(y0)):max(0, int(y1)), max(0, int(x0)):max(0, int(x1))] = True
    return m


class Session:
    def __init__(self, out, card):
        self.out = out
        settings = out / "settings.cfg"
        settings.write_text(SETTINGS)
        env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0", "ROOD_SCALE": "3",
               "ROOD_SETTINGS": str(settings)}
        if os.environ.get("VK_LAYER_PATH"):
            env["ROOD_VK_VALIDATE"] = "1"
        shutil.copyfile(card, out / "card.mcd")
        self.game = launch_at("save_room", card=str(out / "card.mcd"), fast=True, log=out / "game.log", extra_env=env)

    def warp(self, zone, room):
        g = self.game
        g.call("room_goto", zone=zone, room=room, enemies=False, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(60)
        s = g.state()
        return (s["zone"], s["room"]) == (zone, room)

    def frame(self, name, settle=8):
        self.game.run(settle)
        path = self.out / f"{name}.png"
        self.game.present_screenshot(path)
        return np.asarray(Image.open(path).convert("RGB"))

    def yaw(self):
        return struct.unpack("<I", self.game.data(YAW, 4))[0] & 0xFFF

    def turn_to(self, target):
        for _ in range(8):
            if abs(self.yaw() - target) < 8:
                return True
            self.game.call("input", buttons=["r1"], vsyncs=4)
            self.game.run(60)
        return abs(self.yaw() - target) < 8

    def ashley(self, shape):
        """Ashley's feet and head on the window (the game camera's projection, 320 x 240 scaled to it) and the
        pixels a world unit spans at him."""
        p = self.game.state()["player"]
        cam = self.game.call("scene")["camera"]
        points = []
        for up in (0, 160):
            v = np.array(cam["rotation"]) @ np.array([p["x"], p["y"] - up, p["z"]], dtype=np.float64) + np.array(
                cam["translation"])
            points.append(((cam["offset"][0] + cam["h"] * v[0] / v[2]) * shape[1] / 320.0,
                           (cam["offset"][1] + cam["h"] * v[1] / v[2]) * shape[0] / 240.0, v[2]))
        return points[0][:2], points[1][:2], cam["h"] * shape[0] / 240.0 / points[0][2]

    def close(self):
        self.game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the frames here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan":
        print("SKIP: seeing Ashley through walls is Vulkan only")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "see_player"
    out.mkdir(parents=True, exist_ok=True)
    (out / "lights").mkdir(exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    s = Session(out, args.card)
    game = s.game
    try:
        state = game.call("see_player")
        wrong = {k: (state.get(k), v) for k, v in DEFAULTS.items() if state.get(k) != v}
        check(not wrong, f"the defaults ({wrong or 'all as documented'})")
        check(state["body"] == 1, f"Ashley's body is known (chest {state['chest']}, feet {state['feet']})")

        # ---- a wall in front of him: the game's cut narrowed to nothing ----
        if not s.warp(32, 5):
            print("FAIL: not in zone 32 room 5 after the warp")
            return 1
        check(s.turn_to(0x400), f"the camera at yaw 0x400 ({s.yaw():#05x})")
        game.call("graphics", gameplay_walls_reference=True, gameplay_walls_angle=0)
        s.frame("wall-auto")
        check(game.call("see_player")["strength"] == 0, "the game's own camera asks for nothing: no hole (auto)")
        game.call("see_player", see_player="off")
        off = s.frame("wall-off")
        off2 = s.frame("wall-off-2")
        check(game.call("see_player")["strength"] == 0, "off: no hole")

        # A camera's request (third_person.c's pc_see_player_camera) holds for its game frame, then lapses.
        game.call("see_player", see_player="auto", camera=1)
        asked = game.call("see_player")["strength"]
        game.run(2)
        held = game.call("see_player")["strength"]
        game.run(12)
        lapsed = game.call("see_player")
        check(held == 1 and lapsed["strength"] == 0 and lapsed["asked_frames"] > 2,
              f"a camera's request gives the hole and lapses (strength {asked} asked, {held} a frame on, "
              f"{lapsed['strength']} after {lapsed['asked_frames']} game frames)")

        # His body on the window (a narrow box about his feet-to-head line): with it off the wall's pixels there, on
        # what the game's own cut shows there (him, the floor and wall behind him).
        feet, head, k = s.ashley(off.shape)
        print(f"Ashley on the window: feet {feet[0]:.0f},{feet[1]:.0f} head {head[0]:.0f},{head[1]:.0f}, "
              f"{k:.2f} px a unit")
        body = box(off.shape, min(feet[0], head[0]) - 14 * k, head[1] + 10 * k, max(feet[0], head[0]) + 14 * k,
                   feet[1] - 10 * k)
        game.call("graphics", gameplay_walls_angle=45)
        truth = s.frame("wall-cut")
        game.call("graphics", gameplay_walls_angle=0)
        game.call("graphics", gameplay_walls="hole")  # Walls: Hole around Ashley
        results = {}
        for style in ("soft", "dither"):
            game.call("see_player", see_player_style=style)
            results[style] = s.frame(f"wall-on-{style}")
        game.call("see_player", see_player_style="soft", see_player_behind=300)  # the wall is nearer him than that
        far_behind = s.frame("wall-on-behind-300")
        game.call("see_player", see_player_behind=DEFAULTS["see_player_behind"])
        on = results["soft"]
        seen_off = float((~changed(off, truth, 40))[body].mean())
        for style, image in results.items():
            seen = float((~changed(image, truth, 40))[body].mean())
            check(seen_off < 0.45 and seen > 0.8,
                  f"on ({style}): he is seen where the wall hid him ({seen * 100:.0f}% of {int(body.sum())} pixels "
                  f"of his body as the game's own cut shows them; off {seen_off * 100:.0f}%)")
        seen = float((~changed(far_behind, truth, 40))[body].mean())
        check(seen < 0.45, f"see_player_behind 300: the wall stays ({seen * 100:.0f}% of his body seen)")
        # Far from him nothing changes but what changes anyway (the room's animated trigger arrow).
        far = ~box(off.shape, min(feet[0], head[0]) - 200 * k, head[1] - 200 * k, max(feet[0], head[0]) + 200 * k,
                   feet[1] + 200 * k)
        anyway = changed(off2, off) | changed(truth, off2)
        anyway = np.asarray(Image.fromarray(anyway.astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(41))) > 0
        moved = int((changed(on, off) & far & ~anyway).sum())
        check(moved <= 50, f"on: far from him nothing else changes ({moved} pixels)")

        # The floor stays: a wide hole reaching past him (stop -100) cuts the wall behind him but not the floor at
        # his feet; nor with the floor cutoff far below his feet (-1000: he stands in front of its plane). With
        # neither (see_player_behind -200 too) whatever the room draws behind it may show, but never the void.
        band = box(off.shape, feet[0] - 70 * k, feet[1] - 6 * k, feet[0] + 70 * k, feet[1] + 16 * k)
        band &= ~box(off.shape, feet[0] - 20 * k, 0, feet[0] + 20 * k, 10000)  # his own feet and shadow
        game.call("see_player", see_player_radius=220, see_player_stop=-100, see_player_softness=0.05)
        wide = s.frame("wall-wide")
        game.call("see_player", see_player_floor=-1000)
        low = s.frame("wall-floor-low")
        game.call("see_player", see_player_behind=-200)
        floorless = s.frame("wall-floorless")
        game.call("see_player", **{k: DEFAULTS[k] for k in ("see_player_radius", "see_player_stop", "see_player_softness",
                                                            "see_player_floor", "see_player_behind")})
        drawn = float((wide.max(axis=2) > 24)[band].mean())
        kept = 1 - float(changed(low, wide)[band].mean())
        check(drawn > 0.9 and kept > 0.95,
              f"the floor at his feet stays under a wide hole ({drawn * 100:.0f}% of {int(band.sum())} pixels drawn) "
              f"and with the floor cutoff far below ({kept * 100:.0f}% as it was)")
        for name, image in (("soft", on), ("dither", results["dither"]), ("wide", wide), ("floor far below", low),
                            ("everything in the tube", floorless)):
            new = int((void(image) & ~void(off) & ~anyway).sum())
            check(new <= 20, f"never the void: on ({name}), {new} pixels the void's black that were not with it off")
            dark = int((near_black(image, off) & ~anyway).sum())
            check(dark <= 20, f"nor near black: on ({name}), {dark} pixels near black that were lit with it off")

        # A cut lit as itself: a light of its own in front of the wall (this run's lighting folder, reloaded), and a cut
        # that keeps nearly all of the wall's opacity (see_player_opacity 0.97). The cut is translucent, so it is lit
        # where it stands (the renderer's translucent layer), not as what is behind it (him, under that light): the
        # picture is the wall's as it is with it off.
        pl = game.state()["player"]
        cam = game.call("scene")["camera"]
        rot, tr = np.array(cam["rotation"], float), np.array(cam["translation"], float)
        chest = np.array([pl["x"], pl["y"] - 100, pl["z"]], float)
        light = chest + 0.4 * (-rot.T @ tr - chest)  # (between him and the eye, in front of the wall)
        lights = out / "lights" / "zone32_room05.txt"
        lights.write_text("rood-lighting 2\nlight test.front name=Front type=point pos=%.0f,%.0f,%.0f color=1,0.8,0.6 "
                          "intensity=4 radius=900 shadows=1\n" % tuple(light))
        game.call("lights", action="reload")
        game.call("graphics", gameplay_walls="classic")
        game.call("see_player", see_player="off")
        lit_off = s.frame("wall-lit-off")
        moving = changed(s.frame("wall-lit-off-2"), lit_off)  # (the trigger arrow)
        moving = np.asarray(Image.fromarray(moving.astype(np.uint8) * 255).filter(ImageFilter.MaxFilter(41))) > 0
        game.call("graphics", gameplay_walls="hole")
        game.call("see_player", see_player_opacity=0.97)
        lit_on = s.frame("wall-lit-opacity-0.97")
        near = box(off.shape, min(feet[0], head[0]) - 120 * k, head[1] - 60 * k, max(feet[0], head[0]) + 120 * k,
                   feet[1] + 20 * k)
        differ = int((changed(lit_on, lit_off) & near & ~moving).sum())
        check(differ <= 50, f"a cut that keeps 97% of the wall is lit as the wall, not as what is behind it "
                            f"({differ} pixels about him unlike the wall with it off)")
        game.call("see_player", see_player_opacity=DEFAULTS["see_player_opacity"])
        lights.unlink()
        game.call("lights", action="reload")

        game.call("graphics", gameplay_walls="classic")
        game.call("see_player", see_player="auto")
        s.frame("wall-auto-again")
        check(game.call("see_player")["strength"] == 0, "auto again (after on): no hole")
        game.call("graphics", gameplay_walls_reference=False, gameplay_walls_angle=45)

        # ---- only what is in front of him: the beam at the Undercity save point ----
        if not s.warp(51, 1):
            check(False, "zone 51 room 1 through room_goto")
        else:
            game.store_data("vs_actors_actorRecords[0]->instance.position", struct.pack("<3h", *BEAM))
            game.run(60)
            check(s.turn_to(0x400), f"the camera at yaw 0x400 ({s.yaw():#05x})")
            # His pixels the beam hides, in magenta (occlusion's silhouette: only pixels of him behind a room surface
            # take it): off, many; on, almost none.
            game.call("occlusion", **MAGENTA)
            game.call("see_player", see_player="off")
            hidden_off = s.frame("beam-off-magenta", settle=20)
            feet, head, k = s.ashley(hidden_off.shape)
            near = box(hidden_off.shape, feet[0] - 60 * k, head[1] - 20 * k, feet[0] + 60 * k, feet[1] + 20 * k)
            hidden = magenta(hidden_off) & near
            check(hidden.sum() > 300, f"off: the beam hides his legs ({int(hidden.sum())} of his pixels in magenta)")
            game.call("graphics", gameplay_walls="hole")
            for style in ("soft", "dither"):
                game.call("see_player", see_player_style=style)
                image = s.frame(f"beam-on-{style}-magenta", settle=20)
                left = int((magenta(image) & near).sum())
                check(left < 0.05 * max(hidden.sum(), 1),
                      f"on ({style}): his legs are seen ({left} of his pixels still hidden; {int(hidden.sum())} off)")
            game.call("see_player", see_player_style="soft")
            game.call("occlusion", occlusion="off")
            beam_on = s.frame("beam-on")
            game.call("graphics", gameplay_walls="classic")
            game.call("see_player", see_player="off")
            beam_off = s.frame("beam-off")
            game.call("see_player", see_player="auto")
            around = box(beam_off.shape, feet[0] - 90 * k, head[1] - 40 * k, feet[0] + 90 * k, feet[1] + 10 * k)
            beam = around & (beam_off.max(axis=2) < 16)
            opened = float(changed(beam_on, beam_off, 8)[beam].mean())
            check(beam.sum() > 500 and opened > 0.3,
                  f"the beam opens around him ({opened * 100:.0f}% of its {int(beam.sum())} pixels there changed)")
            new = int((void(beam_on) & ~void(beam_off)).sum())
            check(new <= 20, f"never the void: the beam on, {new} pixels the void's black that were not with it off")
            dark = int(near_black(beam_on, beam_off).sum())
            check(dark <= 20, f"nor near black: the beam on, {dark} pixels near black that were lit with it off")
            # Behind him: the wall above the beam keeps its shape (the save point's light pulses on it, so its edges,
            # not its brightness: no new dark pixel where the wall was lit).
            rows = ~(beam_off.max(axis=2) < 16).any(axis=1)
            behind = around & rows[:, None] & ~box(beam_off.shape, feet[0] - 40 * k, 0, feet[0] + 40 * k, 10000)
            holes = float(((beam_on.max(axis=2) < 8) & (beam_off.max(axis=2) >= 24))[behind].mean())
            check(behind.sum() > 2000 and holes < 0.002,
                  f"the wall behind him is not cut ({holes * 100:.2f}% of {int(behind.sum())} pixels went dark)")
    finally:
        s.close()

    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
