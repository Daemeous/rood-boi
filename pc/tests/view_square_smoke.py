#!/usr/bin/env python3
"""The picture is as sharp across as it is down (T6 V4): square pixels at any shape.

    python3 pc/tests/view_square_smoke.py [--out DIR]

The internal resolution (internal_resolution auto: one internal pixel per window pixel or finer) is chosen from the view's height over the
display's; a wider picture stretched `320 * scale` columns over the window's width has columns wider than its rows. With view_square 1 the
scale also meets the width. One session per window shape and per setting (view_square 0, the height alone, is the build before), render
thread 2, the first room from a fixed free-camera pose, the presented window image:

- the window pixels one internal column covers (window width / (320 * scale)) and one internal row (window height / (224 * scale)): at 21:9
  the columns were wider than the rows; with view_square 1 it is at most 1;
- the measured width of the hard horizontal edges (10-90% rise of the strongest luma steps along a row, median in window pixels): at 21:9 it
  falls with view_square 1, and a horizontal edge is no wider than a vertical one's measure at the scale the game chose;
- 4:3 is identical with either setting (the same scale, the same picture); 16:9 is no softer.
--out keeps frames (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import re
import shutil
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402
import golden_frames as gf  # noqa: E402

POSE = (768, -900, 836, 180, -20)
SHAPES = {"21:9": (2310, 990), "16:9": (1760, 990), "4:3": (960, 720)}


def session(name, size, square, args):
    out = args.out / name
    out.mkdir(parents=True, exist_ok=True)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    cfg = out / "settings.cfg"
    cfg.write_text(f"view_aspect auto\nview_square {square}\nrender_thread 2\ninternal_resolution auto\ninternal_resolution_hold 0\n")
    env = {"ROOD_WINDOW": f"{size[0]}x{size[1]}", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0", "ROOD_SETTINGS": str(cfg)}
    os.environ.pop("ROOD_SETTINGS", None)
    log = out / "game.log"
    game = Game.launch(fast=True, log=log, extra_env=env)
    try:
        game.wait_title()
        options = {**gf.DEFAULTS, "scale": 0, "filter": 1, "aa": False, "view_aspect": "auto"}
        options.pop("widescreen")
        game.call("graphics", **options)
        vsync = game.status()["vsync"]
        game.run(8 - vsync % 8)
        start = game.status()["vsync"]
        game.press("start", vsyncs=4, settle=0)
        game.run(start + gf.FIRST_ROOM - game.status()["vsync"])
        x, y, z, yaw, pitch = POSE
        game.call("editor_camera", x=x, y=y, z=z, yaw=yaw, pitch=pitch)
        game.run(gf.SETTLE + 20)
        image = gf.settled(game, out / "frame")
        game.call("editor_camera", off=1)
    finally:
        game.close()
        shutil.rmtree(lights, ignore_errors=True)
    scales = re.findall(r"internal resolution (\d+)x", log.read_text(errors="replace"))
    return image, int(scales[-1]) if scales else None


def luma(image):
    return image.astype(np.float32) @ np.array([0.299, 0.587, 0.114], np.float32)


def edge_width(image, axis, step=24.0, cap=12):
    """Median 10-90% rise width (window pixels) of the hard luma steps along `axis` (1: a row's, horizontal edges; 0: a column's)."""
    lum = luma(image)
    if axis == 0:
        lum = lum.T
    d = np.diff(lum, axis=1)
    mag = np.abs(d)
    widths = []
    rows, cols = np.where((mag[:, 2:-2] >= step) & (mag[:, 2:-2] >= mag[:, 1:-3]) & (mag[:, 2:-2] >= mag[:, 3:-1]))
    for r, c in list(zip(rows, cols + 2))[::max(1, len(rows) // 4000)]:
        sign = np.sign(d[r, c])
        lo = c
        while lo > 0 and d[r, lo - 1] * sign > 0 and c - lo < cap:
            lo -= 1
        hi = c
        while hi < d.shape[1] - 1 and d[r, hi + 1] * sign > 0 and hi - c < cap:
            hi += 1
        total = float(np.abs(d[r, lo:hi + 1]).sum())
        if total < 2 * step:
            continue
        # the 10-90% span: where the cumulative rise crosses 10% and 90%, linearly between samples
        cum = np.concatenate([[0.0], np.cumsum(np.abs(d[r, lo:hi + 1])) / total])
        widths.append(float(np.interp(0.9, cum, np.arange(len(cum))) - np.interp(0.1, cum, np.arange(len(cum)))))
    return float(np.median(widths)) if widths else float("nan"), len(widths)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path)
    args = parser.parse_args()
    keep = args.out is not None
    args.out = args.out or pathlib.Path(tempfile.mkdtemp(prefix="view-square-", dir=OUT))
    fails = []

    def check(ok, text):
        print(("ok   " if ok else "FAIL ") + text)
        if not ok:
            fails.append(text)

    got = {}
    for name, size in SHAPES.items():
        for square in (0, 1):
            image, scale = session(f"{name.replace(':', 'x')}-sq{square}", size, square, args)
            col, row = size[0] / (320 * scale), size[1] / (224 * scale)
            hw, hn = edge_width(image, 1)
            vw, vn = edge_width(image, 0)
            got[name, square] = (image, scale, col, row, hw, vw)
            print(f"{name:5} view_square {square}: scale {scale}x, a column covers {col:.2f} window px and a row {row:.2f}; "
                  f"edge width across {hw:.2f} px ({hn} edges), down {vw:.2f} px ({vn})")
    for name in SHAPES:
        old, new = got[name, 0], got[name, 1]
        print(f"{name:5} edge width across {old[4]:.2f} -> {new[4]:.2f} window px; column/row {old[2] / old[3]:.2f} -> {new[2] / new[3]:.2f}")
    a, b = got["21:9", 0], got["21:9", 1]
    check(a[2] > 1.0 and b[2] <= 1.0, f"21:9: an internal column covers {a[2]:.2f} window px before and {b[2]:.2f} with view_square (at most 1: sharp)")
    check(b[4] < a[4], f"21:9: hard edges are narrower across ({a[4]:.2f} -> {b[4]:.2f} window px)")
    c, d = got["16:9", 0], got["16:9", 1]
    check(d[2] <= c[2] and d[4] <= c[4] + 0.01, f"16:9 is no softer: a column covers {c[2]:.2f} -> {d[2]:.2f} window px, edges {c[4]:.2f} -> {d[4]:.2f}")
    e, f = got["4:3", 0], got["4:3", 1]
    same = e[1] == f[1] and np.array_equal(e[0], f[0])
    check(same, f"4:3 is the same picture with either setting (scale {e[1]}x and {f[1]}x, identical pixels: {same})")
    if not keep:
        shutil.rmtree(args.out, ignore_errors=True)
    print("PASS" if not fails else f"FAIL: {len(fails)} checks")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
