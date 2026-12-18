#!/usr/bin/env python3
"""T2 slice 3 on a simulated 144 Hz display: the classic menus' windows are published records the renderer draws at each image (gpu_hw.c
draw_hud_cells: the cells of the window's tick, moved from where the game had them the game frame before), so a window moves on (nearly) every
image pair while it moves, not once a game frame (about 0.2 of the pairs at 30 a second); the game's memory is the same vsync by vsync when the
scene is played again at the game's rate (actor_word_present_smoke's matrix: 4:3 and 16:9, render_thread 2 and 0).

Scenes (Square opening an item's status view on the Items screen, MENU3): the category icons going up, the STATUS button going out, the stat page
(class / affinity / type) and the equipment's stats coming in; and on Status (MENU4) the basic stats' block going up and coming down as R1
moves to the next of the room's actors."""
import sys

from actor_word_present_smoke import MOTION_PAIRS, matrix, parser_for
from hud_marker_present_smoke import duty, view_box
import classic_parity as cp


def teal(c):
    """The category icons' plates (MENU3's icon sheet: green-blue on the menu's dark backdrop)."""
    return (c[..., 1] > c[..., 0] + 40) & (c[..., 2] > c[..., 0] + 40)


# ---- Items, the weapons' list at rest; Square: the status view comes up, the icons go up out of the screen and the STATUS button goes out left ----
def status_view(g):
    g.call("input", buttons=["square"], vsyncs=3)
    g.run(70)


def weapons(g):
    cp.items_open(g)
    if not cp.items_to_category(g, 0):
        raise RuntimeError("Items: the weapons' list did not come up")
    g.run(20)


status_view.setup = weapons


def icons_motion(frames, directory):
    # (the icons' row as it starts up, left of the list's title (which slides in from the right) and below the DP and PP gauges that come down)
    return duty(frames, directory, view_box(frames[0], "left", 40, 0, 96, 34), mask=teal, name="icons", run=1)


def button_motion(frames, directory):
    # (the button's window, the button and its word, left of the model)
    return duty(frames, directory, view_box(frames[0], "left", 0, 34, 104, 50), name="button", run=1)


def blue(c):
    """The stat page's rows (dark blue bands), not the model beside them."""
    return c[..., 2] > c[..., 0] + 40


def stat_page_motion(frames, directory):
    # (the class / affinity / type rows coming in from the left)
    return duty(frames, directory, view_box(frames[0], "left", 0, 64, 90, 170), mask=blue, name="stat_page")


def white(c):
    return c.min(axis=2) > 150


def equip_stats_motion(frames, directory):
    # (the equipment's stats: RANGE, RISK, ATTACK, AGILITY with their numbers, coming in at the lower right)
    return duty(frames, directory, view_box(frames[0], "right", 200, 135, 312, 200), mask=white, name="equip_stats", run=1)


# ---- Status at rest on Ashley; R1: the next of the room's actors, and the basic stats' block (HP, MP, RISK) goes up and comes down (MENU4) ----
def next_actor(g):
    g.call("input", buttons=["r1"], vsyncs=3)
    g.run(90)


next_actor.setup = cp.status_open


def basic_stats_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "left", 2, 0, 160, 40), name="basic_stats")


SCENES = {
    "icons": (status_view, icons_motion),
    "button": (status_view, button_motion),
    "stat_page": (status_view, stat_page_motion),
    "equip_stats": (status_view, equip_stats_motion),
    "basic_stats": (next_actor, basic_stats_motion),
}


def main():
    parser = parser_for(__doc__, "window_present")
    parser.add_argument("--scene", choices=tuple(SCENES), action="append")
    args = parser.parse_args()
    scenes = [(name, prepare, measure) for name, (prepare, measure) in SCENES.items() if not args.scene or name in args.scene]
    return matrix(args, scenes, MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
