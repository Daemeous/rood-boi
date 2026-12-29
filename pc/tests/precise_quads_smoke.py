#!/usr/bin/env python3
"""A talk bubble's glyphs placed between whole pixels while it zooms shut (ui_subpixel): the fixed-width glyph routine (the text of a
closing box) records each quad's unrounded corners by its item's key (game/battle/pc/fixed_font_char.zig, ui_upscale.c
pc_ui_precise_quad), and the draw finds them by the key of the item it draws (boot_runtime.c item_attr): the item's slot in the game's
frame list (draw_items.h pc_frame_item_key, B9 S6).

    python3 pc/tests/precise_quads_smoke.py [--out DIR]

The duke's bubble (the first_bubble checkpoint), with the game's text drawn as its glyph quads (ui_text original) and ui_subpixel on, is
closed by ○ (the line shown whole, then the bubble closed): as it zooms shut, its glyph quads are recorded (RPC ui_upscale recorded),
each is placed from its recorded corners (precise, at least once each) and some of them between pixels (fractional), as the zoom scales
the text. A draw that keys an item by anything but its own slot (an arena address, the neighbour's slot) misses them."""
import argparse
import os
import pathlib
import sys
import tempfile

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from checkpoints import launch_at  # noqa: E402

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out")
    args = parser.parse_args()
    out = pathlib.Path(args.out) if args.out else pathlib.Path(tempfile.mkdtemp(prefix="precise_quads_"))
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("first_bubble", fast=True, log=out / "game.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("graphics", ui_text="original", ui_subpixel=1)
        g.run(200)  # (the bubble open, its line shown)
        before = g.call("ui_upscale")
        for _ in range(3):  # (the first ○ shows the whole line, the next closes the bubble: it zooms shut, its text scaled with it)
            g.press("circle", vsyncs=3, settle=0)
            g.run(120)
        after = g.call("ui_upscale")
    finally:
        g.close()
    recorded = after["recorded"] - before["recorded"]
    placed = after["precise"] - before["precise"]
    between = after["fractional"] - before["fractional"]
    print(f"  glyph quads recorded: {recorded}, placed from recorded corners: {placed}, between pixels: {between}", flush=True)
    check(recorded > 0, f"the closing bubble's glyph quads are recorded ({recorded})")
    check(placed >= recorded, f"each of them takes the corners recorded by its item's key ({placed} placed of {recorded})")
    check(between > 0, f"... some of them between whole pixels, as the closing zoom scales the text ({between})")
    if failures:
        print(f"precise_quads_smoke: {len(failures)} failed")
        return 1
    print("precise_quads_smoke: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
