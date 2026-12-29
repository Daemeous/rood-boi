#!/usr/bin/env python3
"""A body outside its room's map (vs_field_collisionCellAt: no cell there).

    python3 pc/tests/outside_map_smoke.py [--card pc/build/test-saves] [--out DIR] [--only enemy,walk,charge,ashley,boss]

Some of the game's moves are checked against nothing: a flying enemy's, an event script's, Guildenstern's charge. Where there is no cell there is no trap, no pit, no event, no door and no slow floor. The room is 7 by 17 tiles; a body is put
two tiles beyond each of its four edges and the game runs 200 vsyncs:
  enemy   an enemy, Ashley's weapon drawn and the targeting sphere opened: it keeps its HP and its place in the room
  walk    the same enemy told to walk where it stands (the walk's floor probe finds no cell): no trap, no fall, and not lifted out of the room
  charge  an enemy moved from the room past the edge as Guildenstern's charge moves him (no position written by the test)
  ashley  Ashley himself: he keeps his HP and stays in this room (no fall, no door), standing and told to walk, and brought back in he walks
  boss    Guildenstern in his last arena, its event scripts running: he takes his place at the edge and charges, all of it inside the map;
          put outside, or charging out from his orbit, he comes back by himself and fights on for 2000 vsyncs
A game that stops ends its RPC: the lane fails there, and the next begins from a new boot."""
import argparse
import math
import pathlib
import shutil
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import camera_stick_action_smoke as stick  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)
ENEMY = 3
BOSS_ROOM = (27, 1)
BOSS = 2
BEYOND = 2 * 128 + 64  # units past the edge
VSYNCS = 200
check, failures = stick.check, stick.failures


def feet(g, slot):
    return struct.unpack("<3h", g.data(f"vs_actors_actorRecords[{slot}]->instance.position", 6))


def put(g, slot, at):
    """As the game's own movers do: the place, and the tile it is on (a byte each way)."""
    for k, v in zip(("vx", "vy", "vz"), at):
        g.store(f"vs_actors_actorRecords[{slot}]->instance.position.{k}", v)
    for k, v in zip(("currentTileX", "currentTileZ"), (at[0], at[2])):
        g.store(f"vs_actors_actorRecords[{slot}]->instance.{k}", int(v / 128) & 255)


def hp(g, slot):
    return g.value(f"vs_battle_actors[{slot}]->stats.currentHP")


def boot(out):
    from checkpoints import launch_at
    import effect_census as census
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("save_room", card=stick.card_copy(out), fast=True, log=out / "game.log", extra_env=stick.env_of(out))
    census.warp(g, *ROOM, enemies=True)
    g.press("circle", 3, 30)  # the weapon drawn
    g.run(560)
    g.pause()
    g.mark()
    return g


def places(g):
    wide, deep = (g.value(f"_zoneContext.{k}") * 128 for k in ("tileColumns", "tileRows"))
    x, y, z = feet(g, 0)
    return {"left": (-BEYOND, y, z), "right": (wide + BEYOND, y, z), "near": (x, y, -BEYOND), "far": (x, y, deep + BEYOND)}


def outside(g, at):
    x, _, z = at
    return not (0 <= x < g.value("_zoneContext.tileColumns") * 128 and 0 <= z < g.value("_zoneContext.tileRows") * 128)


def enemy(g, name, at):
    before = hp(g, ENEMY)
    put(g, ENEMY, at)
    g.run(20)
    for _ in range(2):  # the targeting sphere, and what it offers
        g.press("circle", 3, 30)
    g.press("cross", 3, 30)
    g.run(VSYNCS - 119)
    check(outside(g, feet(g, ENEMY)), f"{name}: still outside {feet(g, ENEMY)}")
    check(abs(feet(g, ENEMY)[1] - at[1]) < 1024, f"{name}: at the room's height")
    check(hp(g, ENEMY) == before > 0, f"{name}: no trap and no fall (HP {before}, {hp(g, ENEMY)})")


def walk(g, name, at):
    before = hp(g, ENEMY)
    put(g, ENEMY, at)
    g.run(2)
    record, start = f"vs_battle_actors[{ENEMY}]->", feet(g, ENEMY)
    for v in range(VSYNCS):
        g.store(record + "commandOpcode", 15)  # walk: heading and speed in the first word
        g.store(record + "commandArg0", (16 << 16) | (v // 25 * 512))
        g.store(record + "commandState", 0x80)
        g.run(1)
    end = feet(g, ENEMY)
    check(hp(g, ENEMY) == before > 0, f"{name}: told to walk every way for {VSYNCS} vsyncs, no trap and no fall (HP {before}, {hp(g, ENEMY)})")
    check(abs(end[1] - start[1]) < 1024, f"{name}: at the room's height ({start}, {end})")


def charge(g, name, at):
    """Guildenstern's own movement (command 19: to a place, checked against nothing) from the room past its edge, a stride every frame."""
    before, x, z = hp(g, ENEMY), *feet(g, ENEMY)[::2]
    y, record, out = feet(g, ENEMY)[1], f"vs_battle_actors[{ENEMY}]->", 0
    for v in range(VSYNCS):
        t = min(1, v / 60)
        for arg, value in (("commandArg0", x + (at[0] - x) * t), ("commandArg1.s32", z + (at[2] - z) * t), ("commandArg2", y)):
            g.store(record + arg, int(value) << 12)
        g.store(record + "commandOpcode", 19)
        g.store(record + "commandState", 0x80)
        g.run(1)
        out += outside(g, feet(g, ENEMY))
    check(out > 60, f"{name}: outside for {out} vsyncs, {feet(g, ENEMY)}")
    check(hp(g, ENEMY) == before > 0, f"{name}: no trap and no fall (HP {before}, {hp(g, ENEMY)})")


def ashley(g, name, at):
    before, room, stood = hp(g, 0), g.call("rooms")["current"], feet(g, 0)
    put(g, 0, at)
    g.run(VSYNCS // 2)
    g.call("input", buttons=["left"], vsyncs=20)
    g.run(VSYNCS // 2)
    check(outside(g, feet(g, 0)), f"{name}: still outside {feet(g, 0)}")
    check(hp(g, 0) >= before > 0, f"{name}: no fall (HP {before}, {hp(g, 0)})")
    check(g.call("rooms")["current"] == room and g.data("vs_battle_execMode", 1)[0] == 1, f"{name}: in the same room, in the field")
    put(g, 0, stood)
    g.run(30)
    g.call("input", buttons=["up"], vsyncs=40)
    g.run(60)
    check(feet(g, 0) != stood and not outside(g, feet(g, 0)), f"{name}: back in the room he walks ({stood}, {feet(g, 0)})")


def boss_flag(g):
    """0 he circles, 1 to 3 the event script has him, 4 he charges, 5 and 6 it is over (his spell; or a blow broke it)."""
    return g.data("vs_main_stateFlags", 1, 0xA6)[0]


def boss_boot(out):
    from checkpoints import launch_at
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("save_room", card=stick.card_copy(out), fast=True, log=out / "game.log", extra_env=stick.env_of(out))
    g.call("room_goto", zone=BOSS_ROOM[0], room=BOSS_ROOM[1], cell=[10, 0, 16], enemies=True, scripts=True)
    for _ in range(50):  # the event before the fight
        g.run(100)
        if g.call("rooms")["current"] == list(BOSS_ROOM) and g.data("vs_battle_execMode", 1)[0] == 1:
            break
    g.store("vs_battle_actors[0]->stats.maxHP", 9999)
    g.run(900)
    g.pause()
    g.mark()
    return g


def fight(g, vsyncs, done=lambda: False):
    """Each vsync's flag and place; Ashley's HP kept up."""
    rows = []
    for v in range(vsyncs):
        if v % 50 == 0:
            g.store("vs_battle_actors[0]->stats.currentHP", 9999)
        g.run(1)
        rows.append((boss_flag(g), feet(g, BOSS)))
        if done():
            break
    return rows


def boss(out):
    g = boss_boot(out)
    try:
        if not check(g.value(f"vs_battle_actors[{BOSS}]->subType") == 0xAD, "boss: Guildenstern in his arena"):
            return
        g.rewind()
        g.store(f"vs_battle_actors[{BOSS}]->stats.currentHP", g.value(f"vs_battle_actors[{BOSS}]->stats.maxHP") * 7 // 10)
        rows = fight(g, 6000, lambda: boss_flag(g) == 4)
        rows += fight(g, 6000, lambda: boss_flag(g) == 0)
        path = [at for flag, at in rows if flag == 4]
        far = max((math.dist(at, path[0]) for at in path), default=0)
        check(far > 3000 and rows[-1][0] == 0, f"boss: below three quarters of his HP he charges ({far:.0f} units) and circles again")
        check(not any(outside(g, at) for _, at in rows), "boss: inside the map all through it")
        for side, at in places(g).items():
            g.rewind()
            put(g, BOSS, (at[0], feet(g, BOSS)[1], at[2]))
            back = next((v for v, (_, p) in enumerate(fight(g, 60, lambda: not outside(g, feet(g, BOSS)))) if not outside(g, p)), None)
            check(back is not None, f"boss {side}: put outside while he circles, he is back after {back} vsyncs")
        for hit in (False, True):
            g.rewind()
            g.store_data("vs_main_stateFlags", b"\x04", 0xA6)
            rows = []
            while boss_flag(g) == 4 and len(rows) < 6000:
                if hit:  # as a blow of Ashley's does (vs_battle_aiApplyActorActionReaction)
                    g.store("vs_battle_aiArenaOrbit->isOrbiting", 0)
                rows += fight(g, 1)
            rows += fight(g, 6000, lambda: boss_flag(g) == 0)
            out_at = [at for _, at in rows if outside(g, at)]
            name = f"boss charge from his orbit{', broken by a blow' if hit else ''}"
            check(bool(out_at), f"{name}: it carries him outside ({out_at[-1] if out_at else rows[-1][1]})")
            after = fight(g, 2000)
            back = next((v for v, (_, p) in enumerate(after) if not outside(g, p)), None)
            check(back is not None and not any(outside(g, p) for _, p in after[back:]),
                  f"{name}: back inside {back} vsyncs after it, and there for the rest of 2000")
    except Exception as e:  # the game is gone
        check(False, f"boss: the game stopped ({str(e)[:120]})")
    finally:
        g.close()


LANES = {"enemy": enemy, "walk": walk, "charge": charge, "ashley": ashley}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--only", default=",".join([*LANES, "boss"]))
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    stick.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "outside_map").resolve()
    shutil.rmtree(out, ignore_errors=True)
    lanes = args.only.split(",")
    if "boss" in lanes:
        lanes.remove("boss")
        boss(out / "boss")
    boots, g = 0, boot(out / "0") if lanes else None
    try:
        for lane in lanes:
            for side, at in places(g).items():
                name = f"{lane} {side}"
                try:
                    g.rewind()
                    LANES[lane](g, name, at)
                except Exception as e:  # the game is gone
                    check(False, f"{name}: the game stopped ({str(e)[:120]})")
                    g.close()
                    boots += 1
                    g = boot(out / str(boots))
                    g.rewind()
    finally:
        if g:
            g.close()
    print(f"{len(failures)} failure(s)" if failures else "outside_map_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
