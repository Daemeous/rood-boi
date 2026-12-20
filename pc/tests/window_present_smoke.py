#!/usr/bin/env python3
"""T2 slice 3 on a simulated 144 Hz display: the classic menus' windows are published records the renderer draws at each image (gpu_hw.c
draw_hud_cells: the cells of the window's tick, moved from where the game had them the game frame before), so a window moves on (nearly) every
image pair while it moves, not once a game frame (about 0.2 of the pairs at 30 a second); the game's memory is the same vsync by vsync when the
scene is played again at the game's rate (actor_word_present_smoke's matrix: 4:3 and 16:9, render_thread 2 and 0).

Scenes (Square opening an item's status view on the Items screen, MENU3): the category icons going up, the STATUS button going out, the stat page
(class / affinity / type) and the equipment's stats coming in; on Status (MENU4) the basic stats' block going up and coming down and the limb
list going out and coming in as R1 moves to the next of the room's actors; Storage's buttons coming in as the container's prompt is answered
(MENUD); Rename's grid and commands coming in from either side and its character's box going to the next letter (MENU8); the Map's
controls coming in (MENU5); Data's SAVE header going out and coming in, and a save's panel dimming as the cursor leaves it (MENU7's file
menu: its colour ramp at rest); and
the battle HUD's gauges going up under Status as a piece's detail comes up."""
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
    # (the class / affinity / type rows coming in from the left: a thousand pixels or more an image. At 4:3 a few dozen of the model's bluish
    # pixels beside them change as the page comes up (46, 31, 8 after the page's 6900-pixel appearance): at the default 12 those started
    # the count before the rows moved, and the pairs it took in were the model's, not the rows')
    return duty(frames, directory, view_box(frames[0], "left", 0, 64, 90, 170), threshold=200, mask=blue, name="stat_page")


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


# ---- Status at rest; R1: the limb list (each limb's name and condition) goes out right and comes in again (MENU4 _renderLimbUi) ----
def limb_labels_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "right", 216, 30, 320, 130), mask=white, name="limb_labels")


# ---- Storage: the container's prompt answered Yes; the top menu's buttons come in from the left (MENUD, PC_HUD_STORAGE_BUTTONS) ----
def storage_prompt(g):
    if not g.call("container").get("opened"):
        raise RuntimeError("Storage: the container did not open")
    cp.menu_wait(g, "MENU7's prompt", lambda: g.value("vs_battle_submenuStates[7]") in (1, 5, 12))
    g.run(40)
    if not any(i == 0x1E and sel for i, _, sel in cp.live_rows(g)):
        g.press("up", vsyncs=3, settle=6)


def storage_top(g):
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(80)


storage_top.setup = storage_prompt


def storage_buttons_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "left", 0, 36, 152, 64), name="storage_buttons")


# ---- Rename: Setup's Rename, the first weapon, its Yes; the grid comes in from the right as its commands come in from the left (MENU8) ----
def rename_prompt(g):
    cp.workshop_setup_open(g)
    cp.setup_select(g, 13)
    g.press("circle", vsyncs=3, settle=10)
    cp.items_ready(g)
    g.press("circle", vsyncs=3, settle=10)
    cp.menu_wait(g, "Rename's Yes / No", lambda: any(i == 29 and sel for i, _, sel in cp.live_rows(g)))
    g.run(20)


def rename_in(g):
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(80)


rename_in.setup = rename_prompt


def rename_grid_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "right", 130, 74, 310, 220), name="rename_grid")


def rename_commands_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "left", 0, 30, 110, 100), name="rename_commands", run=1)


# ---- Rename's grid at rest on its first letter; Right: the character's box glides to the next cell (MENU8's box, a semi-transparent quad shaded
# corner to corner) ----
def rename_rest(g):
    rename_prompt(g)
    rename_in(g)


def rename_right(g):
    g.call("input", buttons=["right"], vsyncs=3)
    g.run(40)


rename_right.setup = rename_rest


def rename_box_motion(frames, directory):
    # (the first two cells' strip, under the letters and the hand; the box goes one cell in one game frame, about five images at 144 Hz, and
    # each of them moves it: stepped at the game's rate, it moves on one and no motion of three pairs in a row is found)
    column, row = 0, 0
    left, top = 128 + 12 * column, 80 + 16 * row
    return duty(frames, directory, view_box(frames[0], "right", left - 4, top, left + 40, top + 28), name="rename_box", pairs=4)


# ---- the Map's menu command; Circle: the map comes up and its controls slide in from the left (MENU5's legend: lines, a slanted quad) ----
def map_command(g):
    from menu_present_smoke import setup_at_command
    setup_at_command(cp.MAP_COMMAND)(g)
    g.run(10)


def map_enter(g):
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(100)


map_enter.setup = map_command


def map_controls_motion(frames, directory):
    return duty(frames, directory, view_box(frames[0], "left", 0, 15, 140, 84), name="map_controls")


# ---- Data's list of saves at rest; Cross: its SAVE header goes out right (MENU7's file menu: its panels drawn at once, no ordering table) ----
def file_rest(g):
    cp.data_files_open(g)
    g.run(20)


def file_leave(g):
    g.call("input", buttons=["cross"], vsyncs=3)
    g.run(80)


file_leave.setup = file_rest


def file_header_motion(frames, directory):
    # (the SAVE header's panel, which holds the right edge)
    # (its first pairs: the Data rows that come back in after it cover the same place)
    return duty(frames, directory, view_box(frames[0], "right", 176, 30, 320, 50), name="file_header", run=1)


# ---- Data's list of saves at rest on its last save; Up: the cursor goes to the save above, whose panel lights at once while the panel it leaves dims a level a
# game frame (MENU7's _drawFileMenuElement: outertextBlendFactor; the panels' gradients and pictures, drawn at once) ----
def file_up(g):
    g.call("input", buttons=["up"], vsyncs=3)
    g.run(60)


file_up.setup = file_rest


def file_ramp_motion(frames, directory):
    # (the panels' own pixels, right of the hand's column: the panel left dims over eight game frames, about 38 images at 144 Hz)
    return duty(frames, directory, view_box(frames[0], "centre", 72, 60, 320, 200), name="file_ramp", run=1)


# ---- Data's rows at rest on SAVE; Circle: the list of saves comes up and its SAVE header comes in from the right (MENU7's file menu) ----
def data_rows(g):
    cp.data_open(g)
    if not any(i == cp.DATA_FIRST_ROW and sel for i, _, sel in cp.live_rows(g)):
        g.press("down", vsyncs=3, settle=8)
    g.run(20)


def file_enter(g):
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(80)


file_enter.setup = data_rows


def file_header_in_motion(frames, directory):
    # (the SAVE header's panel coming in, which holds the right edge; before it, Data's rows going out cross the box once a game frame)
    return duty(frames, directory, view_box(frames[0], "right", 176, 30, 320, 50), name="file_header_in")


# ---- Status's equipment list on the weapon; Circle: the weapon's detail comes up, and the battle HUD's gauges move with it (they are drawn
# under the menu at their place among its draws, PC_HUD_GAUGES) ----
def equipment_rest(g):
    cp.status_into(g, "circle", cp.STATUS_EQUIPMENT)
    for _ in range(10):  # (the weapon's row: 10, the list's first)
        if any(i == 10 and sel for i, _, sel in cp.live_rows(g)):
            break
        g.press("up", vsyncs=3, settle=6)
    cp.status_wait(g, cp.STATUS_EQUIPMENT)
    g.run(20)


def status_detail(g):
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(80)


status_detail.setup = equipment_rest


def gauges_motion(frames, directory):
    # (HP, MP and RISK at the top left going up; the detail's DP / PP gauges come down into the same place after them)
    return duty(frames, directory, view_box(frames[0], "left", 0, 0, 110, 24), name="gauges")


SCENES = {
    "icons": (status_view, icons_motion),
    "button": (status_view, button_motion),
    "stat_page": (status_view, stat_page_motion),
    "equip_stats": (status_view, equip_stats_motion),
    "basic_stats": (next_actor, basic_stats_motion),
    "limb_labels": (next_actor, limb_labels_motion),
    "storage_buttons": (storage_top, storage_buttons_motion),
    "rename_grid": (rename_in, rename_grid_motion),
    "rename_commands": (rename_in, rename_commands_motion),
    "file_header": (file_leave, file_header_motion),
    "file_header_in": (file_enter, file_header_in_motion),
    "file_ramp": (file_up, file_ramp_motion),
    "rename_box": (rename_right, rename_box_motion),
    "map_controls": (map_enter, map_controls_motion),
    "gauges": (status_detail, gauges_motion),
}


def main():
    parser = parser_for(__doc__, "window_present")
    parser.add_argument("--scene", choices=tuple(SCENES), action="append")
    args = parser.parse_args()
    scenes = [(name, prepare, measure) for name, (prepare, measure) in SCENES.items() if not args.scene or name in args.scene]
    return matrix(args, scenes, MOTION_PAIRS)


if __name__ == "__main__":
    sys.exit(main())
