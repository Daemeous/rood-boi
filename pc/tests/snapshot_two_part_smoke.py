#!/usr/bin/env python3
"""A save state taken in a fight with a two-part enemy resumes in a new process and plays on as the uninterrupted game.

    ROOD_ARCH=64 python3 pc/tests/snapshot_two_part_smoke.py [--binary rood_battle_probe] [--card card.mcd] [--only NAME]

A two-part enemy (vs_actors_usesSecondaryBodyModel: a Ghost, a Wraith, The Paling's pair) has one heap block, of kind
two_part_actor (vs_actors_spawnRoomEnemy): its actor, stats and model, and where another enemy's weapon records are, its
second part's object, a model of its own whose shape, sequences and pose scripts point into the heap. From the save room
each scenario brings the game to a fight, saves a state there and plays STEPS (some 300 vsyncs), saving a state after
each step:
- ghost, wraith: a training spawn (RPC spawn_enemy) of each, its fight under way;
- ghost-attack: the Ghost's own attack on Ashley under way (the battle's action mode, vs_battle_execMode 2);
- ghost-dying: the Ghost's HP at 0, its death under way, the enemy still drawn;
- targeting: a Bat spawned and come close to Ashley, with the target sphere open on it, its labels naming the Bat's
  parts (each a place in the battle's data, which a resume elsewhere loads at another address);
- status-rows: Status on Ashley, its equipment list (the battle menu's items name the armour's body parts the same way);
- paling: zone 27 room 1 with its enemies and its event (RPC room_goto, a cell: no door leads in), The Paling's two
  two-part actors, their entrance over and the fight under way.
- bestiary-pair: Score's Encyclopaedia, the page of a foe drawn with two models (MENU9: both in one model_objects block,
  the companion's model the block's second object region), the page's preview at rest.
- paling-kill: The Paling's pair defeated by the game's own rule (their HP at 0 while they stand), states saved after the
  kill (the defeat under way, then the scene that follows it) and resumed in a new process: each plays to the room
  change, into the room the uninterrupted game goes to.
Each other state is resumed in a new process, whose heap is elsewhere, and played the same steps: every state after a step must
equal the first run's (snapshot_cast_windows_smoke's comparison), and both parts of each two-part enemy must move over the
steps (each part's model, D_800F4538_t, changes; at The Paling's, one does). Then, in that process, the state is loaded as a player loads one (F9)
and played the same steps again, compared the same way.
"""
import argparse
import contextlib
import os
import pathlib
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
import snapshot_diff  # noqa: E402
from layout_table import Table  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from snapshot_cast_windows_smoke import differences, heap_address  # noqa: E402
from snapshot_held_words_smoke import LEAD, load_here, step, wait  # noqa: E402

GHOST, WRAITH = 10, 11  # bestiary entries (RPC spawn_enemy table: two_part)
BAT = 28  # a bestiary entry: a foe that comes to Ashley (in the target sphere's reach)
TWO_PART_ACTOR = 91  # pc/src/game_heap_kinds.h
HEADER, ACTION_MODE = 24, 2  # VS_HEAP_UNIT; vs_battle_execMode while an actor acts
PALING = (27, 1, [16, 0, 16])  # zone, room, the cell the warp lands on
STEPS = [("run", LEAD)] + [("run", 30)] * 10


def spawn(g, entry):
    g.call("spawn_enemy", action="status")  # (the table: read from the disc on first use)
    assert g.call("spawn_enemy", entry=entry).get("queued"), f"the training spawn of entry {entry} was not queued"
    wait(g, lambda: g.call("heap", action="kinds")["by_kind"].get("two_part_actor"), 120, f"entry {entry}'s two-part block")
    return g.call("spawn_enemy", action="status")["slot"]


def ghost(g):
    spawn(g, GHOST)
    g.run(120)


def foe_near(g, entry):
    """Bestiary entry `entry` spawned in the room (RPC spawn_enemy), up and come close to Ashley (a Bat flies to him:
    in the sphere's reach)."""
    g.call("spawn_enemy", entry=entry)
    wait(g, lambda: g.call("spawn_enemy", action="status")["phase"] == 0, 600, f"entry {entry} spawned")
    g.run(120)


def targeting(g):
    """A Bat in front of Ashley with the target sphere open on it: its labels name its parts (vs_battle_limbNames texts,
    in the battle's data, which a resume elsewhere loads at another address)."""
    import classic_parity as cp
    foe_near(g, BAT)
    assert cp.targeting(g), "the target sphere did not open"
    g.run(60)
    named = [i for i in range(24) if g.value(f"vs_battle_targetSphere->labels[{i}].limbName")]
    assert named, "the target sphere's labels name no part"


def status_rows(g):
    """Status on Ashley (MENU4), its equipment list: the battle menu's items whose armour rows name their body part by a
    vs_battle_limbNames text (MENU4 _equipmentScreen's row types, MAINMENU _initItemRow: subText), in the battle's
    data."""
    import classic_parity as cp
    cp.status_into(g, "circle", cp.STATUS_EQUIPMENT)
    g.run(30)
    named = [i for i in range(40) if g.value(f"vs_battle_menuItems[{i}].subText")]
    assert named, "Status's rows name no body part"


def wraith(g):
    spawn(g, WRAITH)
    g.run(120)


def ghost_attack(g):
    spawn(g, GHOST)
    wait(g, lambda: g.value("vs_battle_execMode") == ACTION_MODE, 600, "the Ghost's attack")
    g.run(10)
    assert g.value("vs_battle_execMode") == ACTION_MODE, "the Ghost's attack ended within 10 vsyncs"


def ghost_dying(g):
    slot = spawn(g, GHOST)
    g.run(60)
    g.store(f"vs_battle_actors[{slot}]->stats->currentHP", 0)
    g.run(30)
    assert g.value(f"vs_battle_actors[{slot}]"), "the Ghost was gone within 30 vsyncs of its death"


def paling(g):
    zone, room, cell = PALING
    g.call("room_goto", zone=zone, room=room, enemies=True, cell=cell)
    for _ in range(120):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            break
    assert (g.state()["zone"], g.state()["room"]) == (zone, room), f"the warp did not reach zone {zone} room {room}"
    assert g.call("heap", action="kinds")["by_kind"].get("two_part_actor") == 2, "The Paling's room holds no two two-part actors"
    for _ in range(60):  # (the room's event: the pair's entrance)
        g.run(20)
        if g.value("vs_battle_execMode") == 1:
            break
    assert g.value("vs_battle_execMode") == 1, "The Paling's entrance did not end"
    g.run(120)


BESTIARY_PAIR = (10, 11)  # the Encyclopaedia's rows of the foes drawn with a second model (MENU9 _modelVariants)


def bestiary_page(g, row):
    """Score's Encyclopaedia with card_fixtures' maxed score, the page of the foe at list row `row` (MENU9)."""
    import classic_parity as cp
    from card_fixtures import score_fixture
    f = score_fixture("maxed")
    for off, data in f["scoredata"].items():
        g.store_data("vs_main_scoredata", data, offset=off)
    for off, data in f["state"].items():
        g.store_data("vs_main_stateFlags", data, offset=off)
    g.store("vs_main_settings.cursorMemory", 0)
    cp.score_open(g)
    encyclopaedia = len(cp.SCORE_SECTIONS) - 1
    for _ in range(8):
        if any(i == cp.SCORE_ROWS + encyclopaedia and sel for i, _, sel in cp.live_rows(g)):
            break
        g.press("down", vsyncs=3, settle=6)
    cp.press_until(g, "circle", lambda: cp.score_state(g) != cp.SCORE_TOP)
    cp.menu_wait(g, "the Encyclopaedia", lambda: cp.score_state(g) == cp.SCORE_SECTIONS[encyclopaedia])
    for _ in range(row):
        g.press("down", vsyncs=3, settle=6)
    g.press("circle", vsyncs=3, settle=10)
    cp.menu_wait(g, "a foe's page", lambda: cp.score_state(g) == 20)


def bestiary_pair(g):
    bestiary_page(g, BESTIARY_PAIR[0])
    wait(g, lambda: g.value("_modelVariant"), 120, "the page's second model")
    g.run(60)


CLOSED = 0x3F  # vs_battle_menuState.currentMenu


def alive(g, i):
    try:
        return g.value(f"vs_battle_actors[{i}]->stats->currentHP") > 0
    except rood_rpc.RpcError:  # (an empty slot)
        return False


def past_paling(g, room, saving=None):
    """The game played on from The Paling's room as the save anywhere checks clear a room: Ashley's HP kept, every
    standing enemy's set to 0 (the game's defeat rule ends them), a menu closed, a scene's text moved on. With `saving`
    (a folder), a state saved at the first step of each answer after the kill ("busy": the defeat; "event": the scene).
    The room the game goes to, and the states: [(answer, path)]."""
    states = []
    for i in range(200):
        s = g.call("save_safe")
        st = g.state()
        if (st["zone"], st["room"]) != room:
            return (st["zone"], st["room"]), states
        g.store("vs_battle_actors[0]->stats->currentHP", g.value("vs_battle_actors[0]->stats->maxHP"))
        if s["hostiles"]:
            for slot in range(1, 16):
                if alive(g, slot):
                    g.store(f"vs_battle_actors[{slot}]->stats->currentHP", 0)
            g.run(10)
            continue
        if saving and s["code"] in ("busy", "event") and s["code"] not in [c for c, _ in states]:
            path = saving / f"paling-kill-{s['code']}.snap"
            g.call("snapshot", action="save", path=str(path))
            states.append((s["code"], path))
        if s["code"] == "menu" or g.value("vs_battle_menuState.currentMenu") != CLOSED:
            g.press("square", vsyncs=3, settle=30)
        elif s["code"] == "event":
            g.press("start" if i % 3 else "cross", vsyncs=3, settle=20)
        else:
            g.run(20)
    return room, states


def paling_kill(card, env, work):
    """The paling-kill scenario: its failures."""
    zone, room, cell = PALING
    g = launch_at("save_room", card=str(card), fast=True, log=work / "paling-kill.log", extra_env=env)
    try:
        g.call("room_goto", zone=zone, room=room, enemies=True, scripts=True, cell=cell)
        for _ in range(300):
            g.run(4)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.call("room_goto", action="clear")  # (the warp ended: the room is the game's own)
        g.run(120)
        for _ in range(40):  # (the pair's entrance, moved on as a player would)
            if g.call("save_safe")["code"] not in ("event", "busy", "warped", "menu"):
                break
            g.press("start", vsyncs=3, settle=60)
        saved_heap = heap_address(g)
        to, states = past_paling(g, (zone, room), saving=work)
    finally:
        g.close()
    if to == (zone, room) or [c for c, _ in states] != ["busy", "event"]:
        return [f"paling-kill: the uninterrupted game went to {to} with states {[c for c, _ in states]}"]
    failed = []
    for answer, path in states:
        h = None
        try:
            h = rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"resume-{path.stem}.log", extra_env=env, snapshot=path)
            moved = heap_address(h)
            assert moved != saved_heap, f"resumed with the heap at its saved address {moved:#x}"
            got, _ = past_paling(h, (zone, room))
            assert got == to, f"went to {got}, the uninterrupted game to {to}"
            print(f"paling-kill: the state saved in the kill's {answer} resumed with the heap at {moved:#x} (saved at "
                  f"{saved_heap:#x}) and played to the room change, into zone {to[0]} room {to[1]}", flush=True)
        except (AssertionError, rood_rpc.RpcError) as e:
            failed.append(f"paling-kill, its {answer} state: {e}")
            print(f"FAIL {failed[-1]}", flush=True)
        finally:
            if h:
                h.close()
    return failed


# name: (set-up, the parts that must move over the steps: every part, or some: The Paling's second parts draw from their
# actors' bones and keep their objects as they are, and the pair's other actor waits, still, in the uninterrupted game
# too; None: no two-part block, the bestiary's page of a foe drawn with two models in one model_objects block)
SCENARIOS = {"ghost": (ghost, all), "wraith": (wraith, all), "ghost-attack": (ghost_attack, all),
             "ghost-dying": (ghost_dying, all),
             "targeting": (targeting, None), "status-rows": (status_rows, None), "paling": (paling, any),
             "bestiary-pair": (bestiary_pair, None)}


def parts(state, layout):
    """Each two-part block's two models (its actor's and its second part's object): {block offset: (bytes, bytes)}."""
    model, second, size = layout
    heap = state["regions"][snapshot_diff.region_id("heap")]
    found, at = {}, 0
    while at + HEADER <= len(heap):
        units, kind = struct.unpack_from("<II", heap, at + 16)
        if not units:
            break
        if kind == TWO_PART_ACTOR:
            body = at + HEADER
            found[at] = tuple(bytes(heap[body + o:body + o + size]) for o in (model, second))
        at += units * HEADER
    return found


def part_layout(binary):
    """The offsets of the actor's model and the second part's object in a two-part block, and a model's size."""
    table = Table.for_binary(binary)

    def type_named(name):
        return next(t for t, ty in table.types.items() if ty["name"] == name and ty["kind"] in "su" and ty["size"])

    def field(tid, name):
        return next((o, table.types[ft]["size"]) for n, o, ft, _, _ in table.types[tid]["fields"] if n == name)
    dat = type_named("vs_battle_actor_dat")
    return field(dat, "body")[0], field(dat, "modelSlots")[0], table.types[type_named("D_800F4538_t")]["size"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", default=str(rood_rpc.BINARY))
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--only", action="append", choices=sorted([*SCENARIOS, "paling-kill"]), help="run these scenarios only")
    args = parser.parse_args()
    binary = pathlib.Path(args.binary)
    os.environ.update(ROOD_BINARY=str(binary), ROOD_SYMBOLS=str(binary), ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    rood_rpc.BINARY = binary
    symbols = snapshot_diff.Symbols(binary)
    layout = part_layout(binary)
    chosen = {k: v for k, v in SCENARIOS.items() if not args.only or k in args.only}
    keep = os.environ.get("TWO_PART_KEEP")  # a folder to keep the states and logs in
    with (contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="two-part-", dir=ROOT / "pc/build")) as directory:
        work = pathlib.Path(directory)
        work.mkdir(parents=True, exist_ok=True)
        card = rood_rpc.save_copy(args.card, work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\nqol_skip_charging 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_STATES_DIR": str(work / "states"), "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}
        failed, found = [], {}
        g = launch_at("save_room", card=str(card), fast=True, log=work / "boot.log", extra_env=env)
        try:
            g.mark()
            for name, (setup, moving) in chosen.items():
                g.call("spawn_enemy", action="status")
                setup(g)
                snap = work / f"{name}.snap"
                g.call("snapshot", action="save", path=str(snap))
                saved_heap = heap_address(g)
                rows = []
                for i, s in enumerate([None] + STEPS):
                    if s:
                        step(g, s)
                    path = work / f"{name}-{i:02d}.snap"
                    g.call("snapshot", action="save", path=str(path))
                    rows.append(path)
                seen = [parts(snapshot_diff.read(path), layout) for path in rows]
                first = seen[0]
                last = {at: next(s[at] for s in reversed(seen) if at in s) for at in first}  # (a dying enemy's: while it lasts)
                parts_moved = {f"block {at:#x}'s {part}": first[at][k] != last[at][k] for at in first
                               for part, k in (("actor", 0), ("second part", 1))}
                still = [p for p, m in parts_moved.items() if not m]
                if moving and (not first or not moving(parts_moved.values())):
                    failed.append(f"{name}: " + (f"{', '.join(still)} did not move" if first else "no two-part block at the save"))
                    print(f"FAIL {failed[-1]}", flush=True)
                print(f"{name}: saved with {len(first)} two-part block(s)", flush=True)
                found[name] = (snap, rows, saved_heap)
                g.rewind()
        finally:
            g.close()

        def compare(name, g, way, rows, first, tag):
            for i, (s, path) in enumerate(zip([None] + STEPS, rows)):
                if i < first:
                    continue
                if i > first:
                    try:
                        step(g, s)
                    except rood_rpc.RpcError as e:
                        raise AssertionError(f"{name}, {way}: step {i} {s}: {e}") from e
                mine = work / f"{name}-{tag}-{i:02d}.snap"
                g.call("snapshot", action="save", path=str(mine))
                d = differences(snapshot_diff.read(path), snapshot_diff.read(mine), symbols)
                assert not d, f"{name}, {way}: after step {i} {s} the game differs from the uninterrupted one: {d}"
                mine.unlink()

        for name, (snap, rows, saved_heap) in found.items():
            second = None
            try:
                second = rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"resume-{name}.log", extra_env=env,
                                              snapshot=snap)
                second.call("spawn_enemy", action="status")
                moved = saved_heap, heap_address(second)
                assert moved[0] != moved[1], f"{name}: resumed with the heap at its saved address {moved[0]:#x}"
                compare(name, second, "resumed in a new process", rows, 0, "resumed")
                passed = load_here(second, snap, work)
                assert 0 <= passed <= LEAD, f"{name}: the load played {passed} vsyncs"
                second.run(LEAD - passed)
                compare(name, second, "loaded in the running game", rows, 1, "loaded")
            except (AssertionError, rood_rpc.RpcError) as e:
                failed.append(f"{name}: {e}")
                print(f"FAIL {failed[-1]}", flush=True)
                continue
            finally:
                if second:
                    second.close()
            print(f"{name}: resumed with the heap at {moved[1]:#x} (saved at {moved[0]:#x}), and loaded in that game: "
                  f"equal to the uninterrupted game through its {len(STEPS)} steps", flush=True)
        kill = not args.only or "paling-kill" in args.only
        if kill:
            failed += paling_kill(card, env, work)
        assert not failed, f"{len(failed)} of {len(chosen) + kill} scenarios: " + "; ".join(failed)
    print(f"PASS: {len(found)} states in two-part fights resume elsewhere and play on" + (", and The Paling's kill" if kill else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
