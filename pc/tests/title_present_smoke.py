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
  placed at 4:3, cut into it as dark rectangles);
- in 16:9 with the resolution following the window, Continue's list of saves is the picture it is at a set resolution: the resolution changes
  as the title gives way to the list, and the title's backdrop, compressed again there at the title's display while the list's texture pages
  and palettes already lay in it, once left stray texels beside the rows and a red box under the hand;
- the area behind the menu is the backdrop (the title's own erase patch is the backdrop's texels, not a second picture: a darker panel
  with the ring's lines and text cut off at its edges once sat there): once the menu is in, no pixel of that area is darker than it was
  before the menu came in.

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


def load_list(out, card, hz, resolution):
    """Continue's list of saves (16:9), its last presented image."""
    os.environ["ROOD_WINDOW"] = "1280x720"
    r = PS.Run(out, card, hz, True, checkpoint="title", settings=f"widescreen 1\ninternal_resolution {resolution}\n", tag=f"load_list_{resolution}")
    try:
        r.g.press("start", vsyncs=4, settle=60)
        r.g.press("circle", vsyncs=4, settle=200)  # Continue: the list of saves
        frame = PS.burst(r.g, "list", 4, lambda: r.g.run(30), r.dir)[-1]
        (r.dir / "list.ppm").write_bytes(b"P6\n%d %d\n255\n" % (frame.shape[1], frame.shape[0]) + frame.tobytes())  # (game imagery: not for git)
        return frame
    finally:
        r.close()


def run_load_list(out, card, hz):
    label = "Continue's list (16:9, internal resolution)"
    fixed, auto = (load_list(out, card, hz, res) for res in (2, "auto"))

    def cells(f):  # (8 x 8 window pixels a cell: the two resolutions' text and edges are not the same to the pixel)
        h, w = f.shape[0] // 8 * 8, f.shape[1] // 8 * 8
        return f[:h, :w].astype(np.float32).reshape(h // 8, 8, w // 8, 8, 3).mean(axis=(1, 3))
    stray = int((np.abs(cells(fixed) - cells(auto)).max(axis=2) > 24).sum())  # (44 of 14400 with the fix, 2739 with the title redrawn into the list)
    print(f"  {stray} cells of 8 x 8 pixels differ between the list at a set resolution and following the window", flush=True)
    check(fixed.mean() > 8, f"{label}: the list is on screen (mean level {fixed.mean():.1f})")
    check(stray <= 200, f"{label}: the same picture whether the resolution is set or follows the window ({stray} cells differ)")


# The menu's erase patch (the game's two 160 x 64 sprites at 176,256 and 176,320 of the 512 x 480 picture, which shows from 8 rows above the draw area's top).
MENU_BOX = (176, 264, 336, 380)  # x0, y0, x1, y1 of the patch in the picture (the copyright's rows, from 384, left out)
COPYRIGHT_BOX = (170, 384, 342, 396)  # the top of the copyright line (picture pixels: the rows the patch's lowest ones lie on)
DARKER = 12  # a channel this much (0..255) darker than the backdrop alone: the menu's labels only ever add light


def backdrop_pictures(out, card, hz, window, settings, tag):
    """The title's picture before the menu's items come in (vsync ~770: the logo and the copyright) and with the menu in (vsync 960)."""
    os.environ["ROOD_WINDOW"] = window
    r = PS.Run(out, card, hz, True, checkpoint="developer_end", settings=settings, tag=tag)
    try:
        g = r.g
        g.run(74)  # (the picture and the copyright, held: from vsync ~780 the copyright fades in and the menu's items follow)
        before = PS.burst(g, "before", 3, lambda: g.run(4), r.dir)[-1]
        g.run(186)
        after = PS.burst(g, "after", 3, lambda: g.run(4), r.dir)[-1]
        for name, frame in (("before", before), ("after", after)):  # (kept for a look: game imagery, not for git)
            (r.dir / f"{name}.ppm").write_bytes(b"P6\n%d %d\n255\n" % (frame.shape[1], frame.shape[0]) + frame.tobytes())
        return before, after
    finally:
        r.close()


def box_blur(plane, k):
    pad = np.pad(plane, ((k, k), (k, k)), mode="edge")
    c = pad.cumsum(axis=0).cumsum(axis=1)
    c = np.pad(c, ((1, 0), (1, 0)))
    n = 2 * k + 1
    return (c[n:, n:] - c[:-n, n:] - c[n:, :-n] + c[:-n, :-n])[:plane.shape[0], :plane.shape[1]] / (n * n)


def area_of(before, after, box, ring=0, both=False, level=DARKER, blur=0):
    """The share of `box` (picture pixels; its `ring` outermost pixels only when `ring`) where `after` differs from `before` by more than DARKER
    after a blur: only where it is darker, or either way with `both`."""
    h, w, _ = before.shape
    sy = h / 480.0
    scale_x = sy * 4 / 3 * 480 / 512  # window pixels per picture pixel across
    left = (w - 4 / 3 * h) / 2
    x0, y0, x1, y1 = box
    xs, xe = int(left + x0 * scale_x), int(left + x1 * scale_x)
    ys, ye = int(y0 * sy), int(y1 * sy)
    k = blur or max(3, round(sy * 4))  # (the picture is not the same to the pixel in both: a box of a few pixels, so only an area's level counts)
    a, b = (np.stack([box_blur(f[:, :, c].astype(np.float32), k) for c in range(3)], axis=2)[ys:ye, xs:xe] for f in (before, after))
    d = (a - b).max(axis=2) if not both else np.abs(a - b).max(axis=2)
    mask = np.ones(d.shape, bool)
    if ring:  # (the top and the two sides: the box ends above the patch's own bottom, which the copyright's rows cover)
        r = max(1, round(ring * sy))
        mask[:] = False
        mask[:r, :] = True
        mask[:, :r * 2] = mask[:, -r * 2:] = True
    return float((d[mask] > level).mean())


def run_menu_backdrop(out, card, hz):
    pad = 4
    inner = (MENU_BOX[0] + pad, MENU_BOX[1] + pad, MENU_BOX[2] - pad, MENU_BOX[3] - pad)
    for label, window, settings in (("4:3", "960x720", "internal_resolution auto\n"),
                                    ("16:9", "1280x720", "widescreen 1\ninternal_resolution auto\n"),
                                    ("16:9 at 2x", "1280x720", "widescreen 1\ninternal_resolution 2\n")):
        tag = "title_menu_" + label.replace(":", "").replace(" ", "_")
        before, after = backdrop_pictures(out, card, hz, window, "title_menu_panel 0\n" + settings, tag)
        share = area_of(before, after, inner)
        print(f"  {label}: {share * 100:.2f}% of the menu's area is darker once the menu is in (title_menu_panel 0)", flush=True)
        check(share < 0.005, f"title ({label}): the area behind the menu is the backdrop ({share * 100:.2f}% of it darker than the backdrop alone)")
        share = area_of(before, after, COPYRIGHT_BOX, level=40, blur=1)  # (the labels' light may reach its top rows; what the patch once cut off was darker)
        check(share < 0.02, f"title ({label}): the copyright line is whole ({share * 100:.2f}% of its pixels darker than before the menu came in)")
    rims = {}
    for feather in (0, 24):
        before, after = backdrop_pictures(out, card, hz, "1280x720", f"title_menu_panel 1\ntitle_menu_feather {feather}\nwidescreen 1\ninternal_resolution auto\n", f"title_menu_soft_{feather}")
        rims[feather] = area_of(before, after, MENU_BOX, ring=10, level=8)  # (the band along the top and the sides, 10 pixels in)
        middle = area_of(before, after, inner)
        print(f"  soft panel, feather {feather}: {rims[feather] * 100:.2f}% of the rectangle's outer band is darker, {middle * 100:.1f}% of its inside", flush=True)
        check(middle > 0.1, f"title (panel, feather {feather}): the original's darker panel is behind the menu ({middle * 100:.1f}% of it darker)")
    check(rims[0] > 0.02, f"title (panel, feather 0): the panel's edge shows, as the test needs ({rims[0] * 100:.1f}% of its edge band darker)")
    check(rims[24] < 0.5 * rims[0], f"title (panel, feather 24): its edge is feathered into the backdrop ({rims[24] * 100:.1f}% of its edge band darker against {rims[0] * 100:.1f}% at feather 0)")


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
    run_load_list(out, args.card, args.hz)
    run_menu_backdrop(out, args.card, args.hz)
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
