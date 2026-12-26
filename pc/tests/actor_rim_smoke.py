#!/usr/bin/env python3
"""The game's rim light on a character, drawn natively (pc/src/actor_rim.h, pc/docs/Native_Rendering.md "Rim light").

The game lights a character's edge by drawing its body a second time, offset and behind it, flat in a colour
(vs_battle_setActorEdgeHighlight: companionSlot 1). Drawn as a mesh at the window's resolution the copy was a second
body beside the first (issue 79: the Ghast "has a ghost head" on the status screen). The copy is no longer drawn: the
body's own draw lights its edge in the copy's colour.

    python3 pc/tests/actor_rim_smoke.py [--card pc/build/test-saves] [--out DIR]

From a copy of the card: the weapon drawn, the Wine Cellar (zone 9 room 18, its enemies benched) by RPC room_goto, a
Ghast spawned passive in front of Ashley (RPC spawn_enemy). Each case reads RPC actor_rim's body draws of the last game
frame (each body drawn once: the copy would be a second draw of the same body) and compares the presented picture
with the rim's strength at 0 (the rim term is what changes it, around the figure only).

- the status screen's figure: Status, R1 to the Ghast; the figure (actor record 1) has the game's rim (companionSlot 1,
  white), is drawn once, and the rim lights pixels of the figure
- in the field: the Ghast given a rim as event opcode 0x3E gives one (companionSlot 1, a colour and an offset written
  by RPC): drawn once, its pixels lit; the rim taken off again (companionSlot 0): no rim body
- a cutscene: "Before the wyvern" (event 1, story scene evt-0001, which gives Ashley a warm rim by opcode 0x3E) from
  the cutscene player: a body with the rim, drawn once
"""
import argparse
import math
import os
import pathlib
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare  # noqa: E402
from test_saves import default_save  # noqa: E402
import classic_parity as cp  # noqa: E402

ROOM, CELL = (9, 18), [3, 0, 9, 0]


def picture(game, path):
    from PIL import Image
    import numpy as np
    game.present_screenshot(str(path))
    return np.asarray(Image.open(path).convert("RGB")).astype(int)


def rim_changes(game, out, name):
    """Pixels the rim term changes: two pictures a few vsyncs apart with the rim (their difference: what the figure's
    own motion changes), then one with the rim's strength at 0; the rim's pixels are the second difference less the
    first."""
    import numpy as np
    lit = picture(game, out / f"{name}.png")
    game.run(2)
    again = picture(game, out / f"{name}-again.png")
    strength = game.call("actor_rim")["actor_rim_strength"]
    game.call("actor_rim", actor_rim_strength=0)
    game.run(2)
    unlit = picture(game, out / f"{name}-no-rim.png")
    game.call("actor_rim", actor_rim_strength=strength)
    game.run(2)
    motion = int((np.abs(lit - again).max(axis=2) > 24).sum())
    return int((np.abs(again - unlit).max(axis=2) > 24).sum()) - motion


def bodies(game):
    return game.call("actor_rim")["bodies"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory (pictures kept there)")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "actor_rim")
    if not ready:
        return 77
    out, card = ready
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))
    check = Checks()
    game = field_game(out, card)
    try:
        val = game.value
        try:
            game.call("actor_rim")
        except Exception as e:  # (main before the native rim: no such method)
            check(False, f"RPC actor_rim: {e}")
            return check.finish("actor_rim_smoke")

        # ---- the scene: the Wine Cellar, a Ghast in front of Ashley
        game.press("circle", vsyncs=3, settle=90)
        game.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=False, scripts=False, cell=CELL)
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        table = game.call("spawn_enemy", action="table")["table"]
        ghast = [e for e in table if e["name"] == "Ghast"]
        check(len(ghast) == 1, f"the bestiary's Ghast: {[(e['entry'], e['zone']) for e in ghast]}")
        if check.failures:
            return check.finish("actor_rim_smoke")
        r = "vs_actors_actorRecords[0]->instance."
        ax, az, f = val(r + "position.vx"), val(r + "position.vz"), val(r + "facing")
        a = (0xC00 - f) * 2 * math.pi / 4096
        game.call("spawn_enemy", entry=ghast[0]["entry"], passive=True,
                  position=[int(ax + 200 * math.cos(a)), int(az + 200 * math.sin(a))])
        slot = None
        for _ in range(40):
            game.run(2)
            st = game.call("spawn_enemy", action="status")
            if st["phase"] == 0:
                slot = st["slot"] if st["message"].startswith("spawned") else None
                break
        check(slot is not None, f"a Ghast spawned in slot {slot}")
        if slot is None:
            return check.finish("actor_rim_smoke")
        game.run(60)
        record = f"vs_actors_actorRecords[{slot}]"

        # ---- the field: no rim until a script gives one
        own = [b for b in bodies(game) if b["slot"] == slot]
        check(len(own) == 1 and own[0]["draws"] == 1 and own[0]["rim"] == 0,
              f"field: the Ghast's body drawn once, no rim ({own})")
        # opcode 0x3E's writes (vs_battle_setActorEdgeHighlight): the offset and depth, the colour, companionSlot 1 (an
        # offset across the view, several game pixels on screen: the band is as wide as the offset looks)
        for k, v in (("x", 6), ("y", 0), ("z", 0), ("otDepth", 12)):
            game.store(f"{record}->companionState.{k}", v)
        for k, v in (("red", 0xB4), ("green", 0xD0), ("blue", 0xFF)):
            game.store(f"{record}->companionColor.{k}", v)
        game.store(f"{record}->companionSlot", 1)
        game.run(4)
        own = [b for b in bodies(game) if b["slot"] == slot]
        check(len(own) == 1 and own[0]["draws"] == 1 and own[0]["rim"] == 1 and own[0]["color"] == [0xB4, 0xD0, 0xFF],
              f"field: the Ghast with a script's rim: its body drawn once (no copy), the rim on ({own})")
        changed = rim_changes(game, out, "field")
        check(changed >= 40, f"field: the rim lights the Ghast's edge ({changed} pixels change with it)")
        game.store(f"{record}->companionSlot", 0)
        game.run(4)
        own = [b for b in bodies(game) if b["slot"] == slot]
        check(len(own) == 1 and own[0]["rim"] == 0, f"field: the rim taken off ({own})")

        # ---- the status screen's figure (MENU4: actor record 1, the game's own white rim)
        cp.status_open(game)
        game.press("r1", vsyncs=3, settle=60)
        game.run(90)
        figure = [b for b in bodies(game) if b["slot"] == 1]
        check(val("vs_actors_actorRecords[1]->modelId") == val(f"{record}->modelId"),
              "status: the figure is the Ghast's model")
        check(len(figure) == 1 and figure[0]["draws"] == 1 and figure[0]["rim"] == 1
              and figure[0]["color"] == [255, 255, 255],
              f"status: the figure drawn once (no copy) with the game's white rim ({figure})")
        changed = rim_changes(game, out, "status")
        check(changed >= 40, f"status: the rim lights the figure's edge ({changed} pixels change with it)")
        for _ in range(4):
            game.press("triangle", vsyncs=3, settle=30)
        game.run(60)
    finally:
        game.close()

    # ---- a cutscene: "Before the wyvern" (event 1) gives Ashley a warm rim
    game = field_game(out, card)
    try:
        def cs(**params):
            return game.call("cutscene", **params)

        cs(action="start", scene="evt-0001")
        deadline = time.monotonic() + 300
        while cs()["busy"] and time.monotonic() < deadline:
            time.sleep(0.05)
        seen = None
        for _ in range(240):  # up to about 80 seconds of the scene, dialogue advanced as it waits
            game.run(20)
            rims = [b for b in bodies(game) if b["rim"]]
            if rims:
                seen = rims
                break
            game.call("input", buttons=["circle"], vsyncs=2)
        check(seen is not None and all(b["draws"] == 1 for b in seen),
              f"cutscene evt-0001: a body with the script's rim, drawn once ({seen})")
        if seen and args.out:
            game.present_screenshot(str(out / "cutscene.png"))
    finally:
        game.close()
    return check.finish("actor_rim_smoke")


if __name__ == "__main__":
    sys.exit(main())
