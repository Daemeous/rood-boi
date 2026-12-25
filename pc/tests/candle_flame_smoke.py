#!/usr/bin/env python3
"""Candle flames on their wicks (room_flames.h; Vulkan).

    python3 pc/tests/candle_flame_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

Continues from a copy of the card (never the card itself; skipped without one), 3840 x 2160, no anti-aliasing, no depth
of field. In the Snowfly Forest's candle shrine (zone 26 room 0, 67 candles) and a sconce corridor (zone 18 room 0, 8
flames), at the stick yaws and zooms below and at 4:3 and 16:9:

- the wicks: the candle tops found in the room's own geometry (the room's OBJ, RPC scene_dump: the topmost vertices
  under each flame group's position, as room_flames.c finds them) are where RPC flames says, for every flame;
- the picture: about each wick's spot on the screen (RPC scene's camera, the one the picture was drawn with), the
  flame's centre (its red-orange body's pixels, weighted) is within WICK_TOLERANCE world units of the wick across the
  view (a flame hidden behind Ashley or a candle is not counted; HEIGHT). Before room_flames.c it was drawn up to a
  candle's width beside;
- RPC flames agrees: each flame's bright centre as drawn, in the render camera's view, is over its wick, from its
  texels;
- a room group swung by writing its angle (as the game's swing effects do) loads nothing again (RPC flames loads, the
  log) and the flames stay on their wicks;
- the bright centres follow the game's pictures (frames copied in turn), each read once a room: 200 vsyncs on nothing
  was read again; rewound and run the same vsyncs, every flame is placed as the first time;
- a candle group the game moves keeps its flames on it, and one hidden and shown again (an event script) gets its
  wicks back: the wicks are searched on what is shown now, not on what was shown when the room loaded;
- a flame over the corner of a wide surface (a floor, a table top, a ledge) has no wick: RPC flames search 24 units over
  such corners in each room finds none (the search before took a lone corner beside a flame for a wick);
- flames with no candle keep the game's place: a lantern's (48/1), a bracket's in a niche (50/17), the bonfires and the
  pyramid brackets of zone 9 room 6; the wall candles of zones 15 to 17 are on their wicks;
- the control: the two bonfires of zone 9 room 6 have no candle under them and keep the game's place; a
  flame kept by hand (RPC flames keep) is drawn at the game's place and clear puts it back; set and save write the
  corrections file (here into --out), and nothing else does.

--out keeps the frames (game imagery: keep it out of git)."""
import argparse
import json
import math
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
from checkpoints import launch_at  # noqa: E402
from rood_rpc import RpcError  # noqa: E402

SETTINGS = "ui_menus 0\nwidescreen 0\naa off\npost_dof 0\n"
ROOMS = [(26, 0, [5, 0, 8, 0]), (18, 0, [10, 0, 15, 0])]
WICK_TOLERANCE = 1.5  # world units across the view (the picture measures to about half a unit; before, 3 to 5)
# (right stick x, y, vsyncs): the room's camera, yawed one way, the other way, zoomed out, zoomed in
MOVES = [(0, 0, 0), (0.5, 0, 20), (-0.5, 0, 40), (0, 1.0, 30), (0, -1.0, 40)]
# A flame's body is a little above its wick (the picture's spot above the quad's foot); a measurement far off that height
# is not the flame (hidden behind Ashley or a candle) and is not counted. The height is the game's in either drawing, so
# this hides no error across.
HEIGHT = (0.0, 10.0)
# A flame's body covers about 20 square units of its window; more red-orange than CLUTTER is something else as well,
# less than FAINT a flame between flickers.
CLUTTER = 40
FAINT = 4
# The HUD's boxes in the picture's 320 x 224 (the hit points and Ashley's figure): not flames.
HUD = [(0, 0, 175, 45), (0, 150, 70, 224)]
ASPECTS = ["4:3", "16:9"]


def default_card():
    path = ROOT / "pc/build/test-card1.mcd"
    if not path.exists():  # a worktree: the main checkout's card
        common = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], cwd=ROOT,
                                capture_output=True, text=True).stdout.strip()
        if common:
            path = pathlib.Path(common).parent / "pc/build/test-card1.mcd"
    return path


def obj_vertices(path):
    return np.array([[float(x) for x in line.split()[1:4]] for line in open(path) if line.startswith("v ")])


def obj_faces(path):
    return [[int(t.split("/")[0]) - 1 for t in line.split("#")[0].split()[1:]] for line in open(path) if line.startswith("f ")]


def surface_corners(vertices, faces, most=4):
    """Corners of wide flat surfaces (a floor, a table top, a ledge: a level polygon 48 units across or more) with
    nothing above them where the wick search looks from 24 units over them: what a flame placed there would find under
    it."""
    out = []
    for face in faces:
        p = vertices[face]
        if np.ptp(p[:, 1]) > 0.5 or max(np.ptp(p[:, 0]), np.ptp(p[:, 2])) < 48:
            continue
        for v in p:
            d = vertices - v
            above = (d[:, 0] ** 2 + d[:, 2] ** 2 <= 64) & (d[:, 1] < -0.5) & (d[:, 1] >= -28)
            if not above.any() and not any(np.abs(np.array(c) - v).max() < 32 for c in out):
                out.append(v.tolist())
            if len(out) == most:
                return out
    return out


def game_place(f):
    """Drawn at the game's place: the bright centre is the picture's offset turned about the group's position, nothing
    more (the offset's length kept; the game's matrix scales by at most a few percent)."""
    if not f["drawn"] or not f["bright"]:
        return False
    return abs(np.linalg.norm(np.array(f["drawn"]) - np.array(f["pivot"])) - np.linalg.norm(f["bright"])) < 1.5


def wicks_from_geometry(vertices, pivots):
    """Each flame's wick from the room's geometry alone: the topmost vertex within 8 units across of its position and at
    most 48 below it, and the vertices at that height there (y is down)."""
    out = {}
    for index, p in pivots.items():
        d = vertices - p
        near = np.unique(vertices[(d[:, 0] ** 2 + d[:, 2] ** 2 <= 64) & (d[:, 1] >= -4) & (d[:, 1] <= 48)], axis=0)
        if not len(near):
            continue
        top = near[:, 1].min()
        out[index] = near[near[:, 1] <= top + 1].mean(axis=0)
    return out


def swing_checks(run, zone, room, out):
    """A room group's angle written every other vsync for a while, as the game's swing effects do (and back): the flames
    are not loaded again (RPC flames loads, the game log's "room flames" lines) and stay on their wicks (RPC flames
    views)."""
    g = run.game
    groups = g.call("room_groups")["groups"]
    moving = max((i for i, x in enumerate(groups) if not x["flags"] & 0x500 and not x["black"]), key=lambda i: groups[i]["polygons"])
    geometry = "vs_battle_roomData.geometrySection[0]"
    at = 4 + moving * 0x40 + 0x14  # (its rotationY: the group record's layout, mpd_geometry_group.zig)
    angle = g.data(geometry, 4, offset=at)
    loads = run.flames()["loads"]
    logged = pathlib.Path(g.log).read_text(errors="replace").count("room flames:")
    worst = 0.0
    for step in range(1, 25):
        g.store_data(geometry, struct.pack("<i", struct.unpack("<i", angle)[0] + step * 40), offset=at)
        g.run(2)
        view = run.views()
        worst = max([worst] + [abs(x) for x in view.values()])
    g.store_data(geometry, angle, offset=at)
    g.run(2)
    r = run.flames()
    found = sum(f["source"] == "found" for f in r["flames"])
    again = pathlib.Path(g.log).read_text(errors="replace").count("room flames:") - logged
    run.check(r["loads"] == loads and again == 0 and found == len(r["flames"]) and worst < 0.05,
              f"{zone}/{room}: group {moving} swung 24 times: loads {loads} -> {r['loads']}, {again} new log lines, "
              f"{found} of {len(r['flames'])} on their wicks, worst {worst:.3f} across")


def candle_group_checks(run, zone, room):
    """A flame's candle group moved by the game (its position words) keeps the flame on it: the wick moves with its
    group (RPC flames wick_group) and the flame is drawn over it. A candle group hidden (flag 0x100) and shown again,
    as an event script does: hidden, its flame has no wick there; shown, the room is searched again and the wick is
    back, whatever was shown when the room loaded."""
    g = run.game
    geometry = "vs_battle_roomData.geometrySection[0]"
    r = run.flames()
    flames = {f["index"]: f for f in r["flames"]}
    cand = [f for f in r["flames"] if f["source"] == "found" and f["wick_group"] not in flames]
    if not cand:
        run.check(False, f"{zone}/{room}: a flame on a candle group of its own")
        return
    f = cand[0]
    k = f["wick_group"]
    shared = [x["index"] for x in r["flames"] if x["wick_group"] == k and x["source"] == "found"]
    at = 4 + k * 0x40 + 4  # (its position x: the group record's layout, mpd_geometry_group.zig)
    x0 = g.data(geometry, 2, offset=at)
    g.store_data(geometry, struct.pack("<h", struct.unpack("<h", x0)[0] + 40), offset=at)
    g.run(2)
    moved = {x["index"]: x for x in run.flames()["flames"]}
    view = run.views()
    g.store_data(geometry, x0, offset=at)
    g.run(2)
    dx = [round(moved[i]["wick"][0] - flames[i]["wick"][0], 3) for i in shared]
    run.check(all(abs(d - 40) < 0.01 for d in dx) and all(abs(view[i]) < 0.05 for i in shared if i in view),
              f"{zone}/{room}: candle group {k} moved 40 across: its {len(shared)} wicks moved {sorted(set(dx))}, "
              f"its flames in view drawn on them ({[round(view[i], 3) for i in shared if i in view]})")
    flags = g.data(geometry, 4, offset=4 + k * 0x40)
    loads = run.flames()["loads"]
    g.store_data(geometry, struct.pack("<I", struct.unpack("<I", flags)[0] | 0x100), offset=4 + k * 0x40)
    g.run(2)
    hidden = {x["index"]: x for x in run.flames()["flames"]}
    g.store_data(geometry, flags, offset=4 + k * 0x40)
    g.run(2)
    shown = run.flames()
    back = {x["index"]: x for x in shown["flames"]}
    run.check(all(hidden[i]["wick_group"] != k for i in shared)
              and all(back[i]["source"] == "found" and back[i]["wick"] == flames[i]["wick"] for i in shared)
              and shown["loads"] == loads + 2,
              f"{zone}/{room}: candle group {k} hidden and shown: hidden, its flames off it "
              f"({[hidden[i]['source'] for i in shared]}); shown, on their wicks again (loads {loads} -> {shown['loads']})")


def measure(path, cam, flames):
    """Each wick on the screen against its flame's centre in the picture: (index, offset across in world units at the
    wick, the flame's height above it). Left out: flames too far to tell a unit, partly off the screen or under the HUD,
    near another flame, hidden, or with something else red-orange (the floor's sigil, a lit edge) crossing the window."""
    R, T, h = cam["rotation"], cam["translation"], cam["h"]
    ofy = cam["offset"][1]
    a = np.asarray(Image.open(path).convert("RGB")).astype(np.float32) / 255
    H, W, _ = a.shape
    sy, sx = H / 224, H * 4 / 3 / 320  # the picture's 320 x 224 at the window's height, centred (16:9 widens the view)
    across = math.sqrt(sum(x * x for x in R[0]))
    # The flame's body: bright red-orange (green under 0.55 of red); the candles' wax is yellow (green about 0.7 of
    # red), the lit stone dim.
    red = a[..., 0]
    flame = (red > 0.45) & (a[..., 1] < 0.55 * red)
    spots = []
    for f in flames:
        w = f["wick"]
        v = [sum(R[i][j] * w[j] for j in range(3)) + T[i] for i in range(3)]
        if v[2] < 64:
            continue
        unit = h * across / v[2] * sx  # pixels per world unit across, at the wick
        px, py = W / 2 + (h * v[0] / v[2]) * sx, (ofy + h * v[1] / v[2]) * sy
        box = (int(px - 6 * unit), int(py - 12 * unit * sy / sx), int(px + 6 * unit) + 1, int(py - 0.5 * unit * sy / sx) + 1)
        spots.append((f["index"], unit, px, py, box))
    rows = []
    for index, unit, px, py, (x0, y0, x1, y1) in spots:
        if unit < 3:
            continue  # too far to tell a unit
        if x0 < 0 or y0 < 0 or x1 > W or y1 > H:
            continue  # (part of it off the screen)
        if any(x0 < W / 2 + (hx1 - 160) * sx and y0 < hy1 * sy and x1 > W / 2 + (hx0 - 160) * sx and y1 > hy0 * sy
               for hx0, hy0, hx1, hy1 in HUD):
            continue  # under the HUD
        if any(i != index and x0 - 6 * u <= qx <= x1 + 6 * u and y0 - 2 * u <= qy <= y1 + 14 * u
               for i, u, qx, qy, _ in spots):
            continue  # another flame beside or in front of it
        win, mask = red[y0:y1, x0:x1], flame[y0:y1, x0:x1]
        if mask.sum() < 4:
            continue  # hidden
        if mask[:, :2].any() or mask[:, -2:].any() or mask[:2, :].any():
            continue  # something else red-orange crosses the window (a flame stays inside it)
        area = mask.sum() / (unit * unit * sy / sx)
        if area < FAINT:
            continue  # the flame between flickers, too faint to place
        if area > CLUTTER:
            continue  # more red-orange than a flame (a line of the floor's sigil through it)
        weight = np.where(mask, win * win, 0)
        ys, xs = np.mgrid[y0:y1, x0:x1]
        cx = (weight * (xs + 0.5)).sum() / weight.sum()
        cy = (weight * (ys + 0.5)).sum() / weight.sum()
        rows.append((index, (cx - px) / unit, (py - cy) / (unit * sy / sx)))
    return rows


class Run:
    def __init__(self, card, out):
        self.out = out
        shutil.copyfile(card, out / "card.mcd")
        settings = out / "settings.cfg"
        settings.write_text(SETTINGS)
        env = {"ROOD_WINDOW": "3840x2160", "ROOD_GI": "0", "ROOD_SETTINGS": str(settings),
               "ROOD_FLAME_ANCHORS": str(out / "flame_anchors.txt")}
        self.game = launch_at("save_room", card=str(out / "card.mcd"), fast=True, log=out / "game.log", extra_env=env)
        self.fails = []

    def check(self, ok, text):
        print(("ok   " if ok else "FAIL ") + text, flush=True)
        if not ok:
            self.fails.append(text)

    def goto(self, zone, room, cell):
        g = self.game
        g.pause(False)
        g.call("room_goto", zone=zone, room=room, enemies=False, scripts=False, **({"cell": cell} if cell else {}))
        for _ in range(120):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(300)  # (the flames' pictures are read once the room has settled: room_flames.c)
        g.pause(True)

    def picture(self, name, flames, takes=5):
        """The pictures of `takes` frames a few game frames apart (the flames flicker; the camera holds still) and the
        camera they were drawn with (kept in --out), measured (measure): each flame's median over the frames it was
        measured in."""
        seen = {}
        for take in range(takes):
            if take:
                self.game.pause(False)
                self.game.run(7)
                self.game.pause(True)
            path = self.out / f"{name}-{take}.png"
            self.game.present_screenshot(str(path))
            cam = self.game.call("scene")["camera"]
            (self.out / f"{name}-{take}.json").write_text(json.dumps(cam))
            for index, dx, up in measure(path, cam, flames):
                seen.setdefault(index, []).append((dx, up))
        return [(index, float(np.median([dx for dx, _ in m])), float(np.median([up for _, up in m])))
                for index, m in sorted(seen.items())]

    def flames(self, **params):
        """RPC flames, or None (a build without it: the checks of the picture still run)."""
        try:
            return self.game.call("flames", **params)
        except RpcError as e:
            self.check(False, f"RPC flames: {e}")
            return None

    def views(self):
        """RPC flames: each flame's drawn bright centre against its wick on the screen, across (world units at the wick)."""
        r = self.flames()
        if r is None:
            return {}
        R = r["camera"]["rotation"]
        across = math.sqrt(sum(x * x for x in R[0]))
        # (on the screen: the drawn centre's direction against the wick's, in world units at the wick)
        return {f["index"]: (f["view_drawn"][0] / f["view_drawn"][2] - f["view_wick"][0] / f["view_wick"][2]) * f["view_wick"][2] / across
                for f in r["flames"] if f["view_drawn"] and f["view_wick"]}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path, default=default_card())
    parser.add_argument("--out", type=pathlib.Path)
    args = parser.parse_args()
    if not args.card.exists():
        print(f"skip: no card at {args.card}")
        return 0
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan":
        print("skip: Vulkan only")
        return 0
    out = args.out or pathlib.Path(tempfile.mkdtemp(prefix="candle_flame_"))
    out.mkdir(parents=True, exist_ok=True)
    run = Run(args.card, out)
    g = run.game
    try:
        for zone, room, cell in ROOMS:
            run.goto(zone, room, cell)
            # The flames and their wicks from the room's data and geometry alone.
            groups = g.call("room_groups")["groups"]
            pivots = {i: np.array(x["position"], dtype=float) for i, x in enumerate(groups) if x["flags"] & 0x400 and not x["flags"] & 0x100}
            obj = out / f"room{zone}_{room}.obj"
            g.call("scene_dump", path=str(obj))
            geometry = wicks_from_geometry(obj_vertices(obj), pivots)
            wicks = [{"index": i, "wick": list(geometry[i])} for i in sorted(geometry)]
            run.check(len(pivots) > 0 and len(geometry) == len(pivots),
                      f"{zone}/{room}: {len(pivots)} flame groups, {len(geometry)} with a candle under them")
            r = run.flames()
            if r is not None:
                listed = {f["index"]: f for f in r["flames"]}
                wrong = [i for i in pivots if i not in listed or (i in geometry) != (listed[i]["wick"] is not None)
                         or (i in geometry and np.abs(np.array(listed[i]["wick"]) - geometry[i]).max() > 0.5)]
                run.check(r["zone"] == zone and r["room"] == room and not wrong,
                          f"{zone}/{room}: RPC flames lists {len(listed)}, each wick the top of the geometry under its flame"
                          + (f"; wrong: {wrong}" if wrong else ""))
            measured = 0
            for aspect in ASPECTS:
                before = measured
                g.call("graphics", view_aspect=aspect)
                for k, (stick_x, stick_y, vsyncs) in enumerate(MOVES):
                    if vsyncs:
                        g.pause(False)
                        g.call("input", right_stick=[stick_x, stick_y], vsyncs=vsyncs)
                        g.run(vsyncs + 40)
                        g.pause(True)
                    else:
                        g.run(8)
                    name = f"z{zone}r{room}-{aspect.replace(':', 'x')}-{k}"
                    rows = run.picture(name, wicks)
                    unclear = [i for i, dx, up in rows if not HEIGHT[0] <= up <= HEIGHT[1]]
                    rows = [row for row in rows if row[0] not in unclear]
                    measured += len(rows)
                    off = [(i, round(dx, 2)) for i, dx, up in rows if abs(dx) > WICK_TOLERANCE]
                    run.check(not off,
                              f"{name}: {len(rows)} flames measured ({len(unclear)} hidden), bright centre within {WICK_TOLERANCE} unit "
                              f"across of the wick (worst {max((abs(dx) for _, dx, _ in rows), default=0):.2f})"
                              + (f"; beside: {off}" if off else ""))
                    view = run.views()
                    if view:
                        worst = max(abs(x) for x in view.values())
                        run.check(worst < 0.05, f"{name}: RPC flames, the drawn centre over the wick across the view (worst {worst:.3f})")
                run.check(measured - before >= 2, f"{zone}/{room} at {aspect}: {measured - before} flame pictures measured")
            if r is None:
                continue
            # The bright centres are read from the flames' texels (the texture provider), not the pictures' middles.
            now = run.flames()
            sources = sorted({f["bright_from"] for f in now["flames"]}) if now else None
            run.check(sources == ["texels"], f"{zone}/{room}: every flame's bright centre is from its texels ({sources})")
            # A swinging part of the room (as vs_field_updateRoomRotationEffect turns a chest lid: its group's angle
            # written every frame) loads nothing again: the flames stay on their wicks through it.
            swing_checks(run, zone, room, out)
            # A flame over the corner of a wide surface (a floor, a table top, a ledge) has no wick there: the search at a
            # position 24 units over such a corner finds none; at each flame's own position it finds that flame's wick.
            corners = surface_corners(obj_vertices(obj), obj_faces(obj))
            wicked = [c for c in corners if g.call("flames", action="search", at=[c[0], c[1] - 24, c[2]])["wick"] is not None]
            run.check(len(corners) >= 2 and not wicked,
                      f"{zone}/{room}: over {len(corners)} corners of wide surfaces no wick" + (f"; found at {wicked}" if wicked else ""))
            r = run.flames()
            same = [f["index"] for f in r["flames"] if f["source"] == "found"
                    and g.call("flames", action="search", at=f["pivot"])["wick"] == [round(x, 3) for x in f["wick"]]]
            run.check(len(same) == sum(f["source"] == "found" for f in r["flames"]),
                      f"{zone}/{room}: the search at each flame's position finds its wick ({len(same)})")
            # The placement is the game's, not the time's: each flame's bright centre follows the picture the game put
            # in the texture memory (its frames copied in turn), each frame read once a room; a rewind and the same
            # vsyncs again place every flame as the first time.
            placed = lambda r: {f["index"]: (f["source"], f["bright_from"], [round(x, 3) for x in f["bright"] or []],
                                             [round(x, 2) for x in f["drawn"] or []]) for f in r["flames"]}
            g.pause(True)
            g.mark()
            before = run.flames()
            g.run(200)
            first = run.flames()
            run.check(first["reads"] == before["reads"],
                      f"{zone}/{room}: 200 vsyncs on, no picture read again (its frames were read once: {before['reads']} -> "
                      f"{first['reads']})")
            g.rewind()
            g.run(200)
            again = run.flames()
            moved = [i for i, p in placed(again).items() if placed(first).get(i) != p]
            run.check(not moved and again["reads"] > first["reads"],
                      f"{zone}/{room}: rewound and run the same 200 vsyncs, every flame placed as the first time"
                      + (f"; moved: {moved}" if moved else "") + f" (the pictures read again: {again['reads'] - first['reads']})")
            # A flame kept by hand (RPC flames keep) is drawn where the game puts it, and clear puts it back on its wick.
            index = min(geometry)
            run.flames(action="keep", index=index)
            g.run(4)
            k = next(f for f in run.flames()["flames"] if f["index"] == index)
            run.check(k["source"] == "keep" and k["wick"] is None and game_place(k),
                      f"{zone}/{room}: flame {index} kept is drawn at the game's place ({k['drawn']}, position {k['pivot']})")
            run.flames(action="clear", index=index)
            g.run(4)
            k = next(f for f in run.flames()["flames"] if f["index"] == index)
            run.check(k["source"] == "found" and abs(run.views().get(index, 9)) < 0.05,
                      f"{zone}/{room}: flame {index} cleared is on its wick again")
            run.check(not (out / "flame_anchors.txt").exists(), "nothing written without save")
            # (last: showing a group again searches the room again, and its pictures are read again)
            candle_group_checks(run, zone, room)
        # A flame inside a lantern (zone 48 room 1, group 9: the lantern's own faces above it on every side, its bottom
        # tip 35 units below) and one on a bracket's tip in a niche (zone 50 room 17, group 7) keep the game's place; the
        # wall candles of zones 15 to 17 (on holders whose arm and backplate rise beside them) are on their wicks.
        for zone, room, index, want in ((48, 1, 9, "none"), (50, 17, 7, "none"), (15, 5, 0, "found"), (17, 0, 8, "found")):
            run.goto(zone, room, None)
            g.run(4)
            r = run.flames()
            f = next((x for x in (r or {}).get("flames", []) if x["index"] == index), None)
            ok = f is not None and f["source"] == want and (want == "found" or game_place(f))
            run.check(ok, f"{zone}/{room}: flame {index} " + ("keeps the game's place" if want == "none" else "is on its wick")
                      + f" ({f and f['source']}, drawn {f and f['drawn']}, position {f and f['pivot']})")
        # The controls: flames with no candle under them keep the game's place. Zone 9 room 6: two bonfires (groups 11
        # and 12) and two flames on pyramid brackets (5 and 10: the bracket's tip is no wick, its sides spread 10 units
        # out 12 below it, a candle stays narrow); its six candles are on their wicks.
        run.goto(9, 6, None)
        g.run(4)
        r = run.flames()
        if r is not None:
            by = {f["index"]: f for f in r["flames"]}
            kept = [by.get(i) for i in (11, 12, 5, 10)]
            run.check(all(f and f["source"] == "none" and game_place(f) for f in kept),
                      "9/6: the bonfires and the bracket flames keep the game's place: "
                      + str([(f["index"], f["source"], f["drawn"], f["pivot"]) for f in kept if f]))
            run.check(sum(f["source"] == "found" for f in r["flames"]) == len(r["flames"]) - 4,
                      f"9/6: the other {len(r['flames']) - 4} flames are on their wicks")
            index = r["flames"][0]["index"]
            r = run.flames(action="set", index=index, wick=[1.0, 2.0, 3.0])
            f = next(f for f in r["flames"] if f["index"] == index)
            run.check(f["source"] == "override" and f["wick"] == [1.0, 2.0, 3.0], f"set: source {f['source']}, wick {f['wick']}")
            run.flames(action="save")
            run.check(f"9 6 {index} wick 1 2 3" in (out / "flame_anchors.txt").read_text(), "save writes the correction")
            run.flames(action="clear", index=index)
            run.flames(action="save")
            run.check(f"9 6 {index} " not in (out / "flame_anchors.txt").read_text(), "clear and save removes it")
    finally:
        g.close()
    print(f"frames in {out}")
    if run.fails:
        print(f"FAIL: {len(run.fails)} checks")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
