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
