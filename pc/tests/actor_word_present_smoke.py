#!/usr/bin/env python3
"""Measure MISS squash and combat-word entry on a simulated 144 Hz display: the word moves on (nearly) every image pair, and the
game's memory is the same vsync by vsync when the scene is played again at the game's rate (interpolation off)."""
import argparse
import os
import pathlib
import sys

import numpy as np
from PIL import Image

from damage_present_smoke import CASES, HZ, PS, ROOT, state_masks
from classic_parity import spawn_word


BURST_IMAGES = 184
BATTLE_HZ = 30
MOTION_PAIRS = round(3 * HZ / BATTLE_HZ)


def play(out, card, aspect, thread, scene, prepare, measure):
    os.environ["ROOD_WINDOW"] = CASES[aspect]
    os.environ["ROOD_RENDER_THREAD"] = str(thread)
    tag = f"{scene}-{aspect.replace(':', 'x')}-thread{thread}"
    settings = f"view_aspect {aspect}\nrender_thread {thread}\n"
    # (a scene may name its checkpoint, with no card for the opening's, and a setup played before the burst and its rewind mark)
    checkpoint = getattr(prepare, "checkpoint", "save_room")
    run = PS.Run(out, None if checkpoint == "first_bubble" else card, HZ, True, checkpoint=checkpoint, settings=settings, tag=tag)
    try:
        g = run.g
        g.run(120)
        if hasattr(prepare, "setup"):
            prepare.setup(g)
        worker = g.call("render_thread")
        if worker["mode"] != thread or worker["active"] != (thread != 0):
            raise RuntimeError(f"expected render_thread {thread}, got {worker}")
        if g.call("graphics")["view"]["n"] != (0 if aspect == "4:3" else 250000):
            raise RuntimeError(f"wrong narrowing for {aspect}")
        g.mark()
        # Capture the live image with its completed UI records. A rewind
        # drops presentation history and starts collecting fresh records.
        frames = PS.burst(g, scene, BURST_IMAGES, lambda: prepare(g), run.dir)
        if len(frames) != BURST_IMAGES:
            raise RuntimeError(f"incomplete {scene} burst ({len(frames)} images)")
        motion = measure(frames, run.dir)
        # The game's memory, vsync by vsync, is the same when the scene is played again at the game's rate (interpolation off).
        same_memory, state = PS.memory_at_game_rate(g, lambda: prepare(g), masks=state_masks(g), ticks=400)
        return motion, same_memory, state
    finally:
        run.close()


def prepare(g, miss):
    g.run(8)
    if spawn_word(g, kind=1 if miss else 2, flags=2 if miss else 0, index=12) is None:
        raise RuntimeError("could not spawn the actor word")
    g.run(86)


def motion(frames, directory, miss):
    height, width = frames[0].shape[:2]
    # Projected over Ashley at the save-room checkpoint. The word path
    # includes the entire 32-pixel entry slide. Use height for both
    # scales so the mask keeps its extent in 16:9.
    scale = height / 240
    centre = width // 2
    top, bottom = (88, 102) if miss else (80, 96)
    area = np.s_[int(top * scale):int(bottom * scale),
                 centre - int(39 * scale):centre + int(39 * scale)]

    def letter_mask(frame):
        r, g, b = frame[area].transpose(2, 0, 1).astype(np.int16)
        return ((np.minimum(np.minimum(r, g), b) > 180) if miss
                else ((r > 65) & (g > 55) & (g - b > 26) & (r - g > 5)))

    backdrop = letter_mask(frames[0])
    masks = [letter_mask(frame) & ~backdrop for frame in frames]
    minimum_visible = 20 if miss else 250
    first = next((i for i, mask in enumerate(masks) if mask.sum() >= minimum_visible), None)
    if first is None:
        return {"entry": (0, 0)}
    Image.fromarray(frames[first + 8]).save(directory / "word.png")
    Image.fromarray(frames[0]).save(directory / "first.png")
    Image.fromarray(frames[-1]).save(directory / "last.png")
    # Age zero is visible for a whole tick before either curve moves.
    # Sample the three changing squash or slide steps after that pose.
    start = first + HZ // BATTLE_HZ
    active = masks[start:start + MOTION_PAIRS + 1]
    minimum = 3 if miss else 12  # discard small changes to the additive word's backdrop
    return {"entry": (sum(np.count_nonzero(a != b) >= minimum for a, b in zip(active, active[1:])), len(active) - 1)}


def matrix(args, scenes, pairs):
    if not args.card.is_file():
        print("SKIP: no test card")
        return 77
    ok = True
    threads = args.thread or ((0,) if os.environ.get("ROOD_RENDERER") == "gl" else (2, 0))
    for scene, prepare_scene, measure in scenes:
        for aspect in args.aspect or CASES:
            for thread in threads:
                on, same_memory, state = play(args.out.resolve(), args.card, aspect, thread, scene, prepare_scene, measure)
                if not same_memory:
                    print(f"  state digest {state}", flush=True)
                if not on:
                    raise RuntimeError(f"no measurements for {scene}")
                for element, (moved, total, *expected) in on.items():  # (expected: the pairs an element's motion lasts, when not `pairs`)
                    duty = moved / max(total, 1)
                    passed = total == (expected[0] if expected else pairs) and duty >= 0.9 and same_memory
                    ok &= passed
                    print(f"{'PASS' if passed else 'FAIL'}: {scene} {element}, {aspect}, render_thread {thread}, "
                          f"moves on {moved}/{total} image pairs ({duty:.3f}, {duty * HZ:.1f}/s, at least 0.9), "
                          f"game memory the same at the game's rate {same_memory} ({state.get('ticks')} vsyncs)", flush=True)
    return 0 if ok else 1


def parser_for(description, scene):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--card", type=pathlib.Path, default=ROOT / "pc/build/test-card1.mcd")
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ.get("ROOD_OUT", f"pc/build/{scene}")))
    parser.add_argument("--aspect", choices=CASES, action="append")
    parser.add_argument("--thread", choices=(0, 2), type=int, action="append")
    return parser


def main():
    parser = parser_for(__doc__, "actor_word_present")
    parser.add_argument("--scene", choices=("miss", "combat-word"), action="append")
    args = parser.parse_args()
    scenes = [(name, lambda g, miss=miss: prepare(g, miss),
               lambda frames, directory, miss=miss: motion(frames, directory, miss))
              for name, miss in (("miss", True), ("combat-word", False)) if not args.scene or name in args.scene]
    return matrix(args, scenes, MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
