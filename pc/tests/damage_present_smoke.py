#!/usr/bin/env python3
"""Measure the motion of a poison damage number on a simulated 144 Hz display: the digits move on (nearly) every image pair of the
bounce, and the game's memory is the same vsync by vsync when the tick is played again at the game's rate (interpolation off)."""
import argparse
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from classic_parity import state_masks
import damage_numbers_smoke as damage
import present_steps as PS

HZ = 144
# Sample nine moving ticks at the 30 Hz battle rate after the initial pose.
BOUNCE_PAIRS = round(9 * HZ / 30)
BURST_IMAGES = 180
CASES = {"4:3": "960x720", "16:9": "1280x720"}


def digit_masks(frames):
    h, w = frames[0].shape[:2]
    area = np.s_[int(0.25 * h):int(0.62 * h), int(0.47 * w):int(0.55 * w)]
    before = frames[0][area].min(axis=2) > 180
    return [(frame[area].min(axis=2) > 180) & ~before for frame in frames]


def movement(masks):
    # Both endpoints must contain the label. The appearance itself and the
    # held pose before the bounce starts are separate from its motion.
    first = next((i for i, (a, b) in enumerate(zip(masks, masks[1:]))
                  if a.sum() >= 20 and b.sum() >= 20 and np.count_nonzero(a != b) >= 3), None)
    if first is None:
        return 0, 0
    moving = masks[first:first + BOUNCE_PAIRS + 1]
    return sum(np.count_nonzero(a != b) >= 3 for a, b in zip(moving, moving[1:])), len(moving) - 1


def prepare_label(g):
    s = damage.Session.__new__(damage.Session)
    s.g = g
    if not s.status_tick(damage.POISON, "damage"):
        raise RuntimeError("poison produced no damage label")
    return s


def capture(run):
    g = run.g
    # The poison tick queues the label. The two frame buffers give the burst
    # time to capture the picture before the label is shown.
    s = prepare_label(g)
    frames = PS.burst(g, "damage", BURST_IMAGES, lambda: g.run(85), run.dir)
    if len(frames) != BURST_IMAGES or s.count():
        raise RuntimeError(f"incomplete damage burst ({len(frames)} images, {s.count()} labels left)")
    masks = digit_masks(frames)
    first = next((i for i, mask in enumerate(masks) if mask.sum() >= 20), None)
    if first is not None and first + 5 < len(frames):
        Image.fromarray(frames[first + 5]).save(run.dir / "digits.png")
    return movement(masks)


def play(out, card, aspect, thread):
    os.environ["ROOD_WINDOW"] = CASES[aspect]
    os.environ["ROOD_RENDER_THREAD"] = str(thread)
    tag = f"{aspect.replace(':', 'x')}-thread{thread}"
    settings = f"view_aspect {aspect}\nrender_thread {thread}\n"
    run = PS.Run(out, card, HZ, True, settings=settings, tag=tag)
    try:
        g = run.g
        g.run(120)
        renderer_thread = g.call("render_thread")
        if renderer_thread["mode"] != thread or renderer_thread["active"] != (thread != 0):
            raise RuntimeError(f"expected render_thread {thread}, got {renderer_thread}")
        narrowing = g.call("graphics")["view"]["n"]
        if narrowing != (0 if aspect == "4:3" else 250000):
            raise RuntimeError(f"expected {aspect}, got viewport narrowing {narrowing}")
        g.store(damage.ACTOR2 + ".currentHP", 100)
        g.mark()
        g.rewind()
        motion = capture(run)
        # The game's memory, vsync by vsync, is the same when the same tick is played again with every image a game frame's own
        # picture (interpolation off): the presenter reads the game's state and writes none. (In the same process: each picture
        # burst gets a fresh simulated display clock, which is host state.)
        same_memory, state = PS.memory_at_game_rate(g, lambda: (prepare_label(g), g.run(85)), masks=state_masks(g), ticks=400)
        return motion, same_memory, state
    finally:
        run.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=pathlib.Path, default=ROOT / "pc/build/test-card1.mcd")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ.get("ROOD_OUT", "pc/build/damage_present")))
    parser.add_argument("--aspect", choices=CASES, action="append")
    parser.add_argument("--thread", choices=(0, 2), type=int, action="append")
    args = parser.parse_args()
    if not args.card.is_file():
        print("SKIP: no test card")
        return 77
    ok = True
    threads = args.thread or ((0,) if os.environ.get("ROOD_RENDERER") == "gl" else (2, 0))
    for aspect in args.aspect or CASES:
        for thread in threads:
            on, same_memory, state = play(args.out.resolve(), args.card, aspect, thread)
            if not same_memory:
                print(f"  state digest {state}", flush=True)
            duty = on[0] / max(on[1], 1)
            passed = on[1] == BOUNCE_PAIRS and duty >= 0.9 and same_memory
            ok &= passed
            print(f"{'PASS' if passed else 'FAIL'}: {aspect}, render_thread {thread}, "
                  f"the number moves on {on[0]}/{on[1]} image pairs ({duty:.3f}, {duty * HZ:.1f}/s, at least 0.9), "
                  f"game memory the same at the game's rate {same_memory} ({state.get('ticks')} vsyncs)", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
