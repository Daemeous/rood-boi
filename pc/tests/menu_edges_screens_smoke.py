#!/usr/bin/env python3
"""Classic menu pieces of four more screens hold the screen edge they hold in 4:3 at 16:9 (setting menu_edges: pc/src/menu_edges.h,
widescreen.h PC_MENU_EDGE / PC_MENU_EDGE_NOW, rood.classic's d.edge).

    python3 pc/tests/menu_edges_screens_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

From a copy of the card, ui_menus 0 (the game's own screens), 1600x900, true widescreen (graphics widescreen + aspect 16:9). Per screen
the distance of a piece's ink to the screen edge it holds, in game pixels (320 across the 4:3 screen):
  - Data's SAVE (MENU7's file menu, drawn at once): the memory card bar's label keeps its 4:3 distance to the RIGHT edge, the message
    under the list (and, in the Overwrite prompt, the YES bar's label) and the INFORMATION header above it (the text box's header, laid
    out by the renderer from the viewport: pc_info_box_emit) to the LEFT edge; the files' panels stay the game's
  - the title's LOAD (TITLE's copy of the file menu): the card bar and the message likewise
  - the rename grid (MENU8, from Setup): the character table's first letter holds the RIGHT edge, the command labels the LEFT
  - MENUF's time attack results: the rating and time block hold the LEFT edge, the stored times the RIGHT
each with the plugin's drawing (rood.classic) and the game's own (the kind's hud_classic_* setting 0): they agree, and with menu_edges 0
(the old layout) the piece is more than 8 game pixels further in. In 4:3 the setting changes nothing (the pictures are identical).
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
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import classic_parity as cp  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def launch(out, name, wide, card, checkpoint="save_room"):
    d = out / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    c = d / "card1.mcd"
    shutil.copyfile(card, c)
    env = {"ROOD_WINDOW": "1600x900" if wide else "960x720", "ROOD_LIGHTS": str(d / "lights"), "ROOD_GI": "0"}
    os.environ.pop("ROOD_SETTINGS", None)
    g = launch_at(checkpoint, card=c, fast=True, log=d / "game.log", extra_env=env)
    g.call("ui_menu", modern=False)
    if wide:
        g.call("settings", apply="aspect 16:9")
        g.call("graphics", widescreen=True)
    g.call("settings", apply="ui_text font")
    g.store("vs_main_settings.cursorMemory", 0)
    g.run(20)
    return g


def shot(g, path):
    return np.asarray(Image.open(g.present_screenshot(str(path))).convert("RGB")).astype(int)


def gp(image):
    return 240.0 / image.shape[0]


def ink(image, band, x_from, x_to, bright=200):
    """First and last ink column (game pixels from the view's left edge; the bright pixels: every channel above `bright` for text, or
    the strongest above it for coloured text) of rows `band` (game pixels), within the view fractions x_from .. x_to; the view's width."""
    s = gp(image)
    rows = image[int(band[0] / s):int(band[1] / s)]
    w = rows.shape[1]
    lit = rows.max(axis=2) > -bright if bright < 0 else rows.min(axis=2) > bright
    cols = np.nonzero(lit.any(axis=0))[0]
    cols = cols[(cols >= w * x_from) & (cols < w * x_to)]
    if not len(cols):
        return None
    return cols.min() * s, cols.max() * s, w * s


def left_of(image, band, x_from=0.0, x_to=0.5, bright=200):
    r = ink(image, band, x_from, x_to, bright)
    return None if r is None else r[0]


def right_of(image, band, x_from=0.5, x_to=1.0, bright=200, last=False):
    r = ink(image, band, x_from, x_to, bright)
    return None if r is None else r[2] - (r[1] if last else r[0])


# --- the screens: open to rest, then the pieces to measure: (name, edge it holds, function of a picture) ---
def open_save(g):
    cp.data_files_open(g, cp.DATA_SAVE)
    g.run(40)


def open_save_prompt(g):
    open_save(g)
    g.press("up", vsyncs=3, settle=20)
    g.press("circle", vsyncs=3, settle=40)  # (a file there already: "Overwrite the file?")
    g.run(60)


def open_title_load(g):
    g.press("start", vsyncs=4, settle=90)
    g.press("circle", vsyncs=3, settle=90)
    g.run(90)


def open_rename(g):
    cp.setup_rename_open(g)


def open_results(g):
    g.pause()
    cp.menuf_rest(g, 2)  # (the time attack's end: the records shown)


SCREENS = {
    "save": dict(open=open_save, kinds=["file_element", "file_menu"], checkpoint="save_room", pieces=[
        ("the card bar's label", "right", lambda i: right_of(i, (56, 66), 0.45, 1.0)),
        ("the message", "left", lambda i: left_of(i, (208, 220), 0.0, 0.5)),
        ("the INFORMATION header", "left", lambda i: left_of(i, (190, 203), 0.0, 0.3, 110))]),
    "save_prompt": dict(open=open_save_prompt, kinds=["file_element", "file_menu"], checkpoint="save_room", pieces=[
        ("the YES bar's label", "left", lambda i: left_of(i, (22, 32), 0.0, 0.3))]),
    "title": dict(open=open_title_load, kinds=["file_element", "file_menu"], checkpoint="title", pieces=[
        ("the card bar's label", "right", lambda i: right_of(i, (56, 66), 0.45, 1.0)),
        ("the message", "left", lambda i: left_of(i, (208, 220), 0.0, 0.5))]),
    "rename": dict(open=open_rename, kinds=["rename_grid", "rename_box"], checkpoint="save_room", pieces=[
        ("the character table", "right", lambda i: right_of(i, (86, 97), 0.3, 1.0)),
        ("the command label", "left", lambda i: left_of(i, (41, 52), 0.0, 0.3))]),
    "results": dict(open=open_results, kinds=["menuf"], checkpoint="save_room", pieces=[
        ("the rating block", "left", lambda i: left_of(i, (160, 196), 0.0, 0.5, -170)),
        ("the stored times", "right", lambda i: right_of(i, (160, 196), 0.5, 1.0, -170, last=True))]),
}


def measure(image, piece):
    return piece[2](image)


def wide_run(out, name, card, spec):
    """16:9: the pieces' distances with menu_edges 1 / 0 and the plugin's drawing / the game's own."""
    g = launch(out, f"{name}_w169", True, card, spec["checkpoint"])
    got = {}
    try:
        spec["open"](g)
        for edges in (1, 0):
            for claim in (1, 0):
                g.call("settings", apply=f"menu_edges {edges}")
                for kind in spec["kinds"]:
                    g.call("settings", apply=f"hud_classic_{kind} {claim}")
                g.run(10)
                image = shot(g, out / f"{name}_w169" / f"e{edges}_c{claim}.png")
                for piece in spec["pieces"]:
                    got[piece[0], edges, claim] = measure(image, piece)
    finally:
        g.close()
    return got


def narrow_run(out, name, card, spec, edges):
    """4:3 with menu_edges set before the screen opens: its picture and the pieces' distances."""
    g = launch(out, f"{name}_n43_{edges}", False, card, spec["checkpoint"])
    got = {}
    try:
        g.call("settings", apply=f"menu_edges {edges}")
        spec["open"](g)
        image = shot(g, out / f"{name}_n43_{edges}" / "rest.png")
        for piece in spec["pieces"]:
            got[piece[0]] = measure(image, piece)
    finally:
        g.close()
    return image, got


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out")
    parser.add_argument("--only", help="comma-separated screens")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "menu_edges_screens"
    out.mkdir(parents=True, exist_ok=True)
    only = args.only.split(",") if args.only else list(SCREENS)
    for name in only:
        spec = SCREENS[name]
        wide = wide_run(out, name, args.card, spec)
        image_on, d43 = narrow_run(out, name, args.card, spec, 1)
        image_off, _ = narrow_run(out, name, args.card, spec, 0)
        for piece in spec["pieces"]:
            label = f"{name}: {piece[0]}"
            ref = d43[piece[0]]
            check(ref is not None, f"{label}: seen in 4:3 ({ref})")
            for claim, who in ((1, "plugin"), (0, "game's own")):
                on, off = wide[piece[0], 1, claim], wide[piece[0], 0, claim]
                check(on is not None and ref is not None and abs(on - ref) <= 2,
                      f"{who}: {label} holds the {piece[1]} edge: {on} game px (4:3 {ref})")
                check(on is not None and off is not None and abs(off - ref) > 8,
                      f"{who}: {label}, menu_edges 0: the old layout, {off} game px")
        check(np.array_equal(image_on, image_off), f"{name}: 4:3 identical with menu_edges 0 and 1")
    print("FAIL: " + "; ".join(failures) if failures else "PASS: menu_edges_screens")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
