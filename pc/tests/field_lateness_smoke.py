#!/usr/bin/env python3
"""The game's clock counts every paced field's lateness, a game late at every field included (T1 W6,
pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md; pc/src/game_clock.c).

    python3 pc/tests/field_lateness_smoke.py [--seconds 3]

Two runs on a private Xvfb, paced at 59.94 Hz (not --fast), from the title, each `seconds` of fields stepped in six parts with the
game held (paused, redrawing) for 0.3 s between them, as the tests' games are between their requests:
- on time: RPC present_stats field_start_late_ms counts nearly every field stepped as paced, and none more than 20 ms late: a
  hold leaves nothing to catch up on;
- late at every field (ROOD_TEST_STALL=25:1: the game's thread sleeps 25 ms each field, longer than a field): nearly every field
  stepped is counted as paced, and nearly all of those as over 4 ms late. Before the clock, fields stepped after a held redraw were
  not counted until one started on time, which a game late at every field never does: this run reported 0 paced fields."""
import argparse
import pathlib
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402

PARTS = 6
HELD_S = 0.3
COUNTED = 0.9  # the share of the fields stepped that must be counted as paced


def run(label, stall, seconds):
    log = OUT / f"field-lateness-{label}.log"
    OUT.mkdir(parents=True, exist_ok=True)
    settings = OUT / f"field-lateness-{label}.cfg"
    settings.write_text("lighting_preset original\naa off\n")  # the host's timing, not the GPU's
    env = {"ROOD_SETTINGS": str(settings)}
    if stall:
        env["ROOD_TEST_STALL"] = stall
    game = Game.launch(headless="xvfb", log=str(log), extra_env=env, fast=False)
    try:
        game.wait_title()
        game.run(30)
        game.call("present_stats", reset=True)
        fields = 0
        for _ in range(PARTS):
            n = int(seconds * 59.94 / PARTS)
            game.run(n)
            fields += n
            time.sleep(HELD_S)
        late = game.call("present_stats")["field_start_late_ms"]
    finally:
        game.close()
    print(f"{label}: {fields} fields stepped, {late['paced']} paced, latest {late['max']:.2f} ms late, over 4/20/40 ms: "
          f"{late['over_4']}/{late['over_20']}/{late['over_40']}")
    return fields, late


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--seconds", type=float, default=3)
    args = parser.parse_args()
    failures = []
    fields, late = run("on-time", "", args.seconds)
    if late["paced"] < fields * COUNTED:
        failures.append(f"on time: only {late['paced']} of {fields} fields counted as paced")
    if late["over_20"]:
        failures.append(f"on time: {late['over_20']} fields counted over 20 ms late (latest {late['max']:.1f} ms): "
                        "the fields after a hold are counted against the schedule the hold left behind")
    fields, late = run("late", "25:1", args.seconds)
    if late["paced"] < fields * COUNTED:
        failures.append(f"late at every field: only {late['paced']} of {fields} fields counted as paced: the lateness count "
                        "does not see a game that is late at every field")
    if late["over_4"] < late["paced"] * COUNTED or late["max"] < 8:
        failures.append(f"late at every field: {late['over_4']} of {late['paced']} paced fields counted over 4 ms late "
                        f"(latest {late['max']:.1f} ms)")
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    print("PASS: every paced field counted, on time after holds, and late when the game is late at every field")
    return 0


if __name__ == "__main__":
    sys.exit(main())
