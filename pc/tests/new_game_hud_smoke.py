#!/usr/bin/env python3
"""No field HUD is presented between New Game's fade and the opening's picture.

    python3 pc/tests/new_game_hud_smoke.py [--out DIR]

The classic look, internal_resolution auto, a simulated 144 Hz display (several presented images per game field, as present_steps.py), window
960x720. From the title with no card, Start (New Game); a present_dump burst records every image presented from the press on
through the title's fade and the black wait before the opening's picture. Once the screen has gone black (an image whose
lit pixels all sit in a few pixels) the images up to the opening's first lit picture must show no HUD: the owner's recording
had the HP / MP bars and RISK ZERO of the field HUD in the top-left for two images on that black screen."""
import argparse
import os
import pathlib
import sys

import numpy as np

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
import present_steps as ps  # noqa: E402

COUNT = 700  # images (at 144 Hz about 290 game fields: the fade is 64 fields, the opening's picture comes ~70 after it)
LIT = 40  # a channel value that counts as a lit pixel
HUD_BOX = (0.0, 0.0, 0.40, 0.22)  # x0, y0, x1, y1 as fractions of the image: the HUD's corner


def lit(frame):
    return frame.max(axis=2) > LIT


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out")
    args = parser.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "new_game_hud"
    out.mkdir(parents=True, exist_ok=True)
    # The owner's setup that shows it: the internal resolution follows the window (the recorded pictures' scale then differs from the
    # present's at the title's exit, and the frame's UI is drawn over the picture, not composed at its submission position).
    os.environ.setdefault("PRESENT_STEPS_SETTINGS", "internal_resolution auto;ui_text font;view_aspect 16:9")
    r = ps.Run(out, None, 144.0, True, checkpoint="title", tag="new_game_hud", window="960x720")
    g = r.g
    try:
        frames = ps.burst(g, "newgame", COUNT, lambda: (g.call("input", buttons=["start"], vsyncs=4), g.run(330)), r.dir)
    finally:
        g.close()
    h, w, _ = frames[0].shape
    x0, y0, x1, y1 = (int(HUD_BOX[0] * w), int(HUD_BOX[1] * h), int(HUD_BOX[2] * w), int(HUD_BOX[3] * h))
    black_at = opening_at = None
    stats = []
    for i, f in enumerate(frames):
        m = lit(f)
        total = int(m.sum())
        corner = int(m[y0:y1, x0:x1].sum())
        stats.append((total, corner))
        if black_at is None and i > 20 and total < 50:
            black_at = i
        if black_at is not None and opening_at is None and total - corner > 2000:
            opening_at = i
    print(f"{len(frames)} images; black from {black_at}, the opening's picture from {opening_at}")
    if black_at is None or opening_at is None:
        print("FAIL: the burst did not see the screen go black and the opening begin")
        return 1
    bad = [(i, stats[i]) for i in range(black_at, opening_at) if stats[i][1] > 150]
    if bad:
        from PIL import Image
        Image.fromarray(frames[bad[0][0]]).save(out / "hud-image.png")
    for i, s in bad:
        print(f"  image {i}: {s[1]} lit pixels in the HUD's corner (of {s[0]} lit)")
    if bad:
        print(f"FAIL: {len(bad)} image(s) show lit pixels in the HUD's corner on the black screen")
        return 1
    print("ok:   no HUD between the fade's black and the opening's picture")
    return 0


if __name__ == "__main__":
    sys.exit(main())
