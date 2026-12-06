#!/usr/bin/env python3
"""Measure the motion of a poison damage number on a simulated 144 Hz display."""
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


def set_damage(g, enabled):
    setting = f"interp_ui_damage {enabled}"
    if g.call("settings", apply=setting, get="interp_ui_damage")["line"] != setting:
        raise RuntimeError("the damage setting did not apply")


def capture(run, enabled):
    g = run.g
    if enabled:
        g.digest("record", ticks=400, masks=state_masks(g))
    # The poison tick queues the label. The two frame buffers give the burst
    # time to capture the picture before the label is shown.
    s = prepare_label(g)
    frames = PS.burst(g, "damage", BURST_IMAGES, lambda: g.run(85), run.dir)
    if len(frames) != BURST_IMAGES or s.count():
        raise RuntimeError(f"incomplete damage burst ({len(frames)} images, {s.count()} labels left)")
    if enabled:
        g.digest("stop")
    masks = digit_masks(frames)
    first = next((i for i, mask in enumerate(masks) if mask.sum() >= 20), None)
    if first is not None and first + 5 < len(frames):
        Image.fromarray(frames[first + 5]).save(run.dir / "digits.png")
    return movement(masks), (frames[0], frames[-1])


def play(out, card, aspect, thread, enabled):
    os.environ["ROOD_WINDOW"] = CASES[aspect]
    os.environ["ROOD_RENDER_THREAD"] = str(thread)
    tag = f"{aspect.replace(':', 'x')}-thread{thread}-{enabled}"
    settings = f"view_aspect {aspect}\nrender_thread {thread}\n"
    if not enabled:
        settings += "interp_ui_damage 0\n"
    run = PS.Run(out, card, HZ, True, settings=settings, tag=tag)
    try:
        g = run.g
        g.run(120)
        if g.call("settings", get="interp_ui_damage")["line"] != f"interp_ui_damage {enabled}":
            raise RuntimeError("the startup damage setting is wrong")
        renderer_thread = g.call("render_thread")
        if renderer_thread["mode"] != thread or renderer_thread["active"] != (thread != 0):
            raise RuntimeError(f"expected render_thread {thread}, got {renderer_thread}")
        narrowing = g.call("graphics")["view"]["n"]
        if narrowing != (0 if aspect == "4:3" else 250000):
            raise RuntimeError(f"expected {aspect}, got viewport narrowing {narrowing}")
        g.store(damage.ACTOR2 + ".currentHP", 100)
        g.mark()
        g.rewind()
        set_damage(g, enabled)
        movement, pictures = capture(run, enabled)
        state = None
        if enabled:
            # Compare gameplay in the same process. Each picture burst gets
            # a fresh simulated display clock, which is host state.
            g.rewind()
            set_damage(g, 0)
            g.digest("compare")
            prepare_label(g)
            g.run(85)
            state = g.digest("stop")
        return movement, pictures, state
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
            on, pictures_on, state = play(args.out.resolve(), args.card, aspect, thread, 1)
            off, pictures_off, _ = play(args.out.resolve(), args.card, aspect, thread, 0)
            same_pictures = all(np.array_equal(a, b) for a, b in zip(pictures_on, pictures_off))
            same_memory = state["error"] == 0 and state["first_tick"] == -1 and state["ticks"] == state["recorded"] > 0
            if not same_memory:
                print(f"  state digest {state}", flush=True)
            duty_on, duty_off = (n / max(pairs, 1) for n, pairs in (on, off))
            passed = on[1] == off[1] == BOUNCE_PAIRS and duty_on >= 0.9 and 0 < duty_off <= 0.6 and same_pictures and same_memory
            ok &= passed
            print(f"{'PASS' if passed else 'FAIL'}: {aspect}, render_thread {thread}, "
                  f"on {on[0]}/{on[1]} ({duty_on:.3f}, {duty_on * HZ:.1f}/s), "
                  f"off {off[0]}/{off[1]} ({duty_off:.3f}, {duty_off * HZ:.1f}/s), "
                  f"endpoint pictures equal {same_pictures}, game memory equal {same_memory} ({state['ticks']} vsyncs)", flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
