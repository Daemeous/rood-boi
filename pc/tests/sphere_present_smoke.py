#!/usr/bin/env python3
"""The battle targeting sphere at the display's rate (T2 slice 3: pc/docs/plans/2026-12-01-t2-display-rate.md; setting native_sphere): the sphere's wire is a
world object drawn from the game's state (the shape's points, the matrix that turns them, where it is): an image between two game frames shows it with
the shape's own animation lerped between the two ticks and the image's camera applied; at the game's frames the picture is the game's.

    python3 pc/tests/sphere_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--pics DIR]

The save room: weapon drawn, Circle into the sphere. The route is played twice on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every
run), with native_sphere 1 (the default) and 0 (the game's lines, once per game frame), the same inputs, the burst of images compared:

- the game's memory (RPC snapshot hash: statics, heap, overlays) is the same in both runs;
- before the sphere starts to move and from its last game frame on every image of the two runs is the same;
- the images that differ lie around the sphere (not the whole picture);
- the wire changes on most image pairs with the native sphere (the display's rate) and only at the game's frames without it (the green wire's
  changes a second): this is the check that fails on the stepping path;
- at a game frame the renderer's draw of the sphere from its records (RPC redraw, t = 1) is the game's picture: the differing pixels, as a share of the wire's, reported.

--pics DIR keeps the images that differ: game imagery, keep it out of git. SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import numpy as np  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402

failures = []
COUNT = 160
BOX = (0.02, 0.0, 0.92, 0.92)  # where the sphere is (picture fractions): it is as large as the picture's 3D


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def green(c):
    """The wire's own colour (the shape's inner ring is red, the sphere green); the picture's figure and gauges lie outside the box."""
    return (c[..., 1] > 120) & (c[..., 0] < 110) & (c[..., 2] < 110)


def grab(g, path):
    """The next presented image of the (paused) game."""
    from rood_rpc import wait_for_file
    from PIL import Image
    ppm = pathlib.Path(path).with_suffix(".ppm")
    ppm.unlink(missing_ok=True)
    g.call("present_dump", path=str(ppm))
    wait_for_file(ppm, 20)
    return np.asarray(Image.open(ppm).convert("RGB")).astype(np.int16)


def play(out, card, hz, native, instants=None):
    r = PS.Run(out, card, hz, True, settings=f"native_sphere {native}\n", tag=f"sphere_{native}")
    try:
        g = r.g
        g.run(60)
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(100)
        g.call("input", buttons=["circle"], vsyncs=3)
        frames = PS.burst(g, "sphere", COUNT, lambda: g.run(COUNT // 4 + 10), r.dir)
        h = g.call("snapshot", action="hash")
        if instants is not None:
            # A game frame's own moment: the newest frame as drawn, and the renderer's draw of it again from the sphere's records (RPC redraw, as recorded: the image at t = 1).
            for k in range(8):
                g.run(2)
                g.wait_presents(2)
                raw = grab(g, r.dir / f"raw{k}")
                g.call("redraw")
                g.wait_presents(2)
                instants.append((raw, grab(g, r.dir / f"redrawn{k}")))
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


def save_pics(pics, name, frames, which):
    from PIL import Image
    d = pathlib.Path(pics) / name
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for i in which:
        Image.fromarray(frames[i]).save(d / f"{i:03d}.png")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the images here")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/sphere_present")).resolve() / "sphere_present"
    out.mkdir(parents=True, exist_ok=True)
    held_instants = []
    held, held_state = play(out, args.card, args.hz, 0, held_instants)
    instants = []
    moving, moving_state = play(out, args.card, args.hz, 1, instants)
    n = min(len(held), len(moving))
    check(n >= 100, f"both runs gave their images ({len(held)}, {len(moving)})")
    check(held_state == moving_state, "the game's memory (statics, heap, overlays) is the same with and without the native sphere")
    differ = [i for i in range(n) if (moving[i] != held[i]).any()]
    check(len(differ) >= 20, f"the runs differ between the game's frames ({len(differ)} images)")
    if len(differ) < 20:
        return 1
    lo, hi = differ[0], differ[-1]
    before = sum(1 for i in range(lo) if (moving[i] != held[i]).any())
    after = sum(1 for i in range(hi + 1, n) if (moving[i] != held[i]).any())
    check(before == 0 and after == 0, f"before the sphere moves and after its last game frame every image is the game's ({before} and {after} differ)")
    h, w, _ = held[0].shape
    box = [10 ** 9, 10 ** 9, -1, -1]
    for i in differ:
        ys, xs = np.nonzero((moving[i] != held[i]).any(axis=2))
        box = [min(box[0], xs.min()), min(box[1], ys.min()), max(box[2], xs.max()), max(box[3], ys.max())]
    inside = box[0] >= BOX[0] * w and box[1] >= BOX[1] * h and box[2] <= BOX[2] * w and box[3] <= BOX[3] * h
    check(inside, f"they differ only around the sphere (x {box[0] / w:.2f}..{box[2] / w:.2f}, y {box[1] / h:.2f}..{box[3] / h:.2f} of the picture)")
    # The sphere's moving span: from the first game frame that changed it to the last, in both runs.
    first, last = lo, hi + 1
    changed, pairs, per_second = PS.track_mask(moving[first:last], BOX, args.hz, green)
    held_changed, held_pairs, held_per_second = PS.track_mask(held[first:last], BOX, args.hz, green)
    print(f"  the wire changes {per_second} a second with the native sphere ({changed} of {pairs} image pairs), {held_per_second} without", flush=True)
    check(per_second >= 100.0, f"with the native sphere the wire changes on most images ({per_second} a second)")
    check(held_per_second <= 45.0, f"without it only at the game's frames ({held_per_second} a second)")
    # A game frame's own moment (RPC redraw: the newest frame drawn again from the records at t = 1) against the frame as the game drew it: the differing pixels as a share of the
    # wire's, line by line the raster of a 3D line (the game's integer GTE ends against the renderer's floats). The image before the frame is the game's own frame at the tick.
    # Each game frame in the two runs (same frames: the game's memory is the same): the picture as the game drew it, and drawn again at t = 1 from the sphere's records.
    # The differing pixels are counted against the wire's own pixels; the lines are drawn by the same raster at the recorded ends, so they should be none.
    pairs = list(zip(instants, held_instants))
    def share(a, b_):
        wire = green(a[int(BOX[1] * h):int(BOX[3] * h), int(BOX[0] * w):int(BOX[2] * w)]).sum()
        return (a != b_).any(axis=2).sum() / max(wire, 1)
    raw_shares = [share(m[0], g[0]) for m, g in pairs]
    redrawn_shares = [share(m[1], g[1]) for m, g in pairs]
    if pairs:
        print(f"  at {len(pairs)} game frames: the picture as drawn differs between the runs in {max(raw_shares) * 100:.2f}% of the wire's pixels at most, "
              f"the picture drawn again at t = 1 from the sphere's records in {max(redrawn_shares) * 100:.2f}%", flush=True)
    check(len(pairs) >= 4 and max(raw_shares) <= 0.02, "at a game frame the picture the game drew is the same with and without the native sphere")
    check(len(pairs) >= 4 and max(redrawn_shares) <= 0.02, "at a game frame the sphere drawn again from its records (t = 1) is the picture of the stepping lines, to a line's raster")
    if args.pics:
        save_pics(args.pics, "native", moving[:n], range(lo, min(hi + 1, lo + 24)))
        save_pics(args.pics, "held", held[:n], range(lo, min(hi + 1, lo + 24)))
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
