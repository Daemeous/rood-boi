#!/usr/bin/env python3
"""ui_text's stem darkening (ui_text_stem_darkening, ui_text_darken_full / _none): small lettering's strokes grow, large text is left alone.

    python3 pc/tests/ui_text_darken_smoke.py [--card pc/build/test-saves] [--out DIR]

The Items status view of the first weapon (the stats panel: RANGE, RISK, ATTACK/STR ... and their numbers; the DP / PP gauges' digits), the
classic menus, 4:3, ui_text font, in a small window (SMALL: two window pixels a game pixel, the lettering at about 20 pixels per em) and a
large one (LARGE: eleven, the font's lettering about 130 and the small digits about 80), each presented with the darkening off (0), at its
default and at twice that, the scene held between them:
 - the setting's default is on (RPC ui_text's tunables);
 - small window: the panels' ink (the sum of the brightness above the backdrop's, INK_FLOOR, over the text's rows) rises with the amount,
   off < default < twice, the default by at least MIN_GAIN of what it was off; the pixels away from the lettering (the 3D figure's) are
   the same;
 - large window: the default changes no pixel of the panels (the lettering is past ui_text_darken_none);
 - large window: a ui_text tunable changed and changed back leaves the panels as they were (0 pixels): a change makes every text region
   again, at other places in the UI atlas, and the same texels must draw the same wherever they are.
--out keeps the pictures (game imagery: keep it out of git). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

os.environ.setdefault("ROOD_ARCH", "64")
os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import classic_parity as cp  # noqa: E402

# LARGE is eleven window pixels a game pixel: the panels' free text (the gauges' and the stats' small digits) is drawn as text records since
# bc3017127, with an em of 7 to 8 game pixels, which nine (2880 x 2160) put at 64 to 72 pixels per em, under ui_text_darken_none's 72.
SMALL, LARGE = (640, 480), (3520, 2640)
# Game pixels (320 x 240): the stats panel (ORG/EQP and the rows under it) and the DP / PP gauges' line.
PANELS = {"stats": (200, 135, 320, 200), "gauges": (8, 31, 150, 46)}
INK_FLOOR = 60      # brightness (0..255) above which a pixel counts as lettering
MIN_GAIN = 0.02     # the default's ink over the ink with the darkening off, at least this much more

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def crop(path, size, box):
    f = size[1] / 240.0
    ox = (size[0] - 320 * f) / 2.0
    im = Image.open(path).convert("L")
    return np.asarray(im.crop((int(ox + box[0] * f), int(box[1] * f), int(ox + box[2] * f), int(box[3] * f)))).astype(float)


def ink(a):
    return float(np.clip(a - INK_FLOOR, 0, None).sum())


def shots(out, card, size):
    d = out / f"{size[0]}x{size[1]}"
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    c = d / "card1.mcd"
    save_copy(card, c)
    os.environ.pop("ROOD_SETTINGS", None)
    g = launch_at("save_room", card=c, fast=True, log=d / "game.log",
                  extra_env={"ROOD_WINDOW": f"{size[0]}x{size[1]}", "ROOD_AUDIO": "none", "ROOD_LIGHTS": str(d / "lights"), "ROOD_GI": "0"})
    try:
        default = float(g.call("ui_text")["tunables"]["stem_darkening"])
        g.call("ui_menu", modern=False)
        g.call("settings", apply="ui_text font")
        g.store("vs_main_settings.cursorMemory", 0)
        g.run(20)
        if not cp.status_view_open(g, 0):
            raise RuntimeError("Items: no status view")
        g.run(30)
        g.pause()
        paths = {}
        g.call("redraw")
        paths["before"] = d / "status-before.png"  # (at the default, before any change)
        g.present_screenshot(paths["before"])
        for amount in (0.0, default, 2 * default):
            g.call("ui_text", stem_darkening=amount)
            g.call("redraw")  # (the same frame each time: the figure's idle animation held)
            paths[amount] = d / f"status-{amount:g}.png"
            g.present_screenshot(paths[amount])
        g.call("ui_text", stem_darkening=default)
        g.call("redraw")
        paths["back"] = d / "status-back.png"
        g.present_screenshot(paths["back"])
        return default, paths
    finally:
        g.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out", default=str(OUT / "ui_text_darken"))
    a = ap.parse_args()
    card = pathlib.Path(a.card)
    if not card.exists():
        print(f"SKIP: no test card at {card}")
        return 77
    out = pathlib.Path(a.out)
    default, small = shots(out, card, SMALL)
    check(default > 0, f"ui_text_stem_darkening defaults on ({default:g})")
    off, on, twice = small[0.0], small[default], small[2 * default]
    for name, box in PANELS.items():
        i0, i1, i2 = (ink(crop(p, SMALL, box)) for p in (off, on, twice))
        check(i0 < i1 < i2 and i1 >= i0 * (1 + MIN_GAIN),
              f"{SMALL[0]}x{SMALL[1]} {name}: ink rises with the darkening (off {i0:.0f}, default {i1:.0f} "
              f"(+{100 * (i1 / max(i0, 1) - 1):.1f} %), twice {i2:.0f})")
    figure = (100, 130, 170, 165)  # game pixels: the 3D figure's legs, no lettering
    same = np.array_equal(crop(off, SMALL, figure), crop(on, SMALL, figure))
    check(same, f"{SMALL[0]}x{SMALL[1]}: pixels away from the lettering are unchanged")
    _, large = shots(out, card, LARGE)
    for name, box in PANELS.items():
        a0, a1 = crop(large[0.0], LARGE, box), crop(large[default], LARGE, box)
        changed = int((a0 != a1).sum())
        check(changed == 0, f"{LARGE[0]}x{LARGE[1]} {name}: large lettering unchanged by the default ({changed} pixels differ)")
        back = int((crop(large["before"], LARGE, box) != crop(large["back"], LARGE, box)).sum())
        check(back == 0, f"{LARGE[0]}x{LARGE[1]} {name}: the same after a tunable changed and changed back ({back} pixels differ)")
    print("ui_text_darken_smoke: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
