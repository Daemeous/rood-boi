#!/usr/bin/env python3
"""Classic menu pieces hold the screen edge they hold in 4:3 at 16:9 (setting menu_edges: pc/src/menu_edges.h, widescreen.h
PC_MENU_EDGE, rood.classic's anchors "edge_left" / "edge_right" / "edges").

    python3 pc/tests/menu_edges_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

From a copy of the card, in the save room, ui_menus 0 (the game's own screens), 1600x900, true widescreen (graphics widescreen + aspect 16:9):
  - the COMMAND menu: a row's label keeps its 4:3 distance to the view's RIGHT edge (within 2 game pixels, 4:3 measured at 960x720);
    menu_edges 0 does not (the old layout: the label is more than 8 game pixels further in)
  - the Items menu's information box: its label (INFORMATION) keeps its 4:3 distance to the LEFT edge likewise
  - the Items menu's tab arrows (a coloured arrow at the screen's left) likewise
  - 4:3: menu_edges 0 and 1 draw the same pictures (pixel for pixel)
  - our Options pages (Graphics): a row's value keeps its distance to its label with menu_edges 1 and 0, the plugin on and off
  - the plugin off (the game's own drawing: ROOD_PLUGINS empty) places the rows and the information box as the plugin does
Distances are the first / last ink column of a band of rows, in game pixels (320 across the 4:3 screen).
--out keeps the screenshots (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from options_classic_smoke import OPTION_COMMAND, VANILLA_ROWS  # noqa: E402
from menu_nav import ABILITIES_COMMAND, top_command  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


ASPECT, ASPECT_RATIO = "16:9", 16 / 9  # --aspect: the wide picture's shape (the window is 900 high and as wide)


def launch(out, name, wide, card, plugins=True):
    d = out / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    c = d / "card1.mcd"
    shutil.copyfile(card, c)
    env = {"ROOD_WINDOW": f"{round(900 * ASPECT_RATIO)}x900" if wide else "960x720", "ROOD_LIGHTS": str(d / "lights"), "ROOD_GI": "0"}
    if not plugins:
        (d / "plugins").mkdir()
        env.update(ROOD_PLUGINS=str(d / "plugins"), ROOD_PLUGIN_DATA=str(d / "data"), ROOD_PLUGINS_SHIPPED=str(d / "none"))
    os.environ.pop("ROOD_SETTINGS", None)
    g = launch_at("save_room", card=c, fast=True, log=d / "game.log", extra_env=env)
    g.call("ui_menu", modern=False)
    if wide:
        g.call("settings", apply="aspect 16:9")
        g.call("graphics", view_aspect=ASPECT)
    g.call("settings", apply="ui_text font")
    g.store("vs_main_settings.cursorMemory", 0)
    g.run(20)
    return g


def shot(g, path):
    return np.asarray(Image.open(g.present_screenshot(str(path))).convert("RGB")).astype(int)


def gp(image):
    """Game pixels per view pixel (the 4:3 screen: 320 x 240; 16:9: the view is 4/3 wider)."""
    h = image.shape[0]
    return 240.0 / h


def ink(image, y0, y1, x_from, x_to, bright=200):
    """First and last ink column (game pixels from the view's left edge) of the bright pixels of rows y0..y1 (game pixels) within
    the view fractions x_from..x_to."""
    s = gp(image)
    rows = image[int(y0 / s):int(y1 / s)]
    w = rows.shape[1]
    cols = np.nonzero((rows.min(axis=2) > bright).any(axis=0))[0]
    cols = cols[(cols >= w * x_from) & (cols < w * x_to)]
    if not len(cols):
        return None
    return cols.min() * s, cols.max() * s, w * s


def distances(image, band, x_from, x_to):
    first, last, width = ink(image, *band, x_from, x_to)
    return first, width - last


def session(out, name, wide, card, plugins=True):
    """The COMMAND menu's picture and the Items menu's (information box), with menu_edges 1 and 0."""
    g = launch(out, name, wide, card, plugins)
    pics = {}
    try:
        g.press("triangle", vsyncs=3, settle=10)
        g.run(40)
        for edges in (1, 0):
            g.call("settings", apply=f"menu_edges {edges}")
            g.run(8)
            pics["command", edges] = shot(g, out / name / f"command_{edges}.png")
        top_command(g, 3)
        g.press("circle", vsyncs=3, settle=10)
        g.run(40)
        for edges in (1, 0):
            g.call("settings", apply=f"menu_edges {edges}")
            g.run(8)
            pics["items", edges] = shot(g, out / name / f"items_{edges}.png")
    finally:
        g.close()
    return pics


def nextline(out, name, wide, card):
    """The Abilities menu (MENU2.PRG): its NEXT / points line, with menu_edges 1 and 0."""
    g = launch(out, name, wide, card)
    pics = {}
    try:
        g.press("triangle", vsyncs=3, settle=10)
        g.run(40)
        top_command(g, ABILITIES_COMMAND)
        g.press("circle", vsyncs=3, settle=10)
        g.run(60)
        for edges in (1, 0):
            g.call("settings", apply=f"menu_edges {edges}")
            g.run(8)
            pics[edges] = shot(g, out / name / f"next_{edges}.png")
    finally:
        g.close()
    return pics


def fixed(out, name, edges, card):
    """4:3 with menu_edges set before the menu opens (a second process: the hand and the figure animate, so one process's two
    pictures differ; two processes of the same inputs do not)."""
    g = launch(out, name, False, card)
    pics = {}
    try:
        g.call("settings", apply=f"menu_edges {edges}")
        g.press("triangle", vsyncs=3, settle=10)
        g.run(40)
        pics["command"] = shot(g, out / name / "command.png")
        top_command(g, 3)
        g.press("circle", vsyncs=3, settle=10)
        g.run(40)
        pics["items"] = shot(g, out / name / "items.png")
    finally:
        g.close()
    return pics


def slide(out, card):
    """16:9, menu_edges 1: the COMMAND menu's rows (Triangle in the field) come in from the view's real right edge (the first light of its rows is
    right of the 4:3 screen's edge), moves left only and comes to rest without a jump (its last step is not larger than the one before
    it), and the hand that follows it sits beside the rows once they rest."""
    g = launch(out, "slide", True, card)
    try:
        g.call("settings", apply="menu_edges 1")
        g.call("input", buttons=["triangle"], vsyncs=3)
        xs = []
        for i in range(30):
            g.run(1)
            image = shot(g, out / "slide" / f"f{i:02d}.png")
            s = gp(image)
            band = image[int(20 / s):int(28 / s)]
            blue = (band[..., 2] > band[..., 0] + 25) & (band[..., 2] > 70)
            lit = np.nonzero(blue.any(axis=0))[0]
            lit = lit[lit > image.shape[1] * 0.45]
            xs.append(lit.min() * s if len(lit) else None)
        g.run(40)
        rest = shot(g, out / "slide" / "rest.png")
    finally:
        g.close()
    seen = [x for x in xs if x is not None]
    width = rest.shape[1] * gp(rest)
    check(len(seen) >= 8, f"slide: the rows are seen sliding for {len(seen)} frames")
    check(seen and seen[0] > width - 60, f"slide: the first light of the rows is at {seen[0] if seen else None} of {width:.0f} game px (the view's right edge)")
    check(all(a >= b - 0.5 for a, b in zip(seen, seen[1:])), "slide: moving left only")
    steps = [a - b for a, b in zip(seen, seen[1:]) if a - b > 0.5]
    check(len(steps) >= 3 and steps[-1] <= max(steps[:-1] or [0]) + 0.5 and max(steps) <= 70,
          f"slide: no jump, the steps ease out {[round(t) for t in steps]}")
    s = gp(rest)
    band = rest[int(20 / s):int(28 / s)]
    blue = (band[..., 2] > band[..., 0] + 25) & (band[..., 2] > 70)
    lit = np.nonzero(blue.any(axis=0))[0]
    lit = lit[lit > rest.shape[1] * 0.45]
    rest_x = lit.min() * s if len(lit) else None
    check(rest_x is not None and abs(rest_x - seen[-1]) <= 8, f"slide: the last frame is at rest ({seen[-1] if seen else None} -> {rest_x})")
    hand = rest[int(16 / s):int(40 / s)]
    yellow = np.nonzero(((hand[..., 0] > 200) & (hand[..., 1] > 140) & (hand[..., 2] < 110)).any(axis=0))[0]
    yellow = yellow[yellow > rest.shape[1] * 0.45]
    check(len(yellow) > 0 and rest_x is not None and abs(yellow.max() * s - rest_x) <= 14,
          f"slide: the hand rests beside the rows ({yellow.max() * s if len(yellow) else None} of the rows at {rest_x})")


def options(out, name, card, plugins):
    """16:9, our Graphics page: per row the game pixels from the label's first light to the value's (yellow), menu_edges 1 and 0."""
    g = launch(out, name, True, card, plugins)
    gaps = {}

    def wait(screen):
        for _ in range(400):
            o = g.call("options")["classic"]
            if o["screen"] == screen and o["ready"]:
                return o
            g.run(1)
        raise AssertionError(f"options screen {screen}")
    try:
        g.press("triangle", vsyncs=3, settle=30)
        top_command(g, OPTION_COMMAND)
        g.press("circle", vsyncs=2, settle=40)
        index = VANILLA_ROWS + wait("list")["entries"].index("rood.options/graphics")
        for _ in range(40):
            if wait("list")["list_focus"] == index:
                break
            g.press("down", vsyncs=2, settle=4)
        g.press("circle", vsyncs=2, settle=40)
        wait("page")
        g.run(20)
        for edges in (1, 0):
            g.call("settings", apply=f"menu_edges {edges}")
            g.run(8)
            image = shot(g, out / name / f"graphics_{edges}.png")
            s = gp(image)
            for row in range(1, 7):  # (not the focused one: the hand is yellow)
                band = image[int((58 + 17 * row) / s):int((68 + 17 * row) / s)]
                half = band.shape[1] * 0.25
                white = np.nonzero((band.min(axis=2) > 170).any(axis=0))[0]
                yellow = np.nonzero(((band[..., 0] > 180) & (band[..., 1] > 170) & (band[..., 2] < 110)).any(axis=0))[0]
                white, yellow = white[white > half], yellow[yellow > half]
                gaps[edges, row] = (yellow[0] - white[0]) * s if len(white) and len(yellow) else None
    finally:
        g.close()
    return gaps


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out")
    parser.add_argument("--aspect", default="16:9")
    args = parser.parse_args()
    global ASPECT, ASPECT_RATIO
    ASPECT = args.aspect
    ASPECT_RATIO = float(ASPECT.split(":")[0]) / float(ASPECT.split(":")[1])
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "menu_edges"
    out.mkdir(parents=True, exist_ok=True)
    narrow = session(out, "n43", False, args.card)
    wide = session(out, "w169", True, args.card)
    plain = session(out, "w169_game", True, args.card, plugins=False)

    # the COMMAND menu's rows: the label's distance to the right edge (rows y 18..30 of 240, the right 60% of the view)
    band, right = (19, 29), (0.45, 1.0)
    d43 = distances(narrow["command", 1], band, 0.45, 1.0)[1]
    for tag, pics in (("plugin", wide), ("game's own", plain)):
        d_on = distances(pics["command", 1], band, 0.45, 1.0)[1]
        d_off = distances(pics["command", 0], band, 0.45, 1.0)[1]
        check(abs(d_on - d43) <= 2, f"{tag}: COMMAND label holds the right edge: {d_on:.1f} game px (4:3 {d43:.1f})")
        check(abs(d_off - d43) > 8, f"{tag}: menu_edges 0 is the old layout: {d_off:.1f} game px from the right edge")
    # the information box's label: the distance to the left edge (rows y 190..204)
    band = (190, 204)
    l43 = distances(narrow["items", 1], band, 0.0, 0.5)[0]
    for tag, pics in (("plugin", wide), ("game's own", plain)):
        l_on = distances(pics["items", 1], band, 0.0, 0.5)[0]
        l_off = distances(pics["items", 0], band, 0.0, 0.5)[0]
        check(abs(l_on - l43) <= 2, f"{tag}: the information label holds the left edge: {l_on:.1f} game px (4:3 {l43:.1f})")
        check(l_off - l43 > 8, f"{tag}: menu_edges 0: the label is {l_off:.1f} game px in (the old layout)")
    # the tab arrows: the coloured arrow at the screen's left (row y 8..26)
    def arrow(image):
        s = gp(image)
        rows = image[int(8 / s):int(26 / s)]
        w = rows.shape[1]
        sat = rows.max(axis=2) - rows.min(axis=2) > 90
        cols = np.nonzero(sat.any(axis=0))[0]
        cols = cols[cols < w * 0.3]
        return cols.min() * s if len(cols) else None
    a43 = arrow(narrow["items", 1])
    for tag, pics in (("plugin", wide), ("game's own", plain)):
        a_on, a_off = arrow(pics["items", 1]), arrow(pics["items", 0])
        check(a_on is not None and a43 is not None and abs(a_on - a43) <= 2,
              f"{tag}: the tab arrow holds the left edge: {a_on} game px (4:3 {a43})")
        check(a_off is not None and a_off - a43 > 8, f"{tag}: menu_edges 0: the arrow is {a_off} game px in")
    # 4:3: the setting changes nothing
    on, off = fixed(out, "n43_on", 1, args.card), fixed(out, "n43_off", 0, args.card)
    for key in ("command", "items"):
        check(np.array_equal(on[key], off[key]), f"4:3: {key} identical with menu_edges 0 and 1")
    for tag, plugins in (("plugin", True), ("game's own", False)):
        gaps = options(out, f"options_{'plugin' if plugins else 'game'}", args.card, plugins)
        rows = [r for r in range(1, 7) if gaps[1, r] is not None and gaps[0, r] is not None]
        check(len(rows) >= 4 and all(abs(gaps[1, r] - gaps[0, r]) <= 3 for r in rows),
              f"{tag}: Options > Graphics: the values stay beside their labels ({[(round(gaps[1, r]), round(gaps[0, r])) for r in rows]})")
    # the NEXT / points line below the Abilities rows: the ink's last column keeps its 4:3 distance to the right edge
    n43, n169 = nextline(out, "next43", False, args.card), nextline(out, "next169", True, args.card)
    band = (64, 82)
    r43 = distances(n43[1], band, 0.45, 1.0)
    r_on, r_off = distances(n169[1], band, 0.45, 1.0), distances(n169[0], band, 0.45, 1.0)
    check(abs(r_on[1] - r43[1]) <= 2, f"NEXT line holds the right edge: {r_on[1]:.1f} game px (4:3 {r43[1]:.1f})")
    check(abs(r_off[1] - r43[1]) > 8, f"NEXT line, menu_edges 0: the old layout, {r_off[1]:.1f} game px from the right edge")
    slide(out, args.card)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: menu_edges")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
