#!/usr/bin/env python3
"""A jump made with the stick reaches a ledge the way the D-pad's does (issue 80: Forest River; vs_actors_moveActorWithCollision.zig).

    python3 pc/tests/ledge_grab_smoke.py [--card pc/build/test-saves] [--out DIR]

In Forest River (Snowfly Forest, zone 40 room 23) the way out of the river is a running jump from a rock in it to a bank: the
bank's top is above the jump's highest point, so he reaches it only by the ledge (he pulls himself up or hangs and climbs).
A jump that meets the bank's wall is pushed back off it by the wall contacts (8 to 16 units a frame) and comes in again, and
that step finds the ledge. The stick's free-angle step held him at the wall instead (the push that reverses a step stops him:
analog_corner_smoke's ratchet), so he slid down the wall into the river nearly every time.

From a copy of the card (skipped without one), warped to Forest River, Ashley is placed on each rock at five distances from
its edge, faces the bank and jumps (Square) with the stick held full toward it, then with the D-pad (the original's input,
the camera set so a D-pad direction points at the bank). Every jump must end on the bank, with either input: with the stick
he used to end in the river in 9 of 10."""
import argparse
import math
import sys

from analog_common import Checks, field_game, prepare, warp

from test_saves import default_save  # noqa: E402
ZONE, ROOM = 40, 23
ACTOR = "vs_actors_actorRecords[0]->"
YAW = "vs_battle_cameraCurrentSpherical.values.yaw"
# (rock tile, its top's height, the heading to the bank (the game's 12-bit direction: 1024 west, 3072 east), the bank's first tile; banks at -512, rocks -368 and -384)
JUMPS = [((20, 11), -368, 3072, (22, 11)), ((18, 9), -384, 1024, (15, 9))]
OFFSETS = (-40, -20, 0, 20, 40)  # along the heading from the rock's centre
DPAD = [["up"], ["up", "right"], ["right"], ["down", "right"], ["down"], ["down", "left"], ["left"], ["up", "left"]]
HOLD = 100


def stick_toward(yaw, heading):
    """The full stick that moves him toward `heading`: the stick's angle is added to the camera's yaw."""
    r = math.radians(((heading - yaw) % 4096) * 360 / 4096)
    return [math.sin(r), -math.cos(r)]


def dpad_toward(yaw, heading):
    turn = ((heading - yaw) % 4096) / 512
    return DPAD[round(turn) % 8] if abs(turn - round(turn)) < 0.01 else None


def jump(game, x, y, z, heading, dpad):
    """Ashley stood at (x, y, z) facing `heading`, running and jumping toward it: where he is HOLD vsyncs later."""
    game.rewind()
    game.store(ACTOR + "instance.position.vx", x)
    game.store(ACTOR + "instance.position.vy", y)
    game.store(ACTOR + "instance.position.vz", z)
    game.store(ACTOR + "instance.facing", heading)
    game.run(20)
    for k in range(HOLD // 2):
        yaw = game.value(YAW)
        press = ["square"] if k in (1, 2) else []
        if dpad:
            game.call("input", vsyncs=2, buttons=dpad_toward(yaw, heading) + press)
        else:
            game.call("input", vsyncs=2, left_stick=stick_toward(yaw, heading), **({"buttons": press} if press else {}))
        game.run(2)
    p = game.state()["player"]
    return p["x"], p["y"], p["z"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "ledge_grab")
    if not ready:
        return 77
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    try:
        game.call("settings", apply=["analog_move 1", "analog_dead_zone 20", "analog_pace 1"])
        if not warp(game, ZONE, ROOM):
            check(False, f"zone {ZONE} room {ROOM} (Forest River): warped")
            return check.finish("ledge_grab_smoke")
        game.store(YAW, 512)  # D-pad directions point east and west
        game.run(4)
        game.mark()
        for (rx, rz), top, heading, (bx, bz) in JUMPS:
            dx = round(math.cos(math.radians((3072 - heading) * 360 / 4096)))
            for mode in ("stick", "D-pad"):
                dpad = mode == "D-pad"
                if dpad and dpad_toward(game.value(YAW), heading) is None:
                    check(False, f"rock ({rx},{rz}): a D-pad direction points at the bank (camera yaw {game.value(YAW)})")
                    continue
                ends = []
                for offset in OFFSETS:
                    ends.append(jump(game, rx * 128 + 64 + dx * offset, top, rz * 128 + 64, heading, dpad))
                on_bank = [e for e in ends if e[1] <= -448 and (e[0] // 128 - bx) * dx >= 0]  # on the bank's height, past its edge
                check(len(on_bank) == len(OFFSETS),
                      f"rock ({rx},{rz}) to the bank ({bx},{bz}), {mode}: {len(on_bank)} of {len(OFFSETS)} jumps reach the bank"
                      + ("" if len(on_bank) == len(OFFSETS) else f" (ends {ends})"))
    finally:
        game.close()
    return check.finish("ledge_grab_smoke")


if __name__ == "__main__":
    sys.exit(main())
