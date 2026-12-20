#!/usr/bin/env python3
"""Every row of a menu list keeps its label where the other rows keep theirs, image by image at the display rate (ui_text font, line
layout, 16:9, a simulated 60 Hz display with frame interpolation): the field menu's list coming in (Triangle), Magic's classes
(Circle on MAGIC) and the Teleportation list (Circle on TELEPORTATION, every Circle found) from its first image and on at rest for
some seconds.

Line layout reads a string's alignment off its gaps to the rectangle drawn about it (ui_text.c fit_string, found_box). A menu row draws
two rectangles of one size, its band and its shadow 2 pixels down and right, and which of them was the string's box went by the slot
of a ring the boxes were noted in, which turns as the ring wraps; on the band, a label nearly as wide as its row ("The Withered Spring")
has equal gaps both sides and was set centred, a few pixels right of the other rows, for a game frame every couple of seconds.

    python3 pc/tests/menu_row_align_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

Checks, in every image where a list's rows are in view: each row's label starts the same distance from its band's left edge as every
other whole row's (within TOLERANCE of the row's height), so no row's text moves against its row; and the Teleportation list showed
its rows at rest (8 rows) and was seen for at least FRAMES images. --out keeps the first and the worst images (game imagery: keep it
out of git). Skipped (77) without a card."""
import argparse
import glob
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_PLUGINS_SHIPPED", "")
from rood_rpc import OUT  # noqa: E402
import card_fixtures as cf  # noqa: E402
import fast_travel_smoke as ft  # noqa: E402
import present_steps as PS  # noqa: E402

HZ = 60
WINDOW = "1280x720"
# PS1 pixels: a row's label against its own band from image to image (sub-pixel placement while a row slides), and against the other rows'
# (a label starts where the game's first letter's ink does, and the game's letters start up to two pixels into their cells: ITEMS' I)
STEADY = 0.75
ACROSS = 2.5
FRAMES = 360  # images of the Teleportation list at rest (six seconds: a few turns of the ring of boxes)


def blue(a):
    """The rows' bands (dark blue), not the cyan scroll arrows, the green headers or the room."""
    return (a[..., 2] > a[..., 0] + 30) & (a[..., 2] > a[..., 1] + 25)


def bands(a):
    """The rows' bands (y0, y1) down a column near the view's right edge, which every row reaches at 16:9."""
    col = blue(a[:, a.shape[1] - 12][None])[0]
    ys = np.where(col)[0]
    out = []
    if len(ys):
        s = p = ys[0]
        for y in ys[1:]:
            if y != p + 1:
                out.append((int(s), int(p) + 1))
                s = y
            p = y
        out.append((int(s), int(p) + 1))
    return [b for b in out if b[1] - b[0] >= 12]


def row_edges(a, band):
    """(the band's left edge, the label's) of a row, None where the row is not whole in view."""
    y0, y1 = band
    w = a.shape[1]
    lefts = []
    for y in (y0 + 1, y0 + 2):  # (above the letters)
        line = blue(a[y][None])[0]
        x, gap = w - 12, 0
        if not line[x]:
            continue
        while x > 0 and gap <= 2:
            x -= 1
            gap = 0 if line[x] else gap + 1
        lefts.append(x + gap + 1)
    if not lefts:
        return None
    left = min(lefts)
    if left > w * 0.9:
        return None
    start = left + round(3 * (y1 - y0) / 12)  # (past the cursor's tip, which reaches 2 pixels into the band; a label starts 6 in)
    region = a[y0:y1, start:]
    ink = (region[..., 0] > 60) & (region[..., 1] > 60)  # (white, yellow or the greyed rows' grey-blue letters; the band has no red)
    cols = np.where(ink.any(axis=0))[0]
    if not len(cols) or start + cols[-1] >= w - 3:
        return None
    return left, start + int(cols[0])


class Measure:
    """The rows' label offsets (label's left edge less its band's) of each image of a list."""

    def __init__(self, name, out):
        self.name, self.out = name, out
        self.images = self.rows = 0
        self.first = None
        self.across = []  # (image, offsets, limit) of images whose rows disagree
        self.by_row = {}  # band top -> runs of images one after another: [(image, offset, screen pixels a PS1 pixel)]
        self.log = []

    def image(self, i, a):
        found = bands(a)
        tall = max((b[1] - b[0] for b in found), default=0)
        # (a list's faded end row, part of its band taken back off the room, is not measured: its band is not whole)
        rows = [(b, row_edges(a, b)) for b in found if b[1] - b[0] >= 0.8 * tall]
        rows = [(b, e) for b, e in rows if e]
        if len(rows) < 2:
            return
        self.images += 1
        self.rows = max(self.rows, len(rows))
        if self.first is None:
            self.first = i
            Image.fromarray(a.astype(np.uint8)).save(self.out / f"{self.name}-first.png")
        offsets = [e[1] - e[0] for _, e in rows]
        self.log.append((i, [b[0] for b, _ in rows], offsets))
        unit = float(np.median([b[1] - b[0] for b, _ in rows])) / 12  # (screen pixels a PS1 pixel)
        if max(offsets) - min(offsets) > ACROSS * unit:
            if not self.across:
                Image.fromarray(a.astype(np.uint8)).save(self.out / f"{self.name}-across.png")
            self.across.append((i, offsets, round(ACROSS * unit, 1)))
        for (y0, _), offset in zip((b for b, _ in rows), offsets):
            # (one row: a band at this height in images one after another; one missing image or more and it is another list's,
            # as the list before goes out and this one comes in)
            runs = self.by_row.setdefault(y0, [])
            if not runs or runs[-1][-1][0] != i - 1:
                runs.append([])
            runs[-1].append((i, offset, unit))
            if abs(offset - runs[-1][0][1]) > STEADY * unit and not (self.out / f"{self.name}-moved.png").exists():
                Image.fromarray(a.astype(np.uint8)).save(self.out / f"{self.name}-moved.png")

    def moved(self):
        """The rows whose label moved against their band: (band top, the offsets seen, the limit)."""
        out = []
        for y0, runs in sorted(self.by_row.items()):
            for seen in runs:
                offsets = [o for _, o, _ in seen]
                limit = STEADY * seen[0][2]
                if max(offsets) - min(offsets) > limit:
                    out.append((y0, seen[0][0], sorted(set(offsets)), round(limit, 1)))
        return out


def burst(g, base, count, action, measure):
    """`count` presented images while `action()` runs, measured as they come and deleted."""
    for old in glob.glob(f"{base}.*.ppm"):
        os.unlink(old)
    g.call("present_dump", path=str(base), count=count)
    action()
    for i in range(count):
        path = pathlib.Path(f"{base}.{i:04d}.ppm")
        for _ in range(120):
            if path.exists() and path.stat().st_size:
                break
            g.run(1)
        if not path.exists():
            break
        try:
            a = PS.load(path).astype(np.int32)
        except (AssertionError, ValueError):  # (still being written)
            g.run(1)
            a = PS.load(path).astype(np.int32)
        measure.image(i, a)
        if i == count - 1:
            Image.fromarray(a.astype(np.uint8)).save(measure.out / f"{measure.name}-last.png")
        path.unlink()


class Menus(ft.Trip):
    """ft.Trip's reads and navigation on a game started here."""

    def __init__(self, g):
        self.g, self.name = g, "menu_row_align"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(cf.default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "menu_row_align").resolve()
    out.mkdir(parents=True, exist_ok=True)
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok   " if ok else "FAIL ") + message)
        if not ok:
            failures.append(message)

    run = PS.Run(out, pathlib.Path(args.card), HZ, True, settings="view_aspect 16:9\n",
                 tag="run", window=WINDOW)
    lists = []
    try:
        g = run.g
        t = Menus(g)
        g.call("graphics", ui_text="font", ui_text_layout="line")
        g.run(30)
        for i in range(35):  # every Circle found: the Teleportation list is longer than a page, its last row faded
            t.set_flag(f"savePointStates[{i}]", 1)
        g.run(4)
        base = run.dir / "burst"

        top = Measure("field-menu", out)
        burst(g, base, 80, lambda: (g.call("input", buttons=["triangle"], vsyncs=3), g.run(70)), top)
        t.wait(lambda: ft.MAGIC_ITEM in t.items(), 120, "the field menu")
        t.wait_ready(ft.MAGIC_ITEM)
        t.nav(range(0, 10), ft.MAGIC_ITEM)
        magic = Measure("magic", out)
        burst(g, base, 80, lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(70)), magic)
        t.wait_ready(ft.TELEPORT_ITEM)
        t.nav(range(10, 15), ft.TELEPORT_ITEM)
        teleport = Measure("teleportation", out)
        burst(g, base, FRAMES + 80, lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(FRAMES + 70)), teleport)
        lists = [top, magic, teleport]
    finally:
        run.close()

    for m in lists:
        with open(out / f"{m.name}-offsets.txt", "w") as f:
            for i, tops, offsets in m.log:
                f.write(f"{i} {tops} {offsets}\n")
        print(f"{m.name}: {m.images} images with rows in view from image {m.first}, up to {m.rows} whole rows")
        check(m.images > 0, f"{m.name}: the list's rows were seen")
        moved = m.moved()
        check(not moved, f"{m.name}: every row's label stays where it is in its band on every image "
                         f"(rows that moved: band top, first image, offsets seen, limit {moved})")
        check(not m.across, f"{m.name}: every row's label starts as far into its band as the other rows' on every image "
                            f"({len(m.across)} images differ; the first: image, offsets, limit {m.across[:1]})")
    if lists:
        check(lists[2].rows >= 7, f"teleportation: 7 whole rows in view at rest ({lists[2].rows}; the 8th is the faded end row)")
        check(lists[2].images >= FRAMES, f"teleportation: seen for {FRAMES} images or more ({lists[2].images})")
    print(f"{len(failures)} failure(s)" if failures else "PASS: menu row align")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
