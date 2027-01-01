#!/usr/bin/env python3
"""A sound is heard from where its source is in the view the player sees (main.c pc_sound_seen, actor_prepare.c pc_actor_sound_heard).

    python3 pc/tests/sound_view_smoke.py [--card pc/build/test-saves] [--out DIR]

Ashley's attack on the Zombie in front of him (camera_stick_action_smoke's room), from one mark, in three lanes: the game's own action camera, the
view staying put, and the right stick held through the action. During the last two the view drawn is not the game's. Every sound with a place in the
world (RPC sfx "placed") is compared with its place projected by the view drawn in that vsync, sampled by this test: the pan within PAN steps (it
runs from 32 to 224) and the volume within VOLUME. In the game's own camera an actor's pan is also within STAYS steps of the place of his root
bone on the screen, which the game pans by. The stick turns the view far enough (APART) that the game's pan would fail, and the game's random numbers and
the actors' places are the same in every vsync of the attack with it as without: a sound out of range in one view and not in the other draws as many."""
import argparse
import os
import pathlib
import shutil
import struct
import sys

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import camera_stick_action_smoke as actions  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402

PAN, VOLUME, STAYS, APART = 3, 3, 10, 12
SPEED = 120  # degrees a second, the setting's default
VSYNCS = 260
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def heard(at, lens, shift):
    """The pan and volume of a camera-space point (main.c vs_main_computeSfxPan); `shift`: 2 for a sound at a point, whose depth is a quarter."""
    z = max(0, min(0xFFFF, int(at[2])))
    x = 160 + at[0] * (min(lens / z, 2) if z else 2)
    return 128 + max(-96, min(96, int((x - 160) * 3 / 10))), 127 - max(0, min(4095, (z >> shift) - 768)) // 32


def seen(view, point):
    m, t = struct.unpack_from("<9h", view), struct.unpack_from("<3i", view, 20)
    return [sum(m[r * 3 + k] * point[k] for k in range(3)) / 4096 + t[r] for r in range(3)]


def lane(g, stick):
    """Every vsync of the attack: the view drawn, its lens and the game's, the root bones, the sounds placed, the game's state."""
    g.call("input", buttons=["circle"], vsyncs=3)
    before, rows = g.call("sfx")["placed_count"], []
    for _ in range(VSYNCS):
        if stick:
            g.call("input", right_stick=[1.0, 0.0], vsyncs=4)
        g.run(1)
        sounds = g.call("sfx")
        new = sounds["placed_count"] - before
        before = sounds["placed_count"]
        roots, places = {}, []
        for i in range(4):
            if g.value(f"vs_actors_actorRecords[{i}]"):
                roots[i] = struct.unpack_from("<3i", g.data(f"vs_actors_actorRecords[{i}]->bones[0]", 32), 20)
                places.append(g.data(f"vs_actors_actorRecords[{i}]->instance.position", 6).hex())
        rows.append({"view": g.data("vs_view.viewMatrix", 32), "lens": g.call("camera_stick")["action"]["frame"]["lens"],
                     "game_lens": g.value("vs_main_projectionDistance"), "roots": roots, "sounds": sounds["placed"][-new:] if new else [],
                     "mode": g.data("vs_battle_execMode", 1)[0], "state": (g.value("randIndex"), places)})
    return rows


def judge(name, rows):
    """Each sound against the views drawn about its vsync. Returns the most the game's own pan differs from what is seen."""
    worst, count, by_game, apart = (0, 0), 0, 0, 0
    for k, row in enumerate(rows):
        for _, slot, x, y, z, pan, volume in row["sounds"]:
            count += 1
            shift = 2 if slot < 0 else 0
            near = [heard(seen(r["view"], (x, y, z)), r["lens"], shift) for r in rows[max(0, k - 2):k + 1]]  # (a game frame is two vsyncs)
            worst = max(worst, min((abs(p - pan), abs(v - volume)) for p, v in near))
            if slot in row["roots"]:
                games = [heard(r["roots"][slot], r["game_lens"], 0)[0] for r in rows[max(0, k - 2):k + 1]]
                by_game = max(by_game, min(abs(p - pan) for p in games))
                apart = max(apart, min(abs(p - q[0]) for p in games for q in near))
    check(count >= 3, f"{name}: the attack has sounds with a place ({count})")
    check(worst[0] <= PAN and worst[1] <= VOLUME, f"{name}: each is heard where the view drawn has it (at most {worst[0]} steps of pan, {worst[1]} of volume)")
    return by_game, apart


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    from checkpoints import launch_at
    import effect_census as census
    import present_steps as steps
    actions.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "sound_view").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    g = launch_at("save_room", card=actions.card_copy(out), fast=True, log=out / "game.log", extra_env=actions.env_of(out))
    try:
        census.warp(g, *actions.ROOM, enemies=True)
        g.press("circle", 3, 30)  # the weapon drawn
        g.run(560)
        steps.enemy_near(g)
        g.call("input", buttons=["circle"], vsyncs=3)  # the targeting sphere
        g.run(30)
        g.pause()
        lanes = {}
        for name, camera, stick in (("the game's camera", 1, False), ("the view staying put", 0, False), ("the stick held", 0, True)):
            g.call("settings", apply=[f"action_camera {camera}", f"camera_stick_speed {SPEED}"])
            g.mark() if not lanes else g.rewind()
            lanes[name] = lane(g, stick)
        for name, rows in lanes.items():
            by_game, apart = judge(name, rows)
            if name == "the game's camera":
                check(by_game <= STAYS, f"{name}: an actor's pan is the game's own within a few steps ({by_game})")
            if name == "the stick held":
                check(apart >= APART, f"{name}: the game's own view would pan a sound {apart} steps away (the control)")
        still, held = lanes["the view staying put"], lanes["the stick held"]
        field = next((k for k, r in enumerate(still) if k > 20 and r["mode"] != 2), len(still))  # (an action begun later waits for the camera)
        first = next((k for k, (a, b) in enumerate(zip(still[:field], held)) if a["state"] != b["state"]), None)
        if first is not None:
            print(f"vsync {first} of {field}: {still[first]['state']} without, {held[first]['state']} with")
        check(first is None, f"the action is the same every vsync with the stick as without ({'first differs at ' + str(first) if first is not None else f'{field} vsyncs: random index, places'})")
    finally:
        g.close()
    print("FAIL: " + "; ".join(failures) if failures else "PASS: every sound is heard where its source is seen")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
