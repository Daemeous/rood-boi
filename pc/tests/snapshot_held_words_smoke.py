#!/usr/bin/env python3
"""A save state taken while a static holds a heap block resumes with the heap elsewhere and plays on as the uninterrupted
game: one state for each such word the census cannot see (it is set only for a few vsyncs between its checkpoints).

    ROOD_ARCH=64 python3 pc/tests/snapshot_held_words_smoke.py [--binary rood_battle_probe] [--card card.mcd] [--only NAME]

From the save room, each scenario brings the game to a field wait where its words are held, saves a state there, plays its
steps (the same buttons and vsyncs), saving a state after each, and is rewound:
- first-person-in: R3, the camera's move into first person under way (vs_battle_cameraTransition, a heap block);
- first-person-out: in first person, R3 again, the move back under way;
- chest: the save room's chest opened, its loot menu up (vs_menu_frameworkLootEntry, the chest's loot; the interaction's
  record in the room's data, vs_field_interactionFocus.triggerRecord; MENUB's lists);
- loot-classic: the loot menu after a fight (RPC loot: a drops list), an item taken into the bag, the menu still up
  (MENUB's block: the list, its working copy, the inventory and its backup);
- loot-modern: the same on the modern Loot screen (loot_bridge.c's copy of the block);
- training-spawn: RPC spawn_enemy queued (its ZUD in the heap, the job's link to it: enemy_spawn.c);
- orbiting-boss: a training spawn made an orbiting boss (its subType set to 0xAC before its AI is made, as an arena boss
  of AI 0xAC / 0xAD is: vs_battle_aiArenaOrbit, a heap block), its fight under way for 60 vsyncs (a Zombie is no arena
  boss: some 140 vsyncs in, the uninterrupted game itself fails on it).
Each word must be held at the save and, in the resumed game, point into its moved heap. Each state is resumed in a new process, whose heap must be
elsewhere, and played the same steps: every state after a step must equal the first run's (raw pointers into a moved
arena aside, and the host's own statics event_seam_smoke leaves out), and the modern Loot screen must show the same (its
rows, cursor, mode and bag: RPC ui_menu). Then, in that process, the held thing over and another of its kind under way
(another move, loot list, chest's loot or spawn), the state is loaded as a player loads one (F9) and played the same
steps again, compared the same way: what the process made of the other one must not show.

Not here, because no test reaches them at a field wait: a room object waiting for its model slot
(vs_field_pendingRoomObject: the object-data queue drains within the room's spawn step on the PC); an orbiting boss of the
game's own (its rooms are past every checkpoint); the credits' illustration decode (the ending); a queued gimmick
animation (a door's or lock's, while it moves)."""
import argparse
import contextlib
import os
import pathlib
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
import snapshot_diff  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from snapshot_cast_windows_smoke import differences, heap_address  # noqa: E402

CURE_ROOT, CURE_BULB = 323, 324
LOOT, MISC, EVERY_DIFFICULTY = 0x220, 0x214, 7  # vs_battle_loot: misc items {id, flags, count}
FIRST_PERSON_MOVE = 7  # vs_battle_execMode: the camera's move into or out of first person
ORBITING_BOSS = 0xAC
MENUB = ("_lootList", "_lootListWorkingCopy", "_inventory", "_inventoryBackup")
MODERN = ("L.list", "L.working", "L.inventory", "L.backup")


def wait(g, cond, limit, what):
    for _ in range(limit):
        if cond():
            return
        g.run(1)
    raise AssertionError(f"{what}: not within {limit} vsyncs")


def drops(*items):
    loot = bytearray(LOOT)
    for k, (item, count) in enumerate(items or ((CURE_ROOT, 3), (CURE_BULB, 2))):
        struct.pack_into("<HBB", loot, MISC + 4 * k, item, EVERY_DIFFICULTY, count)
    return loot.hex()


def first_person_in(g):
    g.call("input", buttons=["r3"], vsyncs=2)
    wait(g, lambda: g.value("vs_battle_cameraTransition") and g.value("vs_battle_execMode") == FIRST_PERSON_MOVE, 30,
         "the move into first person")


def first_person_out(g):
    first_person_in(g)
    g.run(60)
    g.call("input", buttons=["r3"], vsyncs=2)
    g.run(2)
    assert g.value("vs_battle_execMode") == FIRST_PERSON_MOVE, "R3 in first person began no move out"


def chest(g):
    assert g.call("chest", open=0).get("opened"), f"the save room's chest does not open ({g.call('chest')})"
    wait(g, lambda: g.value("vs_menu_frameworkLootEntry") and g.value("_lootList"), 600, "the chest's loot menu")
    g.run(40)


def loot(g, items=(), chest=False):
    assert g.call("loot", hex=drops(*items), chest=chest).get("opened"), "the loot menu did not open"
    g.run(60)
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(30)


# Before the same-process load: the held thing over (its steps played), another of its kind under way where one can be
# (another loot list, a chest's, another move, another spawn), so that what this process holds of that one would show.
def another_move(g):
    g.call("input", buttons=["r3"], vsyncs=2)
    g.run(10)


def another_loot(g):
    loot(g, items=((CURE_BULB, 5), (CURE_ROOT, 1), (CURE_BULB, 1)))


def another_chest(g):
    loot(g, items=((CURE_ROOT, 7),), chest=True)


def another_spawn(g):
    assert g.call("spawn_enemy", entry=1).get("queued"), "another training spawn was not queued"
    g.run(2)


def training_spawn(g):
    g.call("spawn_enemy", action="status")  # (the table: read from the disc on first use)
    assert g.call("spawn_enemy", entry=0).get("queued"), "the training spawn was not queued"


def orbiting_boss(g):
    training_spawn(g)
    g.store("job.data.subType", ORBITING_BOSS)
    wait(g, lambda: g.value("vs_battle_aiArenaOrbit"), 60, "the spawn's orbiting boss state")
    g.run(20)


LEAD = 4  # the steps' first vsyncs: a load in the running game plays some of them (load_here)
TAKE_AND_LEAVE = [("run", LEAD), ("press", "circle"), ("run", 20), ("press", "down"), ("run", 10), ("press", "circle"), ("run", 30),
                  ("press", "cross"), ("run", 30), ("press", "circle"), ("run", 60)]
PLAY = [("run", LEAD)] + [("run", 10)] * 8
# name: (modern UI, set-up, the words held at the save, the steps played after it, another of its kind)
SCENARIOS = {
    "first-person-in": (False, first_person_in, ("vs_battle_cameraTransition",), PLAY, another_move),
    "first-person-out": (False, first_person_out, ("vs_battle_cameraTransition",), PLAY, another_move),
    "chest": (False, chest, ("vs_menu_frameworkLootEntry", "vs_field_interactionFocus.triggerRecord") + MENUB,
              TAKE_AND_LEAVE, another_chest),
    "loot-classic": (False, loot, MENUB, TAKE_AND_LEAVE, another_loot),
    "loot-modern": (True, loot, MODERN, TAKE_AND_LEAVE, another_loot),
    "training-spawn": (False, training_spawn, ("job.zud",), PLAY, another_spawn),
    # (60 vsyncs: a Zombie is no arena boss, and its orbit's state stops holding up some 140 vsyncs in)
    "orbiting-boss": (False, orbiting_boss, ("vs_battle_aiArenaOrbit", "job.actor"), PLAY[:7], another_spawn),
}


def step(g, s):
    kind, what = s
    if kind == "run":
        g.run(what)
    else:
        g.call("input", buttons=[what], vsyncs=3)


def shown(g):
    """What the modern Loot screen shows (its rows, cursor, mode and bag; RPC ui_menu): none outside it."""
    return g.call("ui_menu").get("loot") or None


def load_here(g, snap, work):
    """`snap` loaded in the running game as a player loads one (save_states on, F9 on slot 1): the vsyncs played since."""
    slot = work / "states/slot1.snap"
    slot.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(snap, slot)
    log = pathlib.Path(g.log)
    seen = len(log.read_text(errors="replace").splitlines())
    try:
        g.call("settings", apply="save_states 1")
        g.call("system", key="f9", down=True)
        g.call("system", key="f9", down=False)
        for _ in range(LEAD):
            g.run(1)
            loaded = [x for x in log.read_text(errors="replace").splitlines()[seen:] if x.startswith("[snapshot] loaded ")]
            if loaded:
                return g.call("status")["vsync"] - int(loaded[-1].rsplit(" ", 1)[1].rstrip(")"))
        raise AssertionError(f"F9 loaded no state within {LEAD} vsyncs")
    finally:
        slot.unlink(missing_ok=True)


def held(g, words):
    return [w for w in words if not g.value(w)]


def outside_heap(g, words, state):
    """The words that do not point into the game's heap as `state` (a state of this process) has it: a word a resume
    left raw still holds the saving process's address."""
    base, data = snapshot_diff.read(state)["regions"][snapshot_diff.region_id("heap")]
    return [f"{w} {g.value(w):#x}" for w in words if not base <= g.value(w) < base + len(data)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", default=str(rood_rpc.BINARY))
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--only", action="append", choices=sorted(SCENARIOS), help="run these scenarios only")
    args = parser.parse_args()
    binary = pathlib.Path(args.binary)
    os.environ.update(ROOD_BINARY=str(binary), ROOD_SYMBOLS=str(binary), ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    rood_rpc.BINARY = binary
    symbols = snapshot_diff.Symbols(binary)
    chosen = {k: v for k, v in SCENARIOS.items() if not args.only or k in args.only}
    keep = os.environ.get("HELD_WORDS_KEEP")  # a folder to keep the states and logs in
    with (contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="held-words-", dir=ROOT / "pc/build")) as directory:
        work = pathlib.Path(directory)
        work.mkdir(parents=True, exist_ok=True)
        card = rood_rpc.save_copy(args.card, work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_STATES_DIR": str(work / "states"), "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}

        def host(g, modern):  # (host settings: not in a save state)
            g.call("ui_menu", modern=modern)
            g.call("spawn_enemy", action="status")

        found = {}
        g = launch_at("save_room", card=str(card), fast=True, log=work / "boot.log", extra_env=env)
        try:
            g.mark()
            for name, (modern, setup, words, steps, _) in chosen.items():
                host(g, modern)
                setup(g)
                missing = held(g, words)
                assert not missing, f"{name}: {', '.join(missing)} not held at the save"
                snap = work / f"{name}.snap"
                g.call("snapshot", action="save", path=str(snap))
                rows = []
                for i, s in enumerate([None] + steps):
                    if s:
                        step(g, s)
                    path = work / f"{name}-{i:02d}.snap"
                    g.call("snapshot", action="save", path=str(path))
                    rows.append((path, shown(g)))
                print(f"{name}: saved with {', '.join(words)} held", flush=True)
                found[name] = (snap, rows)
                g.rewind()
        finally:
            g.close()

        failed = []

        def compare(name, g, way, steps, rows, first, tag):
            """`g`, as the uninterrupted game was after step `first` (0: at the save), plays the steps after it: equal to
            the uninterrupted game at each, the Loot screen showing the same."""
            moved = None
            for i, (s, (path, view)) in enumerate(zip([None] + steps, rows)):
                if i < first:
                    continue
                if i > first:
                    try:
                        step(g, s)
                    except rood_rpc.RpcError as e:
                        raise AssertionError(f"{name}, {way}: step {i} {s}: {e}") from e
                mine = work / f"{name}-{tag}-{i:02d}.snap"
                g.call("snapshot", action="save", path=str(mine))
                if moved is None:
                    moved = heap_address(path), heap_address(mine)
                d = differences(snapshot_diff.read(path), snapshot_diff.read(mine), symbols)
                assert not d, f"{name}, {way}: after step {i} {s} the game differs from the uninterrupted one: {d}"
                assert shown(g) == view, (f"{name}, {way}: after step {i} {s} the Loot screen shows {shown(g)}, "
                                          f"not {view}")
                mine.unlink()
            return moved

        for name, (snap, rows) in found.items():
            modern, _, words, steps, other = chosen[name]
            second = rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"resume-{name}.log", extra_env=env,
                                          snapshot=snap)
            try:
                host(second, modern)
                missing = held(second, words)
                assert not missing, f"{name}: the resumed game holds no {', '.join(missing)}"
                mine = work / f"{name}-resumed.snap"
                second.call("snapshot", action="save", path=str(mine))
                raw = outside_heap(second, words, mine)
                assert not raw, f"{name}: the resumed game's {', '.join(raw)} not in its heap"
                mine.unlink()
                moved = compare(name, second, "resumed in a new process", steps, rows, 0, "resumed")
                assert moved[0] != moved[1], f"{name}: resumed with the heap at its saved address {moved[0]:#x}"
                # The same state loaded in this game, the held thing over and another of its kind under way.
                other(second)
                passed = load_here(second, snap, work)
                assert 0 <= passed <= LEAD and steps[0] == ("run", LEAD), f"{name}: the load played {passed} vsyncs"
                missing = held(second, words)
                if not passed:
                    assert not missing, f"{name}: loaded in the running game, it holds no {', '.join(missing)}"
                second.run(LEAD - passed)
                compare(name, second, "loaded in the running game", steps, rows, 1, "loaded")
            except AssertionError as e:
                print(f"FAIL {e}", flush=True)
                failed.append(str(e))
                continue
            finally:
                second.close()
            print(f"{name}: resumed with the heap at {moved[1]:#x} (saved at {moved[0]:#x}), and loaded in that game "
                  f"after another: equal to the uninterrupted game through its {len(steps)} steps, the Loot screen "
                  f"showing the same", flush=True)
        assert not failed, f"{len(failed)} of {len(found)} scenarios: " + "; ".join(failed)
    print(f"PASS: {len(found)} states with held heap words resume elsewhere")
    return 0


if __name__ == "__main__":
    sys.exit(main())
