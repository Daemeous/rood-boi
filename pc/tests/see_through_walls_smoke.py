#!/usr/bin/env python3
"""See-through cut walls (gameplay_walls_see_through, Native_Rendering.md "See-through cut walls"; Vulkan).

    python3 pc/tests/see_through_walls_smoke.py [--card pc/save/card1.mcd] [--out DIR]

Continues from a copy of the card (never the card itself; skipped without one) and warps to a Town Center street
(zone 32 room 5: a wall the game cuts stands between the camera and Ashley). Checked, at 4:3 with no
anti-aliasing:

- the default (the switch off): no group is drawn see-through, before the switch is turned on and after it is
  turned off again;
- the old ghost walls' settings (gameplay_walls_ghost, gameplay_walls_opacity) read as the new switch and its
  opacity;
- switched on: the groups the game cuts are drawn see-through (RPC room_groups "see": both faces while in the way,
  the back faces of a wall piece out of the way), the groups it keeps are
  drawn as before, no black shell is drawn, and no solid black block appears where the picture changed (the
  wall's black outside is never drawn; dark texels are not blocks), in the soft look and in the dither look;
- the see-through region follows Ashley (with the game's own cut set, RPC gameplay_walls_reference): with the
  wall's opacity 0 (a hole) the pixels where the solid wall
  (opacity 1) would hide the room but the hole shows it again lie within the window's radius of his projected
  feet-to-head line, before and after he walks;
- the cutaway angle at 15 keeps walls the game cuts, and at none of the eight yaws does one show its black outside
  as a slab (pixels black at angle 15 in solid blocks that the game's own cut at 45 leaves lit): the black shells
  stay cut and a kept wall's dark outside is left out (Native_Rendering.md "Wall pieces").

--out keeps the frames (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402

YAW = "vs_view.camera.angles.vy"
ZONE, ROOM = 32, 5
SETTINGS = ("ui_menus 0\nwidescreen 0\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 0\n"
            "aa off\nocclusion off\npost_dof 0\n")
# (gameplay_walls_see_whole 1: the window alone, the wall solid elsewhere, which the window checks below measure;
# wall_pieces_smoke covers the whole piece fading.)
SEE = {"gameplay_walls_see_whole": 1, "gameplay_walls_see_radius": 150, "gameplay_walls_see_softness": 0.5, "gameplay_walls_see_opacity": 0.2,
       "gameplay_walls_see_style": "soft", "gameplay_walls_see_enemies": True}


def default_card():
    path = ROOT / "pc/save/card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/save/card1.mcd"
    return path


def changed(a, b, tol=24):
    return np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2) > tol


def dark(a, level=10):
    return a.max(axis=2) < level


def solid_black(mask, k=8):
    """The pixels of mask in k x k blocks it fills: a black face, not the dark texels of a wall's texture."""
    h, w = mask.shape[0] - mask.shape[0] % k, mask.shape[1] - mask.shape[1] % k
    return int(mask[:h, :w].reshape(h // k, k, w // k, k).all(axis=(1, 3)).sum()) * k * k


def segment_distance(xs, ys, a, b):
    ax, ay = a
    dx, dy = b[0] - ax, b[1] - ay
    t = np.clip(((xs - ax) * dx + (ys - ay) * dy) / max(dx * dx + dy * dy, 1e-9), 0, 1)
    return np.hypot(xs - (ax + t * dx), ys - (ay + t * dy))


class Session:
    def __init__(self, out, card, name):
        self.out = out
        settings = out / f"settings-{name}.cfg"
        settings.write_text(SETTINGS)
        env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0", "ROOD_SCALE": "3",
               "ROOD_SETTINGS": str(settings)}
        shutil.copyfile(card, out / f"card-{name}.mcd")
        launch = {"fast": True, "log": out / f"game-{name}.log", "extra_env": env}
        self.game = launch_at("save_room", card=str(out / f"card-{name}.mcd"), **launch)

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

    def turn(self):
        self.game.call("input", buttons=["r1"], vsyncs=4)
        self.game.run(70)

    def ashley(self, shape):
        """Ashley's feet and head on the window (the game camera's projection, 320 x 240 scaled to it) and the
        pixels a world unit spans at him."""
        p = self.game.state()["player"]
        cam = self.game.call("scene")["camera"]
        points = []
        for up in (0, 170):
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
        print("SKIP: see-through cut walls are Vulkan only (OpenGL keeps the game's cut look)")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "see_through_walls"
    out.mkdir(parents=True, exist_ok=True)
    (out / "lights").mkdir(exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    s = Session(out, args.card, "branch")
    game = s.game
    try:
        if not s.warp(ZONE, ROOM):
            print(f"FAIL: not in zone {ZONE} room {ROOM} after the warp")
            return 1
        g = game.call("graphics")
        check(g.get("gameplay_walls_see_through") == 0 and g.get("gameplay_walls_angle") == 45,
              f"defaults: see-through off, angle 45 ({g.get('gameplay_walls_see_through')}, {g.get('gameplay_walls_angle')})")
        off = s.frame("off")
        groups = game.call("room_groups")["groups"]
        check(not any(x["see"] for x in groups), "off: no group drawn see-through")

        # The old ghost walls' settings read as the new ones.
        game.call("settings", apply=["gameplay_walls_ghost 1", "gameplay_walls_opacity 0.4"])
        g = game.call("graphics")
        check(g["gameplay_walls_see_through"] == 1 and abs(g["gameplay_walls_see_opacity"] - 0.4) < 1e-6,
              f"gameplay_walls_ghost 1 / _opacity 0.4 read as see_through {g['gameplay_walls_see_through']}, "
              f"opacity {g['gameplay_walls_see_opacity']}")
        game.call("graphics", gameplay_walls_see_through=False, **SEE)
        s.frame("off-again")
        check(not any(x["see"] for x in game.call("room_groups")["groups"]), "off again: no group drawn see-through")

        # On: the cut groups see-through, the kept ones as before, no black outside.
        game.call("graphics", gameplay_walls_see_through=True)
        see = s.frame("see")
        r = game.call("room_groups")
        facing = r["facing"]
        groups = r["groups"]

        def masked(x):
            return not facing >> 16 and bool((x["flags"] ^ 255) & facing & 255) and not x["flags"] & 0x1100 \
                and not (x["flags"] & 0x8000 and not x["black"])

        cut = [i for i, x in enumerate(groups) if masked(x) and not x["black"] and x["polygons"]]
        see_groups = [i for i, x in enumerate(groups) if x["see"]]
        shells = [i for i, x in enumerate(groups) if x["black"] and (x["see"] or (x["drawn"] == 1 and masked(x)))]
        print(f"zone {ZONE} room {ROOM} yaw {s.yaw():#05x}: cut {cut}, see-through {see_groups}")
        check(see_groups and set(see_groups) <= set(cut) | {i for i, x in enumerate(groups) if x["see"] == 2},
              f"on: the cut groups are drawn see-through ({len(see_groups)} of {len(cut)} cut)")
        check(not shells, f"on: no black shell drawn {shells}")
        m = changed(see, off)
        black = solid_black(m & dark(see))
        check(m.sum() > 2000 and black == 0,
              f"on: the wall is drawn ({int(m.sum())} pixels changed) with no black outside ({black} pixels in black blocks)")
        game.call("graphics", gameplay_walls_see_style="dither")
        dither = s.frame("see-dither")
        md = changed(dither, off)
        blackd = solid_black(md & dark(dither))
        check(md.sum() > 2000 and blackd == 0 and changed(dither, see).sum() > 200,
              f"dither look: drawn ({int(md.sum())} changed, {blackd} pixels in black blocks), unlike soft")
        game.call("graphics", gameplay_walls_see_style="soft")

        # The region follows Ashley: the hole's pixels lie around him (the cone about his feet-to-head line). With the
        # game's own cut (RPC gameplay_walls_reference: no wall pieces), whose cut wall here stands in front of the
        # alley he walks in; wall pieces keep it, out of his way (wall_pieces_smoke.py).
        game.call("graphics", gameplay_walls_reference=True)

        def region(tag):
            game.call("graphics", gameplay_walls_see_through=False)
            base = s.frame(f"{tag}-off")
            game.call("graphics", gameplay_walls_see_through=True, gameplay_walls_see_opacity=1)
            solid = s.frame(f"{tag}-solid")
            game.call("graphics", gameplay_walls_see_opacity=0, gameplay_walls_see_softness=0.05)
            hole = s.frame(f"{tag}-hole")
            game.call("graphics", **SEE)
            window = changed(solid, base) & ~changed(hole, base, 12)
            # 4 x 4 blocks the window fills: not the outline of Ashley's pose, which moves between the frames
            h, w = window.shape[0] // 4 * 4, window.shape[1] // 4 * 4
            ys, xs = np.nonzero(window[:h, :w].reshape(h // 4, 4, w // 4, 4).all(axis=(1, 3)))
            xs, ys = xs * 4 + 2, ys * 4 + 2
            feet, head, k = s.ashley(base.shape)
            near = segment_distance(xs, ys, feet, head) <= SEE["gameplay_walls_see_radius"] * k * 1.25
            share = float(near.mean()) if len(xs) else 0.0
            print(f"window {tag}: {len(xs)} blocks, {share * 100:.1f} % around Ashley (feet {feet[0]:.0f},{feet[1]:.0f})")
            return len(xs), share, feet

        count, share, feet = region("before")
        check(count > 100 and share >= 0.97, "the window through the cut wall is around Ashley")
        game.call("input", buttons=["left"], vsyncs=36)
        game.run(60)
        count2, share2, feet2 = region("after")
        check(count2 > 100 and share2 >= 0.97 and np.hypot(feet2[0] - feet[0], feet2[1] - feet[1]) > 20,
              "after he walks the window is around him again")

        game.call("graphics", gameplay_walls_reference=False)

        # The cutaway angle at 15: no kept wall shows its black outside as a slab.
        slabs = []
        for step in range(8):
            game.call("graphics", gameplay_walls_see_through=False, gameplay_walls_angle=45)
            orig = s.frame(f"angle-{step}-45")
            game.call("graphics", gameplay_walls_angle=15)
            a15 = s.frame(f"angle-{step}-15")
            slabs.append((s.yaw(), solid_black(dark(a15) & ~dark(orig))))
            s.turn()
        print(f"black slabs at angle 15 (yaw, pixels): {slabs}")
        check(all(n <= 3000 for _, n in slabs), f"the cutaway angle at 15 shows no black slab at any yaw {slabs}")
        game.call("graphics", gameplay_walls_see_through=False, gameplay_walls_angle=45)
    finally:
        s.close()

    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
