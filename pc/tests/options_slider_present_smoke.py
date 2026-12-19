#!/usr/bin/env python3
"""The classic Option pages' sliders are drawn on every presented image while a page sits open and the cursor moves between its rows.

From the save room, the field menu's Option list, our Controls page (rood.options: INVERT TURN, STICK ZOOMS, INVERT ZOOM, ZOOM SPEED, ...):
the cursor is brought to ZOOM SPEED (a slider: its gauge, rood.classic d.option_bar, left of its value) and then moved up and back down
between the rows above it (the page does not scroll). On a simulated 60 Hz and 144 Hz display, with the owner's look (16:9, the SDF text field, subpixel text, the menu's
opacity), each image must show the same slider gauges (their pink fill below the screen's top band, where the battle HUD's MP gauge is
also pink): a gauge was drawn on some images and missing on others (a row's band, drawn over the finished picture, covered it). Also
Interface's and Audio's pages (their sliders), held with the cursor moving.

    python3 pc/tests/options_slider_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]"""
import argparse
import json
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402

OPTION_COMMAND, VANILLA_OPTIONS = 7, 9  # (classic_parity: the top level's Option row, the game's own nine options)
OWNER = "view_aspect 16:9\nui_text_field sdf\nui_bubbles vector\nui_subpixel 1\nui_outline_boost 1\nui_menu_opacity 0.86\nui_menu_tint classic\n"
# page, the slider row the cursor goes to, the rows it moves over (down then up, repeated)
PAGES = (("rood.options/controls", "camera_stick_zoom_speed", 2), ("rood.options/interface", "ui_menu_opacity", 2),
         ("rood.options/audio", "master_volume", 1))
COUNT = 96


def gauge_bars(frame):
    """The sliders' gauges in the image: the rows of the picture (below the top band) the pink fill crosses, grouped into bars; each bar's
    middle row as a fraction of the height."""
    h = frame.shape[0]
    top = int(h * 0.12)
    c = frame[top:].astype(np.int16)
    r, g, b = c[..., 0], c[..., 1], c[..., 2]
    rows = np.count_nonzero((r > 150) & (r - g > 50) & (b > 80) & (b < r), axis=1) >= 6
    bars, start = [], None
    for y, on in enumerate(list(rows) + [False]):
        if on and start is None:
            start = y
        elif not on and start is not None:
            bars.append(round((top + (start + y - 1) / 2) / h, 3))
            start = None
    return bars


def open_page(g, entry, row_id):
    from menu_nav import top_command

    def opt():
        return g.call("options")["classic"]

    def wait(screen):
        for _ in range(600):
            o = opt()
            if o["screen"] == screen and o["ready"]:
                return o
            g.run(1)
        raise RuntimeError(f"options screen {screen}: {json.dumps(opt())[:300]}")

    def press(button, settle=2):
        g.press(button, vsyncs=2, settle=settle)

    g.press("triangle", vsyncs=3, settle=30)
    top_command(g, OPTION_COMMAND)
    press("circle")
    o = wait("list")
    index = VANILLA_OPTIONS + o["entries"].index(entry)
    for _ in range(60):
        o = wait("list")
        if o["list_focus"] == index:
            break
        press("down" if o["list_focus"] < index else "up")
    press("circle")
    wait("page")
    for _ in range(80):
        o = wait("page")
        if o["focus_id"] == row_id:
            break
        press("down")
    else:
        raise RuntimeError(f"row {row_id}")
    g.run(30)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=os.environ.get("ROOD_TEST_CARD", str(ROOT / "pc/build/test-card1.mcd")))
    parser.add_argument("--out", default=os.environ.get("ROOD_OUT", str(ROOT / "pc/build/options_slider_present")))
    parser.add_argument("--hz", type=float, action="append")
    parser.add_argument("--page", action="append", help="controls, interface or audio (default: all)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no test card")
        return 77
    out = pathlib.Path(args.out)
    ok = True
    for hz in args.hz or (60.0, 144.0):
        for entry, row_id, span in PAGES:
            if args.page and entry.split("/")[1] not in args.page:
                continue
            tag = f"{entry.split('/')[1]}_{int(hz)}"
            r = PS.Run(out, args.card, hz, True, settings=OWNER, tag=tag)
            try:
                g = r.g
                open_page(g, entry, row_id)

                def wander():
                    for button in (("up",) * span + ("down",) * span) * 2:  # (up first: the cursor came down to its row, the page does not scroll)
                        g.press(button, vsyncs=2, settle=6)

                frames = PS.burst(g, "hold", COUNT, wander, r.dir)
            finally:
                r.close()
            bars = [gauge_bars(f) for f in frames]
            (r.dir / "bars.json").write_text(json.dumps(bars))
            held = max(bars, key=lambda b: (bars.count(b), len(b)))  # (the page holds still: one set of gauges)
            missing = [i for i, b in enumerate(bars) if b != held]
            passed = len(held) > 0 and not missing
            ok &= passed
            if missing:
                Image.fromarray(frames[missing[0]]).save(r.dir / "missing.png")
                Image.fromarray(frames[bars.index(held)]).save(r.dir / "drawn.png")
            print(f"{'PASS' if passed else 'FAIL'}: {entry} at {hz:g} Hz: the same {len(held)} slider gauges (at {held} of the height) on every one "
                  f"of {len(frames)} images (other on {len(missing)}: {missing[:10]}{' ' + str(bars[missing[0]]) if missing else ''})", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
