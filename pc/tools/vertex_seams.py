#!/usr/bin/env python3
"""Seams: pixels no room surface covers inside a room, at 4x internal resolution, with and without vertex snapping.

    python3 pc/tools/vertex_seams.py [--out DIR] [--rooms 9:17,48:21,...] [--card pc/build/test-saves]

For each room (warped to from the save card, Ashley's own camera) the depth view (the graphics setting show_depth: far
is black, a surface log-grey) is taken with vertex_snap 1 (the PS1's whole-unit view positions) and 0 (smooth), and the
pixels left black that touch a surface on both sides are counted: a seam is a gap one or two internal pixels wide
between polygons of the room, a doorway or the room's far end is not (black with no surface across it). The pictures
(--out) are the colour view and the depth view of each.

Reports per room: seam pixels with snapping and without, and the share of the picture."""
import argparse
import pathlib
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))

ROOMS = [(9, 17), (9, 18), (48, 21), (45, 0), (34, 0), (32, 3), (20, 0), (13, 4)]
SETTINGS = {"scale": 4, "filter": 2, "aspect": 0, "widescreen": False, "perspective": True, "show_depth": False,
            "interpolate": False, "aa": True, "texture_filter": False, "gi": False, "rt_shadows": False}


def seam_pixels(depth, width=3):
    """The black pixels of a depth view that a closing along a row or a column fills: gaps of at most `width` pixels
    between surface on both sides (a gap between polygons), not an opening or the room's far end."""
    far = depth.max(axis=2) < 4
    ui = (depth[..., 0] > 140) & (depth[..., 1] < 20)
    solid = ~far & ~ui
    gaps = np.zeros(far.shape, bool)
    for axis in (0, 1):
        structure = np.ones((width + 1, 1), bool) if axis == 0 else np.ones((1, width + 1), bool)
        gaps |= ndimage.binary_closing(solid, structure=structure) & far
    return gaps


def capture(game, path):
    import golden_frames as gf
    return gf.settled(game, path)


def measure(game, out, zone, room, report):
    from analog_common import warp
    if not warp(game, zone, room):
        report(f"zone {zone} room {room}: warp failed")
        return None
    game.call("editor_camera", off=1)
    results = {}
    for snap in (1, 0):
        pictures = {}
        for depth in (False, True):
            game.call("graphics", **{**SETTINGS, "show_depth": depth, "vertex_snap": snap})
            game.run(8)
            pictures[depth] = capture(game, out / "capture.png")
        seams = seam_pixels(pictures[True])
        results[snap] = int(seams.sum())
        stem = f"z{zone}r{room}-snap{snap}"
        Image.fromarray(pictures[False]).save(out / f"{stem}.png")
        marked = pictures[True].copy()
        marked[seams] = (255, 0, 0)
        Image.fromarray(marked).save(out / f"{stem}-depth.png")
        results[f"share{snap}"] = seams.mean()
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", help="output directory (default pc/build/tests/vertex_seams_tool)")
    parser.add_argument("--rooms", default=",".join(f"{z}:{r}" for z, r in ROOMS))
    parser.add_argument("--card", default=None)
    args = parser.parse_args()
    from analog_common import field_game, prepare
    from test_saves import default_save  # noqa: E402
    from rood_rpc import OUT
    out = pathlib.Path(args.out) if args.out else OUT / "vertex_seams_tool"
    out.mkdir(parents=True, exist_ok=True)
    ready = prepare(args.card or str(default_save()), str(out), "vertex-seams")
    if not ready:
        return 77
    _, card = ready
    game = field_game(out, card)
    rows = []
    try:
        for spec in args.rooms.split(","):
            zone, room = (int(x) for x in spec.split(":"))
            r = measure(game, out, zone, room, print)
            if r:
                rows.append((zone, room, r))
                print(f"zone {zone:2d} room {room:2d}: seam pixels snapped {r[1]:6d} ({r['share1'] * 100:.3f}%), smooth {r[0]:6d} ({r['share0'] * 100:.3f}%)",
                      flush=True)
    finally:
        game.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
