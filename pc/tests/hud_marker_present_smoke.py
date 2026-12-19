#!/usr/bin/env python3
"""T2 slices 2 and 5 on a simulated 144 Hz display: the battle HUD's status carousel, the chain abilities' icons, an emote, the area
target's marker and a target row's leader are published records the renderer draws at each image (gpu_hw.c draw_hud_cells,
draw_leader), so each moves on (nearly) every image pair while it moves, not once a game frame (at most about 0.2 of the pairs at 30 a
second); the game's memory is the same vsync by vsync when the scene is played again at the game's rate (actor_word_present_smoke's
matrix: 4:3 and 16:9; run.py runs render_thread 2)."""
import sys

import numpy as np
from PIL import Image

from actor_word_present_smoke import MOTION_PAIRS, matrix, parser_for
import classic_parity as cp


def view_box(frame, anchor, x0, y0, x1, y1):
    """A box of game pixels (4:3 coordinates, 240 lines) in an image of any shape: the HUD's anchors keep square pixels."""
    height, width = frame.shape[:2]
    scale = height / 240
    origin = {"left": 0.0, "centre": width / 2 - 160 * scale, "right": width - 320 * scale}[anchor]
    return np.s_[int(y0 * scale):int(y1 * scale), int(origin + x0 * scale):int(origin + x1 * scale)]


def duty(frames, directory, box, threshold=12, mask=None, name="element", run=3, pairs=MOTION_PAIRS):
    """The image pairs on which the box changes, over `pairs` (MOTION_PAIRS) from the motion's start."""
    crops = [frame[box].astype(np.int16) for frame in frames]
    if mask is not None:
        crops = [np.where(mask(c)[..., None], c, 0) for c in crops]
    changes = [np.count_nonzero(np.any(a != b, axis=2)) for a, b in zip(crops, crops[1:])]
    # (the motion's start: `run` pairs in a row that change; a fixture's own change of the element is one pair, then it holds)
    start = next((i for i in range(len(changes) - run + 1) if min(changes[i:i + run]) >= threshold), None)
    (directory / f"{name}_changes.txt").write_text(" ".join(map(str, changes)) + f"\nstart {start}\n")
    if start is None:
        Image.fromarray(frames[-1]).save(directory / "last.png")
        return {name: (0, 0)}
    for label, index in (("first", 0), ("moving", min(start + 3, len(frames) - 1)), ("last", -1)):
        Image.fromarray(frames[index]).save(directory / f"{label}.png")
    moved = changes[start:start + pairs]
    return {name: (sum(n >= threshold for n in moved), len(moved), pairs)}


# ---- the status carousel: three icons, from the phase before it slides (j 8: the next game frame moves it two pixels) ----
def carousel(g):
    g.run(8)
    cp.status_icons_fixture(g, statuses=0xE0, phase=8, current=1, previous=0, next_icon=2)
    g.run(80)


def carousel_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "left", 160, 8, 192, 24), name="carousel")


# ---- the chain abilities' icons sliding in (L2 + R2 held) ----
def abilities(g):
    g.run(8)
    cp.ability_icons_fixture(g)
    g.run(60)


def abilities_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "centre", 0, 96, 320, 136), name="abilities")


# ---- a selected target row's leader lines: the sweep from the row to the part's point, Ashley (the sphere opened before the burst) ----
LEADER = {}


def leader(g):
    # (the sweep's age, a step a game frame, as the targeting steps it with a target in range; the save room's sphere has none)
    for age in range(34):
        g.store(f"{cp.ROWS}[0].unk3", age)
        g.run(2)


def leader_setup(g):
    import struct
    if not cp.targeting(g):
        raise RuntimeError("the target sphere did not open")
    cp.clear_rows(g)
    g.run(10)
    # (the row written and faded in before the burst, its sweep held at age 0: the burst sees the leader alone)
    cp.write_row(g, 0, selected=1, age=0, x=248, y=32, text=cp.limb_names(g)[1][0])
    g.store_data(f"{cp.ROWS}[0].unk8", g.data("vs_battle_targetSphere->unk0[0].unk8", 6))
    LEADER["y"] = 32 + struct.unpack("<b", g.data("vs_battle_targetColumnTopOffset", 1))[0]
    for _ in range(20):
        g.store(f"{cp.ROWS}[0].unk3", 0)
        g.run(2)


leader.setup = leader_setup


def leader_motion(frames, directory):
    # (the row's own line, at its height plus 4, from before its name leftwards to the knee: the sweep's head runs along it; the sphere's
    # wire crossing the box changes it for a few images now and then, the sweep for every image of its 34 game frames)
    y = LEADER.get("y", 32)
    return duty(frames, directory, view_box(frames[0], "centre", 100, y + 2, 215, y + 7), threshold=8,
                mask=lambda c: (c[..., 2] > c[..., 1] + 15) & (c[..., 0] > 60), name="leader", run=8)


# ---- the area target's marker moved with the d-pad (Explosion's target, up before the burst) ----
def marker(g):
    g.hold(["left"], 60)
    g.run(10)


marker.setup = lambda g: cp.area_target(g) or (_ for _ in ()).throw(RuntimeError("the area target did not come up"))


def marker_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "centre", 40, 20, 280, 220),
                mask=lambda c: c.min(axis=2) > 150, name="marker")


# ---- the opening's first scene: a balloon over each actor, the actors walked sideways a few units a game frame (their positions written) ----
def emote(g):
    import struct
    g.store("vs_battle_actorMarkersHidden", 0)
    g.store_data("vs_battle_actorMarkers", bytes([0] + [1] * 15))
    g.run(10)
    actors = cp.emote_actors(g)
    homes = {at: struct.unpack("<hhh", g.data(at, 6)) for _, at in actors}
    for step in range(1, 25):
        for at, (x, y, z) in homes.items():
            g.store_data(at, struct.pack("<hhh", x + 6 * step, y, z))
        g.run(2)
    g.run(10)


emote.checkpoint = "first_bubble"


def emote_motion(frames, directory):
    # (the balloons are the white over the actors; the talk bubbles hold still)
    return duty(frames, directory, view_box(frames[0], "centre", -60, 0, 380, 240),
                mask=lambda c: c.min(axis=2) > 200, name="emote")


SCENES = {
    "carousel": (carousel, carousel_motion),
    "abilities": (abilities, abilities_motion),
    "leader": (leader, leader_motion),
    "marker": (marker, marker_motion),
    "emote": (emote, emote_motion),
}


def main():
    parser = parser_for(__doc__, "hud_marker_present")
    parser.add_argument("--scene", choices=tuple(SCENES), action="append")
    args = parser.parse_args()
    scenes = [(name, prepare, measure) for name, (prepare, measure) in SCENES.items() if not args.scene or name in args.scene]
    return matrix(args, scenes, MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
