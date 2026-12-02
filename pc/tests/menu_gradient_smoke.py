#!/usr/bin/env python3
"""The battle text boxes' fading edge is a smooth ramp (setting menu_gradient smooth), the game's bands with original.

    python3 pc/tests/menu_gradient_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--keep-crops DIR]

A battle message ("No target in range!", the attack with no enemy in reach: the box with the CAUTION header, also
"This command cannot be used when Silenced.") ends in the screen's last lines darkened to black: sixteen one-line copies
of the frame, each a step darker (BATTLE func_800CD158). At a higher internal resolution each step is a hard band. 1280 x 960
window, 4:3, internal resolution 4 (exact 4x), the same session twice:
  - with menu_gradient smooth the fade's column profile (the mean brightness of each pixel row over the screen's width, from
    the picture above to black) falls steadily: no pixel row steps by more than STEP_MAX of the fade's whole drop, and
    no row is brighter than the one above it by more than a little;
  - with menu_gradient original the same profile has the steps (one game line, 4 rows, flat, then a drop): the largest
    row-to-row step is at least twice smooth's;
  - both start where the fade starts (brightness within 8 percent) and end black."""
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
from rood_rpc import OUT  # noqa: E402

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
from checkpoints import launch_at  # noqa: E402

SCALE = 4
STEP_MAX = 0.15  # smooth: the largest step between two pixel rows, as a fraction of the picture's brightness
RISE_MAX = 0.04
FLAT = 0.03  # a step under this repeats the row above  # and the largest rise


def shot(mode, card, out):
    """The scene without the message and with it: two pictures."""
    work = out / mode
    (work / "prefabs").mkdir(parents=True)
    (work / "plugins").mkdir()
    (work / "settings.cfg").write_text(f"aspect 4:3\nui_menus 0\ninterpolate 0\nmenu_gradient {mode}\n")
    env = {"ROOD_WINDOW": "1280x960", "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_GI": "0",
           "ROOD_OUT": str(work), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_SCALE": str(SCALE),
           "ROOD_PLUGINS": str(work / "plugins")}
    g = launch_at("save_room", card=card, fast=True, log=work / "game.log", extra_env=env)
    try:
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(30)
        g.press("circle", vsyncs=3, settle=40)  # the weapon drawn
        g.run(100)  # (the scene settled)
        bare = np.asarray(Image.open(g.present_screenshot(str(work / "bare.ppm"))).convert("RGB")).astype(float)
        g.press("circle", vsyncs=3, settle=10)  # attack: no target in reach
        g.run(50)
        shown = np.asarray(Image.open(g.present_screenshot(str(work / "box.ppm"))).convert("RGB")).astype(float)
        return shown, bare
    finally:
        g.close()


def fade_ratio(shown, bare):
    """The fade's rows: the picture's brightness with the box over the same picture without it (the mean of each pixel row over the
    screen's middle), relative to the rows just above the fade (the scene is not the same picture to the last pixel), from there to
    the first black row."""
    h = shown.shape[0]
    lo, hi = int(0.30 * shown.shape[1]), int(0.90 * shown.shape[1])  # (right of the CAUTION label)
    a, b = shown[:, lo:hi].mean(axis=(1, 2)), bare[:, lo:hi].mean(axis=(1, 2))
    ratio = a / np.maximum(b, 1e-6)
    above = float(np.median(ratio[int(0.80 * h):int(0.815 * h)]))
    y0 = int(0.815 * h)
    y1 = next((y for y in range(y0, h) if ratio[y] < 0.02 * above), None)
    if y1 is None or above < 0.2:
        return None, None
    rows = ratio[y0:y1 + 1] / above
    start = next(i for i, r in enumerate(rows) if r < 0.97)  # (the fade's first row, with the row above it)
    return rows[max(start - 1, 0):], y0 + max(start - 1, 0)


def crop(shown, path):
    h = shown.shape[0]
    Image.fromarray(shown[int(h * 0.78):int(h * 0.90), :640].astype("uint8")).resize((1280, int(h * 0.12 * 2)), Image.NEAREST).save(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="keep the work here")
    parser.add_argument("--keep-crops", help="save the band's crop of each mode here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "menu_gradient"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    failures = 0

    def check(ok, message):
        nonlocal failures
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        failures += not ok

    steps = {}
    for mode in ("original", "smooth"):
        shown, bare = shot(mode, card, out)
        if args.keep_crops:
            pathlib.Path(args.keep_crops).mkdir(parents=True, exist_ok=True)
            crop(shown, pathlib.Path(args.keep_crops) / f"fade_{mode}.png")
        ratio, y0 = fade_ratio(shown, bare)
        check(ratio is not None and len(ratio) >= 8, f"{mode}: the fade is on screen ({0 if ratio is None else len(ratio)} pixel rows)")
        if ratio is None or len(ratio) < 8:
            continue
        drops = -np.diff(ratio)[:-1]  # (the last step, to the black beyond the fade, is the fade's own end)
        steps[mode] = float(np.abs(drops).max())
        flat = float((np.abs(drops) < FLAT).mean())
        print(f"      {mode}: rows {y0}.. ratio " + " ".join(f"{r:.2f}" for r in ratio), flush=True)
        if mode == "smooth":
            check(ratio[0] > 0.80 and ratio[-1] < 0.25, f"smooth: it starts near the picture ({ratio[0]:.2f}) and ends near black ({ratio[-1]:.2f})")
            check(float(drops.min()) > -RISE_MAX, f"smooth: monotonic: no row brighter than the one above it by {RISE_MAX} ({-float(drops.min()):.3f})")
            check(steps[mode] <= STEP_MAX, f"smooth: no step between pixel rows over {STEP_MAX} of the picture ({steps[mode]:.3f})")
            check(flat <= 0.3, f"smooth: no flat runs ({flat:.2f} of the rows repeat the one above)")
        else:
            check(steps[mode] > STEP_MAX and flat >= 0.5, f"original: the game's bands: steps up to {steps[mode]:.3f} (over {STEP_MAX}), "
                  f"{flat:.2f} of the rows repeat the one above (at least 0.5)")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
