#!/usr/bin/env python3
"""Exercise card and RSAV migration, DATA save, title Continue and card export.

The JSON is checked against the original card, the loaded room is compared
field by field, and exporting then importing the same save produces the
same JSON bytes. Set ROOD_SAVE_BASE_PROBE to use a separate original build.
Only private fixture copies and test save directories are used.
"""
import argparse
import json
import os
import pathlib
import shutil
import struct
import sys
import tempfile
import traceback

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from build_compare import fields  # noqa: E402
from rood_rpc import OUT, Game, save_copy  # noqa: E402
import card_fixtures as cf  # noqa: E402
import checkpoints  # noqa: E402
from ui_data_smoke import menu7_driver, GAMETIME  # noqa: E402

def fnv(data):
    h = 0xCBF29CE484222325
    for byte in data:
        h = ((h ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def write_rsav(path, name, payload):
    header = bytearray(128)
    struct.pack_into("<4sIIIQq", header, 0, b"RSAV", 1, len(header), len(payload), fnv(payload), 0)
    header[32:32 + len(name)] = name.encode("ascii")
    path.write_bytes(header + payload)


def room_state(game):
    location = game.state()
    return {
        "actors": fields(game.call("battle_state")),
        "inventory": game.data("vs_main_inventory").hex(),
        "inventory indices": game.data("vs_main_inventoryIndices").hex(),
        "flags": game.data("vs_main_stateFlags").hex(),
        "play time": game.data("vs_main_gametime", 4).hex(),
        "location": {k: location[k] for k in ("zone", "room", "player")},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--out", help="keep the folders and logs here")
    args = parser.parse_args()
    card = cf.card_source(args.card or cf.default_save())  # (a card image: the import is the subject)
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "save_native"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    try:
        with cf.card_guard(out / "cards", source=card) as cards:
            run(cards, out, check)
    except Exception as e:  # noqa: BLE001
        traceback.print_exc()
        check(False, f"{type(e).__name__}: {e}")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


def launch(out, name, env):
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = dict(env, ROOD_WINDOW="960x720", ROOD_LIGHTS=str(lights), ROOD_GI="0")
    game = Game.launch(fast=True, log=out / f"{name}.log", extra_env=env,
                       socket_path=f"/tmp/rood-save-native-{name}-{os.getpid()}.sock")
    game.call("graphics", interpolate=False)
    game.call("ui_menu", modern=False)
    return game


def run(cards, out, check):
    work = out / "work"
    work.mkdir()
    saves = work / "saves"
    slot1 = saves / "slot1"
    imported = work / "import1.mcd"
    save_copy(cards.card1, imported)
    original = imported.read_bytes()
    image = bytearray(original)
    pinned = cf.saves(image)
    if not pinned:
        raise ValueError("the source card has no saves")
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves),
           "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": ""}
    at = checkpoints.CHECKPOINTS["save_room"][1]

    previous = rood_rpc.BINARY
    try:
        if os.environ.get("ROOD_SAVE_BASE_PROBE"):
            rood_rpc.BINARY = pathlib.Path(os.environ["ROOD_SAVE_BASE_PROBE"])
        game = launch(out, "original", dict(env, ROOD_CARD1=str(cards.card1)))
        try:
            checkpoints._drive(game, "save_room", at)
            expected_room = room_state(game)
            check(expected_room["location"]["player"] is not None, "the original card loaded a room")
        finally:
            game.close()
    finally:
        rood_rpc.BINARY = previous

    game = launch(out, "first", env)
    try:
        checkpoints._drive(game, "save_room", at)
        actual_room = room_state(game)
        for group, expected in expected_room.items():
            actual = actual_room[group]
            if group == "actors":
                diffs = {name: (expected.get(name), actual.get(name))
                         for name in sorted(expected.keys() | actual.keys()) if expected.get(name) != actual.get(name)}
                check(not diffs, f"loaded room actors: {len(diffs)} differing fields {list(diffs.items())[:4]}")
            else:
                check(expected == actual, f"loaded room {group} matches the original card")
        (out / "room-state.json").write_text(json.dumps({"original": expected_room, "native": actual_room}, indent=2))
        check(imported.read_bytes() == original, "the source card is unchanged")
        check((slot1 / "imported.txt").exists(), "the import is marked")
        for n, name in sorted(pinned.items()):
            doc = json.loads((slot1 / f"{name}.json").read_bytes())
            state = doc["state"]
            want = cf.stats(cf.decode(cf.read_file(image, name)))
            timer = state["playTime"]
            check(doc["version"] == 2 and tuple(timer[k] for k in ("hours", "minutes", "seconds")) == want["time"]
                  and state["settings"]["cumulativeSaveCount"] == want["saves"]
                  and (state["ashley"]["currentHP"], state["ashley"]["maxHP"]) == want["hp"]
                  and (state["ashley"]["currentMP"], state["ashley"]["maxMP"]) == want["mp"]
                  and state["saveLocation"] == want["location"] and state["mapCompletion"] == want["map"]
                  and state["scriptFlags"][0] == want["clear"], f"file {n} stores the original named summary")

        first = slot1 / f"{pinned[min(pinned)]}.json"
        before_first = first.read_bytes()
        menu = menu7_driver(game, "N", out, modern=False)
        menu.open_data()
        writes = menu.writes()
        menu.chooser(0)
        menu.file_rows(0)  # the NEW row (file 2): the list starts with it
        menu.confirm_pad()
        menu.wait(lambda: menu.writes() > writes, "the save written")
        menu.g.run(30)
        menu.press("circle", settle=10)
        menu.back_out()
        menu.close_menu()
        path = slot1 / f"{cf.save_name(2)}.json"
        saved = path.read_bytes()
        timer = json.loads(saved)["state"]["playTime"]
        check(tuple(timer[k] for k in ("hours", "minutes", "seconds")) == (GAMETIME[3], GAMETIME[2], GAMETIME[1]),
              f"DATA > SAVE wrote the expected play time ({timer})")
        check(before_first == first.read_bytes(), "DATA > SAVE left file 1 unchanged")
        check(not list(slot1.glob("*.tmp")), "no temporary file remains after the save")

        export = work / "export.mcd"
        response = game.call("card", slot=0, export=str(export))
        check(response["done"] == 1 and export.exists(), f"explicit card export ({response['message']})")
        image = bytearray(export.read_bytes())
        check(set(cf.saves(image)) == set(pinned) | {2}, "the card export contains the expected files")
        for n, name in cf.saves(image).items():
            check(cf.checksums_ok(cf.decode(cf.read_file(image, name))), f"exported file {n} checksums hold")
        check(game.call("card", slot=0, export=str(export))["done"] == -1, "export refuses an existing file")
    finally:
        game.close()

    before = {p.name: p.read_bytes() for p in slot1.glob("*.json")}
    game = launch(out, "second", env)
    try:
        checkpoints._drive(game, "save_room", at)
        h, m = game.data("vs_main_gametime", 4)[3], game.data("vs_main_gametime", 4)[2]
        check((h, m) == (GAMETIME[3], GAMETIME[2]), f"title Continue loaded DATA's newest save ({h}:{m:02d})")
        check("imported" not in (out / "second.log").read_text(errors="replace").split("native saves in")[0],
              "startup does not import the card again")
    finally:
        game.close()
    check(before == {p.name: p.read_bytes() for p in slot1.glob("*.json")}, "loading does not rewrite JSON")

    migration = work / "migration"
    migration_slot = migration / "slot1"
    migration_slot.mkdir(parents=True)
    name = cf.save_name(2)
    rsav = migration_slot / f"{name}.rsav"
    write_rsav(rsav, name, cf.read_file(image, name))
    original_rsav = rsav.read_bytes()
    game = launch(out, "migrate", dict(env, ROOD_SAVE_DIR=str(migration), ROOD_SAVE_IMPORT1=""))
    try:
        checkpoints._drive(game, "save_room", at)
        migrated = migration_slot / f"{name}.json"
        def without_picture(raw):  # (the picture is the port's own addition: a card payload has no room for it)
            doc = json.loads(raw)
            doc.pop("picture", None)
            return doc
        expected = without_picture(saved)  # (a card keeps the quarter turn he faces, no more)
        expected["state"]["place"]["facing"] = expected["state"]["location"]["entryFacing"] * 1024
        check(without_picture(migrated.read_bytes()) == expected,
              "JSON -> card payload -> RSAV migration writes identical JSON (but the picture's entry and the exact facing)")
        print("saved JSON has picture:", "picture" in json.loads(saved))
        check(rsav.read_bytes() == original_rsav, "migration preserves the original RSAV")

        bad_export = work / "invalid.mcd"
        for variant in (
            saved.replace(b'"version":2', b'"version":3', 1),
            saved.replace(b'"state":{', b'"state":{"unexpected":0,', 1),
            saved.replace(b'"roomCacheSlot":', b'"unknownSlot":', 1),
            saved.replace(b'"roomCacheSlot":', b'"roomCacheSlot":4,"roomCacheSlot":', 1),
            saved.replace(b'"roomCacheSlot":' + str(json.loads(saved)["state"]["roomCacheSlot"]).encode(),
                          b'"roomCacheSlot":4', 1),
        ):
            migrated.write_bytes(variant)
            check(game.call("card", slot=0, export=str(bad_export))["done"] == -1 and not bad_export.exists(),
                  "invalid JSON rejected before export")
        migrated.write_bytes(saved)
    finally:
        game.close()
    check(imported.read_bytes() == original, "the imported card remains unchanged")


if __name__ == "__main__":
    sys.exit(main())
