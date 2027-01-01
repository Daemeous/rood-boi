#!/usr/bin/env python3
"""Saving away from a save point (pc/plugins/rood.save_rest, pc/src/save_place.c): DATA > Save in a safe room, refused with its
reason elsewhere, and title Continue from such a save. Classic menus, by pad, on a copy of the saves.

    python3 pc/tests/save_anywhere_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]

  off_original         the plugin off, in the clear room save_load saves in: DATA > Save is grey, no words (the original's): the
                       negative control of save_load
  refused_reason       on, an enemy in the room: grey, its line is the plugin's words for `hostile`
  state_room_refused   on, a room with crates: grey, the words for `room_state`
  save_load            on, Ashley turned off the quarter turns, SAVE > NEW: the JSON's place is this room and his facing; Continue in a
                       new process: the same room, place and facing, stats, bag and flags, no enemies; the list shows the
                       room's name, in the game and at the title
  load_plugin_off      the same Continue with the plugin off
  save_point_unchanged on, at the save point: the save is a save point's, as before
  long_name            a room with one of the longest names: its row leaves MAP out, where the name ends; a save point's row keeps it
  modern               the modern menus' System > Data: Save on in a clear room and it saves, the reason beside an enemy; the control,
                       the plugin off: Save off in both, no reason of the plugin's
  file_gone            an item in the container, the save continued, its file deleted: DATA > Save lists the files and the new save has the
                       item, not marked empty; that file deleted too: the container opens with the item and is left with it
  file_gone_clear      the same at the title's clear save, after the ending: its list, and the save has the item
  file_gone_no         the same, but the game holds no container for the journey (the RPC's invalidate): DATA > Save warns; No: nothing
                       written, nothing marked empty (the container's No: ui_container_smoke set 5)
  file_gone_other      the journey's id another than the container's, whose file is there: DATA > Save warns; Yes: the new save holds none
                       of the other journey's items
  marked_empty         a save with an item, marked empty (as Yes at the warning left it while the game held the container): continued, it
                       is there, no file changes, and the next save is not marked; one with nothing in it stays marked
  overwrite_fails      the save he goes on from overwritten in a folder that cannot be written: told that it failed, nothing else asked, every
                       file the same, the container with its item
  overwrite_fails_moved  the same from the container, a weapon taken out of it, then one put in: its own question; No, Cross, or back to the
                       list and out of it: bag and container as before. Written once it can be: both as moved, in the game and the file
  overwrite_fails_clear  the same at the title's clear save: asked again, and then saved with the container
  words                every reason the core can give has words
"""
import argparse
import contextlib
import json
import os
import pathlib
import re
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
from analog_common import Checks, prepare  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from save_fixtures import CATEGORIES  # noqa: E402
from save_picture_smoke import launch  # noqa: E402
from save_safe_smoke import ASHLEY, BAT, CRATES, Room  # noqa: E402
from test_saves import default_save  # noqa: E402
from ui_container_smoke import container_driver  # noqa: E402
from ui_data_smoke import menu7_driver  # noqa: E402

CLEAR = (32, 19)  # (zone, room): no enemies, crates, traps or platforms
LONG = (29, 6)    # Wiping Blood from Blades
FACING = 1500     # not a quarter turn (1024 each)
ROOM_LOCATION = 0x7F  # save_place.h PC_SAVE_LOCATION_ROOM
PLUGIN, SWITCH = "rood.save_rest", "plugin:rood.save_rest/save_anywhere"
CHOOSER, SHOWN = 6, 11  # MENU7's state at Save / Load; the information box's, up


class Run:
    """The saves of one test run, and the games on them, one after the other."""

    def __init__(self, card, out):
        self.out, self.saves, self.game = out, out / "saves", None
        self.saved = None  # what save_load saved
        shutil.rmtree(self.saves, ignore_errors=True)
        self.env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(self.saves), "ROOD_SAVE_IMPORT2": "",
                    "ROOD_PLUGINS_SHIPPED": str(ROOT / "pc/plugins"), "ROOD_PLUGIN_DATA": str(out / "plugin_data")}
        if pathlib.Path(card).is_dir():
            shutil.copytree(card, self.saves)
            self.env["ROOD_SAVE_IMPORT1"] = ""
        else:
            save_copy(card, out / "import.mcd")
            self.env["ROOD_SAVE_IMPORT1"] = str(out / "import.mcd")

    def files(self):
        return {p.name: p.read_bytes() for p in (self.saves / "slot1").glob("*.json")}

    def start(self, name, on):
        self.close()
        self.game = launch(self.out, name, self.env)
        self.game.call("lua", action="enable", plugin=PLUGIN, enabled=on)
        if on:
            answer = self.game.lua(f"rood.settings.set('{SWITCH}', true) return rood.settings.get('{SWITCH}')", plugin=PLUGIN)
            assert answer.get("results") == [True], f"the switch: {answer}"
        return self.game

    def field(self, name, on):
        """A game at the save room."""
        g = self.start(name, on)
        checkpoints._drive(g, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
        g.run(60)
        return g

    def close(self):
        if self.game:
            self.game.close()
        self.game = None


def refused(g, out, name):
    """DATA open at Save / Load in a room it cannot be saved in: whether Save is grey (Circle on it leaves the chooser up),
    and the words on its line."""
    menu, words = chooser(g, out, name)
    menu.press("circle", settle=30)
    grey = menu.menu7_state() == CHOOSER
    menu.back_out()
    menu.close_menu()
    return grey, words


def chooser(g, out, name):
    """DATA open at Save / Load, the cursor on Save: its driver and the words on its line."""
    menu = menu7_driver(g, name, out, modern=False)
    menu.open_data()
    g.run(60)
    words = g.data("rood_ovl_menu_menu7_prg:_pcSaveRefusal").split(b"\0")[0].decode()
    shown = g.value("vs_battle_textBoxes[7].state") == SHOWN
    g.present_screenshot(out / f"{name}.png")
    return menu, words if shown else ""


def reasons():
    """The plugin's words by reason, as its file says them."""
    text = (ROOT / "pc/plugins/rood.save_rest/words.lua").read_text()
    return dict(re.findall(r'^    (\w+) = "(.*)",$', text, re.M))


def look(g):
    """What a load must give back."""
    st = g.state()
    return {"room": (st["zone"], st["room"]), "facing": g.value(ASHLEY + "facing") & 0xFFF,
            "at": [g.value(ASHLEY + "position.v" + a) for a in "xyz"],
            "hp": [g.value(f"vs_battle_actors[0]->stats->{k}") for k in ("currentHP", "maxHP", "currentMP", "maxMP")],
            "bag": g.data("vs_main_inventory").hex(), "flags": g.data("vs_main_stateFlags").hex()}


def case_off_original(r, check):
    g = r.field("off", False)
    check(Room(g).goto(CLEAR) and g.call("save_safe")["ok"], f"a clear room, off: {g.call('save_safe')}")
    grey, words = refused(g, r.out, "off")
    check(grey and not words, f"the plugin off: Save grey {grey}, its line {words!r}")


def case_refused_reason(r, check):
    g = r.field("hostile", True)
    check(Room(g).goto(CLEAR), "the clear room")
    x, z = (g.value(ASHLEY + "position.v" + a) for a in "xz")
    g.call("spawn_enemy", entry=BAT, passive=True, position=[int(x + 250), int(z)])
    for _ in range(100):
        g.run(6)
        if g.call("save_safe")["hostiles"]:
            break
    grey, words = refused(g, r.out, "hostile")
    check(grey and words == reasons()["hostile"], f"an enemy in the room: Save grey {grey}, {words!r}")


def case_state_room_refused(r, check):
    g = r.field("crates", True)
    check(Room(g).goto(CRATES), "the room with crates")
    grey, words = refused(g, r.out, "crates")
    check(grey and words == reasons()["room_state"], f"crates: Save grey {grey}, {words!r}")


def save_new(r, g, name, check):
    """SAVE > NEW from DATA; the file it wrote."""
    before = r.files()
    menu, words = chooser(g, r.out, name)
    check(not words, f"{name}: Save on, no line ({words!r})")
    writes = menu.writes()
    menu.chooser(0)
    menu.file_rows(0)
    menu.confirm_pad()
    menu.wait(lambda: menu.writes() > writes, "the save written")
    g.run(30)
    g.present_screenshot(r.out / f"{name}-saved.png")
    location = g.value("rood_ovl_menu_menu7_prg:_saveFileInfo[0].summary.stats.saveLocation")
    menu.press("circle", settle=10)
    menu.back_out()
    menu.close_menu()
    after = r.files()
    new = sorted(set(after) - set(before))
    check(len(new) == 1 and all(after[n] == before[n] for n in before), f"{name}: one new file ({new}), the others as they were")
    return json.loads(after[new[0]])["state"], location


def continue_newest(r, name, on):
    """Title > Continue > the newest save; the game once Ashley stands in his room."""
    g = r.start(name, on)
    checkpoints._title(g)
    g.press("start", vsyncs=4, settle=90)
    g.press("circle", vsyncs=3, settle=90)
    g.present_screenshot(r.out / f"{name}-list.png")
    g.press("circle", vsyncs=3, settle=90)
    for _ in range(200):
        g.run(10)
        try:
            if g.call("save_safe")["code"] not in ("no_room", "event", "busy") and g.value("vs_battle_execMode") == 1:
                break
        except Exception:  # noqa: BLE001 (no room yet)
            pass
    return g


def compare(r, g, before, check, name):
    after = look(g)
    turn = (after["facing"] - before["facing"] + 2048) % 4096 - 2048
    check(after["room"] == before["room"], f"{name}: the room {after['room']}, saved in {before['room']}")
    check(abs(turn) <= 16, f"{name}: his facing {after['facing']}, saved {before['facing']}")
    off = [b - a for a, b in zip(before["at"], after["at"])]
    check(max(map(abs, off)) <= 64 and off[1] == 0, f"{name}: he stands in the same tile ({off} off)")
    hp, max_hp, mp, max_mp = (b - a for a, b in zip(before["hp"], after["hp"]))
    check(0 <= hp <= 8 and max_hp == mp == max_mp == 0, f"{name}: HP and MP as saved, but for the HP that comes back by itself "
          f"({before['hp']}, {after['hp']})")
    check(after["bag"] == before["bag"], f"{name}: bag as saved")
    a, b = bytes.fromhex(before["flags"]), bytes.fromhex(after["flags"])
    check(a == b, f"{name}: the story's flags as saved ({[(hex(i), a[i], b[i]) for i in range(len(a)) if a[i] != b[i]][:12]})")
    s = g.call("save_safe")
    check(s["ok"] and s["hostiles"] == 0, f"{name}: the room is safe again: {s}")


def case_save_point_unchanged(r, check):
    g = r.field("point", True)
    point = g.value("vs_field_pendingDestinationDoor.zndId"), g.value("vs_field_pendingDestinationDoor.mpdId")
    state, location = save_new(r, g, "save-point", check)
    check(state["saveLocation"] == location and 1 <= location <= 63 and state["place"]["kind"] == 0
          and (state["place"]["zone"], state["place"]["room"]) == point, f"a save point's: {state['place']}, location {location}")


def case_save_load(r, check):
    g = r.field("save", True)
    room = Room(g)
    check(room.goto(CLEAR), "the clear room")
    x, y, z = (g.value(ASHLEY + "position.v" + a) for a in "xyz")
    room.place(x, y, z, FACING)
    before = look(g)
    state, location = save_new(r, g, "anywhere", check)
    place = state["place"]
    check(state["saveLocation"] == 0 and place["kind"] == 1 and (place["zone"], place["room"]) == CLEAR
          and abs(place["facing"] - before["facing"]) <= 16, f"the JSON's place: {place}, location {state['saveLocation']}")
    check(location == ROOM_LOCATION, f"its row's location {location:#x}")
    r.saved = before
    g = continue_newest(r, "continue", True)
    compare(r, g, before, check, "Continue")


def case_load_plugin_off(r, check):
    if r.saved is None:
        case_save_load(r, check)
    g = continue_newest(r, "continue-off", False)
    compare(r, g, r.saved, check, "Continue, the plugin off")


def case_long_name(r, check):
    if r.saved is None:
        case_save_load(r, check)
    shots = []
    for percent in (3, 77):
        kinds = []
        for path in sorted((r.saves / "slot1").glob("*.json"), key=lambda p: int(re.findall(r"\d+", p.stem)[-1]), reverse=True):
            doc = json.loads(path.read_text())
            state = doc["state"]
            state["mapCompletion"] = percent
            kind = state.get("place", {}).get("kind", 0)  # (a version 1 save has no place: a save point's)
            if kind == 1:
                for where in ("place", "location", "roomState"):
                    state[where].update(zone=LONG[0], room=LONG[1])
                state["roomState"].update(parts=[], doors=[], spawns=[])
            kinds.append(kind)
            path.write_text(json.dumps(doc))
        g = r.start(f"long-{percent}", True)
        checkpoints._title(g)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        g.present_screenshot(r.out / f"long-{percent}.png")
        shots.append(np.asarray(Image.open(r.out / f"long-{percent}.png").convert("RGB"), dtype=np.int16))
    # each row's MAP column (x 172..214 of 320, in the 960 x 720 window) in the two lists
    moved = [int(np.abs(shots[0][y:y + 30, 516:642] - shots[1][y:y + 30, 516:642]).max()) for y in (245, 373)]
    ink = [int((shots[0][y:y + 30, 516:642].min(axis=2) > 180).sum()) for y in (245, 373)]
    check(kinds[:2] == [1, 0] and moved[0] < 8 and moved[1] > 60, f"MAP 3 or 77 %: a room's row the same ({moved[0]}), a save point's not ({moved[1]})")
    check(ink[0] > 60, f"the long name's end stands in its place ({ink[0]} light pixels)")


def modern_chooser(g, out, name):
    """System > Data in the modern menus: its driver and what the frame says of Save."""
    menu = menu7_driver(g, name, out, modern=True)
    menu.open_data()
    g.run(40)
    g.present_screenshot(out / f"{name}.png")
    return menu, g.call("ui_menu")["data"]


def case_modern(r, check):
    for on in (False, True):
        name = "modern" if on else "modern-off"
        g = r.field(name, on)
        g.call("ui_menu", modern=True)
        check(Room(g).goto(CLEAR), f"{name}: the clear room")
        menu, d = modern_chooser(g, r.out, name)
        check((bool(d["save_ok"]), d["refusal"]) == (on, ""), f"{name}: a clear room: Save {d['save_ok']}, {d['refusal']!r}")
        if on:
            before, writes = r.files(), menu.writes()
            menu.chooser(0)
            menu.file_rows(0)
            menu.confirm_pad()
            menu.wait(lambda: menu.writes() > writes, "the save written")
            g.run(60)
            g.present_screenshot(r.out / f"{name}-saved.png")
            new = sorted(set(r.files()) - set(before))
            places = [json.loads(r.files()[n])["state"]["place"] for n in new]
            check([(p["kind"], p["zone"], p["room"]) for p in places] == [(1, *CLEAR)], f"{name}: one new file, of this room: {places}")
            menu.press("circle", settle=10)
        menu.back_out()
        menu.close_menu()
        x, z = (g.value(ASHLEY + "position.v" + a) for a in "xz")
        g.call("spawn_enemy", entry=BAT, passive=True, position=[int(x + 250), int(z)])
        for _ in range(100):
            g.run(6)
            if g.call("save_safe")["hostiles"]:
                break
        g.run(30)
        menu, d = modern_chooser(g, r.out, f"{name}-hostile")
        check((d["save_ok"], d["refusal"]) == (0, reasons()["hostile"] if on else ""), f"{name}: an enemy: Save {d['save_ok']}, {d['refusal']!r}")
        menu.press("circle", settle=30)
        check(menu.menu7_state() == CHOOSER or g.call("ui_menu")["data"]["op"] != 1, f"{name}: Circle on the grey Save opens no list")


def stored(g):
    """What the game holds of the container, and whether it calls it empty."""
    return g.call("resident")["counts"], g.value("vs_main_settings.containerEmpty")


def store_item(g, check, categories=range(7)):
    """An item of the bag in the container: what is stored then."""
    sent = next((c for c in categories for s in range(8) if g.call("resident", send_category=c, send_slot=s)["sent"] == 0), None)
    held = stored(g)
    check(sent is not None and sum(held[0]) > 0 and held[1] == 0, f"an item of category {sent} put in the container: {held}")
    return held


def open_container(g, r, name, check):
    """The container opened and left again: no warning on the way."""
    box = container_driver(g, name, r.out)
    box.open()
    box.answer(True)
    box.wait(lambda: box.m7_state() == 4 or box.menu() == 14, "the container, or its warning")
    g.run(30)
    g.present_screenshot(r.out / f"{name}.png")
    opened = box.menu() == 14
    check(opened, f"{name}: the container opens without a warning")
    if opened:
        box.to_top()
        box.exit_s1("triangle")
        box.closed()


def newest_deleted(r):
    """The newest save's file deleted by hand: its name."""
    name = max(r.files().items(), key=lambda f: json.loads(f[1])["state"]["fileIdentity"]["generation"])[0]
    (r.saves / "slot1" / name).unlink()
    return name


def case_file_gone(r, check):
    g = r.field("gone", True)
    held = store_item(g, check)
    first, _ = save_new(r, g, "gone-first", check)
    g = continue_newest(r, "gone-continue", True)
    print(f"deleted {newest_deleted(r)}")
    check(stored(g) == held, f"the game holds the container: {stored(g)}")
    state, _ = save_new(r, g, "gone-save", check)
    check(state["container"] == first["container"] and not state["settings"]["containerEmpty"] and stored(g) == held,
          f"the new save: the container as in the first {state['container'] == first['container']}, {stored(g)}")
    print(f"deleted {newest_deleted(r)}")
    open_container(g, r, "gone-container", check)
    check(stored(g) == held, f"left as it was: {stored(g)}")


def ending_list(g):
    """The ending, to the list its clear save goes into, the cursor on the save the game goes on from."""
    g.call("ending")
    g.run(1200)
    g.press("start", vsyncs=4, settle=200)
    for _ in range(60):
        g.run(30)
        if g.value("vs_ending_resultsAnimationFrame") > 0x120:
            break
    g.press("cross", vsyncs=4, settle=240)


def case_file_gone_clear(r, check):
    g = r.field("gone-clear", True)
    held = store_item(g, check, range(6))  # (a clear save leaves the first of the miscellaneous items out)
    first, _ = save_new(r, g, "gone-clear-first", check)
    g = continue_newest(r, "gone-clear-continue", True)
    print(f"deleted {newest_deleted(r)}")
    before = r.files()
    ending_list(g)
    g.present_screenshot(r.out / "gone-clear-list.png")
    for _ in range(8):  # (the list opens on the newest save; NEW is its first row)
        g.press("up", vsyncs=3, settle=20)
    g.press("circle", vsyncs=3, settle=400)
    g.present_screenshot(r.out / "gone-clear-saved.png")
    new = sorted(set(r.files()) - set(before))
    check(len(new) == 1, f"the clear save, no warning before it: {new}")
    if new:
        state = json.loads(r.files()[new[0]])["state"]
        check(state["container"] == first["container"] and not state["settings"]["containerEmpty"] and sum(held[0]) > 0,
              f"its container as in the first save {state['container'] == first['container']}, marked empty {state['settings']['containerEmpty']}")
        newest_deleted(r)  # (Continue in the other cases is not its opening)


def case_file_gone_no(r, check):
    g = r.field("gone-no", True)
    store_item(g, check)
    save_new(r, g, "gone-no-first", check)
    g = continue_newest(r, "gone-no-continue", True)
    print(f"deleted {newest_deleted(r)}")
    g.call("resident", invalidate=True)
    before, (_, empty) = r.files(), stored(g)
    menu, _ = chooser(g, r.out, "gone-no-data")
    menu.chooser(0)
    g.run(120)
    g.present_screenshot(r.out / "gone-no-warning.png")
    check(menu.file_cursor() < 0 and menu.menu7_state() != CHOOSER, "none held: the warning, no list")
    menu.press("circle", settle=90)  # (the words; then Yes / No, the cursor on No)
    g.present_screenshot(r.out / "gone-no-prompt.png")
    menu.press("circle", settle=120)
    check(menu.menu7_state() == CHOOSER, f"No: back at Save / Load ({menu.menu7_state()})")
    menu.back_out()
    menu.close_menu()
    check(r.files() == before and stored(g)[1] == empty == 0, f"No: no file changed {r.files() == before}, marked empty {stored(g)[1]}")


def case_file_gone_other(r, check):
    g = r.field("gone-other", True)
    held = store_item(g, check)
    save_new(r, g, "gone-other-first", check)
    journey = "vs_main_settings.slotState"
    g.store(journey, (g.value(journey) ^ 1) & 0x7FFFFFFF)
    before = r.files()
    menu, _ = chooser(g, r.out, "gone-other-data")
    menu.chooser(0)
    g.run(120)
    check(menu.file_cursor() < 0 and menu.menu7_state() != CHOOSER, "another journey's container: the warning, no list")
    menu.press("circle", settle=90)  # (the words; then Yes / No, the cursor on No)
    g.present_screenshot(r.out / "gone-other-prompt.png")
    menu.press("up", settle=30)
    menu.press("circle", settle=120)
    writes = menu.writes()
    check(menu.file_cursor() >= 0, "Yes: the list")
    menu.file_rows(0)
    menu.confirm_pad()
    menu.wait(lambda: menu.writes() > writes, "the save written")
    g.run(60)
    after = r.files()
    new = sorted(set(after) - set(before))
    check(len(new) == 1 and all(after[n] == before[n] for n in before), f"one new file ({new}), the others as they were")
    saved = json.loads(after[new[0]])
    kept = [len(saved["storage"][c]) for c in CATEGORIES]
    check(sum(held[0]) > 0 and not any(kept) and saved["state"]["settings"]["containerEmpty"] == 1,
          f"its save holds nothing of the other's {held[0]}: {kept}")


def case_marked_empty(r, check):
    g = r.field("marked", True)
    held = store_item(g, check)
    g.store("vs_main_settings.containerEmpty", 1)  # (all that Yes at the old warning did before it saved)
    state, _ = save_new(r, g, "marked-save", check)
    check(state["settings"]["containerEmpty"] == 1, "a save marked empty")
    files = r.files()
    g = continue_newest(r, "marked-continue", True)
    check(stored(g) == held, f"continued: the items, not marked empty: {stored(g)}")
    open_container(g, r, "marked-container", check)
    check(stored(g) == held and r.files() == files, f"looked at and left: {stored(g)}, no file changed {r.files() == files}")
    again, _ = save_new(r, g, "marked-again", check)
    check(again["container"] == state["container"] and again["settings"]["containerEmpty"] == 0, "the next save: the same items, not marked empty")
    g.call("resident", new=True)
    g.store("vs_main_settings.containerEmpty", 1)
    save_new(r, g, "marked-none", check)
    g = continue_newest(r, "marked-none-continue", True)
    check(stored(g) == ([0] * 7, 1), f"a save with nothing in it, continued: marked empty still: {stored(g)}")


@contextlib.contextmanager
def no_permission(r):
    """Slot one's folder read-only: no file in it can be made or replaced."""
    (r.saves / "slot1").chmod(0o555)
    try:
        yield
    finally:
        (r.saves / "slot1").chmod(0o755)


def saved_bytes(r):
    """Every file of the save folder: the saves and their pictures."""
    return {str(p.relative_to(r.saves)): p.read_bytes() for p in r.saves.rglob("*") if p.is_file()}


def moment(g):
    """The bag and the container: always a pair of one moment."""
    return g.data("vs_main_inventory"), g.data("vs_main_inventoryIndices"), stored(g)


def move_weapon(g, box, out):
    """In the container: a weapon taken out of it, or the bag's last put in; then to the list to save in."""
    box.open()
    box.answer(True)
    box.to_top()
    box.top_to(0 if out else 1)
    box.press("circle")
    for _ in range(8):  # weapons
        if (g.data("vs_menu_frameworkMenuMemory", 1, offset=0xA0)[0] - 1) & 7 == 0:
            break
        box.press("r1")
    for button in (() if out else ("up",)) + ("circle", "circle", "circle", "cross", "circle"):  # pick, actions, move; End, Yes
        box.press(button)
    box.top_to(2)
    box.exit_s1("circle")


def overwrite(box, menu, newest):
    """The list up: the save he goes on from chosen, and written over."""
    box.file_rows(0)
    box.file_rows(menu.row_of(0, newest))
    box.press("circle", settle=10)
    box.wait(lambda: box.cursor()[0] == 0 and box.cursor()[2] != 0, "the overwrite prompt")
    box.g.run(10)
    if (box.cursor()[1] - 10) // 16:
        box.press("up", settle=8)
    box.press("circle", settle=10)
    box.wait(lambda: box.cursor()[2] == 0, "the answer taken")
    box.g.run(120)


def weapons(path):
    """A save's weapons, in the bag and in the container."""
    doc = json.loads(path.read_text())
    return sum(bool(w["blade"]) for w in doc["state"]["inventory"]["weapons"]), len(doc["storage"]["weapons"])


def case_overwrite_fails_moved(r, check):
    for name in set(r.files()) - {"BASLUS-01040VAG1.json"}:  # (the other cases' saves, their items moved already)
        (r.saves / "slot1" / name).unlink()
    g = r.field("moved", True)
    store_item(g, check, (0,))
    save_new(r, g, "moved-first", check)
    newest = max(int(re.findall(r"\d+", n)[-1]) for n in r.files())
    menu = menu7_driver(g, "moved", r.out, modern=False)
    box = container_driver(g, "moved", r.out)
    path = next(p for p in (r.saves / "slot1").glob("*.json") if int(re.findall(r"\d+", p.stem)[-1]) == newest)
    total = weapons(path)
    for out in (True, False):
        for way in ("leave", "back", "list", "again"):
            name = f"{'taken out' if out else 'put in'}, {way}"
            before, files = moment(g), saved_bytes(r)
            move_weapon(g, box, out)
            check(g.data("vs_main_inventory") != before[0], f"{name}: the bag in the container's menu is another")
            with no_permission(r):
                overwrite(box, menu, newest)
                check(saved_bytes(r) == files, f"{name}: every file as it was, byte for byte")
            box.press("circle", settle=10)  # (the words)
            box.prompt()
            g.present_screenshot(r.out / f"moved-{'out' if out else 'in'}-{way}.png")
            check(box.m7_state() == 12, f"{name}: the container's own question ({box.m7_state()})")
            if way in ("list", "again"):
                box.answer(True)
            if way == "again":
                overwrite(box, menu, newest)
                box.press("circle", settle=10)
            elif way == "list":
                box.file_rows(0)
                box.press("cross", settle=30)
                box.prompt()
            if way == "leave" or way == "list":
                if box.item_selected(0x1E):
                    box.press("down", settle=6)
                box.press("circle")
            elif way == "back":
                box.press("cross")
            box.closed()
            after = moment(g)
            if way != "again":
                check(after == before and saved_bytes(r) == files,
                      f"{name}: bag {after[:2] == before[:2]} and container {after[2]} as before, no file changed {saved_bytes(r) == files}")
                continue
            in_bag, in_store = weapons(path)
            held = after[2][0][0]
            check(after[0] != before[0] and (held, before[2][0][0]) == ((0, 1) if out else (1, 0)) and in_store == held,
                  f"{name}: written: the container holds {held} weapons, {before[2][0][0]} before, its save {in_store}")
            check(in_bag + in_store == sum(total), f"{name}: as many weapons in all ({in_bag} + {in_store}, {total} before)")
    g = continue_newest(r, "moved-continue", True)
    check(moment(g)[2] == after[2], f"continued: {stored(g)}")


def case_overwrite_fails(r, check):
    g = r.field("refused", True)
    held = store_item(g, check)
    save_new(r, g, "refused-first", check)
    files = saved_bytes(r)
    newest = max(int(re.findall(r"\d+", n)[-1]) for n in r.files())
    menu, _ = chooser(g, r.out, "refused-data")
    menu.chooser(0)
    menu.file_rows(0)
    menu.file_rows(menu.row_of(0, newest))
    menu.press("circle", settle=30)
    menu.press("up", settle=10)
    with no_permission(r):
        menu.press("circle", settle=120)
        g.present_screenshot(r.out / "refused-failed.png")
    menu.press("circle", settle=120)  # (the words)
    g.present_screenshot(r.out / "refused-after.png")
    check(menu.menu7_state() == CHOOSER, f"the words put away: Save / Load, nothing asked ({menu.menu7_state()})")
    menu.back_out()
    menu.close_menu()
    check(saved_bytes(r) == files, "every file as it was, byte for byte")
    check(stored(g) == held, f"the container as it was: {stored(g)}")
    open_container(g, r, "refused-container", check)


def case_overwrite_fails_clear(r, check):
    g = r.field("refused-clear", True)
    store_item(g, check, range(6))  # (a clear save leaves the first of the miscellaneous items out)
    first, _ = save_new(r, g, "refused-clear-first", check)
    files, before = r.files(), saved_bytes(r)
    ending_list(g)
    g.press("circle", vsyncs=3, settle=60)
    g.press("up", vsyncs=3, settle=20)
    with no_permission(r):
        g.press("circle", vsyncs=3, settle=240)
        g.present_screenshot(r.out / "refused-clear-failed.png")
    check(saved_bytes(r) == before, "every file as it was, byte for byte")
    g.press("circle", vsyncs=3, settle=120)  # (the words)
    g.present_screenshot(r.out / "refused-clear-again.png")
    phase = g.value("_titleCardSavePhase")
    check(phase == 3, f"the title's own question, save now? ({phase})")  # (22C.c cardSaveConfirmation)
    g.press("circle", vsyncs=3, settle=240)  # (save? Yes)
    for _ in range(8):
        g.press("up", vsyncs=3, settle=20)
    g.press("circle", vsyncs=3, settle=400)
    g.present_screenshot(r.out / "refused-clear-saved.png")
    new = sorted(set(r.files()) - set(files))
    check(len(new) == 1, f"asked again, and saved: {new}")
    if new:
        state = json.loads(r.files()[new[0]])["state"]
        check(state["container"] == first["container"] and not state["settings"]["containerEmpty"],
              f"its container as in the first save {state['container'] == first['container']}, marked empty {state['settings']['containerEmpty']}")
        newest_deleted(r)


def case_words(r, check):
    rules = (ROOT / "pc/src/save_safe_rules.c").read_text()
    codes = set(re.findall(r'"(\w+)"', rules[rules.index("pc_save_reason_code"):rules.index("pc_room_kind_name")])) - {"ok"}
    have = set(reasons())
    check(len(codes) >= 17 and have == codes, f"the words' reasons {sorted(have ^ codes)} differ from the core's {len(codes)}")


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    prepared = prepare(args.card, args.out, "save_anywhere")
    if prepared is None:
        return 77
    out, card = prepared
    check, r = Checks(), Run(card, out)
    for name in args.cases.split(",") if args.cases else CASES:
        print(f"-- {name}", flush=True)
        try:
            CASES[name](r, check)
        finally:
            r.close()
    return check.finish("save_anywhere_smoke")


if __name__ == "__main__":
    sys.exit(main())
