#!/usr/bin/env python3
"""Walls (gameplay_walls; gameplay_walls.h): Classic, the default, is the game's own cutaway; no choice draws a roof the
original hides; a cut wall's faces seen from behind are not lit by their front's light.

    python3 pc/tests/walls_classic_smoke.py [--card pc/save/card1.mcd] [--out DIR] [--binary BINARY]

Continues from a copy of the card (never the card itself; skipped without one) with a settings file holding the owner's
wall and occlusion lines and no gameplay_walls line, warps to the workshop of zone 43 room 0 (the forge on the left,
the Circle of Magic on the right) and turns the camera to yaw 512 with the game's far camera and the right stick zoomed
out all the way, where the workshop's roof (group 9: 58 polygons the game's mask cuts from seven of the eight
directions) stood over the back of the room when the wall pieces drew every piece out of the way. Checked:

- the settings: Walls is Classic (the file has no gameplay_walls line); the retired occlusion fade_silhouette keeps its
  silhouettes and leaves the fade (now Walls' See-through circle) off;
- the drawn room groups (RPC room_groups) are the game's own mask's at the cutaway angle (RPC graphics
  gameplay_walls_reference, the same camera), the roof among those left out;
- the picture: the band over the back of the room, where the roof stood, is the reference's (at most 0.2% of its pixels off by more than
  40 in any channel);
- no wall piece decides under Classic; with Cut whole walls (gameplay_walls cut) they do;
- every choice (Classic, Cut whole walls, Fade whole walls, Hole around Ashley, See-through circle) leaves the roof out,
  and the band over the back of the room is the reference's; under Cut and Fade whole walls the roof is a cover (RPC
  room_groups "cover": a piece lying flat, which follows the game's mask);
- faces seen from behind (Fade whole walls drawn fully, gameplay_walls_see_whole and _opacity 1; Classic at the
  cutaway angle 0, every wall the mask cuts kept): the doorway's reveal and lintel, lit by the doorway on their fronts,
  are capped at the room's wall shade (RPC room_groups back_shade): few near-white pixels in the room (min channel over
  200; the pale slab by the door made thousands; the windows' own light stays).

--binary runs another build (e.g. main's before Walls was a choice: it fails). --out keeps the frames (game imagery:
keep it out of git)."""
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
import rood_rpc  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402

YAW = "vs_view.camera.angles.vy"
ZONE, ROOM = 43, 0
TARGET_YAW = 512
ROOF = 9  # zone 43 room 0: the workshop's roof (flags 0x4210)
BAND = 140  # rows of the 1280 x 720 picture over the back of the room
ROOM_ROWS, ROOM_COLS = slice(150, 650), slice(300, 950)  # the room in that picture (no HUD, no map)
SETTINGS = ("ui_menus 0\nview_aspect 16:9\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 1\ncamera_stick_invert_x 1\n"
            "aa off\npost_dof 0\n"
            # the owner's wall and occlusion lines
            "occlusion fade_silhouette\nocclusion_style soft\nocclusion_visibility 0.3\nocclusion_radius 152\n"
            "occlusion_softness 0.4\ngameplay_walls_see_radius 240\ngameplay_walls_see_softness 0.75\n"
            "gameplay_walls_see_opacity 0.1\n")


def default_card():
    path = ROOT / "pc/save/card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/save/card1.mcd"
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the frames here")
    parser.add_argument("--binary", help="run this build instead (booted, no save states)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "walls_classic"
    out.mkdir(parents=True, exist_ok=True)
    (out / "lights").mkdir(exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    settings = out / "settings.cfg"
    settings.write_text(SETTINGS)
    shutil.copyfile(args.card, out / "card.mcd")
    env = {"ROOD_WINDOW": "1280x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0", "ROOD_SETTINGS": str(settings)}
    if args.binary:
        rood_rpc.BINARY = pathlib.Path(args.binary)
        os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    game = launch_at("save_room", card=str(out / "card.mcd"), fast=True, log=out / "game.log", extra_env=env)

    def yaw():
        return struct.unpack("<I", game.data(YAW, 4))[0] & 0xFFF

    def drawn():
        return [g["drawn"] for g in game.call("room_groups")["groups"]]

    try:
        g = game.call("graphics")
        check(g.get("gameplay_walls") == "classic", f"Walls is Classic by default ({g.get('gameplay_walls')})")
        occ = game.call("occlusion")
        check(occ.get("occlusion") == "silhouette" and occ.get("occlusion_fades") == 0,
              f"occlusion fade_silhouette keeps the silhouettes, not the fade ({occ.get('occlusion')}, "
              f"fades {occ.get('occlusion_fades')})")

        game.call("room_goto", zone=ZONE, room=ROOM, enemies=False, scripts=False)
        for _ in range(80):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        s = game.state()
        if (s["zone"], s["room"]) != (ZONE, ROOM):
            print(f"FAIL: not in zone {ZONE} room {ROOM} after the warp")
            return 1
        spherical = "vs_battle_cameraCurrentSpherical"
        game.store_data(spherical + ".delta.mode", struct.pack("<i", 2))  # the game's far camera
        game.store_data(spherical + ".initialDistance", struct.pack("<i", 0x900))
        game.run(90)
        game.call("input", right_stick=[0, 1], vsyncs=120)  # zoomed out all the way
        game.run(60)
        for _ in range(9):
            if abs(((yaw() - TARGET_YAW + 2048) & 0xFFF) - 2048) <= 16:
                break
            game.call("input", buttons=["r1"], vsyncs=4)
            game.run(70)
        game.run(60)
        check(abs(((yaw() - TARGET_YAW + 2048) & 0xFFF) - 2048) <= 16, f"turned to yaw {TARGET_YAW} ({yaw()})")
        zoom = game.call("camera_stick").get("zoom_applied")
        check(zoom is not None and zoom >= 1.4, f"zoomed out ({zoom})")

        ours = drawn()
        shot = out / "classic.png"
        game.present_screenshot(shot)
        game.call("graphics", gameplay_walls_reference=True)  # the game's own mask at the angle
        game.run(30)  # (the picture a few frames behind the setting)
        theirs = drawn()
        ref = out / "reference.png"
        game.present_screenshot(ref)
        game.call("graphics", gameplay_walls_reference=False)
        game.run(30)
        differ = [i for i, (a, b) in enumerate(zip(ours, theirs)) if a != b]
        check(not differ, f"the drawn groups are the game's mask's (differ: {differ})")
        check(len(ours) > ROOF and ours[ROOF] == 0, f"the roof (group {ROOF}) is left out "
              f"({ours[ROOF] if len(ours) > ROOF else 'no group'})")
        a = np.asarray(Image.open(shot).convert("RGB")).astype(int)
        b = np.asarray(Image.open(ref).convert("RGB")).astype(int)
        off = float((np.abs(a - b).max(axis=2) > 40)[:BAND].mean())
        check(off < 0.002, f"the band over the back of the room is the reference's ({off:.5f} of it differs; the roof drawn: 0.07)")

        def band_off(path):
            c = np.asarray(Image.open(path).convert("RGB")).astype(int)
            return float((np.abs(c - b).max(axis=2) > 40)[:BAND].mean())

        def white(path):
            c = np.asarray(Image.open(path).convert("RGB")).astype(int)[ROOM_ROWS, ROOM_COLS]
            return int((c.min(axis=2) > 200).sum())

        check(all("shown" not in x for x in game.call("room_groups")["groups"]), "Classic: no wall piece decides")
        for mode in ("cut", "fade", "hole", "circle"):
            game.call("graphics", gameplay_walls=mode)
            game.run(60)
            groups = game.call("room_groups")["groups"]
            path = out / f"{mode}.png"
            game.present_screenshot(path)
            roof = groups[ROOF]
            check(roof.get("drawn") == 0, f"{mode}: the roof is left out (drawn {roof.get('drawn')})")
            if mode in ("cut", "fade"):
                check(roof.get("piece") == -1 and roof.get("cover") == 1,
                      f"{mode}: the roof is a cover, the mask decides (piece {roof.get('piece')}, cover {roof.get('cover')})")
            off = band_off(path)
            check(off < 0.002, f"{mode}: the band over the back of the room is the reference's ({off:.5f} differs)")
        back = game.call("room_groups").get("back_shade", -1)
        check(0 < back < 128, f"the room's wall shade for faces seen from behind ({back})")
        game.call("settings", apply=["gameplay_walls_see_opacity 1", "gameplay_walls_see_whole 1"])
        game.call("graphics", gameplay_walls="fade")
        game.run(60)
        game.present_screenshot(out / "fade-solid.png")
        n = white(out / "fade-solid.png")
        check(n < 4000, f"Fade whole walls drawn fully: no pale slab ({n} near-white pixels; the slab before: 8400)")
        game.call("settings", apply=["gameplay_walls_see_opacity 0.1", "gameplay_walls_see_whole 0.35"])
        game.call("graphics", gameplay_walls="classic", gameplay_walls_angle=0)
        game.run(60)
        game.present_screenshot(out / "classic-angle0.png")
        n = white(out / "classic-angle0.png")
        check(n < 2000, f"Classic at the cutaway angle 0: no pale slab ({n} near-white pixels; the slab before: 6900)")
        game.call("graphics", gameplay_walls_angle=45)
        game.call("graphics", gameplay_walls="cut")
        game.run(30)
        groups = game.call("room_groups")["groups"]
        check(any("shown" in x for x in groups), "Cut whole walls: the wall pieces decide")
        game.call("graphics", gameplay_walls="classic")
    finally:
        game.close()
    print(f"{len(failures)} failure(s)" if failures else "walls_classic_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
