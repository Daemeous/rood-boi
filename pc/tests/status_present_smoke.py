#!/usr/bin/env python3
"""Status (MENU4) on a simulated 144 Hz display: Ashley's model and the limbs' leader lines move on (nearly) every image pair, not once a
game frame (about 0.2 of the pairs at 30 a second); the game's memory is the same vsync by vsync when the scene is played again at the game's
rate (actor_word_present_smoke's matrix: 4:3 and 16:9; run.py runs render_thread 2).

The model is drawn in the game frame and moved between them by the renderer as the field's actors are (its pose on the line from the frame
before's). Each leader runs from a limb's projected point on the model to the limb's label (MENU4 _drawLimbLeaderLine); the renderer moves
its ends between game frames (a follow-lines record, hud_bridge.c pc_ui_follow_lines_publish), so the model's end follows the model.

Scenes: Status at rest on Ashley (his idle pose: the model), and the model turned by L2 and Right (the model, and the chosen limb's leader,
R.ARM's, drawn opaque: measured by where its colour is, so the model moving under it does not count; at rest the limbs move a pixel or
less a game frame, too little to move a line on every image)."""
import sys

from actor_word_present_smoke import MOTION_PAIRS, matrix, parser_for
from hud_marker_present_smoke import duty, view_box
import classic_parity as cp


def rest(g):
    g.run(60)


rest.setup = cp.status_open


def turn(g):
    g.call("input", buttons=["l2", "right"], vsyncs=40)
    g.run(20)


turn.setup = cp.status_open


def warm(c):
    """Ashley's skin, leather and hair: red over blue (the backdrop's emblem is grey-blue, the leaders teal)."""
    return c[..., 0] > c[..., 2] + 30


def chosen(c):
    """The chosen limb's leader (R.ARM's, 0x687018 doubled: 48, 224, 208), drawn opaque: its pixels are its colour whatever is under them,
    so the mask changes only where the line moves (the other limbs' lines are half over the model, which moves under them)."""
    r, g, b = (c[..., k].astype(int) for k in range(3))
    return (abs(r - 48) < 12) & (abs(g - 224) < 12) & (abs(b - 208) < 12)


def model_motion(frames, directory):
    # (the model's figure left of the leaders' labels, below the gauges)
    return duty(frames, directory, view_box(frames[0], "centre", 0, 44, 150, 232), mask=warm, name="model", run=1)


def leaders_motion(frames, directory):
    # (R.ARM's line from the arm to its label at x 216, the slanted leg and the level one; run 3, as the burst's first images can be the
    # ones before the turn's)
    return duty(frames, directory, view_box(frames[0], "centre", 50, 36, 180, 120), mask=chosen, name="leaders")


def turned(frames, directory):
    return {**model_motion(frames, directory), **leaders_motion(frames, directory)}


SCENES = {
    "rest": (rest, model_motion),
    "turn": (turn, turned),
}


def main():
    parser = parser_for(__doc__, "status_present")
    parser.add_argument("--scene", choices=tuple(SCENES), action="append")
    args = parser.parse_args()
    scenes = [(name, prepare, measure) for name, (prepare, measure) in SCENES.items() if not args.scene or name in args.scene]
    return matrix(args, scenes, MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
