#!/usr/bin/env python3
"""Room scripts that address an actor who isn't there: rooms entered out of the story's order (the Room Browser).

A room's spawn list hides its boss on one story flag, its scene plays on another. Zone 53 room 1's boss sets the first
(187) past what zone 48 room 3 and zone 14 room 0 ask for, so their scenes play with no boss: the game stopped there
("attempt to use null value"). Such an opcode is passed over, with a line in the log (game/battle/script_actors.zig),
and a door the scene barred for a fight that cannot happen opens. One case a kind:

  in_order  48/3 and 14/0 as the story reaches them: the enemies are there, the doors stay barred for the fight, nothing
            is passed over (an actor the port lost would show here)
  after     53/1's boss defeated, then 48/3 and 14/0: the scene ends, the log says so, the story's flags stay, he walks out
  sweep     after 53/1 too: every room whose entry script bars the doors: the game runs, the scene ends, and barred doors
            have an enemy to fight
  lost      models that do not load (forced: RPC fail_actor_textures, as damaged files would): 48/3's boss as the story reaches
            him, and a room whose entry script bars the doors for its enemies, first as it is (the control: enemies, barred),
            then with them lost: none is there, the player is told, no door stays barred, he walks out; no win stands in
            for theirs (the boss's end's story flags and the room's clear flags stay). in_order and sweep: a room that lost no
            actor is left as it is, its player not told
  scene_spawn  a scene's actor (op 0x20, installed before its model loads) whose model does not load: taken out, the scene ends
  ashley    Ashley's own model does not load: a plain error in the log, and the game closes (status 3)

    python3 pc/tests/absent_actor_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]
"""
import argparse
import math
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import story_scan  # noqa: E402
from analog_common import Checks, prepare  # noqa: E402
from room_state_smoke import clear  # noqa: E402
from rood_rpc import RpcError  # noqa: E402
from save_anywhere_smoke import Run  # noqa: E402
from save_safe_smoke import ASHLEY, Room  # noqa: E402
from test_saves import default_save  # noqa: E402

BOSS = (53, 1)
CLEAR_ROOM = (32, 19)  # no enemies, crates, traps or platforms
ROOMS = {(48, 3): 293, (14, 0): 190}  # the room and the flag its scene plays on
DOORS = {(48, 3): (5, 1, -1), (14, 0): (6, 13, 1)}  # the cell before a door of each, and which way in z the door is
PROGRESS, BARRED = 187, 40
PASSED = "isn't there: passed over"
SCENE = 900  # steps of 10 frames at most for a scene, its dialogue skipped


def flag(g, n):
    return g.data("vs_main_stateFlags", 1, n)[0]


def enemies(g):
    """The enemies in the room, defeated ones still on the floor included."""
    slots = [i for i in range(1, 16) if g.value(f"vs_battle_actors[{i}]")]
    return [i for i in slots if g.value(f"vs_battle_actors[{i}]->allegiance") & 0x7FFF == 4]


def heal(g):
    g.store("vs_battle_actors[0]->stats->maxHP", 999)
    g.store("vs_battle_actors[0]->stats->currentHP", 999)  # (he fights nobody here)


def scene(g):
    """The room's event to its end: whether it ended."""
    quiet = 0
    for step in range(SCENE):
        heal(g)
        if g.value("vs_event_playbackPhase") == 0:
            quiet += 1
            if quiet == 6:
                return True
        else:
            quiet = 0
            if step % 3 == 0:
                g.press("start" if step % 2 else "cross", vsyncs=3, settle=3)
        g.run(10)
    return False


def log_of(g):
    return pathlib.Path(g.log).read_text(errors="replace")


def beat_boss(r, name, check):
    g = r.field(name, True)
    room = Room(g)
    check(room.goto(BOSS, enemies=True) and scene(g), f"{BOSS} entered")
    clear(g)
    check(flag(g, PROGRESS) == 30, f"{BOSS}'s boss defeated: story flag {PROGRESS} is {flag(g, PROGRESS)}")
    return g, room


def walks_out(g, where):
    """He goes to one of the room's doors, opens it and walks through: whether another room takes him, or the door says
    it is barred (None)."""
    x, z, way = DOORS[where]
    heading = 0x800 if way > 0 else 0  # (facing 0 looks to lower z)
    for name, value in ("position.vx", x * 128 + 64), ("position.vz", z * 128 + 64), ("currentTileX", x), ("currentTileZ", z), ("facing", heading):
        g.store(ASHLEY + name, value)
    g.run(10)
    g.press("cross", vsyncs=3, settle=20)
    if g.value("vs_event_playbackPhase"):
        scene(g)
        return None
    for _ in range(90):
        yaw = g.value("vs_battle_cameraCurrentSpherical.values.yaw")
        r = math.radians(((heading - yaw) % 4096) * 360 / 4096)
        g.call("input", vsyncs=6, left_stick=[math.sin(r), -math.cos(r)])
        g.run(6)
        st = g.state()
        if (st["zone"], st["room"]) != where:
            return True
    return False


def case_in_order(r, check):
    for where in ROOMS:
        g = r.field(f"order-{where[0]}", True)
        check(Room(g).goto(where, enemies=True), f"{where} entered, story flag {PROGRESS} at {flag(g, PROGRESS)}")
        check(scene(g), "its scene ends")
        check(enemies(g) and flag(g, BARRED) == 1, f"enemies {enemies(g)}, doors barred {flag(g, BARRED)}")
        check(PASSED not in log_of(g), "no opcode passed over")
        check(walks_out(g, where) is None, "the door says it is barred")
        check(not lost_lines(g), f"no actor lost, the fight not asked, the player not told: {lost_lines(g)[:2]}")


def case_after(r, check):
    for where, story in ROOMS.items():
        g, room = beat_boss(r, f"after-{where[0]}", check)
        before = flag(g, PROGRESS), flag(g, story)
        check(room.goto(where, enemies=True), f"{where} entered after it")
        check(scene(g), "its scene ends")
        lines = [x for x in log_of(g).splitlines() if PASSED in x and f"room {where[0]}/{where[1]}:" in x]
        check(len(lines) == 1, f"one line in the log for it: {lines}")
        check(flag(g, BARRED) == 0, f"enemies {enemies(g)}, doors barred {flag(g, BARRED)}")
        check((flag(g, PROGRESS), flag(g, story)) == before, f"story flags {PROGRESS} and {story} as before: {before}")
        check(walks_out(g, where) is True, "he walks out")


def barring_rooms():
    """The rooms whose entry script sets the flag that bars the doors."""
    sizes, _, rooms = story_scan.load(ROOT / "data", None)
    for where, room in sorted(rooms.items()):
        script, at = room["script"] or b"", 16
        while at < len(script) and sizes[script[at]]:
            if script[at] == 0x50 and script[at + 1] == 0x70 and script[at + 2] >> 2 == BARRED and script[at + 3] == 1:
                yield where
                break
            at += sizes[script[at]]


def case_sweep(r, check):
    g, room = beat_boss(r, "sweep", check)
    passed = 0
    for where in barring_rooms():
        heal(g)
        arrived, ended = room.goto(where, enemies=True), scene(g)
        count = log_of(g).count(PASSED)
        note = "passed over" if count > passed else ""
        passed = count
        stuck = flag(g, BARRED) == 1 and not enemies(g)
        check(arrived and ended and not stuck, f"{where}: arrived {arrived}, scene ended {ended}, enemies {len(enemies(g))}, "
              f"doors barred {flag(g, BARRED)} {note}")
    check(passed > 0, f"{passed} rooms with an absent actor")
    check(not lost_lines(g), f"no actor lost in them, no fight asked for one, the player not told (barred doors with no enemy "
                             f"standing are the game's own): {lost_lines(g)[:2]}")


LOST = "did not load"
OPENED, TOLD, TAKEN = "for actors that did not load, and no enemy is left: they open", "told the player: Someone in this room", \
    "the scene's actor did not load: taken out"
CLEARED = (201,)  # the flag 12/1's fight end sets (its door script 1, with the doors unbarred)


def lost_lines(g):
    """The log's lines of a lost actor: its barred doors opened, the player told (script_actors.zig lostActors)."""
    return [x for x in log_of(g).splitlines() if OPENED in x or TOLD in x]


def settle(g):
    """A scene that starts after (none should, for the lost actors: script_actors.zig lostActors), to its end."""
    for _ in range(12):
        g.run(10)
        if g.value("vs_event_playbackPhase"):
            return scene(g)
    return True


def case_lost(r, check):
    where, story = (48, 3), ROOMS[(48, 3)]
    g = r.field("lost-boss", True)
    before = flag(g, PROGRESS), flag(g, story)
    g.call("fail_actor_textures", who="others")
    check(Room(g).goto(where, enemies=True), f"{where} entered, story flag {PROGRESS} at {before[0]}, its boss's models failing")
    check(scene(g) and settle(g), "its scene ends")
    lines = [x for x in log_of(g).splitlines() if LOST in x]
    check(not enemies(g) and lines, f"no enemy there ({enemies(g)}), the log says why: {lines[:2]}")
    check(TOLD in log_of(g), "the player is told: an enemy did not load, the files may be damaged, back to a save")
    check((flag(g, PROGRESS), flag(g, story)) == before, f"no win stands in for the boss's: story flags {PROGRESS} and {story} as "
                                                         f"before, {before} ({(flag(g, PROGRESS), flag(g, story))})")
    check(flag(g, BARRED) == 0, f"doors barred {flag(g, BARRED)}")
    check(walks_out(g, where) is True, "he walks out")
    r.close()

    g = r.field("lost-doors", True)
    room = Room(g)
    for where in (w for w in barring_rooms() if w not in ROOMS and w != BOSS):
        if room.goto(where, enemies=True) and scene(g) and enemies(g) and flag(g, BARRED) == 1:
            break
    else:
        check(False, "a room whose entry script bars the doors for enemies there")
        return
    check(not lost_lines(g), f"{where} as it is (the control): enemies {enemies(g)}, doors barred, the fight not asked, no word")
    heal(g)
    cleared = [flag(g, n) for n in CLEARED]
    g.call("fail_actor_textures", who="others")
    check(room.goto(CLEAR_ROOM) and room.goto(where, enemies=True), f"{where} entered again, its enemies' models failing")
    check(scene(g) and settle(g), "its scene ends")
    check(not enemies(g) and LOST in log_of(g), f"no enemy there ({enemies(g)}), the log says why")
    check(TOLD in log_of(g), "the player told")
    check([flag(g, n) for n in CLEARED] == cleared, f"no win stands in for the fight's: flags {CLEARED} as before, {cleared}")
    check(flag(g, BARRED) == 0 and OPENED not in log_of(g), "its scene, which needs the enemy, did not bar the doors (nothing opened)")
    # (a room whose doors are barred with a lost enemy and none standing, as a scene that bars them without asking for him would
    # leave it: the room's lost count and the flag set as that scene would, and the doors open)
    g.store("vs_actors_lostRoomActors", 1)
    g.store_data("vs_main_stateFlags", [1], offset=BARRED)
    g.run(20)
    told = log_of(g).count(TOLD)
    check(flag(g, BARRED) == 0 and OPENED in log_of(g) and told == 1, f"barred so, the doors open, the log says why, the player told "
                                                                       f"once a room ({told}): doors barred {flag(g, BARRED)}")
    check(flag(g, BARRED) == 0, f"doors barred {flag(g, BARRED)}")
    g.call("fail_actor_textures", who="none")


SCENE_SPAWNS = [(32, 6), (32, 2), (9, 4), (20, 0), (32, 17), (33, 0)]  # rooms whose entry script spawns actors (op 0x20)


def case_scene_spawn(r, check):
    g = r.field("lost-scene", True)
    room = Room(g)
    g.call("fail_actor_textures", who="others")
    for where in SCENE_SPAWNS:
        arrived = room.goto(CLEAR_ROOM) and room.goto(where)
        if arrived and TAKEN in log_of(g):
            break
    else:
        check(False, f"a scene spawned an actor whose model failed, in one of {SCENE_SPAWNS}")
        return
    check(scene(g) and settle(g), f"{where}: the scene that spawned the actor ends, with it taken out")
    taken = [x for x in log_of(g).splitlines() if TAKEN in x]
    slots = [int(x.split("slot ")[1].split(":")[0]) for x in taken]
    left = [k for k in slots if g.value(f"vs_battle_actors[{k}]")]
    check(slots and not left, f"the actors taken out are not there ({taken[:2]}; left: {left})")
    g.run(120)
    check(g.status().get("vsync", 0) > 0 and TOLD in log_of(g), "the game goes on, the player told")
    g.call("fail_actor_textures", who="none")


def case_ashley(r, check):
    env, r.env = r.env, dict(r.env, ROOD_TEST_FAIL_ACTOR_TEXTURES="ashley")
    try:
        r.field("lost-ashley", True)
        check(False, "the game went on without Ashley's model")
    except (OSError, RpcError):
        pass
    finally:
        r.env = env
    status = r.game.processes[0].wait(timeout=60) if r.game else None
    lines = [x for x in log_of(r.game).splitlines() if "Ashley's model did not load" in x] if r.game else []
    check(status == 3 and lines, f"the game closed with status {status}, the log says why: {lines[:1]}")


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "absent_actor")
    if not ready:
        return 77
    out, card = ready
    check, r = Checks(), Run(card, out)
    for name in args.cases.split(",") if args.cases else CASES:
        say = lambda ok, message, name=name: check(ok, f"{name}: {message}")  # noqa: E731
        try:
            CASES[name](r, say)
        except (OSError, RpcError) as error:
            say(False, f"the game is gone: {str(error)[:200]}")
        finally:
            try:
                r.close()
            except (OSError, RpcError):
                r.game = None
    return check.finish("absent_actor_smoke")


if __name__ == "__main__":
    sys.exit(main())
