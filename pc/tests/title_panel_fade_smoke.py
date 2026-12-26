#!/usr/bin/env python3
"""The title menu's dim panel comes in with the menu: the darker panel behind NEW GAME / CONTINUE / VIBRATION (title_menu_panel, on by default) is
crossfaded in from the backdrop over the menu's fade-in, as the original crossfades it (TITLE 22C.c _uploadMenuPatch at each level of the fade),
not laid all at once as the labels begin to come in (a darker rectangle, its edges showing, appeared in one image).

    python3 pc/tests/title_panel_fade_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144]

From the developer logo's end, every image at 144 Hz from before the menu comes in until its labels are lit, in a 4:3 window. Measured: the mean
level of the patch's top band (its first 15 rows, inside the feathered edge and above the labels and their outlines), where only the panel
changes the picture:

- the band darkens (the panel is there once the menu is in);
- no single image darkens it by more than MAX_STEP of the whole: the panel arrives over the fade's levels, not in one image;
- it never brightens back on the way (BRIGHTEN levels at most);
- no seam down the picture's centre: over the band, the change from the first image along picture column 255 (the last texel of the
  backdrop's first 256-texel tile) is no more than SEAM levels above its neighbours' (253 and 257). A sprite to a texture page's edge
  (u 256) sampled its last texel short (254 twice), so the backdrop's column showed the wrong texel and changed on its own as the patch
  came over it: a line down the sword. (Lower down, the labels' own edges change more than any seam.)

Game imagery stays in DIR (keep it out of git). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

import numpy as np

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402

WINDOW = "1440x1080"  # (4:3: the picture, 512 x 448 shown, fills it)
SETTINGS = "view_aspect 16:9\n"  # (the view the owner plays in: the backdrop is drawn in 256-texel tiles, one edge at the picture's centre)
SPAN = (776, 860)  # vsyncs from boot: the copyright is in, the menu's fade-in (the panel and the labels) is done by the end
# The band (picture pixels of the 512 x 448 shown: the patch is 176..336 across, from the draw area's row 256, shown from row 16): 2 pixels in from its sides
BAND = (178, 241, 334, 255)
MIN_DARKER = 0.5  # levels (0..255) the band's mean is darker once the menu is in, at least
MAX_STEP = 0.3  # the share of the whole darkening one image may make
BRIGHTEN = 0.05  # levels an image may brighten the band by (rounding)
SEAM = 2.5  # levels the centre column's change over the band may exceed its neighbours' (the seam was 4.6 to 5.3; without it, 1.2 at most)

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def band_levels(out, card, hz):
    """The band's mean level on every image over SPAN, and the centre column's change above its neighbours' (the largest)."""
    r = PS.Run(out, card, hz, True, checkpoint="developer_end", settings=SETTINGS, tag="panel_fade", window=WINDOW)
    try:
        g = r.g
        g.run(SPAN[0] - g.status()["vsync"])
        count = int((SPAN[1] - SPAN[0]) * hz / PS.FIELD_HZ)
        base = r.dir / "fade"
        g.call("present_dump", path=str(base), count=count)
        g.run(SPAN[1] - SPAN[0])
        paths = [pathlib.Path(f"{base}.{i:04d}.ppm") for i in range(count)]
        for _ in range(60):
            if all(p.exists() for p in paths):
                break
            g.run(1)
        levels, first, seam, worst = [], None, 0.0, None
        for i, p in enumerate(paths):
            if not p.exists():
                continue
            frame = PS.load(p)
            h, w, _ = frame.shape
            sx, sy = w / 512.0, h / 448.0
            x0, y0, x1, y1 = BAND
            levels.append(float(frame[int(y0 * sy):int(y1 * sy), int(x0 * sx):int(x1 * sx)].astype(np.float32).mean()))
            if first is None:
                first = frame.astype(np.float32)
            else:
                change = np.abs(frame.astype(np.float32) - first).max(2)[int(y0 * sy):int(y1 * sy)]
                column = lambda c: float(change[:, int((c + 0.5) * sx)].mean())
                excess = column(255) - (column(253) + column(257)) / 2
                if excess > seam:
                    seam, worst = excess, i
            if i in (0, count - 1):
                p.rename(r.dir / f"{'first' if i == 0 else 'last'}.ppm")  # (kept for a look: game imagery, not for git)
            elif worst == i:
                p.rename(r.dir / "seam.ppm")  # (the image the centre column changed most on, so far)
            else:
                p.unlink()
        print(f"  centre column: {seam:.2f} above its neighbours, image {worst}", flush=True)
        return levels, seam
    finally:
        r.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    from rood_rpc import OUT
    out = pathlib.Path(args.out) if args.out else OUT / "title_panel_fade"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    os.environ["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    levels, seam = band_levels(out, args.card, args.hz)
    check(len(levels) >= 100, f"the burst gave its images ({len(levels)})")
    if levels:
        steps = [b - a for a, b in zip(levels, levels[1:])]
        whole = levels[0] - levels[-1]
        largest = max((-s for s in steps), default=0.0)
        print(f"  band: {levels[0]:.2f} -> {levels[-1]:.2f}; darkest step {largest:.2f} over {sum(1 for s in steps if s < -0.01)} darkening images",
              flush=True)
        check(whole >= MIN_DARKER, f"the panel darkens the band once the menu is in ({whole:.2f} levels, at least {MIN_DARKER})")
        check(whole > 0 and largest <= MAX_STEP * whole,
              f"the panel comes in over the fade: no image darkens the band by more than {MAX_STEP:.0%} of it ({largest:.2f} of {whole:.2f})")
        check(max(steps, default=0.0) <= BRIGHTEN, f"the band never brightens on the way ({max(steps, default=0.0):.2f}, at most {BRIGHTEN})")
    check(seam <= SEAM, f"no seam down the centre: its column changes no more than its neighbours ({seam:.2f} above them, at most {SEAM})")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
