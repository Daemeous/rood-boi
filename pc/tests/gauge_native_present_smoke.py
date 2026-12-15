#!/usr/bin/env python3
"""Measure battle HUD fills and the panel slide on a simulated 144 Hz display (actor_word_present_smoke's matrix: the motion on
nearly every image pair, the game's memory the same at the game's rate)."""
import sys

import numpy as np
from PIL import Image

from actor_word_present_smoke import MOTION_PAIRS, matrix, parser_for
from damage_numbers_smoke import ACTOR2


def drain(g):
    g.run(8)
    for pool, limit in (("HP", 300), ("MP", 100)):
        g.store(f"{ACTOR2}.max{pool}", limit)
        g.store(f"{ACTOR2}.current{pool}", limit)
    g.store(f"{ACTOR2}.risk", 100)
    g.run(10)
    for step in range(1, 12):
        g.store(f"{ACTOR2}.currentHP", 300 - 24 * step)
        g.store(f"{ACTOR2}.currentMP", 100 - 8 * step)
        g.store(f"{ACTOR2}.risk", 100 - 8 * step)
        g.run(2)
    g.run(54)


def slide(g):
    g.run(14)
    g.store("vs_battle_hudHidden", 1)
    g.run(16)
    g.store("vs_battle_hudHidden", 0)
    g.run(64)


def capture_details(frames, directory, index):
    for name, frame in (("first", frames[0]), ("moving", frames[index]), ("last", frames[-1])):
        Image.fromarray(frame).save(directory / f"{name}.png")


def pair_changes(crops):
    return [np.count_nonzero(np.any(a != b, axis=2)) for a, b in zip(crops, crops[1:])]


def fill_motion(frames, directory):
    scale = frames[0].shape[0] / 240
    # The burst includes ten settled vsyncs after the initial value edits.
    # These pairs are inside the eleven successive ticks of scripted drain.
    start = 55
    capture_details(frames, directory, start)
    changes = {}
    for pool, x, y in (("HP", 10, 18), ("MP", 80, 18), ("RISK", 10, 22)):
        box = np.s_[int((y + 1) * scale):int((y + 4) * scale),
                    int((x + 1) * scale):int((x + 65) * scale)]
        pairs = pair_changes([frame[box] for frame in frames[start:start + MOTION_PAIRS + 1]])
        changes[pool] = sum(n >= 12 for n in pairs), len(pairs)
    return changes


def slide_motion(frames, directory):
    scale = frames[0].shape[0] / 240
    box = np.s_[:int(32 * scale), int(10 * scale):int(145 * scale)]
    masks = [frame[box].min(axis=2) > 185 for frame in frames]
    changes = [np.count_nonzero(a != b) for a, b in zip(masks, masks[1:])]
    start = next((i for i, n in enumerate(changes) if n >= 50), None)
    if start is None:
        return {"slide": (0, 0)}
    capture_details(frames, directory, start + 5)
    pairs = changes[start:start + MOTION_PAIRS]
    return {"slide": (sum(n >= 50 for n in pairs), len(pairs))}


def main():
    parser = parser_for(__doc__, "gauge_native_present")
    parser.add_argument("--scene", choices=("fill", "slide"), action="append")
    args = parser.parse_args()
    scenes = [("fill", drain, fill_motion), ("slide", slide, slide_motion)]
    return matrix(args, [scene for scene in scenes if not args.scene or scene[0] in args.scene], MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
