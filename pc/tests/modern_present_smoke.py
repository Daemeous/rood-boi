#!/usr/bin/env python3
"""The modern menus at the display's rate (interp_ui_modern, issue #33; pc/docs/plans/2026-12-01-t2-display-rate.md "Why the modern UI is
at 60, not 144"): the overlay is built once per game field, and with interp_ui_modern 1 the menus are drawn again, visual only, between
two builds, so their glides (the focus bar, a list's scroll, the tab ink) move on every image of a faster display.

    python3 pc/tests/modern_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144]

The modern menu (ui_menus 1) opens in the card's save room and the focus moves down a row, on a simulated display (ROOD_PRESENT_SIM_HZ: the
same images every run), with interp_ui_modern 1 and 0 and the same inputs:

- the game's memory (RPC snapshot hash: statics, heap) is the same in both runs: the extra pictures read no input and send nothing;
- with 0 the menus' list changes on at most about one image pair a game field (the build's rate: 0.42 of the pairs at 144 Hz); with 1 on
  half again as many or more while the focus glides (the ease-out's last, sub-pixel steps count as still);
- on a 60 Hz display (one image a field) and with frame interpolation off, every image is the same with 1 and 0: the switch changes
  nothing there.

SKIP (77) without the pinned test card. Needs the 64-bit Vulkan build."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import numpy as np  # noqa: E402
import present_steps as PS  # noqa: E402

failures = []
COUNT = 90
LIST = PS.MODERN["list"]  # the command list and its focus bar (fractions of the picture)


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def play(out, card, hz, interp, modern):
    r = PS.Run(out, card, hz, interp, ui_menus=1, settings=f"interp_ui_modern {modern}\n",
               tag=f"modern_{int(hz)}_{modern}{'' if interp else 'c'}")
    try:
        g = r.g
        g.run(120)
        g.call("input", buttons=["triangle"], vsyncs=3)
        g.run(100)  # (the menu open and at rest)
        frames = PS.burst(g, "down", COUNT if interp else COUNT // 2,
                          lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(40)), r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"])
    finally:
        r.close()


def region(frame, box):
    h, w = frame.shape[:2]
    x0, y0, x1, y1 = box
    return frame[int(y0 * h):int(y1 * h), int(x0 * w):int(x1 * w)].astype(np.int16)


def duty(frames, box):
    """The share of image pairs, from the region's first change to its last, in which at least 3 of its pixels changed; and that count."""
    changed = [int((np.abs(region(b, box) - region(a, box)) > PS.THRESHOLD).any(axis=2).sum() >= 3)
               for a, b in zip(frames, frames[1:])]
    hits = [i for i, c in enumerate(changed) if c]
    if not hits:
        return 0.0, 0
    stretch = changed[hits[0]:hits[-1] + 1]
    return sum(stretch) / len(stretch), len(hits)


def same(a, b):
    return len(a) == len(b) and all(np.array_equal(x, y) for x, y in zip(a, b))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", default=str(ROOT / "pc/build/modern_present"))
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print(f"SKIP: no test card ({args.card})")
        return 77
    out = pathlib.Path(args.out)

    on, hash_on = play(out, args.card, args.hz, True, 1)
    off, hash_off = play(out, args.card, args.hz, True, 0)
    check(hash_on == hash_off, f"the game's memory is the same with interp_ui_modern 1 and 0 ({hash_on} / {hash_off})")
    d_on, n_on = duty(on, LIST)
    d_off, n_off = duty(off, LIST)
    field_share = 59.94 / args.hz
    print(f"  list region at {args.hz:g} Hz: changes on {d_on:.2f} of the image pairs while it moves with 1 ({n_on} pairs), "
          f"{d_off:.2f} with 0 ({n_off}); one a field is {field_share:.2f}", flush=True)
    check(n_off > 0 and n_on > 0, "the focus moved in both runs")
    check(d_off <= field_share + 0.12, f"with interp_ui_modern 0 the list changes at most once a field ({d_off:.2f})")
    # (not every pair: the glide is an ease-out, and its tail moves less than a pixel an image, which the measure counts as still;
    # measured 0.64 for one row down, 0.78 held, 0.82 in a submenu, against 0.35 to 0.42 with 0)
    check(d_on >= 0.55 and d_on >= 1.5 * d_off,
          f"with interp_ui_modern 1 the list changes on more image pairs than once a field ({d_on:.2f}, at least 0.55 and 1.5 x {d_off:.2f})")

    a, _ = play(out, args.card, 60.0, True, 1)
    b, _ = play(out, args.card, 60.0, True, 0)
    check(same(a, b), "on a 60 Hz display every image is the same with interp_ui_modern 1 and 0")
    a, _ = play(out, args.card, args.hz, False, 1)
    b, _ = play(out, args.card, args.hz, False, 0)
    check(same(a, b), "with frame interpolation off every image is the same with interp_ui_modern 1 and 0")

    print(("FAIL: " + "; ".join(failures)) if failures else "PASS: modern menus at the display's rate", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
