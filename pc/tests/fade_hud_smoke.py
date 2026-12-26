#!/usr/bin/env python3
"""Every screen fade takes the HUD with the picture (the owner's report: dying, the fade to the Game Over screen left the HP and MP numbers lit;
a room exit's black once did the same).

    python3 pc/tests/fade_hud_smoke.py [--card pc/build/test-saves] [--out DIR] [--scene door ...]

The HUD's parts (the gauges, their numbers and labels, the figure, markers, rows, the menus' window records) are records the renderer draws over
the picture, and the font's numerals are held back and drawn at the window's resolution after the grade pass: each must be under every fade the
game puts over its picture, as the game's own drawing is. Each fade source is played on a simulated 144 Hz display at 16:9 with the owner's look
(font text from distance fields, the HUD figure as the model) and every presented image recorded:

- door: a room exit's black and the next room's fade-in (the save room's neighbour, room_goto);
- game_over: Ashley's HP written to 0: the death, the fall to black and the Game Over screen;
- soft_reset: the soft reset's fade (its chord) to the title;
- cutscene: a room whose cutscene starts on entry (the Wine Cellar), the load's black and the reveal;
- file_menu: DATA > LOAD from the field (the game's own menu), a save loaded and its notice closed: from the menu's black, the loaded
  room's fade-in;
- title: the title's fade on its first item (no HUD there: nothing of the game's left over it).

A fade takes the same amount off the HUD as off the picture (the PS1's fade subtracts one level from everything under it; a darkening
that scales the picture takes at least as much off the HUD's brighter pixels): so on every image, each HUD corner (the gauges with their
numbers at the top left, the figure at the bottom left; its brightest pixels, 99.5th percentile of the brightest channel) is no brighter than
it is in the scene's first or last image (the lit picture before and after) less what the picture has lost since then (its 90th percentile
outside the corners), give or take 24 levels. A HUD left lit while the picture darkens, or lit over the black, fails; a HUD that outlasts a
dark room under a subtractive fade (white less the level) passes. Each scene's picture must reach black (90th percentile at most 4).

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

import numpy as np
from PIL import Image

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402

HZ = 144
SETTINGS = "view_aspect 16:9\nui_text font\nui_text_field sdf\nhud_figure model\n"
WINDOW = "1280x720"
BLACK = 4  # the picture outside the HUD this dark (nine in ten of its pixels at most this, 0..255): the fade's tail (the Game Over banner aside)
SLACK = 24  # levels a HUD corner may be brighter than the fade allows (rounding, the bars' gradients)
# The HUD's corners (x0, y0, x1, y1 as fractions of the 16:9 picture): the gauges with their numbers, the figure.
HUD = ((0.0, 0.0, 0.42, 0.16), (0.0, 0.70, 0.16, 1.0))


def door(g):
    state = g.state()
    rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
    return PS.burst(g, "door", int(HZ * 3.5), lambda: (g.call("room_goto", zone=state["zone"], room=rooms[0]["room"]), g.run(200)), g.out)


def game_over(g):
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    g.run(60)
    return PS.burst(g, "game_over", int(HZ * 3.6), lambda: g.run(210), g.out)


def soft_reset(g):
    chord = ["1", "2", "q", "w", "tab"]  # L2, R2, L1, R1, Select (the default keys)

    def press():
        for k in chord:
            g.call("system", key=k, down=True)
        g.run(6)
        g.call("system", key="return", down=True)
        g.run(6)
        for k in chord + ["return"]:
            g.call("system", key=k, down=False)
        g.run(150)
    return PS.burst(g, "soft_reset", int(HZ * 2.8), press, g.out)


def cutscene(g):
    # (cutscene_entry_black_smoke's Wine Cellar: zone 9 room 4, its story step before the first visit)
    from cutscene_entry_black_smoke import ROOMS, STEP
    zone, room, step = ROOMS["9/4"]
    g.store_data("vs_main_stateFlags", bytes([step]), offset=STEP)
    return PS.burst(g, "cutscene", int(HZ * 4.0),
                    lambda: (g.call("room_goto", zone=zone, room=room, scripts=True, hold=True, entry=0), g.run(260)), g.out)


def file_menu(g):
    from ui_data_smoke import Session, menu7_symbols
    session = Session.__new__(Session)
    session.g, session.name, session.modern = g, "file menu fade", False
    session.m7 = menu7_symbols()
    session.open_data()
    session.chooser(1)
    session.file_rows(0)
    g.call("input", buttons=["circle"], vsyncs=4)  # the save loads: "Game loaded."
    g.run(90)
    # The notice closed, the menu fades out with its words (the HUD figure the game draws again over it with them, its own records' fade:
    # not the backdrop's, which the measure reads): from its black, the loaded room's fade-in.
    g.call("input", buttons=["circle"], vsyncs=4)
    g.run(40)
    return PS.burst(g, "file_menu", int(HZ * 3.0), lambda: g.run(200), g.out)


def title(g):
    return PS.burst(g, "title", int(HZ * 2.4), lambda: (g.call("input", buttons=["start"], vsyncs=4), g.run(100)), g.out)


# name: (checkpoint, scene)
SCENES = {"door": ("save_room", door), "game_over": ("save_room", game_over), "soft_reset": ("save_room", soft_reset),
          "cutscene": ("save_room", cutscene), "file_menu": ("save_room", file_menu), "title": ("title", title)}


def measure(frames):
    """Per image: the level nine in ten of the picture's pixels outside the HUD's corners are under, and each corner's brightest level."""
    rows = []
    for f in frames:
        h, w, _ = f.shape
        mask = np.zeros((h, w), bool)
        luma = f.max(axis=2)
        corners = []
        for x0, y0, x1, y1 in HUD:
            box = np.s_[int(h * y0):int(h * y1), int(w * x0):int(w * x1)]
            mask[box] = True
            corners.append(float(np.percentile(luma[box], 99.5)))
        rows.append((float(np.percentile(luma[~mask], 90)), corners))
    return rows


def left_lit(rows):
    """(image, corner, level, allowed) where a HUD corner is brighter than the fade leaves it: the first and last images are the references."""
    found = []
    for i, (level, corners) in enumerate(rows):
        for c, hud in enumerate(corners):
            allowed = max(max(ref[1][c] - max(ref[0] - level, 0.0) for ref in (rows[0], rows[-1])), 0.0) + SLACK
            if hud > allowed:
                found.append((i, c, hud, allowed))
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=os.environ.get("ROOD_OUT", "pc/build/fade_hud"))
    parser.add_argument("--scene", choices=tuple(SCENES), action="append")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out).resolve()
    os.environ["ROOD_WINDOW"] = WINDOW
    ok = True
    for name in args.scene or SCENES:
        checkpoint, scene = SCENES[name]
        r = PS.Run(out, args.card, HZ, True, checkpoint=checkpoint, settings=SETTINGS, tag=name)
        try:
            g = r.g
            g.out = r.dir
            g.run(120 if checkpoint != "title" else 30)
            frames = scene(g)
        finally:
            r.close()
        rows = measure(frames)
        (r.dir / "levels.txt").write_text("".join(f"{i} {level:.0f} " + " ".join(f"{c:.0f}" for c in corners) + "\n"
                                                  for i, (level, corners) in enumerate(rows)))
        for i in range(0, len(frames), 24):  # (for looking: the scene every sixth of a second)
            Image.fromarray(frames[i]).save(r.dir / f"image-{i:04d}.png")
        black = sum(level <= BLACK for level, _ in rows)
        lit = left_lit(rows)
        for i in sorted({i for i, *_ in lit})[:2]:
            Image.fromarray(frames[i]).save(r.dir / f"lit-{i:04d}.png")
        passed = bool(black) and not lit
        ok &= passed
        where = ("the gauges", "the figure")
        print(f"{'PASS' if passed else 'FAIL'}: {name}: {black} of {len(frames)} images black"
              + (f"; the HUD brighter than the fade leaves it on {len({i for i, *_ in lit})} images (image {lit[0][0]}: "
                 f"{where[lit[0][1]]} at {lit[0][2]:.0f}, at most {lit[0][3]:.0f})" if lit else
                 "; the HUD fades with the picture" if black else " (the fade never reached black)"), flush=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
