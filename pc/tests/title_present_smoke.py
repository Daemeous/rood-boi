#!/usr/bin/env python3
"""The title menu at the display's rate (T2: pc/docs/plans/2026-12-01-t2-display-rate.md), in 4:3 and in 16:9.

    python3 pc/tests/title_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144]

The cursor moves one row (Down) on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), once with interp_ui_menus 1 (the
default: the menu's outlines and strips are drawn between the game's updates from their published poses) and once with 0 (the game's picture
held between its frames), the same inputs and the same window:

- the game's memory (statics, heap) is the same in both runs;
- the images between the game's updates differ only inside the menu's own box; before the move and from the game's update on every image is the game's;
- the menu changes on most of those images with the glide (the display's rate) and on few without it;
- nothing is drawn away from where the game's own menu goes: no stray pieces of the texture pages beside it (a glide cell that read up to
  the page's edge once ran the texture backwards and drew the pages' contents, mirrored, next to the menu);
- at rest (a burst with no input) the two runs give the same image on every image: nothing is drawn that was not;
- in 16:9 the 4:3 backdrop keeps its width when the internal resolution follows the window (internal_resolution auto changes the targets' size
  once the view is known: the picture the game loaded into its frame buffer was left spread over the whole view, with the menu's pieces,
  placed at 4:3, cut into it as dark rectangles).

Game imagery stays in DIR (keep it out of git). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import numpy as np  # noqa: E402
import present_steps as PS  # noqa: E402
from menu_present_smoke import changes, span  # noqa: E402

failures = []
COUNT = 70
WINDOWS = {"4:3": ("960x720", ""), "16:9": ("1280x720", "widescreen 1")}


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


STRAY_REACH = 24  # game pixels of a 1280-wide picture a glided label may be from where the game's own menu has been
STRAY_PIXELS = 100  # pixels on one image, away from every place the game's menu changes, that may differ from the picture at rest


def dilate(mask, reach):
    """`mask` grown by `reach` pixels each way (a box)."""
    out = mask
    for axis in (0, 1):
        grown = out.copy()
        for k in range(1, reach + 1):
            lo, hi = [slice(None)] * 2, [slice(None)] * 2
            lo[axis], hi[axis] = slice(k, None), slice(None, -k)
            grown[tuple(lo)] |= out[tuple(hi)]
            grown[tuple(hi)] |= out[tuple(lo)]
        out = grown
    return out


def strays(moving, held):
    """The most pixels on one image of `moving` that differ from the picture at rest (held[0]) at a place the game's own menu (the images of
    `held`, the game's picture held between its updates) never changes, within STRAY_REACH of it."""
    rest = held[0].astype(np.int16)
    changed = np.zeros(rest.shape[:2], bool)
    for f in held:
        changed |= (np.abs(f.astype(np.int16) - rest).max(axis=2) > 24)
    reach = max(1, round(STRAY_REACH * rest.shape[1] / 1280))
    allowed = dilate(changed, reach)
    worst = 0
    for f in moving:
        away = (np.abs(f.astype(np.int16) - rest).max(axis=2) > 24) & ~allowed
        worst = max(worst, int(away.sum()))
    return worst


def play(out, card, hz, menus, aspect, move):
    window, settings = WINDOWS[aspect]
    os.environ["ROOD_WINDOW"] = window
    r = PS.Run(out, card, hz, True, checkpoint="title", settings=f"interp_ui_menus {menus}\ninterp_ui_fades 0\n{settings}\n",
               tag=f"title_{aspect.replace(':', '')}_{menus}_{'move' if move else 'rest'}")
    try:
        g = r.g
        g.run(60)
        frames = PS.burst(g, "title", COUNT, (lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60))) if move else (lambda: g.run(60)), r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"])
    finally:
        r.close()


def run(out, card, hz, aspect):
    label = f"title ({aspect})"
    held, held_state = play(out, card, hz, 0, aspect, True)
    moving, moving_state = play(out, card, hz, 1, aspect, True)
    n = min(len(held), len(moving))
    check(n >= 40, f"{label}: both runs gave their images ({len(held)}, {len(moving)})")
    check(held_state == moving_state, f"{label}: the game's memory (statics, heap) is the same with and without the glide")
    lo, hi, box, which = span(moving[:n], held[:n])
    check(len(which) >= 2, f"{label}: the runs differ between the game's updates ({len(which)} images)")
    if len(which) < 2:
        return
    before = sum(1 for i in range(0, lo) if (moving[i] != held[i]).any())
    after = sum(1 for i in range(hi + 1, n) if (moving[i] != held[i]).any())
    check(before == 0 and after == 0, f"{label}: before the glide and from the game's update on every image is the game's ({before} and {after} differ)")
    h, w, _ = held[0].shape
    # (the menu: the title's labels are 160 game pixels wide and a few rows tall; in 16:9 its picture is the 4:3 one narrowed)
    bw, bh = (box[2] - box[0] + 1) / w, (box[3] - box[1] + 1) / h
    print(f"  the images that differ ({len(which)}, {lo}..{hi}) lie in a box of {bw:.2f} x {bh:.2f} of the picture", flush=True)
    check(bw <= 0.4 and bh <= 0.5, f"{label}: they differ only inside the menu's box")
    x0, y0, x1, y1 = box
    piece = np.zeros((y1 - y0 + 1, x1 - x0 + 1), bool)
    for i in which:
        piece |= (moving[i][y0:y1 + 1, x0:x1 + 1] != held[i][y0:y1 + 1, x0:x1 + 1]).any(axis=2)
    m, g = changes(moving, box, which, piece), changes(held, box, which, piece)
    print(f"  on the {len(which)} images between updates the menu changes on {m} with the glide, {g} without", flush=True)
    check(m >= 0.75 * len(which), f"{label}: with the glide the menu changes on most images (the display's rate)")
    check(g <= 0.4 * len(which) + 1, f"{label}: without it only at the game's updates")
    stray = strays(moving[:n], held[:n])
    check(stray <= STRAY_PIXELS, f"{label}: nothing is drawn away from the game's own menu ({stray} stray pixels on the worst image)")
    rest_held, _ = play(out, card, hz, 0, aspect, False)
    rest_moving, _ = play(out, card, hz, 1, aspect, False)
    k = min(len(rest_held), len(rest_moving))
    differ = sum(1 for a, b in zip(rest_held[:k], rest_moving[:k]) if (a != b).any())
    check(k >= 40 and differ == 0, f"{label}: at rest every image is the same with and without the glide ({differ} of {k} differ)")


def logo_span(frame):
    """The first and last columns (fractions of the width) that hold bright pixels in the rows of the logo's glow."""
    h, w, _ = frame.shape
    bright = frame[int(h * 0.28):int(h * 0.52)].max(axis=2).max(axis=0) > 60
    cols = np.nonzero(bright)[0]
    return (cols.min() / w, cols.max() / w) if len(cols) else (1.0, 0.0)


def backdrop_width(out, card, hz, resolution):
    os.environ["ROOD_WINDOW"] = "1280x720"
    r = PS.Run(out, card, hz, True, checkpoint="title", settings=f"widescreen 1\ninternal_resolution {resolution}\n", tag=f"title_res_{resolution}")
    try:
        r.g.run(120)
        frames = PS.burst(r.g, "title", 4, lambda: r.g.run(30), r.dir)
        return logo_span(frames[-1])
    finally:
        r.close()


def run_backdrop(out, card, hz):
    label = "title (16:9, internal resolution)"
    fixed = backdrop_width(out, card, hz, 2)
    auto = backdrop_width(out, card, hz, "auto")
    print(f"  the logo's glow spans {fixed[0]:.3f}..{fixed[1]:.3f} of the width at a set resolution, {auto[0]:.3f}..{auto[1]:.3f} following the window", flush=True)
    check(fixed[0] > 0.10, f"{label}: the 4:3 backdrop is compressed into the middle of the view at a set resolution (left edge {fixed[0]:.3f})")
    check(abs(auto[0] - fixed[0]) < 0.02 and abs(auto[1] - fixed[1]) < 0.02,
          f"{label}: it is the same width when the resolution follows the window ({auto[0]:.3f}..{auto[1]:.3f} against {fixed[0]:.3f}..{fixed[1]:.3f})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--aspects", default="4:3,16:9")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    from rood_rpc import OUT
    out = pathlib.Path(args.out) if args.out else OUT / "title_present"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    os.environ["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    for aspect in args.aspects.split(","):
        run(out, args.card, args.hz, aspect)
    run_backdrop(out, args.card, args.hz)
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
