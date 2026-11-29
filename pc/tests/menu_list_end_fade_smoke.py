#!/usr/bin/env python3
"""A menu list's faded end rows keep their whole text (menu_end_fade; ui_text font with the text
overlay): the Teleportation list (Triangle > Magic > TELEPORTATION, every Circle found, scrolled
until a row is half out at each end) drawn with the text overlay on and off. The end rows' opacity
runs down them per vertex; the overlay's shaders took one vertex's value for a whole glyph quad,
so a faded top row showed its first letter only.

    python3 pc/tests/menu_list_end_fade_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

Checks: each end row's text ink (the picture's light pixels in the row's right part, away from the
first letters) with the overlay on is at least half, and at most twice, what the overlay off draws;
and the list is more than the nine rows one page holds (so both ends fade).
--out keeps the pictures (game imagery: keep it out of git). Skipped (77) without a card."""
import argparse
import os
import pathlib
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_PLUGINS_SHIPPED", "")
from rood_rpc import OUT  # noqa: E402
import card_fixtures as cf  # noqa: E402
import fast_travel_smoke as ft  # noqa: E402

SCALE = 3  # the 960x720 window shows the 320x240 picture at 3x
COLUMNS = (700, 940)  # screen x: past the first letters of a row ("W" of "Work of Art/WS")
STEPS = 9  # downs from the first row: the list's top row is the scrolled-off one, the bottom one half out


def ink(path, y0, y1):
    """The light pixels of a row's right part: its text."""
    a = np.asarray(Image.open(path).convert("RGB"), dtype=np.int32)[y0:y1, COLUMNS[0]:COLUMNS[1]]
    return int((a.min(axis=2) > 110).sum())


def row_bands(t):
    """The screen bands (y0, y1) of the list's top and bottom rows (the list's rows from y 50, 16 apart)."""
    top = (50 + 2) * SCALE, (50 + 16) * SCALE
    bottom = (162 + 2) * SCALE, (162 + 16) * SCALE
    return top, bottom


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(cf.default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "menu_list_end_fade").resolve()
    out.mkdir(parents=True, exist_ok=True)
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok   " if ok else "FAIL ") + message)
        if not ok:
            failures.append(message)

    with cf.card_guard(out / "cards", source=args.card) as cards:
        lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
        env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0"}
        t = ft.Trip("fade", out, cards.card1, "off", env, True)
        try:
            g = t.g
            for key in ("ui_text font", "menu_end_fade 1", "menu_end_fade_length 12"):
                g.call("settings", apply=key)
            for i in range(35):
                t.set_flag(f"savePointStates[{i}]", 1)
            g.run(4)
            ft.open_list(t)
            for _ in range(STEPS):
                g.press("down", vsyncs=3, settle=6)
            g.run(12)
            top, bottom = row_bands(t)
            ink_of = {}
            for overlay in ("auto", "off"):
                g.call("ui_text", ui_text="font")
                g.call("settings", apply=f"ui_text_overlay {overlay}")
                g.run(6)
                path = out / f"fade-{overlay}.png"
                g.present_screenshot(path)
                ink_of[overlay] = (ink(path, *top), ink(path, *bottom))
            for name, k in (("top", 0), ("bottom", 1)):
                on, off = ink_of["auto"][k], ink_of["off"][k]
                check(off > 30, f"{name} end row: text drawn with the overlay off ({off} light pixels)")
                check(off / 2 <= on <= off * 2,
                      f"{name} end row: the overlay's text matches the original drawing ({on} against {off} light pixels)")
        finally:
            t.close()
    print(f"{len(failures)} failure(s)" if failures else "PASS: menu list end fade")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
