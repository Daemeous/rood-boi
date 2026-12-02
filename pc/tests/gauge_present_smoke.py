#!/usr/bin/env python3
"""The HP, MP and risk gauges at the display's rate (T2 slice 1: pc/docs/plans/2026-12-01-t2-display-rate.md, "phase lists"): the classic
draw function draws each gauge from the record at the image's own moment between two game frames, and at the game's own frames the picture
is the game's.

    python3 pc/tests/gauge_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144]

Played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), each scene with interp_ui 1 (the default) and interp_ui 0
(the game's picture held between its frames), the burst of images over the bars compared image by image:

- drain: Ashley's HP falls by 24 on every game frame (RPC stores). Outside the HP bar's box every image is the same in both runs (the
  presenter touches only the bar: the numerals and the label are the game frame's); the game's memory (RPC snapshot hash) is the same in
  both; with the presenter the bar changes on most images while it moves (the display's rate), without it only at the game's frames;
- appear / empty: MP's maximum goes 0 -> 50 (the bar appears) and 50 -> 0 (it empties): the presenter draws the bar growing and shrinking
  in between (several widths between nothing and full), the game's picture is one jump;
- interpolation off (one image a field: every image is a game frame as drawn): the whole picture of every image is the same with
  interp_ui 1 and 0.

SKIP (77) without the pinned test card."""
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
import damage_numbers_smoke as D  # noqa: E402

HP_BOX = (0.03, 0.075, 0.25, 0.115)  # picture fractions: the HP bar (the digits above it are the game frame's, the same in both runs)
MP_BOX = (0.25, 0.08, 0.47, 0.1)  # (the bar alone: the digits above it are text that holds, a picture of their own in the replay)
failures = []


def fit(box, frame, anchor):
    """The 4:3 picture fractions of a box in this frame's aspect (16:9: the 4:3 game area is narrower): a piece anchored at the left edge
    ("left") keeps its distance from it in game pixels, one at the centre ("centre") about it."""
    h, w, _ = frame.shape
    k = (4.0 / 3.0) / (w / h)
    if anchor == "left":
        return (box[0] * k, box[1], box[2] * k, box[3])
    return (0.5 + (box[0] - 0.5) * k, box[1], 0.5 + (box[2] - 0.5) * k, box[3])


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def crop(frame, box):
    h, w, _ = frame.shape
    return frame[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)]


def scene_drain(g):
    g.store(D.ACTOR2 + ".maxHP", 300)
    g.store(D.ACTOR2 + ".currentHP", 300)
    g.run(4)

    def act():
        for i in range(12):
            g.store(D.ACTOR2 + ".currentHP", 300 - 24 * i)
            g.run(2)
    return act


def scene_mp(g, appear):
    """MP's maximum 0 -> 50 (the bar appears) or 50 -> 0 (it empties) at one game frame."""
    g.store(D.ACTOR2 + ".maxMP", 0 if appear else 50)
    g.store(D.ACTOR2 + ".currentMP", 0 if appear else 50)
    g.run(6)

    def act():
        g.run(4)
        g.store(D.ACTOR2 + ".maxMP", 50 if appear else 0)
        g.store(D.ACTOR2 + ".currentMP", 50 if appear else 0)
        g.run(10)
    return act


def play(out, card, hz, interp_ui, scene, interp=True):
    r = PS.Run(out, card, hz, interp, settings=f"interp_ui {interp_ui}\n", tag=f"gauge_{scene}_{interp_ui}{'' if interp else 'c'}")
    try:
        g = r.g
        g.run(60)
        act = scene_drain(g) if scene == "drain" else scene_mp(g, scene == "appear")
        frames = PS.burst(g, "gauge", 100 if interp else 50, act, r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


def moving_window(frames, box):
    """The images while the bar drains: from the game's own run's first change after its longest rest to its last."""
    ch = [i for i in range(1, len(frames)) if (crop(frames[i], box) != crop(frames[i - 1], box)).any()]
    if len(ch) < 3:
        return (0, 0), len(ch)
    gaps = [b - a for a, b in zip(ch, ch[1:])]
    k = gaps.index(max(gaps))
    return (ch[k + 1], ch[-1]), len(ch)


def main():
    global HP_BOX, MP_BOX
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(D.default_card()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/gauge_present")
    out = (out / "gauge_present").resolve()
    out.mkdir(parents=True, exist_ok=True)

    held, held_state = play(out, args.card, args.hz, 0, "drain")
    moving, moving_state = play(out, args.card, args.hz, 1, "drain")
    HP_BOX, MP_BOX = fit(HP_BOX, held[0], "left"), fit(MP_BOX, held[0], "left")
    check(held_state == moving_state, "the game's memory (statics, heap, overlays) is the same with and without the presenter")
    n = min(len(held), len(moving))
    check(n >= 40, f"both runs gave their images ({len(held)}, {len(moving)})")
    h, w, _ = held[0].shape
    mask = np.ones((h, w), bool)
    mask[int(HP_BOX[1] * h):int(HP_BOX[3] * h), int(HP_BOX[0] * w):int(HP_BOX[2] * w)] = False
    outside = sum(1 for a, b in zip(held[:n], moving[:n]) if (a[mask] != b[mask]).any())
    check(outside == 0, f"outside the bar's box every image is the same in both runs ({outside} of {n} differ)")
    (lo, hi), _ = moving_window(held[:n], HP_BOX)
    pairs = hi - lo + 1
    changes = sum(1 for i in range(lo, hi + 1) if (crop(moving[i], HP_BOX) != crop(moving[i - 1], HP_BOX)).any())
    game = sum(1 for i in range(lo, hi + 1) if (crop(held[i], HP_BOX) != crop(held[i - 1], HP_BOX)).any())
    print(f"  while the bar moves (images {lo}..{hi}): it changes on {changes} of {pairs} image pairs with the presenter, {game} without", flush=True)
    check(changes >= 0.85 * pairs, "with the presenter the fill changes on most images while it moves (the display's rate)")
    check(game <= 0.4 * pairs, "without it the fill changes only at the game's frames")

    for scene in ("appear", "empty"):
        held, _ = play(out, args.card, args.hz, 0, scene)
        moving, _ = play(out, args.card, args.hz, 1, scene)
        n = min(len(held), len(moving))
        a = {crop(x, MP_BOX).tobytes() for x in held[:n]}
        b = {crop(x, MP_BOX).tobytes() for x in moving[:n]}
        print(f"  MP bar {scene}s: {len(a)} distinct pictures of it without the presenter, {len(b)} with", flush=True)
        check(len(a) <= 3, f"MP bar {scene}s: the game's picture is a jump (at most nothing, full and the frame between)")
        check(len(b) >= len(a) + 2, f"MP bar {scene}s: the presenter draws it at widths in between")

    off, off_state = play(out, args.card, args.hz, 0, "drain", interp=False)
    on, on_state = play(out, args.card, args.hz, 1, "drain", interp=False)
    m = min(len(off), len(on))
    whole = sum(1 for a, b in zip(off[:m], on[:m]) if (a != b).any())
    check(m >= 40 and whole == 0, f"interpolation off: every whole image is the same with interp_ui 1 and 0 ({whole} of {m} differ)")
    check(off_state == on_state, "interpolation off: the game's memory is the same too")
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
