#!/usr/bin/env python3
"""The tone curves keep a colour's ratios (pc/shaders/vulkan/post_grade.glsl pg_tonemap; pc/docs/Post_Processing.md,
step 9): bent channel by channel, a bright warm surface turned pale (its R and G met at the shoulder while B lagged)
and its texture's colour went with it, while a relief's dip came back down the curve with its colour.

    python3 pc/tests/tonemap_ratio_smoke.py [--card SAVES] [--shots DIR]

The save room (checkpoint `save_room`), 960 x 720, internal resolution 4x, no path tracing, every other post effect
neutral (manual exposure, no bloom or LUT, grading only where named). One paused frame drawn again under each setting, so the pixels
line up; the 3D only (the depth view's mask).

For each tonemapper that bends a curve (aces, agx, filmic, neutral):
- ratios: the same frame at exposure 0 and +3 EV. Saturated texels (linear R/B >= 1.6, B not near black) that stay
  below white at +3 keep their R/B: the median |ln((R/B) at +3 / (R/B) at 0)| is at most 0.06 (channel by channel it
  is several times that: measured filmic 0.35, aces 0.74, agx 1.13, neutral 0.42; kept about 0.012);
- white: with white at 1, +4 EV and the grade's gain at 16 (light 4096 times exposure 0's), the texels whose every
  channel is at least 0.1 (display) under filmic at exposure 0, every channel past 4 x white, reach white (every
  channel 250 or more) for 98% of them (aces, agx, filmic: Khronos PBR Neutral by its design turns a saturated
  colour white only slowly, channel by channel too, so it is not asked).
Reinhard (on luminance) and None (the original picture) are not bent here.
"""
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
from rood_rpc import OUT, wait_for_file  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

WINDOW = "960x720"
RATIO_BAND = 0.06  # median |ln(ratio change)|: kept about 0.012, channel by channel 0.35 (filmic) to 1.1 (agx)
WHITE_SHARE = 0.98
failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def capture(game, path, timeout=20):
    ppm = path.with_suffix(".ppm")
    ppm.unlink(missing_ok=True)
    game.call("present_dump", path=str(ppm))
    wait_for_file(ppm, timeout)
    image = np.asarray(Image.open(ppm).convert("RGB")).astype(np.float32)
    ppm.unlink()
    return image


def drawn(game, path, **values):
    """Only these values in the gameplay layer, the paused frame drawn again."""
    game.call("post", layer="gameplay", clear="all", set=values, snap=True)
    game.wait_presents(2)
    game.call("redraw")
    game.wait_presents(4)
    return capture(game, path)


def linear(image):
    return (np.maximum(image, 0.5) / 255.0) ** 2.2


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--shots", help="save the pictures here (game imagery: keep them local)")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print(f"skip: no saves {card}: the save room is needed")
        return 0
    out = OUT / "tonemap_ratio"
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots) if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="tonemap-", dir=out))
    (work / "lights").mkdir()
    env = {"ROOD_WINDOW": WINDOW, "ROOD_LIGHTS": str(work / "lights"), "ROOD_GI": "0", "ROOD_SCALE": "4"}
    os.environ.pop("ROOD_SETTINGS", None)
    game = launch_at("save_room", card=str(card), fast=True, log=out / "game.log", extra_env=env)
    try:
        game.call("graphics", aa="fxaa")
        game.call("graphics", show_depth=True)
        game.wait_presents(2)
        game.call("redraw")
        game.wait_presents(4)
        depth = capture(game, out / "depth")
        game.call("graphics", show_depth=False)
        ui = (depth[..., 0] > 140) & (depth[..., 1] < 20) & (depth[..., 2] > 140)
        solid = ~ui & (depth.max(axis=2) >= 4)
        check(solid.mean() > 0.3, f"mask: {solid.mean() * 100:.0f}% of the picture is 3D")
        lit = None  # every channel lit (filmic at exposure 0): far past white under the far setting
        for tm in ("filmic", "aces", "agx", "neutral"):
            lo = drawn(game, out / "lo", tonemapper=tm, exposure=0)
            hi = drawn(game, out / "hi", tonemapper=tm, exposure=3)
            far = drawn(game, out / "far", tonemapper=tm, exposure=4, tonemap_white=1, gain=[4, 4, 4, 4])
            if lit is None:
                lit = solid & (lo.min(axis=2) >= 26)
            if shots:
                for name, image in (("lo", lo), ("hi", hi), ("far", far)):
                    Image.fromarray(image.astype(np.uint8)).save(shots / f"{tm}-{name}.png")
            l, h = linear(lo), linear(hi)
            # Saturated warm texels, B well above the 8-bit floor, below white at +3 (no channel near 255).
            pick = (solid & (lo[..., 2] >= 40) & (l[..., 0] / l[..., 2] >= 1.6) & (hi.max(axis=2) <= 240)
                    & (lo.max(axis=2) >= 60))
            n = int(pick.sum())
            if n < 200:
                check(False, f"{tm}: only {n} saturated texels to measure (needs 200)")
                continue
            change = np.abs(np.log((h[..., 0] / h[..., 2])[pick]) - np.log((l[..., 0] / l[..., 2])[pick]))
            median = float(np.median(change))
            check(median <= RATIO_BAND, f"{tm}: R/B kept from 0 to +3 EV over {n} saturated texels: median "
                  f"|ln change| {median:.3f} (band {RATIO_BAND}), mean R/B {np.exp(np.log((l[..., 0] / l[..., 2])[pick]).mean()):.2f}"
                  f" -> {np.exp(np.log((h[..., 0] / h[..., 2])[pick]).mean()):.2f}")
            if tm == "neutral":
                continue
            m = int(lit.sum())
            share = float((far[lit].min(axis=1) >= 250).mean()) if m else 0.0
            check(m >= 200 and share >= WHITE_SHARE, f"{tm}: far above white reaches white: {share * 100:.1f}% of "
                  f"{m} texels (needs {WHITE_SHARE * 100:.0f}% of 200 or more)")
    finally:
        game.close()
    text = pathlib.Path(game.log).read_text(errors="replace")
    bad = [line for line in text.splitlines() if "validation:" in line or "[crash]" in line
           or ("shader" in line and "error" in line.lower())]
    check(not bad, "no crash, shader error or validation message" + (f": {bad[:3]}" if bad else ""))
    shutil.rmtree(work, ignore_errors=True)
    if failures:
        print(f"FAIL: {len(failures)} checks failed")
        return 1
    print("PASS: the tone curves keep a colour's ratios and still reach white")
    return 0


if __name__ == "__main__":
    sys.exit(main())
