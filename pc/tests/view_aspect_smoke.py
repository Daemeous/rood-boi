#!/usr/bin/env python3
"""The picture takes the window's shape (view_aspect auto), at any aspect.

    python3 pc/tests/view_aspect_smoke.py [--out DIR] [--old]   (--old: the build before, widescreen 16:9 only; prints the same numbers)

One session per window shape, the first room from a fixed free-camera pose (golden_frames' scenes), the presented window image:

- the picture's coverage of the window (pixels that are not black bars): 16:9 (1760 x 990), 21:9 (2310 x 990), a tall 1760 x 1216 (1.447)
  and 4:3 (960 x 720) windows; with auto the picture fills each (>= 99.5%); the 4:3 window is untouched by the setting (the same picture
  as view_aspect 4:3);
- Hor+: the 21:9 picture of the same height has the 16:9 picture in its middle (the vertical view is the same, only the sides add):
  the middle crop of the 21:9 image against the 16:9 image, mean difference small (the same pixels, not a stretch);
- the record the game reports (RPC graphics: view.aspect, n, margin) is the window's shape clamped to view_aspect_min and view_aspect_max
  (a window wider than the max shows bars at the sides: view_aspect_max 2.0 at 21:9 covers 2.0 / 2.333 of the window);
- settings files: `widescreen 1` (the old key) is 16:9 and `view_aspect 21:9` the 21:9 record;
- narrower than 4:3 clamps to 4:3 with bars (a 960 x 1024 window).
--out keeps frames (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402
import golden_frames as gf  # noqa: E402

POSE = (768, -900, 836, 180, -20)
SHAPES = {"16:9": (1760, 990), "21:9": (2310, 990), "tall": (1760, 1216), "4:3": (960, 720), "narrow": (960, 1024)}


def session(name, size, args, graphics, settings=""):
    out = args.out / name
    out.mkdir(parents=True, exist_ok=True)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    cfg = out / "settings.cfg"
    cfg.write_text(settings)
    env = {"ROOD_WINDOW": f"{size[0]}x{size[1]}", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0", "ROOD_SCALE": "2", "ROOD_SETTINGS": str(cfg)}
    os.environ.pop("ROOD_SETTINGS", None)
    game = Game.launch(fast=True, log=out / "game.log", extra_env=env)
    try:
        game.wait_title()
        options = {**gf.DEFAULTS, "scale": 2, "filter": 0, "aa": False, **graphics}
        if settings:
            options.pop("widescreen")  # (the settings file's own shape stands)
        game.call("graphics", **options)
        vsync = game.status()["vsync"]
        game.run(8 - vsync % 8)
        start = game.status()["vsync"]
        game.press("start", vsyncs=4, settle=0)
        game.run(start + gf.FIRST_ROOM - game.status()["vsync"])
        x, y, z, yaw, pitch = POSE
        game.call("editor_camera", x=x, y=y, z=z, yaw=yaw, pitch=pitch)
        game.run(gf.SETTLE + 4)
        image = gf.settled(game, out / "frame")
        info = game.call("graphics")
        game.call("editor_camera", off=1)
    finally:
        game.close()
        shutil.rmtree(lights, ignore_errors=True)
    return image, info


def coverage(image):
    """(share of the window the picture covers, its rectangle x0, y0, x1, y1): bars are rows and columns of exact black."""
    lit = image.max(axis=2) > 0
    cols, rows = np.where(lit.any(axis=0))[0], np.where(lit.any(axis=1))[0]
    x0, x1, y0, y1 = int(cols[0]), int(cols[-1]) + 1, int(rows[0]), int(rows[-1]) + 1
    return (x1 - x0) * (y1 - y0) / (image.shape[0] * image.shape[1]), (x0, y0, x1, y1)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path)
    parser.add_argument("--old", action="store_true", help="the build before: widescreen on (16:9) in every window")
    args = parser.parse_args()
    keep = args.out is not None
    args.out = args.out or pathlib.Path(tempfile.mkdtemp(prefix="view-aspect-", dir=OUT))
    fails = []

    def check(ok, text):
        print(("ok   " if ok else "FAIL ") + text)
        if not ok:
            fails.append(text)

    results = {}
    for name, size in SHAPES.items():
        if args.old:
            graphics = {"widescreen": name != "4:3"}
        else:
            graphics = {"view_aspect": "auto"}
        image, info = session(name, size, args, graphics)
        share, rect = coverage(image)
        results[name] = (image, share, rect, info)
        print(f"{name:7} window {size[0]}x{size[1]} ({size[0] / size[1]:.3f}): picture {rect[2] - rect[0]}x{rect[3] - rect[1]} at {rect[0]},{rect[1]}, "
              f"covers {share * 100:.1f}% of the window; view {info.get('view')}")
    if args.old:
        return 0
    for name in ("16:9", "21:9", "tall"):
        check(results[name][1] >= 0.995, f"{name}: the picture fills the window ({results[name][1] * 100:.1f}%)")
    w, h = SHAPES["21:9"]
    check(abs(results["21:9"][3]["view"]["aspect"] - w / h) < 1e-3, f"21:9: the record's shape is the window's ({results['21:9'][3]['view']['aspect']:.4f})")
    check(results["21:9"][3]["view"]["margin"] > results["16:9"][3]["view"]["margin"] > 0, "21:9 shows more beyond the 4:3 screen than 16:9: margin "
          f"{results['21:9'][3]['view']['margin']} vs {results['16:9'][3]['view']['margin']}")
    # Hor+: the 21:9 picture's middle is the 16:9 picture
    a, b = results["16:9"][0].astype(np.int16), results["21:9"][0].astype(np.int16)
    left = (b.shape[1] - a.shape[1]) // 2
    mid = b[:, left:left + a.shape[1]]
    mean = float(np.abs(mid - a).mean())
    check(mean < 6.0, f"21:9 holds the 16:9 picture in its middle (mean difference {mean:.2f})")
    # 4:3 window: the setting does not change the picture
    c, c_info = session("4:3-setting", SHAPES["4:3"], args, {"view_aspect": "4:3"})
    d = float(np.abs(c.astype(np.int16) - results["4:3"][0].astype(np.int16)).mean())
    check(d < 0.5, f"a 4:3 window is the same with view_aspect auto and 4:3 (mean difference {d:.2f})")
    check(results["4:3"][3]["view"]["n"] == 0, "4:3 window: the record is 4:3 (n 0)")
    # settings files: the old key reads as before, the new one names a ratio
    legacy, legacy_info = session("legacy", SHAPES["4:3"], args, {}, "widescreen 1\n")
    check(legacy_info["view"]["n"] == 250000 and legacy_info["view"]["mode"] == 1, f"settings `widescreen 1` is 16:9 ({legacy_info['view']})")
    share, rect = coverage(legacy)
    check(abs((rect[2] - rect[0]) / (rect[3] - rect[1]) - 16 / 9) < 0.01, "... a 16:9 picture with bars above and below in the 4:3 window")
    named, named_info = session("named", SHAPES["21:9"], args, {}, "view_aspect 21:9\n")
    check(named_info["view"]["n"] == 428571, f"settings `view_aspect 21:9` is the 21:9 record ({named_info['view']})")
    # narrower than 4:3 clamps to 4:3
    check(results["narrow"][3]["view"]["n"] == 0, f"960x1024: the record clamps to 4:3 (aspect {results['narrow'][3]['view']['aspect']:.3f})")
    share, rect = results["narrow"][1:3]
    check(abs((rect[2] - rect[0]) / (rect[3] - rect[1]) - 4 / 3) < 0.01, "960x1024: the picture is 4:3 with bars above and below")
    # the max clamps the shape: bars at the sides
    e, e_info = session("max", SHAPES["21:9"], args, {"view_aspect": "auto", "view_aspect_max": 2.0})
    share, rect = coverage(e)
    check(abs((rect[2] - rect[0]) / (rect[3] - rect[1]) - 2.0) < 0.01, f"view_aspect_max 2.0 at 21:9: a 2.0 picture with bars at the sides ({(rect[2] - rect[0]) / (rect[3] - rect[1]):.3f})")
    if not keep:
        shutil.rmtree(args.out, ignore_errors=True)
    print("PASS" if not fails else f"FAIL: {len(fails)} checks")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
