#!/usr/bin/env python3
"""Autosaves (pc/plugins/rood.save_rest, pc/src/save_auto.c, autosave_writer.c, memory_card.c), on a copy of the saves. Classic menus.
The files alone, their rotation, a failed write: save_store_test. Through every case the player's own files stay as they were.

    python3 pc/tests/autosave_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]

  off        the plugin on, its Autosave off: a clear room entered, no file and no notice: the negative control of `enter`
  enter      on: a clear room entered is saved once ("Autosaved"), where he stands; standing there writes no more, nor does the save
             point's room, which is another file; and the game's own counters are as they were
  fight      a room's enemy killed: nothing is written from the blow until its loot is taken, then one file, the room without it
  dropped    asked for while saving is off, then the room left, the switch turned off, the plugin, or he dies: nothing written once it is
             on; the control, nothing done: written
  refused    a clear room whose state no save records: none is written there; the next room's is
  fails      the writes refused, then the folder read-only: the game goes on, every file as it was, "Autosave failed" told once; the
             next takes the file those would have (a disk that fills up: save_store_test). The notice waits while a menu is open
  slow       a clear room entered with its file's read held back 1.2 s, past load_screen_delay: told of at the same vsync, in the field, and
             the same file as after a quick read. The control: with load_screen always, whose waits are real, the vsync is another
  lists      title Continue, the newest: the autosave, back in its room, which writes none; DATA > Save greys the autosaves (Circle does
             nothing on one) and starts on NEW; the modern list too
  first      a game never saved, its container in use: its first autosave gives it an id, which the player's first save keeps; that save and
             the numbers drawn for it are as with the switch off. A second new game: another id, and three autosaves of its own
  clear      the ending, its clear save, Continue: the id is the first playthrough's, one more clear; the second's autosaves leave the
             first's alone
  goes_on    an item in the container, an autosave continued, and autosaves past their count: the one continued is still there, so the
             container opens and DATA > Save lists the files, neither warning of a lost container, and the item is in the save made
  intro_retry  he dies in an intro fight (its flag set, in the save room) and tries again: back in the intro, the game still holds the
             journey's container; a clear room entered then is saved once the prologue is over
"""
import argparse
import json
import pathlib
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import save_safe_smoke as safe  # noqa: E402
from analog_common import Checks, prepare  # noqa: E402
from save_anywhere_smoke import (CLEAR, PLUGIN, Run, chooser, compare, continue_newest, ending_list, look, modern_chooser,  # noqa: E402
                                 open_container, save_new, store_item, stored)
from save_safe_smoke import LONE_ENEMY, Room  # noqa: E402
from test_saves import default_save  # noqa: E402

AUTOSAVE = "plugin:rood.save_rest/autosave"
REFUSED = [(23, 1), (24, 7)]  # no enemies, but traps; platforms
OTHERS = [(24, 3), (28, 0)]  # as CLEAR: no enemies, crates, traps or platforms


def autos(r):
    return {n: b for n, b in r.files().items() if "AUTO" in n}


def own(r):
    return {n: b for n, b in r.files().items() if "AUTO" not in n}


def switch(g, on):
    answer = g.lua(f"rood.settings.set('{AUTOSAVE}', {str(on).lower()}) return rood.settings.get('{AUTOSAVE}')", plugin=PLUGIN)
    assert answer.get("results") == [on], f"the switch: {answer}"


def begin(r, name, on=True):
    """A game at the save room with the switch as told, and what is told of autosaves kept in Lua."""
    g = r.field(name, True)
    answer = g.lua("ended = {} for _, e in ipairs { 'save.written', 'save.failed' } do "
                   "rood.on(e, function(p) ended[#ended + 1] = p.file or 0 end) end return true")
    assert answer.get("results") == [True], answer
    switch(g, on)
    return g


def ended(g):
    """The number of each autosave that ended since the game began (0: one that failed)."""
    text = g.lua("return table.concat(ended, ' ')")["results"][0]
    return [int(n) for n in text.split()]


def notices(g):
    """What the notice said since the game began."""
    lines = pathlib.Path(g.log).read_text(errors="replace").splitlines()
    return [x.split("] ", 1)[1] for x in lines if x.startswith("[notice] ")]


def shown(g):
    """The notice in the picture now (None: none)."""
    return g.call("hud")["notice"]


def ask(g):
    answer = g.lua("return rood.game.effect.run('save.auto', { slots = 3 })", plugin=PLUGIN)
    assert answer.get("results") == [True, "ok"], answer


def waiting(g):
    """How many files the autosave asked for and not yet written may use; 0: none is."""
    return g.call("save_safe")["autosave"]


def settled(g):
    """The autosave under way ended and told of: the file is written in real time, however fast the game runs."""
    for _ in range(600):
        if not waiting(g):
            break
        time.sleep(0.05)
        g.run(1)
    g.run(4)


def arrive(g, room):
    there = Room(g).goto(room)
    settled(g)
    return there


def unchanged(r, check, before):
    check(own(r) == before, "the player's own files as they were")


def case_off(r, check):
    g = begin(r, "off", on=False)
    before = own(r)
    check(arrive(g, CLEAR), "the clear room")
    g.run(240)
    check(not autos(r) and not notices(g) and not waiting(g), f"off: files {sorted(autos(r))}, notices {notices(g)}")
    unchanged(r, check, before)


def case_enter(r, check):
    g = begin(r, "enter")
    before = own(r)
    counters = ("vs_main_settings.saveFileGeneration", "vs_main_settings.cumulativeSaveCount",
                "vs_main_settings.currentGameSaveCount", "vs_main_settings.key")
    was = [g.value(c) for c in counters]
    check(arrive(g, CLEAR), "the clear room")
    check(sorted(autos(r)) == ["BASLUS-01040AUTO1.json"] and ended(g) == [1] and notices(g) == ["Autosaved"],
          f"entered: files {sorted(autos(r))}, ended {ended(g)}, notices {notices(g)}")
    state = json.loads(autos(r)["BASLUS-01040AUTO1.json"])["state"]
    at = look(g)
    check((state["place"]["kind"], state["place"]["zone"], state["place"]["room"]) == (1, *CLEAR)
          and abs(state["place"]["facing"] - at["facing"]) <= 16, f"its place {state['place']}, he faces {at['facing']}")
    newest = max(json.loads(b)["state"]["fileIdentity"]["generation"] for b in before.values())
    check(state["fileIdentity"]["generation"] == newest + 1, f"its generation {state['fileIdentity']['generation']}, the others' newest {newest}")
    check([g.value(c) for c in counters] == was, "the journey's own save counters as they were")
    g.run(300)
    check(ended(g) == [1], f"standing there: ended {ended(g)}")
    for n, room in enumerate((*OTHERS, CLEAR), 2):
        check(arrive(g, room), f"zone {room[0]} room {room[1]}")
        file = (n - 1) % 3 + 1
        place = json.loads(autos(r)[f"BASLUS-01040AUTO{file}.json"])["state"]["place"]
        check(ended(g)[-1] == file and len(ended(g)) == n and (place["zone"], place["room"]) == room, f"room {n}: ended {ended(g)}, {place}")
    check(len(autos(r)) == 3, f"three files: {sorted(autos(r))}")
    arrive(g, OTHERS[0])
    g.present_screenshot(r.out / "notice.png")
    unchanged(r, check, before)


def case_fight(r, check):
    g = begin(r, "fight")
    before = own(r)
    seen, room = [], Room(g)
    answer = room.safe

    def watched():
        s = answer()
        seen.append((s["code"], s["autosave"], len(autos(r))))
        return s

    room.safe = watched
    safe.fight(room, check, LONE_ENEMY, ("ok",))
    for _ in range(60):
        g.run(4)
        watched()
    settled(g)
    watched()
    first = next((i for i, s in enumerate(seen) if s[2]), None)
    check(first is not None and seen[first][0] == "ok" and ended(g) == [1], f"written once, and only when it is ok: {seen[first or 0]}, ended {ended(g)}")
    g.present_screenshot(r.out / "fight.png")
    g = continue_newest(r, "fight-continue", True)
    s = g.call("save_safe")
    check(tuple(s["room"]) == LONE_ENEMY and s["ok"] and not s["hostiles"], f"Continue: {s}")
    unchanged(r, check, before)


def case_dropped(r, check):
    """The moment that is not safe: the game's own saveDisabled, stored."""
    g = begin(r, "dropped", on=False)
    before = own(r)
    ways = {"kept": lambda: None, "left": lambda: Room(g).goto(OTHERS[0]), "switch": lambda: switch(g, False),
            "plugin": lambda: g.call("lua", action="enable", plugin=PLUGIN, enabled=False),
            "dies": lambda: g.store("vs_battle_actors[0]->stats->currentHP", 0)}  # (the last: the game is over)
    for name, act in ways.items():
        g.call("lua", action="enable", plugin=PLUGIN, enabled=True)
        switch(g, False)
        check(arrive(g, CLEAR), f"{name}: the clear room")
        for path in (r.saves / "slot1").glob("*AUTO*"):
            path.unlink()
        g.store("vs_main_stateFlags.saveDisabled", 1)
        g.run(4)
        if name == "switch":
            switch(g, True)
        ask(g)
        g.run(60)
        check(waiting(g) == 3 and not autos(r), f"{name}: asked for, not safe: waiting {waiting(g)}, files {sorted(autos(r))}")
        act()
        g.store("vs_main_stateFlags.saveDisabled", 0)
        g.run(600 if name == "dies" else 60)
        if name != "dies":
            settled(g)
        check(bool(autos(r)) == (name == "kept") and (name == "dies" or not waiting(g)), f"{name}: safe again: files {sorted(autos(r))}, waiting {waiting(g)}")
    unchanged(r, check, before)


def case_fails(r, check):
    g = begin(r, "fails")
    before = own(r)
    check(arrive(g, CLEAR) and ended(g) == [1], f"the first: {ended(g)}")
    kept, slot = r.files(), r.saves / "slot1"
    g.call("card", fail_writes=1)
    check(arrive(g, OTHERS[0]), "the writes refused: he goes on to another room")
    check(r.files() == kept and ended(g) == [1, 0] and notices(g) == ["Autosaved", "Autosave failed"],
          f"every file as it was {r.files() == kept}, ended {ended(g)}, notices {notices(g)}")
    g.present_screenshot(r.out / "failed.png")
    told = shown(g)
    menu, _ = chooser(g, r.out, "fails-menu")
    in_menu = shown(g)
    time.sleep(3)  # (longer than a notice shows)
    later = shown(g)
    menu.back_out()
    menu.close_menu()
    check((told, in_menu, later, shown(g)) == ("Autosave failed", None, None, "Autosave failed"),
          f"it waits while a menu is open: {told}, in the menu {in_menu}, 3 s on {later}, the menu closed {shown(g)}")
    g.present_screenshot(r.out / "failed-after.png")
    time.sleep(3)
    check(shown(g) is None, f"and then it ends: {shown(g)}")
    g.call("card", fail_writes=0)
    slot.chmod(0o555)
    try:
        check(arrive(g, OTHERS[1]), "the folder read-only: and on to the next")
    finally:
        slot.chmod(0o755)
    check(r.files() == kept and ended(g) == [1, 0, 0] and notices(g) == ["Autosaved", "Autosave failed"],
          f"every file as it was {r.files() == kept}, ended {ended(g)}, told once: {notices(g)}")
    check(arrive(g, CLEAR) and ended(g) == [1, 0, 0, 2] and notices(g)[2:] == ["Autosaved"], f"the next: ended {ended(g)}, notices {notices(g)}")
    unchanged(r, check, before)


def case_refused(r, check):
    g = begin(r, "refused")
    before = own(r)
    for room in REFUSED:
        check(Room(g).goto(room), f"zone {room[0]} room {room[1]}")
        g.run(300)
        s = g.call("save_safe")
        check(not s["ok"] and s["code"] == "room_state" and not s["hostiles"] and s["autosave"] == 3, f"clear, and it cannot be saved: asked for, waiting: {s}")
        check(not autos(r) and not notices(g) and not ended(g), f"nothing written: {sorted(autos(r))}, notices {notices(g)}")
    check(arrive(g, CLEAR) and ended(g) == [1], f"a room that can be (the control): ended {ended(g)}")
    unchanged(r, check, before)


def case_slow(r, check):
    stall, told = r.out / "stall", {}
    r.env["ROOD_TEST_DISC_STALL"] = str(stall)
    for name, hold, screen in (("quick", False, "auto"), ("slow", True, "auto"), ("always", False, "always")):
        for path in (r.saves / "slot1").glob("*AUTO*"):
            path.unlink()
        g = begin(r, f"slow-{name}")
        g.call("settings", apply=f"load_screen {screen}")
        g.lua("vsync, told = 0, {} rood.on('tick', function(e) vsync = e.vsync end) rood.on('room.clear', function(e) "
              "told[#told + 1] = string.format('%d %s %s', vsync, e.cause, rood.game.mode()) end) "
              "rood.on('tick', function() local ok, why = rood.game.save_safe() if #told == 1 and why ~= last then last = why "
              "told[1] = told[1] .. ' ' .. vsync .. ':' .. why end end) return true")
        g.call("rooms")  # (the catalogue reads every room's file once: before the hold)
        if hold:
            stall.write_text("1200:.MPD")
        there = arrive(g, CLEAR)
        stall.unlink(missing_ok=True)
        held = pathlib.Path(g.log).read_text(errors="replace").count("[test] disc read held")
        check(there and ended(g) == [1] and bool(held) == hold, f"{name}: the clear room, written, {held} reads held")
        told[name] = (g.lua("return table.concat(told, ', ')")["results"][0], json.loads(autos(r)["BASLUS-01040AUTO1.json"])["state"])
    words = {name: t[0] for name, t in told.items()}
    check(words["quick"].split()[1:3] == ["entered", "field"] and words["quick"].endswith(":ok"), f"told of once, in the field, and then it can be saved: {words['quick']}")
    check(words["slow"] == words["quick"], f"the slow load tells of it, and can be saved, at the same vsyncs: {words}")
    check(told["slow"][1] == told["quick"][1], "and its save is the same")
    check(words["always"] != words["quick"], f"the control, a load of more vsyncs: {words['always']}")


def case_lists(r, check):
    g = begin(r, "lists")
    for room in (*OTHERS, CLEAR):
        check(arrive(g, room), f"zone {room[0]} room {room[1]}")
    saved = look(g)
    before = r.files()
    g = continue_newest(r, "lists-continue", True)
    compare(r, g, saved, check, "Continue")
    g.run(200)
    check(r.files() == before, f"back in the room it was made in: nothing more is written ({[n for n in r.files() if r.files()[n] != before.get(n)]})")

    menu, words = chooser(g, r.out, "lists-data")
    menu.chooser(0)
    g.run(30)
    files = "rood_ovl_menu_menu7_prg:"
    count = g.value(files + "_pcCount")
    numbers = list(g.data(files + "_pcFileNo")[:count])
    check(numbers[:4] == [numbers[0], 103, 102, 101] and numbers[0] < 100, f"SAVE's rows: NEW, then the autosaves, the newest first: {numbers}")
    g.run(60)  # (its rows slide in)
    g.present_screenshot(r.out / "lists-save.png")
    menu.file_rows(1)
    g.run(20)
    g.present_screenshot(r.out / "lists-save-auto.png")
    g.press("circle", vsyncs=3, settle=60)
    g.present_screenshot(r.out / "lists-save-circle.png")
    check(r.files() == before, "Circle on an autosave: no file changed")
    menu.file_rows(0)
    writes = menu.writes()
    menu.confirm_pad()
    menu.wait(lambda: menu.writes() > writes, "the save written")
    new = sorted(set(r.files()) - set(before))
    check(len(new) == 1 and "VAG" in new[0], f"NEW after it: {new}")
    check(all(r.files()[n] == b for n, b in before.items()), "the others as they were")
    before = r.files()
    g = r.field("lists-modern", True)
    g.run(240)
    check(r.files() == before and not notices(g), f"the save point's save loaded, the switch on: nothing written, notices {notices(g)}")
    g.call("ui_menu", modern=True)
    check(arrive(g, CLEAR), "the clear room")
    menu, _ = modern_chooser(g, r.out, "lists-modern-data")
    menu.chooser(0)
    g.run(30)
    g.present_screenshot(r.out / "lists-modern.png")
    check(notices(g) == ["Autosaved"] and shown(g) is None, f"told as he came in, and not over the menu: {notices(g)}, {shown(g)}")
    menu.back_out()
    menu.close_menu()
    check(shown(g) == "Autosaved", f"the menu closed: {shown(g)}")


CLEARS = 0  # vs_main_flags_t.clearCount among the script flags
SAVED_AS = ("slotState", "key", "saveFileGeneration", "cumulativeSaveCount", "currentGameSaveCount")


def never_saved(g):
    """The journey as New Game leaves it (TITLE _initEnvironment): no save of it, no id. Its container in use since."""
    for name in SAVED_AS:
        g.store(f"vs_main_settings.{name}", 0)
    held = g.call("resident", new=True)["held"]
    g.store("vs_main_settings.containerEmpty", 0)
    assert held, "the new container"


def journeys(r):
    """The autosaves' numbers by journey."""
    found = {}
    for name, data in sorted(autos(r).items()):
        state = json.loads(data)["state"]
        found.setdefault((state["settings"]["slotState"], state["scriptFlags"][CLEARS]), []).append(int(name.split("AUTO")[1][:-5]))
    return found


def case_first(r, check):
    saves, drawn, start = {}, {}, None
    for on in (False, True):
        name = "first-on" if on else "first-off"
        if start:
            for extra in set(r.files()) - set(start):
                (r.saves / "slot1" / extra).unlink()
        g = begin(r, name, on)
        start = start or own(r)  # (the first game imports a card's)
        never_saved(g)
        check(Room(g).goto(CLEAR), f"{name}: the clear room")
        time.sleep(2)  # (the file is written in real time: the same vsyncs run in both games)
        g.run(60)
        check(len(autos(r)) == on and g.call("resident")["held"], f"{name}: {len(autos(r))} autosaves, the container held {g.call('resident')['held']}")
        first = g.value("vs_main_settings.slotState")
        check((first > 2) == on and g.value("vs_main_settings.key") == 0, f"{name}: its id {first:#x}, no key of a save")
        walked = g.value("_keystreamState")
        state, _ = save_new(r, g, name, check)
        drawn[on] = walked, g.value("_keystreamState")
        check(state["settings"]["slotState"] > 2 and (state["settings"]["slotState"] == first) == on, f"{name}: the save's id {state['settings']['slotState']:#x}")
        for part, its in (("fileIdentity", ("slotState", "generation")), ("settings", ("slotState", "saveFileGeneration"))):
            for key in its:  # (the id; and the autosave is a save before this one)
                state[part].pop(key)
        state.pop("picture", None)
        saves[on] = state
    apart = [k for k in saves[True] if saves[True][k] != saves[False][k]]
    check(not apart, f"the player's first save, the switch on or off: apart in {apart}")
    check(drawn[True] == drawn[False], f"the numbers drawn up to the save and by it: {drawn}")
    for room in OTHERS:
        arrive(g, room)
    check([len(n) for n in journeys(r).values()] == [3], f"three of the first game: {journeys(r)}")
    kept = autos(r)
    never_saved(g)
    for room in (CLEAR, *OTHERS, CLEAR):
        arrive(g, room)
    check(sorted(len(n) for n in journeys(r).values()) == [3, 3] and all(autos(r)[n] == b for n, b in kept.items()),
          f"a second new game: three of its own, the first's as they were: {journeys(r)}")


def case_clear(r, check):
    g = begin(r, "clear")
    for room in (CLEAR, *OTHERS):
        arrive(g, room)
    first, kept, before = g.value("vs_main_settings.slotState"), autos(r), r.files()
    ending_list(g)
    for _ in range(8):  # (the list opens on the newest save; NEW is its first row)
        g.press("up", vsyncs=3, settle=20)
    g.press("circle", vsyncs=3, settle=400)
    g.present_screenshot(r.out / "clear-saved.png")
    new = sorted(set(r.files()) - set(before))
    check(len(new) == 1, f"the clear save: {new}")
    settings, flags = (json.loads(r.files()[new[0]])["state"][k] for k in ("settings", "scriptFlags"))
    check((settings["slotState"], flags[CLEARS]) == (first, 1), f"its id {settings['slotState']:#x} (the game's {first:#x}), clears {flags[CLEARS]}")
    g = continue_newest(r, "clear-continue", True)
    switch(g, True)
    for _ in range(400):  # (the opening's scenes)
        if g.call("save_safe")["code"] != "event":
            break
        g.press("start", vsyncs=3, settle=20)
        g.press("circle", vsyncs=3, settle=20)
    check((g.value("vs_main_settings.slotState"), g.value("vs_main_stateFlags.clearCount")) == (first, 1), "Continue: the same id, one clear")
    g.present_screenshot(r.out / "clear-second.png")
    for room in (CLEAR, *OTHERS, CLEAR):
        check(arrive(g, room), f"the second playthrough, zone {room[0]} room {room[1]}")
    found = journeys(r)
    check({k: len(n) for k, n in found.items()} == {(first, 0): 3, (first, 1): 3} and all(autos(r)[n] == b for n, b in kept.items()),
          f"three of each playthrough, the first's as they were: {found}")


def case_goes_on(r, check):
    g = begin(r, "goes-on", on=False)
    held = store_item(g, check)
    switch(g, True)
    check(arrive(g, CLEAR), "the clear room")
    kept = autos(r)
    g = continue_newest(r, "goes-on-continue", True)
    switch(g, True)
    check(len(kept) == 1 and stored(g) == held, f"continued from {sorted(kept)}: {stored(g)}")
    for room in (*OTHERS, CLEAR, OTHERS[0]):
        arrive(g, room)
    check(all(autos(r).get(n) == b for n, b in kept.items()) and len(autos(r)) == 3,
          f"four more autosaves: {sorted(autos(r))}, the one he goes on from as it was {all(autos(r).get(n) == b for n, b in kept.items())}")
    open_container(g, r, "goes-on-container", check)
    check(stored(g) == held, f"the container left again: {stored(g)}")
    state, _ = save_new(r, g, "goes-on-save", check)
    first = json.loads(next(iter(kept.values())))["state"]
    check(state["container"] == first["container"] and not state["settings"]["containerEmpty"] and stored(g) == held,
          f"the save's container as the autosave's {state['container'] == first['container']}, {stored(g)}")


def case_intro_retry(r, check):
    g = begin(r, "intro-retry", on=False)
    before = own(r)
    start = g.call("save_safe")["room"]
    g.call("resident", new=True)  # (as New Game leaves it)
    g.store("vs_main_stateFlags.introState", 1)
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    room = None
    for _ in range(120):
        g.press("circle", vsyncs=3, settle=30)
        try:
            room = g.call("save_safe")["room"]
        except Exception:  # noqa: BLE001 (no room yet)
            continue
        if room[0] in range(1, 9):
            break
    g.run(120)
    g.present_screenshot(r.out / "intro-retry.png")
    check(start[0] > 8 and room and room[0] in range(1, 9), f"tried again: from room {start} to {room}")
    check(g.call("resident")["held"], f"the container is the journey's still: {g.call('resident')}")
    switch(g, True)
    code = arrive(g, CLEAR) and g.call("save_safe")["code"]
    check(code == "disabled" and not ended(g) and not autos(r), f"a clear room, the prologue not over: {code}, ended {ended(g)}")
    g.store("vs_main_stateFlags.introState", 3)  # (save_safe.c PROLOGUE_OVER)
    settled(g)
    check(ended(g) == [1] and len(autos(r)) == 1, f"the prologue over: ended {ended(g)}, files {sorted(autos(r))}")
    unchanged(r, check, before)


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    prepared = prepare(args.card, args.out, "autosave")
    if prepared is None:
        return 77
    out, card = prepared
    check = Checks()
    for name in args.cases.split(",") if args.cases else CASES:
        (out / name).mkdir(parents=True, exist_ok=True)
        r = Run(card, out / name)
        print(f"-- {name}", flush=True)
        try:
            CASES[name](r, check)
        finally:
            r.close()
    return check.finish("autosave_smoke")


if __name__ == "__main__":
    sys.exit(main())
