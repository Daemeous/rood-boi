#!/usr/bin/env python3
"""A save state keeps the Room Browser's warp (pc/src/room_warp.c): resumed in a new process, the game is as warped as it was.

    ROOD_ARCH=64 python3 pc/tests/snapshot_warp_smoke.py [--card card.mcd]

From the save room, one game warps and saves a state: arrived (the savePointStates of the chain's start held, one more Circle
found since), and while the room still loads (enemies off, scripts off, in a room with an enemy). Then:
- arrived, resumed in a new process: save_safe (now, and the field's own answer) and fast travel say warped, as the first game
  did, and the way back leads to the room the warps started in, where the Circles are as before them;
- that state loaded in the running game, home again: warped again; and a rewind to before the warp: not warped;
- loading, resumed in a new process: the warp arrives, warped, the room's enemy benched and its scripts dropped, though this
  process was never told to.
"""
import argparse
import os
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from analog_common import Checks  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from snapshot_held_words_smoke import load_here  # noqa: E402
from test_saves import default_save  # noqa: E402

LONE_ENEMY = (53, 20)  # (zone, room)
LOADING, DONE = 2, 4   # pc_room_warp_phase
POINTS = "vs_main_stateFlags.savePointStates"


def where(g):
    st = g.state()
    return st["zone"], st["room"]


def answers(g):
    safe, warp, travel = g.call("save_safe"), g.call("room_goto", action="status"), g.call("fast_travel")
    return {"save_safe": (safe["code"], safe["field_code"]), "travel": travel["state"]["warped"],
            "warped": warp["warped"], "origin": tuple(warp["origin"]), "points_held": warp["points_held"]}


def arrive(g):
    for _ in range(300):
        g.run(10)
        if g.call("room_goto", action="status")["phase"] in (0, DONE):
            break
    g.run(60)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    check = Checks()
    with tempfile.TemporaryDirectory(prefix="snapshot-warp-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        card = rood_rpc.save_copy(args.card, work / "saves")
        env = {"ROOD_STATES_DIR": str(work / "states"), "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work)}
        arrived, loading = work / "arrived.snap", work / "loading.snap"

        def resume(snap, name):
            return rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"{name}.log", extra_env=env, snapshot=snap)

        g = launch_at("save_room", card=str(card), fast=True, log=work / "first.log", extra_env=env)
        try:
            home = where(g)
            g.mark()
            clean = answers(g)
            check(clean["save_safe"] == ("ok", "ok") and not clean["warped"] and not clean["travel"], f"at the start: {clean}")
            before = g.data(POINTS, 48)
            spare = next(i for i in range(48) if not before[i])
            g.call("room_goto", zone=LONE_ENEMY[0], room=LONE_ENEMY[1], scripts=False, enemies=False)
            for _ in range(600):
                g.run(1)
                if g.call("room_goto", action="status")["phase"] == LOADING:
                    break
            g.run(2)
            check(g.call("room_goto", action="status")["phase"] == LOADING, "a state while the room loads")
            g.call("snapshot", action="save", path=str(loading))
            arrive(g)
            g.store(f"{POINTS}[{spare}]", 1)
            g.run(4)
            first = answers(g)
            check(where(g) == LONE_ENEMY and first == {"save_safe": ("warped", "warped"), "travel": 1, "warped": True,
                                                       "origin": home, "points_held": 1}, f"warped: {first}")
            g.call("snapshot", action="save", path=str(arrived))
            g.rewind()
            g.run(4)
            check(answers(g) == clean, f"rewound to before the warp: {answers(g)}")
        finally:
            g.close()

        g = resume(arrived, "arrived")
        try:
            check(answers(g) == first, f"resumed in a new process: {answers(g)}")
            g.run(60)
            check(answers(g) == first, f"and after 60 vsyncs: {answers(g)}")
            if answers(g)["warped"]:
                g.call("room_goto", action="return")
                arrive(g)
                check(where(g) == home and not answers(g)["warped"] and answers(g)["points_held"] == 0
                      and g.data(POINTS, 48) == before, f"back where the warps started, the Circles as before them: {where(g)}, {answers(g)}")
            load_here(g, arrived, work)
            g.run(4)
            check(answers(g) == first, f"loaded in the running game: {answers(g)}")
        finally:
            g.close()

        g = resume(loading, "loading")
        try:
            g.call("room_goto", action="status", enemies=True, scripts=True)  # (the next warp's; this one was asked without)
            arrive(g)
            now = answers(g)
            check(where(g) == LONE_ENEMY and now == first, f"resumed while the room loads, arrived: {where(g)}, {now}")
            log = (work / "loading.log").read_text(errors="replace")
            check("benched" in log and "Arrived in zone" in log, "its enemy benched")
            check(g.value("_mpdScriptSection") == 0, "its scripts dropped")
        finally:
            g.close()
    return check.finish("snapshot_warp_smoke")


if __name__ == "__main__":
    sys.exit(main())
