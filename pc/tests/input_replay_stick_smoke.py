#!/usr/bin/env python3
"""A recording of play with the left stick replays it exactly (input_record.c: L lines).

    python3 pc/tests/input_replay_stick_smoke.py [--card pc/build/test-saves] [--out DIR]

Bug reports carry an input recording (ROOD_RECORD, RPC record) to replay the player's route. It kept the pad bits and the
camera stick but not the left stick that analog movement reads (analog_move.c), so a report of a stick bug (issue 80:
Forest River's ledges) replayed as the D-pad's eight directions and did not happen again.

From a copy of the card (skipped without one), in Forest River (zone 40 room 23) on a rock in the river: a checkpoint, then
a recording of Ashley walked and run with the stick at angles off the D-pad's (part travel, then full), and the stick jump
toward the bank (ledge_grab_smoke's). Back at the checkpoint the recording replays with no input given: his position and
facing must equal the recorded play's at every vsync."""
import argparse
import math
import sys

from analog_common import Checks, field_game, prepare, warp

from test_saves import default_save  # noqa: E402
ZONE, ROOM = 40, 23
ACTOR = "vs_actors_actorRecords[0]->"
YAW = "vs_battle_cameraCurrentSpherical.values.yaw"
ROCK, TOP, HEADING = (20, 11), -368, 3072  # ledge_grab_smoke's first rock, its top, the heading to the bank (east)
STEPS = 140


def stick_toward(yaw, heading, travel=1.0):
    r = math.radians(((heading - yaw) % 4096) * 360 / 4096)
    return [travel * math.sin(r), -travel * math.cos(r)]


def where(game):
    return tuple(game.value(ACTOR + k) for k in ("instance.position.vx", "instance.position.vy", "instance.position.vz",
                                                 "instance.facing"))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "input_replay_stick")
    if not ready:
        return 77
    out, card = ready
    check = Checks()
    recording = out / "stick.rec"
    game = field_game(out, card)
    try:
        game.call("settings", apply=["analog_move 1", "analog_dead_zone 20", "analog_pace 1"])
        if not warp(game, ZONE, ROOM):
            check(False, f"zone {ZONE} room {ROOM} (Forest River): warped")
            return check.finish("input_replay_stick_smoke")
        game.store(YAW, 512)
        game.store(ACTOR + "instance.position.vx", ROCK[0] * 128 + 64 - 40)
        game.store(ACTOR + "instance.position.vy", TOP)
        game.store(ACTOR + "instance.position.vz", ROCK[1] * 128 + 64)
        game.store(ACTOR + "instance.facing", HEADING)
        game.run(20)
        game.mark()

        game.record(recording)
        played = []
        for k in range(STEPS):
            yaw = game.value(YAW)
            if k < 60:  # wander on the rock: part travel, angles between the D-pad's
                stick = stick_toward(yaw, HEADING + int(700 * math.sin(k / 9)), 0.45 + 0.3 * (k % 20) / 20)
            elif k < 80:
                stick = stick_toward(yaw, (HEADING + 2048) % 4096, 0.7)  # back to the rock's far side
            else:
                stick = stick_toward(yaw, HEADING + 37)  # the run and the jump to the bank, a little off east
            press = {"buttons": ["square"]} if k in (96, 97, 98, 99) else {}
            game.call("input", vsyncs=1, left_stick=stick, **press)
            game.run(1)
            played.append(where(game))
        game.record(None)
        text = recording.read_text()
        lefts = [line for line in text.splitlines() if line.startswith("L ")]
        check(len(lefts) >= 20, f"the recording holds the left stick ({len(lefts)} L lines)")
        moved = math.dist(played[0][:3], played[-1][:3])
        check(moved > 128, f"the stick moved him ({moved:.0f} units from his first vsync's place)")
        angles = {p[3] for p in played}
        check(any(a % 512 for a in angles), "he faced angles the D-pad cannot give (not multiples of 512)")

        game.rewind()
        game.replay(recording)
        replayed = []
        for k in range(STEPS):
            game.run(1)
            replayed.append(where(game))
        game.replay(None)
        differ = [k for k in range(STEPS) if played[k] != replayed[k]]
        check(not differ, f"the replay's position and facing equal the play's at every one of {STEPS} vsyncs"
              + ("" if not differ else f" (first differs at vsync {differ[0]}: played {played[differ[0]]}, "
                                       f"replayed {replayed[differ[0]]}; {len(differ)} differ)"))
    finally:
        game.close()
    return check.finish("input_replay_stick_smoke")


if __name__ == "__main__":
    sys.exit(main())
