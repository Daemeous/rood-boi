#!/usr/bin/env python3
"""The baked light's direction under the relief has no steps along the light's contours (pc/docs/Materials.md, "Height and normals").

    python3 pc/tests/relief_shade_steps_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

The Wine Cellar's room 9/4 (where the owner saw it) with its brown wall given the rough stone preset (its relief estimated from the
colours), Vulkan, in the relief view (view_mode 12: blue is the size of the baked light's tilt, scaled.frag relief_gradients). The tilt is
the baked (vertex) light's gradient between screen neighbours, read from the shade target. When that target held 8 bits a channel, a slow
change of the light came in steps of 1/255 and the gradient jumped at each step's line: parallel diagonal streaks across the lit wall, in
the lit picture faint stripes on the wall behind Ashley. Now the tilt changes smoothly over the wall: its high-pass (minus a Gaussian of
3 pixels) is small almost everywhere (measured: 8 bits, mean 0.0157 with 54 % of the wall's pixels above 0.01; 16 bits 0.0041 and 10 %).
Skips without the card or off Vulkan."""
import argparse
import json
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402

ROOM = (9, 4)
WALL_CLUT = "93d540f3a6"  # the brown wall's palette (RPC material pick on it)
WALL = (0.55, 0.03, 0.75, 0.36)  # the wall's lit face at the game camera (fractions of the view: x0, y0, x1, y1)
HIGH_PASS = 0.01
MEAN_MAX, ABOVE_MAX = 0.008, 0.25  # half way between the measured 8 and 16 bit pictures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=os.environ.get("ROOD_TEST_CARD") or str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="keep the frames and logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan":
        print("SKIP: OpenGL draws no relief")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "relief_shade_steps"
    shutil.rmtree(out, ignore_errors=True)
    (out / "lights").mkdir(parents=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    (out / "lights/materials.json").write_text(json.dumps({"format": 2, "entries": [
        {"id": "Rwall", "name": "the brown wall", "match": {"clut": WALL_CLUT}, "preset": "rough stone"}]}))
    (out / "settings.cfg").write_text("light_animation 0\ndust 0\naa off\n")
    env = {"ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_GI": "0", "ROOD_WINDOW": "1280x720", "ROOD_LIGHTS": str(out / "lights"),
           "ROOD_OUT": str(out)}
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    try:
        game.call("room_goto", zone=ROOM[0], room=ROOM[1], scripts=False, hold=True, entry=0)
        game.run(200)
        if (game.state()["zone"], game.state()["room"]) != ROOM:
            print("FAIL: could not reach", ROOM)
            return 1
        game.call("graphics", view_mode=12)
        game.wait_presents(10)
        game.present_screenshot(str(out / "tilt.png"))
    finally:
        game.close()
    tilt = np.asarray(Image.open(out / "tilt.png").convert("RGB")).astype(np.float32)[..., 2] / 255.0
    h, w = tilt.shape
    wall = tilt[int(WALL[1] * h):int(WALL[3] * h), int(WALL[0] * w):int(WALL[2] * w)]
    inside = ndimage.binary_erosion(wall > 0.02, iterations=6)  # the relief's pixels away from the face's edges
    high = np.abs(wall - ndimage.gaussian_filter(wall, 3))[inside]
    failures = 0
    if inside.sum() < 20000:
        print(f"FAIL: the wall shows little relief ({int(inside.sum())} pixels): the preset did not reach it")
        return 1
    mean, above = float(high.mean()), float((high > HIGH_PASS).mean())
    ok = mean < MEAN_MAX and above < ABOVE_MAX
    print(("PASS" if ok else "FAIL") + f": the tilt is smooth over the wall (high-pass mean {mean:.4f} < {MEAN_MAX}, "
          f"{above:.1%} of {int(inside.sum())} pixels above {HIGH_PASS} < {ABOVE_MAX:.0%})")
    failures += not ok
    print("PASS" if not failures else "FAIL")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
