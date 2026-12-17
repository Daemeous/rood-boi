#!/usr/bin/env python3
"""Wall pieces (gameplay_walls.c, Native_Rendering.md "Wall pieces"): walls cut whole, only while in the way.

    python3 pc/tests/wall_pieces_smoke.py [--card pc/save/card1.mcd] [--out DIR] [--binary BINARY]

Continues from a copy of the card (never the card itself; skipped without one) with a settings file that still says
`gameplay_walls smart` (the retired smart walls), warps to the Abandoned Mines' save room with the wooden door (zone
48 room 4: a cross-shaped room with ledges, windows and an alcove) and puts Ashley at (1316, 0, 1048). Checked:

- the smart setting migrated: the cutaway angle is 20, walls in the way fade (see-through); the checks below cut
  (see-through off) unless they say;
- the room's pieces, worked out here from the scene capture (RPC scene_dump: the room's triangles in world space on
  integer vertices): groups the mask can cut (low byte not 0 or 0xFF, not a black shell, the alternate set, a
  camera-facing plane or hidden) that share an edge join when their masks are equal. They hold the window ledges and
  frames with their walls (17 / 18 and 22 / 23 / 24, which smart walls drew apart);
- at the yaws 512, 3583, 2560 and 1024 (L1 / R1 turns): every piece is drawn whole or cut whole (no floating
  ledge); a piece the mask cuts is only left out while it is in the way (RPC room_groups in_way); the drawn set
  holds still over 30 frames; the share of the picture in solid black blocks is never above the game's own mask's
  (RPC graphics gameplay_walls_reference at angle 45, the same camera);
- a fine sweep of the camera stick from yaw 3074 down to 3060 (the mask constant): no group's drawing flips back
  and forth, and a piece's drawing changes only with its being in the way;
- the owner's two views at the save point (1088, 0, 1216), 16:9, the game's far camera (its zoom toggle): yaw 2470 at the
  stick's zoom 1 and yaw 2749 zoomed out all the way. Near pieces that hide the play space (the floor within
  gameplay_walls_play_radius of Ashley) but not him are cut: the block right of him at 2470 (group 21's piece),
  both blocks framing the view at 2749 (17's and 19's); the walls beside the room that hide none of it stay (22's
  at 2470, 21's and 22's at 2749); pieces whole; the share of the picture in solid black not above the game's
  own mask's (printed too with gameplay_walls_play_radius 0, the rule before, which kept those blocks);
  faded (gameplay_walls_see_through, what smart migrates to; Vulkan) those pieces are drawn see-through and the
  picture holds no more black than cut;
- zoomed in (the camera stick's zoom) at Ashley's spot (1316, 0, 1780) at yaw 1536: the wall right in front of
  the camera, which the angle keeps, covers the screen's middle (and Ashley); it is cut.
- mounts: the save room's hanging lamp (groups 34 / 71: a piece of its own, mask 7, on a bracket of group 17 it
  touches without an edge) joins group 17's piece (RPC room_groups mount 17, joined) and, at the owner's yaw 2749
  where that piece is cut, is cut with it, and faded with it (see-through); the stone bench by the wall (group 30,
  never cut) hangs on nothing;
- the workshop (zone 42 room 0, Ashley at (448, 0, 800), the far camera): the saws and saw rack on the right-hand
  wall (groups 30 and 31, pieces of their own, mask 241) hang on the never-cut wall 15 / 42 (mount); at yaws 512 and
  1100, the camera behind that wall (it is not drawn), they are gone (anchor_gone), see-through or not, and the
  picture holds no more black than the game's own mask; at yaw 2048, the wall in view, they are drawn; the lantern
  standing on a barrel by them (groups 32 / 33) and the panel standing on the floor (group 57, a piece) hang on
  nothing and stay drawn.

--binary runs another build (e.g. main's: it fails). --out keeps the frames (game imagery: keep it out of git)."""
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
ZONE, ROOM = 48, 4
SPOT, ZOOM_SPOT = (1316, 1048), (1316, 1780)
YAWS = (512, 3583, 2560, 1024)
SAVE_POINT = (1088, 1216)
# The owner's views: (yaw, stick zoom out, pieces cut by group, pieces kept by group).
OWNER_VIEWS = ((2470, False, (21,), (22,)), (2749, True, (17, 19), (21, 22)))
LAMP, LAMP_WALL, BENCH = (34, 71), 17, 30  # zone 48 room 4
WORKSHOP, WORKSHOP_SPOT = (42, 0), (448, 800)
SAWS, SAW_WALL, STANDING = (30, 31), (15, 42), (32, 33, 57)  # zone 42 room 0
SETTINGS = ("ui_menus 0\nwidescreen 0\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 1\ncamera_stick_invert_x 0\n"
            "aa off\nocclusion off\npost_dof 0\ngameplay_walls smart\n")


def default_card():
    path = ROOT / "pc/save/card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/save/card1.mcd"
    return path


def pieces_of(obj_path, groups):
    """The room's pieces from a scene dump: {piece: [groups]} (gameplay_walls.c build_pieces)."""
    def eligible(i):
        f = groups[i]["flags"]
        return not f & (0x1100 | 0x8000 | 0x400) and (f & 255) not in (0, 255) and not groups[i]["black"]
    verts, edges = [], {}
    for line in open(obj_path):
        if line.startswith("v "):
            verts.append(tuple(int(round(float(x))) for x in line.split()[1:4]))
        elif line.startswith("f "):
            head, rest = line.split("#", 1)
            words = rest.split()
            g = int(words[words.index("group") + 1])
            if g >= len(groups) or not eligible(g):
                continue
            idx = [int(x) - 1 for x in head.split()[1:4]]
            for k in range(3):
                e = tuple(sorted((verts[idx[k]], verts[idx[(k + 1) % 3]])))
                edges.setdefault(e, set()).add(g)
    parent = list(range(len(groups)))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x
    for gs in edges.values():
        gs = sorted(gs)
        for a in gs:
            for b in gs:
                if a < b and groups[a]["flags"] & 255 == groups[b]["flags"] & 255:
                    ra, rb = find(a), find(b)
                    if ra != rb:
                        parent[max(ra, rb)] = min(ra, rb)
    out = {}
    for i in range(len(groups)):
        if eligible(i):
            out.setdefault(find(i), []).append(i)
    return out


def black_share(path, k=8):
    """The share of the picture in k x k blocks of black (< 10): the void, a black slab; not dark texels."""
    m = np.asarray(Image.open(path).convert("RGB")).max(axis=2) < 10
    h, w = m.shape[0] - m.shape[0] % k, m.shape[1] - m.shape[1] % k
    return float(m[:h, :w].reshape(h // k, k, w // k, k).all(axis=(1, 3)).mean())


def present(x):
    return x["drawn"] == 1 or x.get("see", 0) != 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep the frames here")
    parser.add_argument("--binary", help="run this build instead (booted, no save states)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "wall_pieces"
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
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0", "ROOD_SCALE": "3",
           "ROOD_SETTINGS": str(settings)}
    if args.binary:
        rood_rpc.BINARY = pathlib.Path(args.binary)
        os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    game = launch_at("save_room", card=str(out / "card.mcd"), fast=True, log=out / "game.log", extra_env=env)

    def yaw():
        return struct.unpack("<I", game.data(YAW, 4))[0] & 0xFFF

    def place(spot):
        game.store_data("vs_actors_actorRecords[0]->instance.position", struct.pack("<3h", spot[0], 0, spot[1]))
        game.run(60)

    def turn_to(target):
        for _ in range(9):
            if abs(((yaw() - target + 2048) & 0xFFF) - 2048) <= 16:
                return True
            game.call("input", buttons=["r1"], vsyncs=4)
            game.run(70)
        return False

    def groups():
        return game.call("room_groups")["groups"]

    def camera():
        c = game.call("scene")["camera"]
        return None if c is None else (tuple(map(tuple, c["rotation"])), tuple(c["translation"]))

    try:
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
        g = game.call("graphics")
        check(g.get("gameplay_walls_angle") == 20 and g.get("gameplay_walls_see_through") == 1,
              f"gameplay_walls smart migrated to the cutaway angle 20 ({g.get('gameplay_walls_angle')}) and fading "
              f"walls (see-through {g.get('gameplay_walls_see_through')})")
        game.call("graphics", gameplay_walls_see_through=False)  # cut: what is in the way, checked by drawn groups
        place(SPOT)

        game.call("scene_dump", path=str(out / "scene.obj"))
        first = groups()
        pieces = pieces_of(out / "scene.obj", first)
        piece_of = {i: p for p, gs in pieces.items() for i in gs}
        joined = [gs for gs in pieces.values() if len(gs) > 1]
        print(f"{len(pieces)} pieces: {sorted(pieces.values())}")
        check(any({17, 18} <= set(gs) for gs in joined) and any({22, 23, 24} <= set(gs) for gs in joined),
              "the window ledges join their walls (17 / 18, 22 / 23 / 24)")

        def whole(gs_now, tag):
            split = [pieces[p] for p in pieces if 0 < sum(present(gs_now[i]) for i in pieces[p]) < len(pieces[p])]
            check(not split, f"{tag}: every piece drawn or cut whole (split: {split})")

        # The four yaws.
        for target in YAWS:
            if not turn_to(target):
                check(False, f"turned to yaw {target} (at {yaw()})")
                continue
            game.run(60)
            y = yaw()
            now = groups()
            whole(now, f"yaw {y}")
            masked = [pieces[p] for p in pieces if not present(now[pieces[p][0]])]
            not_in_way = [gs for gs in masked if not now[gs[0]].get("in_way")]
            check(not not_in_way, f"yaw {y}: only pieces in the way are cut (cut {masked}, not in the way {not_in_way})")
            sets = set()
            for _ in range(30):
                game.run(1)
                sets.add(tuple(present(x) for x in groups()))
            check(len(sets) == 1, f"yaw {y}: the drawn set holds still over 30 frames ({len(sets)} sets)")
            shot = out / f"yaw{y}.png"
            cam = camera()
            game.present_screenshot(shot)
            game.call("graphics", gameplay_walls_reference=True, gameplay_walls_angle=45)  # the game's own mask
            game.run(4)
            ref = out / f"yaw{y}-reference.png"
            game.present_screenshot(ref)
            same_camera = camera() == cam
            game.call("graphics", gameplay_walls_reference=False, gameplay_walls_angle=20)
            game.run(60)
            ours, theirs = black_share(shot), black_share(ref)
            check(same_camera and ours <= theirs + 0.001,
                  f"yaw {y}: black {ours:.4f} of the picture, the game's mask {theirs:.4f} (same camera {same_camera})")

        # The fine sweep: yaw 3074 down to 3060, the mask constant.
        turn_to(3072)
        game.run(30)

        def nudge(x):
            game.call("input", right_stick=[x, 0], vsyncs=1)
            game.run(20)  # the stick's easing settles
        before = yaw()
        nudge(0.3)
        up = 1 if ((yaw() - before + 2048) & 0xFFF) - 2048 > 0 else -1  # which way the stick turns
        for _ in range(30):  # a little past 3074
            if yaw() >= 3075:
                break
            nudge(0.3 * up)
        rows = []
        for _ in range(80):
            now = groups()
            rows.append((yaw(), [present(x) for x in now], {p: now[gs[0]].get("in_way") for p, gs in pieces.items()}))
            if yaw() <= 3058:
                break
            nudge(-0.3 * up)
        yaws = [r[0] for r in rows]
        print(f"sweep: yaws {yaws}")
        check(len(rows) > 5 and max(yaws) >= 3070 and min(yaws) <= 3062, f"the sweep covered 3074..3060 ({len(rows)} steps)")
        flips = {}
        unexplained = []
        for a, b in zip(rows, rows[1:]):
            for i, (was, now_) in enumerate(zip(a[1], b[1])):
                if was != now_:
                    flips[i] = flips.get(i, 0) + 1
                    p = piece_of.get(i)
                    if p is None or not any(r[2][p] != rows[0][2][p] for r in rows):
                        unexplained.append((b[0], i))
        check(all(n <= 1 for n in flips.values()), f"sweep: no group flips back and forth (changes per group {flips})")
        check(not unexplained, f"sweep: drawing changes only with being in the way ({unexplained[:8]})")
        for k, r in enumerate(rows):
            if k and r[1] != rows[k - 1][1]:
                print(f"  yaw {r[0]}: drawn {sum(r[1])}, in the way {sorted(p for p, v in r[2].items() if v)}")

        # The owner's views: near pieces hiding the play space go, walls beside the room stay.
        def stick_to(target):
            for _ in range(200):
                d = ((camera_yaw() - target + 2048) & 0xFFF) - 2048
                if abs(d) <= 3:
                    return True
                m = max(0.2, min(1.0, abs(d) / 200))
                game.call("input", right_stick=[m if d > 0 else -m, 0], vsyncs=2 if abs(d) > 20 else 1)
                game.run(8)
            return False

        def camera_yaw():
            return game.call("camera_stick")["yaw"] & 0xFFF

        place(SAVE_POINT)
        game.call("graphics", view_aspect="16:9")  # the owner's
        spherical = "vs_battle_cameraCurrentSpherical"
        game.store_data(spherical + ".delta.mode", struct.pack("<i", 2))  # the game's far camera
        game.store_data(spherical + ".initialDistance", struct.pack("<i", 0x900))
        game.run(90)
        for target, zoom_out, gone, stay in OWNER_VIEWS:
            ok = stick_to(target)
            if zoom_out:
                game.call("input", right_stick=[0, 1], vsyncs=120)
                game.run(60)
                ok = stick_to(target) and ok
            game.run(60)
            reply = game.call("room_groups")
            now = reply["groups"]
            print("play floor", reply.get("play_cells"), "cells; hidden per piece",
                  {gs[0]: now[gs[0]].get("cells", [0, 0, 0])[2:] for gs in pieces.values()})
            tag = f"owner's view yaw {camera_yaw()} zoom {game.call('camera_stick').get('zoom_applied')}"
            check(ok, f"{tag}: turned to {target}")
            whole(now, tag)
            check(all(not present(now[g]) for g in gone), f"{tag}: the near pieces hiding the play space are cut "
                  f"({[pieces[piece_of[g]] for g in gone if present(now[g])]} drawn)")
            check(all(present(now[g]) for g in stay), f"{tag}: the walls beside the room stay "
                  f"({[pieces[piece_of[g]] for g in stay if not present(now[g])]} cut)")
            shot = out / f"owner{target}.png"
            game.present_screenshot(shot)
            game.call("graphics", gameplay_walls_play_radius=0)  # the landed rule: only what hides him
            game.run(60)
            landed = out / f"owner{target}-play0.png"
            game.present_screenshot(landed)
            game.call("graphics", gameplay_walls_reference=True, gameplay_walls_angle=45)  # the game's own mask
            game.run(30)
            ref = out / f"owner{target}-reference.png"
            game.present_screenshot(ref)
            game.call("graphics", gameplay_walls_reference=False, gameplay_walls_angle=20, gameplay_walls_play_radius=768)
            game.run(60)
            game.call("graphics", gameplay_walls_see_through=True)  # fading instead of cutting
            game.run(60)
            faded = groups()
            fade_shot = out / f"owner{target}-fade.png"
            game.present_screenshot(fade_shot)
            game.call("graphics", gameplay_walls_see_through=False)
            game.run(60)
            check(all(faded[g].get("see") == 1 for g in gone), f"{tag}: faded, the near pieces are drawn see-through")
            if LAMP_WALL in gone:
                check(all(now[g].get("mount") == LAMP_WALL and now[g].get("joined") == 1 for g in LAMP)
                      and all(now[g].get("piece") == now[LAMP_WALL].get("piece") for g in LAMP),
                      f"{tag}: the lamp {LAMP} hangs on group {LAMP_WALL} and joins its piece "
                      f"({[(now[g].get('piece'), now[g].get('mount'), now[g].get('joined')) for g in LAMP]}, "
                      f"wall's piece {now[LAMP_WALL].get('piece')})")
                check(all(not present(now[g]) for g in LAMP), f"{tag}: the lamp is cut with its wall "
                      f"({[g for g in LAMP if present(now[g])]} drawn)")
                check(all(faded[g].get("see") == 1 for g in LAMP), f"{tag}: faded, the lamp fades with its wall "
                      f"({[faded[g].get('see') for g in LAMP]})")
                check(now[BENCH].get("piece", -1) < 0 and present(now[BENCH]),
                      f"{tag}: the stone bench by the wall (group {BENCH}) hangs on nothing and stays")
            ours, before, theirs, fade = black_share(shot), black_share(landed), black_share(ref), black_share(fade_shot)
            check(fade <= ours + 0.001, f"{tag}: fading shows no more black ({fade:.4f}) than cutting ({ours:.4f})")
            print(f"{tag}: black with the play space off (the landed rule) {before:.4f}")
            check(ours <= theirs + 0.001, f"{tag}: black {ours:.4f} of the picture, the game's mask {theirs:.4f}")
        game.store_data(spherical + ".delta.mode", struct.pack("<i", 0))
        game.store_data(spherical + ".initialDistance", struct.pack("<i", 0x600))
        game.call("graphics", view_aspect="4:3")
        game.call("input", right_stick=[0, -1], vsyncs=60)  # back to the stick's zoom 1 or below
        game.run(90)

        # Zoomed in: a wall right in front of the camera over the middle.
        place(ZOOM_SPOT)
        turn_to(1536)
        game.call("input", right_stick=[0, -1], vsyncs=240)
        game.run(60)
        zoom = game.call("camera_stick")
        game.call("graphics", gameplay_walls_near=0)
        game.run(40)
        kept = groups()
        game.present_screenshot(out / "zoom-near0.png")
        game.call("graphics", gameplay_walls_near=600)
        game.run(40)
        cut = groups()
        game.present_screenshot(out / "zoom.png")
        whole(cut, "zoomed in")
        near = [gs for gs in pieces.values() if cut[gs[0]].get("cells", [0, 0])[1] > 100 and not cut[gs[0]].get("candidate")]
        gone = [gs for gs in near if not present(cut[gs[0]])]
        print(f"zoom {zoom.get('zoom_applied')}, distance {zoom.get('distance')}: near the camera over the middle {near}; "
              f"with gameplay_walls_near 0 drawn {[gs for gs in near if present(kept[gs[0]])]} (one hiding him goes anyway)")
        check(zoom.get("zoom_applied", 1) < 0.8, f"zoomed in ({zoom.get('zoom_applied')})")
        check(near and gone == near, f"zoomed in: the wall the angle keeps near the camera over the middle is cut ({near})")

        # The workshop: saws on a never-cut wall go while the camera is behind it.
        game.call("input", right_stick=[0, 1], vsyncs=60)  # back out to the stick's zoom 1
        game.call("room_goto", zone=WORKSHOP[0], room=WORKSHOP[1], enemies=False, scripts=False)
        for _ in range(80):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        s = game.state()
        check((s["zone"], s["room"]) == WORKSHOP, f"warped to the workshop {WORKSHOP}")
        place(WORKSHOP_SPOT)
        game.store_data(spherical + ".delta.mode", struct.pack("<i", 2))  # the game's far camera
        game.store_data(spherical + ".initialDistance", struct.pack("<i", 0x900))
        game.run(90)
        for target, behind in ((512, True), (1100, True), (2048, False)):
            ok = stick_to(target)
            game.run(60)
            now = groups()
            tag = f"workshop yaw {camera_yaw()}"
            check(ok, f"{tag}: turned to {target}")
            check(all(now[g].get("mount") in SAW_WALL and not now[g].get("joined") for g in SAWS),
                  f"{tag}: the saws {SAWS} hang on the never-cut wall {SAW_WALL} "
                  f"({[(now[g].get('mount'), now[g].get('joined')) for g in SAWS]})")
            check(all(now[g].get("mount", -1) < 0 for g in STANDING) and all(present(now[g]) for g in STANDING),
                  f"{tag}: the lantern on its barrel and the panel standing on the floor {STANDING} hang on nothing "
                  f"and stay ({[(now[g].get('mount'), now[g]['drawn']) for g in STANDING]})")
            if behind:
                check(all(now[g].get("anchor_gone") == 1 and not present(now[g]) for g in SAWS),
                      f"{tag}: the camera behind their wall, the saws are gone "
                      f"({[(now[g].get('anchor_gone'), now[g]['drawn'], now[g].get('see')) for g in SAWS]})")
                shot = out / f"workshop{target}.png"
                game.present_screenshot(shot)
                game.call("graphics", gameplay_walls_see_through=True)
                game.run(60)
                faded = groups()
                game.present_screenshot(out / f"workshop{target}-fade.png")
                game.call("graphics", gameplay_walls_see_through=False)
                check(all(not present(faded[g]) for g in SAWS), f"{tag}: see-through too, the saws are gone "
                      f"({[(faded[g]['drawn'], faded[g].get('see')) for g in SAWS]})")
                game.call("graphics", gameplay_walls_reference=True, gameplay_walls_angle=45)  # the game's own mask
                game.run(30)
                ref = out / f"workshop{target}-reference.png"
                game.present_screenshot(ref)
                game.call("graphics", gameplay_walls_reference=False, gameplay_walls_angle=20)
                game.run(60)
                ours, theirs = black_share(shot), black_share(ref)
                check(ours <= theirs + 0.001, f"{tag}: black {ours:.4f} of the picture, the game's mask {theirs:.4f}")
            else:
                check(all(not now[g].get("anchor_gone") and present(now[g]) for g in SAWS),
                      f"{tag}: their wall in view, the saws are drawn "
                      f"({[(now[g].get('anchor_gone'), now[g]['drawn']) for g in SAWS]})")
    finally:
        game.close()

    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
