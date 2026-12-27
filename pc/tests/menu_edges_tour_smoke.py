#!/usr/bin/env python3
"""Every classic menu holds its screen edges at any aspect: a tour of the screens at 16:9 and 21:9 against 4:3.

    python3 pc/tests/menu_edges_tour_smoke.py [--card pc/build/test-saves] [--out DIR] [--only a,b] [--aspects 16:9,21:9]

From a copy of the card, ui_menus 0 (the game's own screens, the classic look), the window 720 high at 4:3, 16:9 and 21:9 (a game pixel is
three window pixels in every shape: the pictures compare directly). Each screen of the tour opens to rest and is presented in the three
shapes; the 4:3 picture is the reference. A piece of a classic menu holds the screen edge it holds in 4:3 (pc/src/menu_edges.h), so
its ink keeps its distance to that edge: the LEFT strip of the wide picture (the first 150 game pixels from the view's left edge) is the
4:3 picture's, the RIGHT strip (the last 150) the 4:3 picture's own right strip. Per band of 8 game pixels' rows and per strip, the
bright ink of the 4:3 picture (text, counts, the hand, arrows and icons) must be found at the same place in the wide picture within
2 game pixels (RECALL of it, at least MIN_RECALL; the wide picture may have more: a bar that reaches further). A row whose text or
count sat further from its edge in the wide picture than in 4:3, a hand or an icon that stayed centre-compressed, fails with its band, its
strip and how far it moved.

The screens: the COMMAND menu, Items (a category with a long list, Misc; the Manage page's Equip and its weapon's list with the compare
panel), Status (the status page, its equipment list), Abilities, Data (the rows, the list of saves), the container (Storage), the loot
menu, the workshop's Setup, the quick item list (L2 + Up), the Option pages (the list, a page) and the title's Continue (its load screen).
The pieces that are the game's own by design (a file's panel and its picture, which span the screen; the 3D figure) are excluded per screen
(EXCLUDE: bands of game rows and the strip they are in).
The measure is the picture, the one thing every drawing path (the game's and the classic look's) ends up in.
--out keeps the screenshots (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import classic_parity as cp  # noqa: E402
from menu_nav import ABILITIES_COMMAND, top_command  # noqa: E402

failures = []
GAP = 24  # game pixels between the letters of one piece
AMBIGUOUS = 80  # game pixels: a piece this near to centred may hold either edge (a label belongs to the rows beside it)
INFO_ROW = 196  # game row: from here down, the information box
INFO_START = 80  # game column: its lines start left of this
CENTRE = 24  # game pixels: pieces this near to centred are the game's (menu_edges.h)
BAND = 8  # game pixels
TOLERANCE = 2  # game pixels
MIN_RECALL = 0.6  # (the icons and gauges animate)
MIN_INK = 120  # window pixels (at 3 per game pixel: a band with less ink of the 4:3 picture is not a piece)
HEIGHT = 720


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def launch(out, name, aspect, card, checkpoint="save_room"):
    d = out / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    c = d / "card1.mcd"
    save_copy(card, c)
    wide = aspect.split("@")[-1]  # "2.0@21:9": a 21:9 window whose picture is held to view_aspect_max 2.0 (bars at the sides)
    a, b = map(int, wide.split(":"))
    env = {"ROOD_WINDOW": f"{round(HEIGHT * a / b)}x{HEIGHT}", "ROOD_LIGHTS": str(d / "lights"), "ROOD_GI": "0"}
    os.environ.pop("ROOD_SETTINGS", None)
    g = launch_at(checkpoint, card=c, fast=True, log=d / "game.log", extra_env=env)
    g.call("ui_menu", modern=False)
    if "@" in aspect:
        g.call("settings", apply="aspect auto")
        g.call("graphics", view_aspect="auto", view_aspect_max=float(aspect.split("@")[0]))
    elif aspect != "4:3":
        g.call("settings", apply=f"aspect {aspect}")
        g.call("graphics", view_aspect=aspect)
    g.call("settings", apply="ui_text font")
    g.store("vs_main_settings.cursorMemory", 0)
    g.run(20)
    return g


# --- the screens: each opens one to rest (the game at its checkpoint, the classic menus on) ---
def open_command(g):
    g.press("triangle", vsyncs=3, settle=10)
    g.run(60)


def open_items_misc(g):
    cp.items_open(g)
    if not cp.items_to_category(g, 6):
        raise RuntimeError("Items: the misc category never reached")
    g.run(40)


def open_items_weapons(g):
    cp.items_open(g)
    if not cp.items_to_category(g, 0):
        raise RuntimeError("Items: the weapons category never reached")
    g.run(40)


def open_items_status_view(g):
    if not cp.status_view_open(g, 0):
        raise RuntimeError("Items: no status view")


def open_equip_list(g):
    """Items, the Manage page's Equip: its parts, the weapon's list (the compare panel beside it)."""
    g.store_data("vs_main_stateFlags.introState", bytes([max(g.data("vs_main_stateFlags.introState", 1)[0], 3)]))
    cp.items_open(g)
    for _ in range(9):
        if cp.items_category_now(g) == 7:
            break
        g.press("r1", vsyncs=3, settle=10)
        cp.items_ready(g)
    g.press("circle", vsyncs=3, settle=20)  # Equip
    cp.items_ready(g)
    g.press("circle", vsyncs=3, settle=20)  # the weapon's list
    cp.items_ready(g)
    g.press("down", vsyncs=3, settle=6)
    g.run(40)


def open_status(g):
    cp.status_open(g)


def open_status_equipment(g):
    cp.status_into(g, "circle", cp.STATUS_EQUIPMENT)
    g.run(30)


def open_status_detail(g):
    cp.status_detail_open(g)


def open_abilities(g):
    cp.screen_open(g, ABILITIES_COMMAND, cp.ABILITIES_MENU)
    g.run(30)


def open_abilities_list(g):
    cp.screen_open(g, ABILITIES_COMMAND, cp.ABILITIES_MENU)
    g.press("circle", vsyncs=3, settle=30)
    cp.items_ready(g)
    g.run(40)


def open_data(g):
    cp.data_open(g)
    g.run(30)


def open_data_files(g):
    cp.data_files_open(g, cp.DATA_SAVE)


def open_container(g):
    cp.storage_open(g)
    g.run(30)


def open_loot(g):
    cp.loot_open(g)
    g.run(30)


def open_workshop(g):
    cp.workshop_setup_open(g)
    g.run(30)


def open_quick_list(g):
    g.call("input", buttons=["l2"], vsyncs=80)
    g.run(30)
    g.call("input", buttons=["up"], vsyncs=3)
    g.run(60)
    cp.items_ready(g)


def open_title_continue(g):
    g.press("start", vsyncs=4, settle=90)  # Continue: the list of saves comes straight up
    g.run(90)


def options_open(page):
    """The Option list (page False), or our Graphics page."""
    def open_(g):
        def wait(screen):
            for _ in range(400):
                o = g.call("options")["classic"]
                if o["screen"] == screen and o["ready"]:
                    return o
                g.run(1)
            raise RuntimeError(f"options screen {screen}")
        g.press("triangle", vsyncs=3, settle=30)
        top_command(g, cp.OPTION_COMMAND)
        g.press("circle", vsyncs=2, settle=40)
        o = wait("list")
        if page:
            index = cp.VANILLA_OPTIONS + o["entries"].index("rood.options/graphics")
            for _ in range(40):
                if wait("list")["list_focus"] == index:
                    break
                g.press("down", vsyncs=2, settle=4)
            g.press("circle", vsyncs=2, settle=40)
            wait("page")
        g.run(30)
    return open_


# EXCLUDE: screen -> [(first column, first row, last column, last row)] in 4:3 game pixels: what the game draws as its own, not held to an
# edge: the 3D figure (centred, compressed about the middle), the field's scene behind a menu, a file's panel and its picture (they span
# the screen). A piece that overlaps one is left out.
FIGURE = (55, 50, 190, 200)
SCENE = (100, 100, 200, 200)  # the field behind a menu that lets it show (a figure of the scene)
TABLE = (55, 85, 260, 200)  # a table composed about the screen's middle (the container's two columns)
PAGE = (40, 40, 280, 200)  # our Options pages: a table about the middle
RUNE = (105, 0, 170, 30)  # the backdrop's bright rune (centred)
EXCLUDE = {
    "command": [SCENE],
    "items_misc": [FIGURE],
    "items_weapons": [FIGURE],
    "items_status_view": [(95, 56, 190, 200)],
    "equip_list": [(95, 56, 190, 200)],
    "status": [FIGURE],
    "status_equipment": [FIGURE],
    "status_detail": [FIGURE],
    "abilities": [SCENE],
    "abilities_list": [SCENE],
    "container": [TABLE],
    "loot": [SCENE],
    "option_list": [SCENE],
    "option_page": [PAGE],
    "data_files": [(0, 56, 320, 200)],
    "title_continue": [(0, 56, 320, 200)],
}

SCREENS = {
    "command": (open_command, "save_room"),
    "items_misc": (open_items_misc, "save_room"),
    "items_weapons": (open_items_weapons, "save_room"),
    "items_status_view": (open_items_status_view, "save_room"),
    "equip_list": (open_equip_list, "save_room"),
    "status": (open_status, "save_room"),
    "status_equipment": (open_status_equipment, "save_room"),
    "status_detail": (open_status_detail, "save_room"),
    "abilities": (open_abilities, "save_room"),
    "abilities_list": (open_abilities_list, "save_room"),
    "data": (open_data, "save_room"),
    "data_files": (open_data_files, "save_room"),
    "container": (open_container, "save_room"),
    "loot": (open_loot, "save_room"),
    "workshop": (open_workshop, "save_room"),
    "quick_list": (open_quick_list, "save_room"),
    "option_list": (options_open(False), "save_room"),
    "option_page": (options_open(True), "save_room"),
    "title_continue": (open_title_continue, "title"),
}


LIMIT_ASPECT = "2.0@21:9"  # view_aspect_max 2.0 in a 21:9 window: a 2.0 picture, bars at the sides
LIMIT_SCREENS = ("command", "items_misc", "equip_list", "status", "container")


def shot(g, path):
    return np.asarray(Image.open(g.present_screenshot(str(path))).convert("RGB")).astype(int)


def ink(image, level=170):
    """The bright ink: white text and counts, and the saturated bright hand, arrows and icons."""
    low, high = image.min(axis=2), image.max(axis=2)
    return (low > level) | ((high > level + 30) & (high - low > 90))


def dilate(mask, r):
    """`mask` grown by r window pixels each way."""
    out = mask.copy()
    for dx in range(-r, r + 1):
        for dy in range(-r, r + 1):
            if dx or dy:
                out |= np.roll(np.roll(mask, dx, axis=1), dy, axis=0)
    return out


def runs_of(columns, gap):
    """[(first, last)] of the lit columns, joined where they are less than `gap` apart."""
    lit = np.nonzero(columns)[0]
    if not len(lit):
        return []
    cuts = np.nonzero(np.diff(lit) > gap)[0]
    firsts, lasts = np.concatenate(([lit[0]], lit[cuts + 1])), np.concatenate((lit[cuts], [lit[-1]]))
    return list(zip(firsts.tolist(), lasts.tolist()))


def compare(narrow, wide, excluded=()):
    """[(band's first game row, edge, first game column, last, recall, shift in game px)] of the pieces of the 4:3 picture's ink that the
    wide picture does not have at the same distance to the edge the piece holds.

    A piece is a run of ink along a band of rows (its letters closer than GAP game pixels): in 4:3 it is nearer to one edge, which it
    holds (a piece within CENTRE game pixels of being centred is the game's centre-compressed own and left out, as pc_menu_edge_of
    does); in the wide picture it must be where it was from that edge: the same columns from the left edge, or the same columns
    from the right (the wide picture's extra width, `delta`, further right)."""
    s = narrow.shape[0] / 240.0  # window pixels to a game pixel's: 3
    delta = wide.shape[1] - narrow.shape[1]
    r = round(TOLERANCE * s)
    near = dilate(ink(wide), r)
    na, seg = ink(narrow), ink(narrow, 110)
    for x0, y0, x1, y1 in list(excluded) + [RUNE]:  # (what the game draws as its own is not looked at)
        window = (slice(round(y0 * s), round(y1 * s)), slice(round(x0 * s), round(x1 * s)))
        na[window] = seg[window] = False  # (the dimmer ink only joins the letters of a piece: the information text fades at its end)
    found = []
    for y0 in range(0, 240, BAND):
        ys = slice(round(y0 * s), round((y0 + BAND) * s))
        band_runs = runs_of(seg[ys].any(axis=0), round(GAP * s))
        info_rows = y0 >= INFO_ROW and any(first / s < INFO_START for first, _ in band_runs)  # (a line of the information box's text)
        for first, last in band_runs:
            g0, g1 = first / s, (last + 1) / s
            # (a piece whose ink here is only the last rows of one above the information box is that piece's, not a line of the
            # text: the quick list's SORT prompt, beside the INFORMATION label, reaches a game row into the box's first band and holds
            # the right edge)
            rows = seg[ys, first:last + 1].any(axis=1)
            tail = (rows[0] and ys.start > 0 and seg[ys.start - 1, first:last + 1].any() and not rows[round(2 * s):].any()
                    and y0 - BAND < INFO_ROW)
            info = info_rows and not tail
            piece = na[ys, first:last + 1]
            if int(piece.sum()) < MIN_INK:
                continue
            left, right = g0, narrow.shape[1] / s - g1
            if abs(left - right) <= CENTRE:
                continue
            either = abs(left - right) <= AMBIGUOUS and not info  # (a label beside a row of the other side: the piece holds one of the two)
            edge = "left" if left < right or info else "right"  # (a menu's information text holds the left edge, however long)
            expected = 0 if edge == "left" else delta

            def recall(k):
                lo, hi = first + k, last + 1 + k
                if lo < 0 or hi > wide.shape[1]:
                    return 0.0
                return float((piece & near[ys, lo:hi]).sum()) / piece.sum()

            def mixed():  # (two pieces that touch, one of each edge: the tab arrow beside the title bar's label)
                lo = (piece & near[ys, first:last + 1]).any(axis=0)
                hi = (piece & near[ys, first + delta:last + 1 + delta]).any(axis=0)
                part = lambda m: float(piece[:, m].sum()) / piece.sum()
                return part(lo | hi) >= 0.85 and part(lo) >= 0.15 and part(hi) >= 0.15
            if recall(expected) >= MIN_RECALL or (either and recall(delta - expected) >= MIN_RECALL) or mixed():
                continue
            best = max(range(-int(30 * s), delta + int(30 * s)), key=recall)
            found.append((y0, edge, round(g0), round(g1), recall(expected), (best - expected) / s))
    return found


def tour(out, name, aspects, card):
    opener, checkpoint = SCREENS[name]
    pictures = {}
    for aspect in aspects:
        g = launch(out, f"{name}_{aspect.replace(':', '_')}", aspect, card, checkpoint)
        try:
            opener(g)
            picture = shot(g, out / f"{name}_{aspect.replace(':', '_')}" / "rest.png")
            if "@" in aspect:  # (the picture is the view: the bars at the window's sides are not the menu's)
                view = round(g.call("graphics")["view"]["aspect"] * picture.shape[0])
                bar = (picture.shape[1] - view) // 2
                check(bar > 0 and not picture[:, :bar].any(), f"{name} at {aspect}: bars at the sides ({bar} px), the picture {view} wide")
                picture = picture[:, bar:bar + view]
            pictures[aspect] = picture
        finally:
            g.close()
    narrow = pictures["4:3"]
    for aspect in aspects[1:]:
        wide = pictures[aspect]
        found = compare(narrow, wide, EXCLUDE.get(name, ()))
        if found:
            for y0, edge, g0, g1, recall, shift in found:
                print(f"      {name} {aspect}: rows {y0}..{y0 + BAND}, columns {g0}..{g1} ({edge}-held): {recall:.0%} of its ink where it was; best match {shift:+.1f} game px")
        check(not found, f"{name} at {aspect}: every piece holds its 4:3 distance to its edge ({len(found)} bands off)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--only", help="comma-separated screens")
    parser.add_argument("--aspects", default="16:9,21:9", help=f"(and {LIMIT_ASPECT} on the screens of LIMIT_SCREENS)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "menu_edges_tour"
    out.mkdir(parents=True, exist_ok=True)
    aspects = ["4:3"] + args.aspects.split(",")
    for name in args.only.split(",") if args.only else SCREENS:
        tour(out, name, aspects + ([LIMIT_ASPECT] if name in LIMIT_SCREENS else []), args.card)
    print("FAIL: " + "; ".join(failures) if failures else "PASS: menu_edges_tour")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
