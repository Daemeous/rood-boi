#!/usr/bin/env python3
"""The enemies' emote balloons draw no bar beside them while they move (the owner's report: a solid bar next to an enemy's "..." balloon,
fixed once for the game's own polygons by flipped_sprite_smoke's rule and back when the balloons became records).

A balloon facing left is a quad whose texels run backwards (U 87 down to 63 over 24 pixels). The PS1 takes a pixel's texel at its top-left
corner (87..64); taken at the pixel's centre it is one texel past the image (86..63), and texel 63 is the grey edge of the next image in the
HUD page: a thin light bar beside the balloon. The game's polygons take the PS1's texels (gpu_hw.c pc_hw_set_flipped_uv); a balloon that
moves between two game frames is drawn from its record's cells (draw_hud_cells, ui_cell), which must take them too.

The opening's first scene on a simulated 144 Hz display (16:9, render_thread 2, the owner's vector bubbles and font text): a balloon over
each actor, the actors walked sideways (hud_marker_present_smoke's emote scene). Every presented image is searched for a thin light-grey
bar, at least 8 game pixels tall, at most 1.5 wide, nothing grey two game pixels to either side, away from the window's edges; none may
be found. The balloons must be seen moving (the record is what draws them then) and shown on at least 20 images.

    ROOD_ARCH=64 python3 pc/tests/emote_edge_smoke.py [--out DIR]
"""
import argparse
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402
from hud_marker_present_smoke import emote, view_box  # noqa: E402

HZ = 144
IMAGES = 184


def bars(frame):
    """Where a thin light-grey bar stands alone in `frame`: (x, y) of each column that has one."""
    scale = frame.shape[0] / 240
    a = frame.astype(np.int16)
    grey = (a.min(axis=2) > 120) & (a.max(axis=2) - a.min(axis=2) < 40)
    gap, tall = int(round(2 * scale)), int(8 * scale)
    side = np.zeros_like(grey)
    side[:, gap:] |= grey[:, :-gap]
    side[:, :-gap] |= grey[:, gap:]
    lone = (grey & ~side).astype(np.int32)
    # (a run of `tall` lone pixels down a column: the sum over a window of that height)
    runs = np.cumsum(np.vstack([np.zeros((1, lone.shape[1]), np.int32), lone]), axis=0)
    full = (runs[tall:] - runs[:-tall]) == tall
    ys, xs = np.nonzero(full)
    found = {}
    for x, y in zip(xs, ys):
        if 2 * gap <= x < lone.shape[1] - 2 * gap:  # (a balloon cut by the window's edge is a sliver there, no bar)
            found.setdefault(int(x), int(y))
    return sorted(found.items())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ.get("ROOD_OUT", "pc/build/emote_edge")))
    args = parser.parse_args()
    os.environ["ROOD_WINDOW"] = "1280x720"
    settings = "view_aspect 16:9\nrender_thread 2\nui_bubbles vector\nui_text_field sdf\n"
    run = PS.Run(args.out.resolve(), None, HZ, True, checkpoint="first_bubble", settings=settings, tag="emote")
    ok = True
    try:
        g = run.g
        g.run(120)
        frames = PS.burst(g, "emote", IMAGES, lambda: emote(g), run.dir)
        if len(frames) != IMAGES:
            raise RuntimeError(f"incomplete burst ({len(frames)} images)")
        # (the balloons are the light grey over the actors, there once the markers are on; they move on the image pairs of the walk)
        box = view_box(frames[0], "centre", -60, 0, 380, 240)
        box = np.s_[box[0], max(box[1].start, 0):box[1].stop]  # (-60 is left of a 16:9 window's edge: not an index from the right)
        light = [np.count_nonzero((f[box].min(axis=2) > 170) & (np.ptp(f[box].astype(np.int16), axis=2) < 24)) for f in frames]
        moved = sum(np.count_nonzero(np.any(a[box] != b[box], axis=2)) >= 12 for a, b in zip(frames, frames[1:]))
        shown = sum(n > min(light) + 200 for n in light)
        print(f"{'PASS' if moved >= 20 and shown >= 20 else 'FAIL'}: the balloons are shown on {shown} images and the picture "
              f"moves on {moved} image pairs (at least 20 each)", flush=True)
        ok &= moved >= 20 and shown >= 20
        Image.fromarray(frames[31]).save(run.dir / "moving.png")  # (for looking: the balloons on their way)
        found = [(i, b) for i, f in enumerate(frames) if (b := bars(f))]
        for i, b in found[:3]:
            Image.fromarray(frames[i]).save(run.dir / f"bar-{i:03d}.png")
        passed = not found
        ok &= passed
        print(f"{'PASS' if passed else 'FAIL'}: no bar beside a balloon on any of {len(frames)} images"
              + ("" if passed else f" (on {len(found)}: image {found[0][0]} at x, y {found[0][1][:4]})"), flush=True)
    finally:
        run.close()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
