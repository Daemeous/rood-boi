#!/usr/bin/env python3
"""The HP, MP and risk gauges at the display's rate. The native pass draws each gauge from the records at the image's moment
between two game frames. The images at game frames match the classic tick draw.

    python3 pc/tests/gauge_present_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144]

Played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), a burst of images over the bars:

- drain: Ashley's HP falls by 24 on every game frame (RPC stores): the bar changes on most images while it moves (the display's rate);
- appear / empty: MP's maximum goes 0 -> 50 (the bar appears) and 50 -> 0 (it empties): the bar is drawn growing and shrinking
  in between (several widths between nothing and full; the game's own picture is one jump);
- each scene played again from a mark at the game's rate (interpolation off): the game's memory is the same vsync by vsync (pc/docs/Oracle.md
  digests): the presenter reads the game's state and writes none.

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402
from classic_parity import state_masks  # noqa: E402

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


def play(out, card, hz, scene):
    r = PS.Run(out, card, hz, True, tag=f"gauge_{scene}")
    try:
        g = r.g
        g.run(60)
        act = scene_drain(g) if scene == "drain" else scene_mp(g, scene == "appear")
        g.mark()
        frames = PS.burst(g, "gauge", 100, act, r.dir)
        same_memory, state = PS.memory_at_game_rate(g, act, masks=state_masks(g), ticks=400)
        return frames, same_memory, state
    finally:
        r.close()


def moving_window(frames, box):
    """The images while the bar drains: from the first change after its longest rest to its last."""
    ch = [i for i in range(1, len(frames)) if (crop(frames[i], box) != crop(frames[i - 1], box)).any()]
    if len(ch) < 3:
        return (0, 0), len(ch)
    gaps = [b - a for a, b in zip(ch, ch[1:])]
    k = gaps.index(max(gaps))
    return (ch[k + 1], ch[-1]), len(ch)


def main():
    global HP_BOX, MP_BOX
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/gauge_present")
    out = (out / "gauge_present").resolve()
    out.mkdir(parents=True, exist_ok=True)

    moving, same_memory, state = play(out, args.card, args.hz, "drain")
    HP_BOX, MP_BOX = fit(HP_BOX, moving[0], "left"), fit(MP_BOX, moving[0], "left")
    check(same_memory, f"the game's memory is the same vsync by vsync at the game's rate (interpolation off) ({state.get('ticks')} vsyncs)")
    n = len(moving)
    check(n >= 40, f"the run gave its images ({n})")
    (lo, hi), _ = moving_window(moving, HP_BOX)
    pairs = hi - lo + 1
    changes = sum(1 for i in range(lo, hi + 1) if (crop(moving[i], HP_BOX) != crop(moving[i - 1], HP_BOX)).any())
    print(f"  while the bar moves (images {lo}..{hi}): it changes on {changes} of {pairs} image pairs", flush=True)
    check(pairs >= 20 and changes >= 0.85 * pairs, "the fill changes on most images while it moves (the display's rate)")

    for scene in ("appear", "empty"):
        moving, same_memory, _ = play(out, args.card, args.hz, scene)
        b = {crop(x, MP_BOX).tobytes() for x in moving}
        print(f"  MP bar {scene}s: {len(b)} distinct pictures of it", flush=True)
        # (the game's own picture is a jump: nothing, full and the frame between, at most three)
        check(len(b) >= 5, f"MP bar {scene}s: drawn at widths in between nothing and full (at least two besides the game's three)")
        check(same_memory, f"MP bar {scene}s: the game's memory is the same at the game's rate")

    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
