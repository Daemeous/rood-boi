#!/usr/bin/env python3
"""The pointer census along the way (T17-S1): no raw pointer appears in a state between the checkpoints.

    python3 pc/tests/snapshot_route_census_smoke.py [--card pc/build/test-saves] [--every N] [--burners N]
                                                     [--only route,game_over]

snapshot_census_smoke takes the census at the fixed checkpoints, and slots the game fills only on the way
(a door match while Ashley stands on a door tile, the collision workspace's actor while it resolves a move,
the Game Over screen's buffers) are empty there. Here the game boots to save_room with the heap, port arena
and stack where the system places them (as every boot: a value near one is nothing like a small number) and:

- route: warps through determinism_smoke's five platform rooms (RPC room_goto {hold}), taking the census
  (RPC snapshot census) every N vsyncs through each warp's room setup and after it settles;
- game_over: drops Ashley's HP to 0 and takes it at every vsync through Game Over, its choices, Continue and the
  LOAD menu it opens (MENU7's file menu and its card data);
- file_menu: at every vsync through DATA > SAVE and the overwrite prompt (MENU7's message from the card text),
  backed out with no save;
- title_load: boots to the title and takes it at every vsync through Continue, the title's file menu and the load
  into the game;
- sphere: a Bat spawned in the save room and come close to Ashley, then Circle twice (the battle mode, then the
  targeting sphere: vs_battle_targetSphere's block, its target rows and its labels, which name the Bat's parts) and
  takes it at every vsync while the sphere opens and runs;
- intro_movie: boots into the intro movie and takes it every N vsyncs to its end and the title;
- ending: asks for the ending from the save room (RPC ending) and takes it every N vsyncs through the credits, Start, the
  MISSION COMPLETE screen and back to the title;
- soft_reset: L1+L2+R1+R2+Start+Select in the save room, then every N vsyncs to the title;
- door_load: with load_screen always (the original NOW LOADING picture and waits), a door into another zone (RPC
  room_goto, not held), every N vsyncs until the new room plays;
- casts: the casters' room (skip_charging_smoke's) with its enemies, whose shapes and weapons load through the object
  queue (SHP, WEP), then Lightning Bolt, Explosion, Radial Surge and Gaea Strike (RPC action: their effect packages, the
  trails' and the untextured particles' states) and an ETM through the queue (etm_load_fail_smoke's way: only the
  event scripts load one), every N vsyncs;
- map: the map (MENU5: its background and ARM files) with ui_map_smoke's areas, another area's map loaded from its list,
  at every vsync;
- loot: the loot menu (RPC loot, snapshot_held_words_smoke's drops: MENUB's inventory work block and the item text),
  an item taken, at every vsync;
- bestiary: Score's Encyclopaedia with card_fixtures' maxed score, a foe's page (MENU9: MON.BIN), at every vsync;
- manual: the Quick Manual, a topic's page (MENUE: its help text and pictures), at every vsync;
- workshop: Setup in a workshop (classic_parity's: MENUC's commands and the item text), at every vsync;
- bestiary_pair: the Encyclopaedia's page of a foe drawn with two models (MENU9: both in one model_objects block,
  snapshot_two_part_smoke's), at every vsync;
- status: Status on Ashley (MENU4: the battle menu's items, whose body-part rows name their parts by a vs_battle_limbNames
  text), into its equipment list, at every vsync;
- two_part: a two-part enemy's fight (its block of kind two_part_actor: its actor, its model and its second part's,
  snapshot_two_part_smoke's): a Ghost and a Wraith spawned in the save room (RPC spawn_enemy) through their fights and the
  Ghost's death, then The Paling's pair in zone 27 room 1, every N vsyncs.

A census that lists a word, or refuses the state (a link that does not encode: the refusal names it), fails. So does
a leg with a field outside the field wait (RPC snapshot kind's count: no state is taken there, C9 and D4).
Each census also walks the heap by kind (RPC heap kinds, with ROOD_HEAP_CHECK on): a handed-out block of no kind (every
leg boots, so every block is this build's), a free block with a kind or a kind no entry has fails; the kinds seen
along the way are listed at the end. And it tests what the kinds say their blocks hold (pc/src/game_heap_kinds.h): with
scan (RPC heap kinds scan, and ROOD_HEAP_KIND_SCAN on, every block as it is freed, so a file a call reads and frees again
is seen too), a block of a plain kind with an 8-byte word that is an address in a saved region, the game stack or the
image fails, naming the kind (it goes to pointers; no kind is excused). The plain kinds no block of was seen are listed
as unproven (a type's plain is the pointer lint's, from its layout).
--burners loads the machine with CPU burners, varying where the host's threads are when the game steps.
"""
import argparse
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import classic_parity as cp  # noqa: E402
import rood_rpc  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
import snapshot_diff  # noqa: E402
from determinism_smoke import ROOMS  # noqa: E402
from snapshot_census_smoke import census, LIGHTNING_BOLT, EXPLOSION  # noqa: E402
from menu_nav import DATA_COMMAND, top_command  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402
from snapshot_pointer_lint import heap_kinds_table  # noqa: E402
import skip_charging_smoke as casting  # noqa: E402
import etm_load_fail_smoke as etm  # noqa: E402
import snapshot_two_part_smoke as two  # noqa: E402

GAEA_STRIKE, RADIAL_SURGE = 118, 126  # (warlock spells, snapshot_cast_windows_smoke's)
SPELLS = (LIGHTNING_BOLT, EXPLOSION, RADIAL_SURGE, GAEA_STRIKE)



class Tally:
    def __init__(self, symbols, limit):
        self.symbols, self.limit, self.taken, self.bad = symbols, limit, 0, 0
        self.kinds, self.heap_bad = {}, 0  # (the most blocks of each kind at one census; the heap walks that failed)
        self.stack = {}  # leg: the fields outside the field wait since boot (RPC snapshot kind's count)
        self.scanned, self.hits = {}, {}  # plain kind: blocks scanned (live at a census, or freed); the first address found

    def fields(self, game, leg):
        self.stack[leg] = game.call("snapshot", action="kind")["fields"]["stack"]

    def take(self, game, label):
        results = []
        lines, count = census(game, self.symbols, label, self.limit, results)
        self.taken += 1
        if count:
            self.bad += count
            print("\n".join(lines), flush=True)
        heap = game.call("heap", action="kinds", scan=True)
        for kind, s in heap["scan"].items():
            self.scanned[kind] = self.scanned.get(kind, 0) + s["live"] + s["freed"]
            if s["hits"] and kind not in self.hits:
                self.hits[kind] = f"{label}: {s['hits']} address(es), the first {s['first']:#x} (into {s['to']}) at byte {s['first_at']}"
                print(f"FAIL: a {kind} block holds an address: {self.hits[kind]}", flush=True)
        for kind, blocks in heap["by_kind"].items():
            self.kinds[kind] = max(self.kinds.get(kind, 0), blocks)
        if heap["untyped"] or heap["free_with_kind"] or heap["unknown"] or not heap["whole"]:
            self.heap_bad += 1
            print(f"FAIL: {label}: the heap by kind: {heap['untyped']} blocks of no kind {heap['untyped_list']}, "
                  f"{heap['free_with_kind']} free blocks with a kind, {heap['unknown']} of a kind no entry has, "
                  f"whole {heap['whole']}", flush=True)


def censused(game, tally, label):
    """game.run takes the census after every vsync it runs (press and until run through it)."""
    run = game.run

    def each(vsyncs):
        for _ in range(vsyncs):
            run(1)
            tally.take(game, f"{label}, vsync {game.status()['vsync']}")
        return game.wait_paused()
    game.run = each


def route(card, tally, every, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.run(10)
        tally.take(game, "save_room +10")
        for room in ROOMS:
            game.call("room_goto", hold=True, zone=room[0], room=room[1], enemies=False, scripts=False)
            for _ in range(800 // every):
                game.run(every)
                vsync = game.status()["vsync"]
                tally.take(game, f"warp to {room[0]}-{room[1]}, vsync {vsync}")
                if game.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            for _ in range(120 // every):
                game.run(every)
                tally.take(game, f"in {room[0]}-{room[1]}, vsync {game.status()['vsync']}")
        arrived = (game.state()["zone"], game.state()["room"]) == ROOMS[-1]
        tally.fields(game, "route")
    finally:
        game.close()
    return arrived


def game_over(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.run(30)
        game.store("vs_battle_actors[0]->stats->currentHP", 0)

        def choices():
            tally.take(game, f"game over, vsync {game.status()['vsync']}")
            return cp.data_state(game) == 2 and cp.ovl(game, "menu7", "color1") == 128

        game.until(choices, step=1, what="Game Over choices")
        for _ in range(27):
            game.run(1)
            tally.take(game, f"game over choices, vsync {game.status()['vsync']}")
        game.call("input", buttons=["circle"], vsyncs=3)

        def exiting():
            tally.take(game, f"game over exit, vsync {game.status()['vsync']}")
            return cp.ovl(game, "menu7", "color1") < 0

        game.until(exiting, step=1, what="Game Over's exit")
        censused(game, tally, "continue's load menu")
        game.run(240)
        tally.fields(game, "game_over")
    finally:
        game.close()


def file_menu(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        censused(game, tally, "data > save")
        game.press("triangle", vsyncs=3, settle=60)
        top_command(game, DATA_COMMAND)
        game.press("circle", vsyncs=3, settle=60)  # DATA: SAVE is the first row
        game.press("circle", vsyncs=3, settle=150)  # the list of saves, the NEW row first
        game.press("down", vsyncs=3, settle=30)
        game.press("circle", vsyncs=3, settle=150)  # the newest save: "Overwrite the file?"
        game.press("cross", vsyncs=3, settle=60)  # NO: nothing saved
        for _ in range(4):
            game.press("triangle", vsyncs=3, settle=40)
        tally.fields(game, "file_menu")
    finally:
        game.close()


def title_load(card, tally, log):
    game = checkpoints.launch_at("title", card=card, fast=True, log=log)
    try:
        censused(game, tally, "title > continue")
        continue_game(game)
        tally.fields(game, "title_load")
    finally:
        game.close()


def sphere(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.run(60)
        two.foe_near(game, two.BAT)  # (a foe: the sphere's labels name its parts, places in the battle's data)
        game.call("input", buttons=["circle"], vsyncs=3)
        game.run(100)
        censused(game, tally, "the target sphere")
        game.call("input", buttons=["circle"], vsyncs=3)
        game.run(120)
        tally.fields(game, "sphere")
    finally:
        game.close()


def intro_movie(tally, every, log):
    game = checkpoints.launch_at("intro_movie", fast=True, log=log)
    try:
        for _ in range(2400 // every):  # (the movie, then the title's own frames)
            game.run(every)
            tally.take(game, f"intro movie, vsync {game.status()['vsync']}")
        tally.fields(game, "intro_movie")
    finally:
        game.close()


def ending(card, tally, every, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)

    def span(vsyncs, label):
        for _ in range(vsyncs // every):
            game.run(every)
            tally.take(game, f"{label}, vsync {game.status()['vsync']}")
    try:
        game.call("ending")
        span(1200, "the credits")
        game.press("start", vsyncs=4, settle=0)
        span(1800, "to MISSION COMPLETE")
        for button, settle in (("cross", 240), ("cross", 60), ("down", 30), ("circle", 60)):  # leave it: no clear-data save
            game.press(button, vsyncs=4, settle=0)
            span(settle, f"after {button}")
        span(1200, "to the title")
        tally.fields(game, "ending")
    finally:
        game.close()


def soft_reset(card, tally, every, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.call("input", buttons=["l1", "l2", "r1", "r2", "start", "select"], vsyncs=6)
        for _ in range(1200 // every):
            game.run(every)
            tally.take(game, f"soft reset, vsync {game.status()['vsync']}")
        tally.fields(game, "soft_reset")
    finally:
        game.close()


def door_load(card, tally, every, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.call("settings", apply="load_screen always")
        zone = game.state()["zone"]
        target = next(r for r in game.call("rooms")["rooms"] if r["zone"] != zone and r.get("entries"))
        game.call("room_goto", zone=target["zone"], room=target["room"])
        for _ in range(900 // every):
            game.run(every)
            tally.take(game, f"door to {target['zone']}-{target['room']}, vsync {game.status()['vsync']}")
        state = game.state()
        tally.fields(game, "door_load")
        return (state["zone"], state["room"]) == (target["zone"], target["room"])
    finally:
        game.close()


def casts(card, tally, every, log):
    """snapshot_census_smoke's uses, a census every `every` vsyncs: the warp with the enemies, then (resumed from a state
    there, as charge_skip_soak plays) a cast through the menus (the RPC replays its kind), Lightning Bolt, Explosion,
    Radial Surge (PLG073: its trails' states, func_800FA76C_arg3), Gaea Strike (PLG065: its untextured particles' states,
    vs_effects_ParticleState) and an ETM through the object queue."""
    import charge_skip_soak as soak
    with tempfile.TemporaryDirectory(prefix="census-casts-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}
        room = work / "room.snap"
        game = checkpoints.launch_at("save_room", card=str(card), fast=True, log=log, extra_env=env)

        def span(g, vsyncs, label):
            for _ in range(max(1, vsyncs // every)):
                g.run(every)
                tally.take(g, f"{label}, vsync {g.status()['vsync']}")
        try:
            game.call("room_goto", zone=casting.ROOM[0], room=casting.ROOM[1], enemies=True, scripts=False)
            for _ in range(1600 // every):
                span(game, every, f"warp to {casting.ROOM[0]}-{casting.ROOM[1]} with its enemies")
                if game.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            span(game, casting.APPROACH, "the enemies come")
            game.call("snapshot", action="save", path=str(room))
        finally:
            game.close()
        r = soak.Soak("casts", room, card, env, work, None, fast=True)
        g = r.g

        def settled(what):
            for _ in range(soak.WATCHDOG // every):
                span(g, every, what)
                if r.mode_now()[0] == 1:
                    break
            else:
                raise AssertionError(f"{what}: the action did not end")
            span(g, checkpoints.FRAMES, f"after {what}")
        try:
            r.prepare()
            g.call("skip_charging", mode="skip", who="all", name=casting.NAME_SECONDS)
            for spell in SPELLS:
                g.store(f"vs_main_actions[{spell}].unlocked", 1)
            g.run(4)
            g.call("action", capture=True)
            r.refill()
            r.spell_menu()
            r.act("capture")
            g.call("action", capture=False)
            settled("a Solid Shock through the menus")
            for spell in SPELLS:
                r.refill()
                began = g.call("action")["started"]
                reply = g.call("action", id=spell)
                assert reply["accepted"], f"spell {spell}: refused ({reply.get('why')})"
                for _ in range(60):
                    g.run(2)
                    if g.call("action")["started"] > began:
                        break
                else:
                    raise AssertionError(f"spell {spell}: did not start")
                settled(f"spell {spell}")
            sizes = g.data("_etmFileSectorSizes", 64)
            model = next(i for i, s in enumerate(sizes) if s)
            flags = g.data("vs_render_legacyTexturePageReservations", 0x20)
            pages = g.data("vs_actors_sequenceTexturePagesOneBased", etm.OBJECTS)
            page = next(p for p in etm.PAGES if not flags[p])
            obj = max(i for i in (1, 2, 3) if not pages[i])
            etm.queue(g, model, obj, page)
            span(g, 60, f"an ETM ({model}) through the object queue")
            tally.fields(g, "casts")
        finally:
            r.close()


def map_menu(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        cp.map_fixture(game)
        censused(game, tally, "the map")
        cp.map_list(game)
        for _ in range(4):
            game.press("down", vsyncs=3, settle=8)
        game.press("circle", vsyncs=3, settle=90)  # another area's map
        for _ in range(4):
            game.press("triangle", vsyncs=3, settle=30)
        tally.fields(game, "map")
    finally:
        game.close()


def loot_menu(card, tally, log):
    import snapshot_held_words_smoke as held
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.run(30)
        censused(game, tally, "the loot menu")
        held.loot(game)
        for _ in range(4):
            game.press("triangle", vsyncs=3, settle=30)
        tally.fields(game, "loot")
    finally:
        game.close()


def bestiary(card, tally, log):
    from card_fixtures import score_fixture
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        f = score_fixture("maxed")
        for off, data in f["scoredata"].items():
            game.store_data("vs_main_scoredata", data, offset=off)
        for off, data in f["state"].items():
            game.store_data("vs_main_stateFlags", data, offset=off)
        game.store("vs_main_settings.cursorMemory", 0)
        censused(game, tally, "the bestiary")
        cp.score_open(game)
        encyclopaedia = len(cp.SCORE_SECTIONS) - 1
        for _ in range(8):
            if any(i == cp.SCORE_ROWS + encyclopaedia and sel for i, _, sel in cp.live_rows(game)):
                break
            game.press("down", vsyncs=3, settle=6)
        cp.press_until(game, "circle", lambda: cp.score_state(game) != cp.SCORE_TOP)
        cp.menu_wait(game, "the Encyclopaedia", lambda: cp.score_state(game) == cp.SCORE_SECTIONS[encyclopaedia])
        game.press("down", vsyncs=3, settle=6)
        game.press("circle", vsyncs=3, settle=10)
        cp.menu_wait(game, "a foe's page", lambda: cp.score_state(game) == 20)
        game.run(30)
        game.press("right", vsyncs=3, settle=20)  # (the next foe)
        cp.menu_close(game)
        tally.fields(game, "bestiary")
    finally:
        game.close()


def manual(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.store("vs_main_settings.cursorMemory", 0)
        censused(game, tally, "the quick manual")
        cp.manual_open(game)
        game.press("circle", vsyncs=3, settle=10)  # (topic 0)
        cp.manual_wait(game, cp.MANUAL_PAGE)
        game.run(20)
        game.press("circle", vsyncs=3, settle=10)
        cp.manual_wait(game, cp.MANUAL_LIST)
        game.press("down", vsyncs=3, settle=4)
        game.press("circle", vsyncs=3, settle=10)  # (topic 1: another file)
        cp.manual_wait(game, cp.MANUAL_PAGE)
        game.run(20)
        cp.menu_close(game)
        tally.fields(game, "manual")
    finally:
        game.close()


def workshop(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        censused(game, tally, "the workshop's setup")
        cp.workshop_setup_open(game)  # (the warp to the workshop, its bag, Setup)
        game.run(30)
        cp.menu_close(game)
        tally.fields(game, "workshop")
    finally:
        game.close()


def bestiary_pair(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        censused(game, tally, "the bestiary's page of a foe drawn with two models")
        two.bestiary_pair(game)
        game.press("down", vsyncs=3, settle=40)  # (the next foe: the other of the pair)
        game.run(30)
        cp.menu_close(game)
        tally.fields(game, "bestiary_pair")
    finally:
        game.close()


def status(card, tally, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        censused(game, tally, "Status on Ashley (its equipment list: the armour's body-part rows)")
        cp.status_into(game, "circle", cp.STATUS_EQUIPMENT)
        game.run(30)
        cp.menu_close(game)
        tally.fields(game, "status")
    finally:
        game.close()


def two_part(card, tally, every, log):
    game = checkpoints.launch_at("save_room", card=card, fast=True, log=log)
    try:
        game.call("spawn_enemy", action="status")
        for entry, name in ((two.GHOST, "Ghost"), (two.WRAITH, "Wraith")):
            slot = two.spawn(game, entry)
            for _ in range(300 // every):
                game.run(every)
                tally.take(game, f"the {name}'s fight, vsync {game.status()['vsync']}")
            game.store(f"vs_battle_actors[{slot}]->stats->currentHP", 0)
            for _ in range(300 // every):
                game.run(every)
                tally.take(game, f"the {name}'s death, vsync {game.status()['vsync']}")
                if not game.value(f"vs_battle_actors[{slot}]"):
                    break
        two.paling(game)
        for _ in range(300 // every):
            game.run(every)
            tally.take(game, f"The Paling's room, vsync {game.status()['vsync']}")
        tally.fields(game, "two_part")
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--every", type=int, default=10, help="vsyncs between two of the route's censuses")
    parser.add_argument("--burners", type=int, default=0)
    parser.add_argument("--only", default="route,game_over,file_menu,title_load,sphere,intro_movie,ending,soft_reset,door_load,"
                                           "casts,map,loot,bestiary,manual,workshop,bestiary_pair,status,two_part")
    parser.add_argument("--limit", type=int, default=400, help="words listed per census")
    args = parser.parse_args()
    if not args.card.exists():
        print("SKIP: no memory card", args.card)
        return 77
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # boot: a resumed state's stale words would hold the old addresses
    os.environ.pop("ROOD_SETTINGS", None)
    os.environ["ROOD_HEAP_CHECK"] = "1"  # (a free block with a kind stops the game where it happens)
    os.environ["ROOD_HEAP_KIND_SCAN"] = "1"  # (every block of a plain kind is looked at as it is freed)
    rood_rpc.OUT.mkdir(parents=True, exist_ok=True)
    tally = Tally(snapshot_diff.Symbols(rood_rpc.BINARY), args.limit)
    legs = args.only.split(",")
    burners = [subprocess.Popen([sys.executable, "-c", "while True: pass"]) for _ in range(args.burners)]
    arrived = True
    try:
        with tempfile.TemporaryDirectory() as work:
            card = pathlib.Path(work) / "card.mcd"  # (Game Over goes on to the title: the pinned card stays as it is)
            save_copy(args.card, card)
            if "route" in legs:
                arrived = route(card, tally, args.every, rood_rpc.OUT / "route_census.log")
            if "game_over" in legs:
                game_over(card, tally, rood_rpc.OUT / "game_over_census.log")
            if "file_menu" in legs:
                file_menu(card, tally, rood_rpc.OUT / "file_menu_census.log")
            if "title_load" in legs:
                title_load(card, tally, rood_rpc.OUT / "title_load_census.log")
            if "sphere" in legs:
                sphere(card, tally, rood_rpc.OUT / "sphere_census.log")
            if "intro_movie" in legs:
                intro_movie(tally, args.every, rood_rpc.OUT / "intro_movie_census.log")
            if "ending" in legs:
                ending(card, tally, args.every, rood_rpc.OUT / "ending_census.log")
            if "soft_reset" in legs:
                soft_reset(card, tally, args.every, rood_rpc.OUT / "soft_reset_census.log")
            if "door_load" in legs and not door_load(card, tally, args.every, rood_rpc.OUT / "door_load_census.log"):
                print("FAIL: the door did not arrive in the other zone's room")
                arrived = False
            if "casts" in legs:
                casts(card, tally, args.every, rood_rpc.OUT / "casts_census.log")
            if "map" in legs:
                map_menu(card, tally, rood_rpc.OUT / "map_census.log")
            for leg, run_leg in (("loot", loot_menu), ("bestiary", bestiary), ("manual", manual), ("workshop", workshop),
                                 ("bestiary_pair", bestiary_pair), ("status", status)):
                if leg in legs:
                    run_leg(card, tally, rood_rpc.OUT / f"{leg}_census.log")
            if "two_part" in legs:
                two_part(card, tally, args.every, rood_rpc.OUT / "two_part_census.log")
    finally:
        for b in burners:
            b.kill()
            b.wait()
    if not arrived:
        print("FAIL: the route did not arrive in", ROOMS[-1])
    outside = sum(tally.stack.values())
    print(("FAIL: " if outside else "ok:   ") + "fields outside the field wait: "
          + ", ".join(f"{k} {v}" for k, v in tally.stack.items()))
    print("heap kinds seen (the most blocks at one census): "
          + ", ".join(f"{k} {v}" for k, v in sorted(tally.kinds.items())), flush=True)
    kinds = heap_kinds_table()  # (a type's plain is its layout's, the pointer lint's: a kind of bytes' is only this test's)
    plain = sorted(k for k, (_, holds, what) in kinds.items() if holds == "plain")
    print("plain kinds tested (blocks scanned): " + ", ".join(f"{k} {tally.scanned[k]}" for k in plain if tally.scanned.get(k)))
    print("unproven kinds of bytes (no block seen): "
          + (", ".join(k for k in plain if kinds[k][2] == "bytes" and not tally.scanned.get(k)) or "none"))
    for kind, where in sorted(tally.hits.items()):
        print(f"FAIL: {kind} holds addresses (move it to pointers): {where}")
    failed = tally.bad or not arrived or outside or tally.heap_bad or tally.hits
    print("FAIL" if failed else "PASS", f"({tally.bad} raw pointers or refusals in {tally.taken} censuses, "
          f"{tally.heap_bad} heap walks by kind failed)")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
