#!/usr/bin/env python3
"""What a room keeps across DATA > Save away from a save point (rood.save_rest) and title Continue. One case a kind.

    python3 pc/tests/room_state_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]

  enemies  two rooms cleared, back in the first, saved there, Continue in a new process: no enemies in it, nor in the second
           on entering it. Negative controls: a third room, never entered, has its own; and the same save with its record of
           the rooms emptied brings the first room's back
"""
import argparse
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, prepare  # noqa: E402
from save_anywhere_smoke import Run, continue_newest, save_new  # noqa: E402
from save_safe_smoke import CLOSED, Room, alive  # noqa: E402
from test_saves import default_save  # noqa: E402

FIRST, SECOND, UNSEEN = (53, 20), (53, 22), (53, 26)  # rooms with enemies that read ok once cleared


def hostiles(g):
    return g.call("save_safe")["hostiles"]


def clear(g):
    """Every enemy defeated by the game's own rule (at 0 HP, as poison leaves one) and the loot taken; the answer then."""
    quiet = 0
    for step in range(400):
        g.store("vs_battle_actors[0]->stats->currentHP", g.value("vs_battle_actors[0]->stats->maxHP"))  # (he fights nobody here)
        s = g.call("save_safe")
        if s["hostiles"]:
            for i in range(1, 16):
                if alive(g, i):
                    g.store(f"vs_battle_actors[{i}]->stats->currentHP", 0)
        elif g.value("vs_battle_menuState.currentMenu") != CLOSED:
            g.press("square", vsyncs=3, settle=30)  # Take all
        elif s["code"] == "event":
            g.press("cross", vsyncs=3, settle=20)  # its message read
        elif s["code"] == "ok":
            quiet += 1
            if quiet == 10:
                return s
            g.run(20)
            continue
        quiet = 0
        g.run(10)
    return g.call("save_safe")


def case_enemies(r, check):
    g = r.field("enemies", True)
    room = Room(g)
    for where in (FIRST, SECOND):
        check(room.goto(where, enemies=True) and hostiles(g) > 0, f"{where}: {hostiles(g)} enemies")
        s = clear(g)
        check(s["ok"] and s["hostiles"] == 0, f"{where} cleared: {s}")
    check(room.goto(FIRST, enemies=True) and hostiles(g) == 0, f"back in {FIRST}: {hostiles(g)} enemies")
    save_new(r, g, "cleared", check)
    g = continue_newest(r, "cleared-continue", True)
    room = Room(g)
    st = g.state()
    check((st["zone"], st["room"]) == FIRST and hostiles(g) == 0, f"Continue in {FIRST}: {hostiles(g)} enemies")
    check(room.goto(SECOND, enemies=True) and hostiles(g) == 0, f"{SECOND} after it: {hostiles(g)} enemies")
    check(room.goto(UNSEEN, enemies=True) and hostiles(g) > 0, f"{UNSEEN}, never entered: {hostiles(g)} enemies")
    r.close()
    newest = max((r.saves / "slot1").glob("*.json"), key=lambda p: p.stat().st_mtime_ns)
    doc = json.loads(newest.read_text())
    for kept in doc["state"]["roomCache"]:
        for enemy in kept["actors"]:
            enemy["spawnSlot"] = 0
    newest.write_text(json.dumps(doc))
    g = continue_newest(r, "forgotten-continue", True)
    check(hostiles(g) > 0, f"the save's record of the rooms emptied: {hostiles(g)} enemies in {FIRST}")


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "room_state")
    if not ready:
        return 77
    out, card = ready
    check, r = Checks(), Run(card, out)
    for name in args.cases.split(",") if args.cases else CASES:
        try:
            CASES[name](r, lambda ok, message, name=name: check(ok, f"{name}: {message}"))
        finally:
            r.close()
    return check.finish("room_state_smoke")


if __name__ == "__main__":
    sys.exit(main())
