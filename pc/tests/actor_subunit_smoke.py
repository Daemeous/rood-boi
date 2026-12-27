#!/usr/bin/env python3
"""A character moves smoothly: the fraction of a unit the game's whole-unit position loses (pc/src/analog_move.c pc_actor_subunit_offset).

    python3 pc/tests/actor_subunit_smoke.py [--card pc/build/test-saves] [--out DIR]

The game adds a step to an actor's whole-unit position each tick and drops the fraction (the stick's step: its carried remainder is
what it dropped; an eased move: a fraction of what is left, truncated), so a slow walk moves 0, 0, 1, 0, 0, 1 units a game frame.
The port keeps the dropped fraction in its own record per actor (never read by the game: its position, collision, AI and saves are
the same) and draws the actor where it truly is. From a copy of the card (skipped without one), warped to the Crumbling Market
(zone 48 room 21), the weapon sheathed, Ashley walking with the stick (RPC state: the game's position and the fraction he is
drawn past it):

- the control: the game's own position path jitters (cubic-fit residual over 10 game frames) and steps unevenly at a slow walk
- smooth: the path he is drawn at is smooth to rounding (under 0.02 unit RMS) and his steps even (CV under 0.02), at a half
  push and a slow one, and he is never a unit or more from the game's position
- vertex_snap 1 (the PS1's look): he is drawn at the game's position
- the fraction is void when the game moves his any other way: warped, he stands at his whole position; rewound to a marked moment
  he is where the game had his (the record is port state, never part of the game's state, and the position it was stamped with is another)"""
import argparse
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from analog_common import Checks, field_game, prepare, warp
from test_saves import default_save  # noqa: E402
import vertex_jitter as vj

ROOM = (48, 21)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "actor_subunit")
    if not ready:
        return 77
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    try:
        check(warp(game, *ROOM), f"warped to zone {ROOM[0]} room {ROOM[1]}")
        game.call("settings", apply=["analog_move 1"])
        game.call("graphics", interpolate=True, vertex_snap=0)
        game.run(30)
        for travel in (0.5, 0.3):
            report = vj.position_steps(game, travel)
            rows = [r for r in report["actors"] if r["slot"] == 0]
            check(len(rows) == 1, f"Ashley walks at {travel} of the stick's travel")
            if not rows:
                continue
            whole, drawn, whole_cv, drawn_cv = rows[0]["whole"], rows[0]["drawn"], rows[0]["whole_cv"], rows[0]["drawn_cv"]
            check(whole > 0.04 and whole_cv > 0.01, f"control: the game's own position jitters {whole:.3f} units RMS, its steps CV {whole_cv:.3f}")
            check(drawn < 0.02, f"smooth: he is drawn on a path that jitters {drawn:.3f} units RMS (under 0.02)")
            check(drawn_cv < 0.02, f"smooth: his steps are even (CV {drawn_cv:.3f}, under 0.02)")
            check(report["gap"] < 1.0, f"smooth: never a unit from the game's position (worst {report['gap']:.3f})")

        # vertex_snap 1: the PS1's whole units
        game.call("graphics", vertex_snap=1)
        game.run(4)
        report = vj.position_steps(game, 0.3)
        check(report["gap"] == 0.0, "vertex_snap 1: he is drawn at the game's position")
        game.call("graphics", vertex_snap=0)

        # the record is port state, not game state: a rewind restores the game's position, and he stands where the game has him, within a
        # unit, until his next step; warped, he stands at his whole position
        game.call("input", vsyncs=60, left_stick=[0.0, -0.3])
        game.run(30)
        game.mark()
        marked = [a for a in game.state()["actors"] if a["slot"] == 0][0]
        game.run(30)
        game.rewind()
        again = [a for a in game.state()["actors"] if a["slot"] == 0][0]
        check((again["x"], again["z"]) == (marked["x"], marked["z"]) and max(abs(v) for v in again["sub"]) < 1.0,
              f"a rewind restores his position (his fraction {again['sub'][0]:.3f}, {again['sub'][2]:.3f}, under a unit)")
        game.run(60)
        warp(game, 48, 21)
        stood = [a for a in game.state()["actors"] if a["slot"] == 0][0]
        check(all(abs(v) == 0.0 for v in stood["sub"]), "warped, he stands at his whole position")
    finally:
        game.close()
    return check.finish("actor_subunit_smoke")


if __name__ == "__main__":
    sys.exit(main())
