#!/usr/bin/env python3
"""The battle MISS pop-up's outline is solid with ui_text font (text_dist.glsl; README "2D / UI").

    python3 pc/tests/miss_stroke_smoke.py [--card pc/build/test-saves] [--shots DIR]

MISS (BATTLE.PRG vs_battle_drawLockedFloatingLabel) draws its letters from the info style's page as a semi-transparent sprite
(B/2 + F/2). The info CLUT's black outline (index 1) is 0x8000: the STP bit stands in for "not the colour key", so
on the PS1 the outline blended half and half with the picture while the white fill, without the bit, stayed solid.
ui_text font draws the glyph from a distance field: its outline is a band of the glyph, not texels of its own, and
text_colour took that band's STP bit from the CLUT entry, so the stroke read see-through at any resolution while the
fill looked right. The lettering decides (as pc_ui_dist_colour's blend555 does).

The game's own status tick makes a popup (as damage_numbers_smoke), its label turned into MISS (style 2). At ui_text
font, over a hot picture, the same frame without the label is the backdrop; where the MISS made the picture darker
than its backdrop (its stroke), the stroke is nearly black (a solid black stroke shows the backdrop at 0): the
darkest tenth of the picture's luminance over the backdrop's there is under 0.15 (a half-and-half stroke: about 0.5). The
fill (white) is solid: its pixels are at least 0.8 as bright as the letters' white. --shots keeps the pictures (game
imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import damage_numbers_smoke as D  # noqa: E402
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def luma(image):
    return image[..., 0] * 0.299 + image[..., 1] * 0.587 + image[..., 2] * 0.114


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--shots", help="keep the pictures here (game imagery: keep it out of git)")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (OUT / "miss_stroke").resolve()
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots).resolve() if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    env = {"ROOD_WINDOW": "1920x1440", "ROOD_GI": "0"}
    if not os.environ.get("ROOD_OUT"):
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    s = D.Session(out, card, env)
    try:
        g = s.g
        lab = s.status_tick(D.POISON, "miss")
        if not lab:
            return 1
        raw = bytearray(lab["raw"])
        raw[14], raw[11] = 2, 12  # style 2: MISS (vs_battle_updateAndDrawFloatingLabels: unkE == 2)
        g.store_data(D.POOL + "[0]", bytes(raw))
        g.call("graphics", ui_text="font", scale=4)
        g.call("ui_text", forget_signs=True)
        g.run(5)  # (the first presented frame after a change can be the one before it)
        with_miss = out / "with.png"
        g.present_screenshot(with_miss)
        g.store(D.ACTOR2 + ".statusTimers[5]", 0)
        g.store("vs_battle_floatingLabelCount", 0)
        g.run(8)
        without = out / "without.png"
        g.present_screenshot(without)
        a = np.asarray(Image.open(with_miss).convert("RGB")).astype(float)
        b = np.asarray(Image.open(without).convert("RGB")).astype(float)
        if shots:
            shutil.copyfile(with_miss, shots / "miss-with.png")
            shutil.copyfile(without, shots / "miss-without.png")
        la, lb = luma(a), luma(b)
        # The MISS: the largest patch of what changed (the picture moves a little between the two frames).
        from scipy import ndimage
        patches, count = ndimage.label(ndimage.binary_dilation(np.abs(la - lb) > 12, iterations=6))
        if not check(count > 0, f"the MISS is on the picture ({count} patches differ from its backdrop)"):
            return 1
        sizes = ndimage.sum(patches > 0, patches, range(1, count + 1))
        ys, xs = np.nonzero(patches == 1 + int(np.argmax(sizes)))
        box = (slice(ys.min(), ys.max() + 1), slice(xs.min(), xs.max() + 1))
        check(150 < xs.max() - xs.min() < 600, f"it is the word's size ({xs.max() - xs.min()} pixels wide)")
        la, lb = la[box], lb[box]
        white = float(np.percentile(la, 99))
        # The stroke: darker than the backdrop, over a backdrop bright enough to tell (not the fill, not the black).
        stroke = (la < lb * 0.8) & (lb > 40) & (la < 0.5 * white)
        check(int(stroke.sum()) > 100, f"the stroke is found ({int(stroke.sum())} pixels darker than their backdrop)")
        # (the stroke's anti-aliased edge is in between: its darkest tenth is the core)
        ratio = float(np.percentile(la[stroke] / lb[stroke], 10)) if stroke.any() else 1.0
        check(ratio < 0.15, f"the stroke is solid: its core shows {ratio:.2f} of its backdrop (half and half: 0.5)")
        fill = la > 0.8 * white
        check(int(fill.sum()) > 100 and white > 150,
              f"the fill is solid and bright ({int(fill.sum())} pixels, white {white:.0f})")
    finally:
        s.g.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
