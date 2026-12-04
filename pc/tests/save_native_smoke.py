#!/usr/bin/env python3
"""The native save store through the game's own screens (T22; pc/src/memory_card.c, pc/src/save_store.c).

    python3 pc/tests/save_native_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

A copy of the tests' pinned card is the import source and a temp folder the save folder (ROOD_SAVE_DIR, ROOD_SAVE_IMPORT1;
no ROOD_CARD1, which would make the slot a card file); the player's cards and save folders are hashed before and after
(card_fixtures.card_guard) and nothing here names them.

  1 import: the first start imports the card's saves as one file each, game bytes identical, the header's summary (play
    time, location, HP, saves) as the game's own header says, the card file untouched, the game Continues from it
  2 save: DATA > SAVE > slot 1 > file 2 through the original screen writes file 2 as a native file (data decodes and
    checks out, play time 1:23:45, no temp file left), file 1 untouched
  3 export: RPC card {export} writes a card image of the slot; its files are the native files' bytes; an existing file
    is never replaced
  4 load: a second start (no import again) lists both saves and Continue > file 2 loads the new save (play time 1:23)

Skipped (77) without the pinned card."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402
import card_fixtures as cf  # noqa: E402
import checkpoints  # noqa: E402
from ui_data_smoke import menu7_driver, GAMETIME  # noqa: E402

HEADER = 128


def parse(path):
    """A native save file: (header fields, data)."""
    raw = pathlib.Path(path).read_bytes()
    magic, version, header, size, digest, when = struct.unpack_from("<4sIIIQq", raw, 0)
    name = raw[32:56].split(b"\0")[0].decode()
    flags = struct.unpack_from("<I", raw, 56)[0]
    f, s, m, h, saves, journey, hp, hp_max, mp, mp_max, loc, clear, mapc = struct.unpack_from("<BBBBHHHHHHBBB", raw, 60)
    data = raw[header:]
    return dict(magic=magic, version=version, header=header, size=size, digest=digest, saved_at=when, name=name,
                flags=flags, time=(h, m, s), saves=saves, journey=journey, hp=(hp, hp_max), mp=(mp, mp_max),
                location=loc, clear=clear, map=mapc), data


def fnv(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--out", help="keep the folders and logs here")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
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
    saves = work / "saves"
    slot1 = saves / "slot1"
    work.mkdir()
    imported = work / "import1.mcd"
    shutil.copyfile(cards.card1, imported)
    original = imported.read_bytes()
    image = bytearray(original)
    pinned = cf.saves(image)
    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": str(imported),
           "ROOD_SAVE_IMPORT2": ""}
    at = checkpoints.CHECKPOINTS["save_room"][1]

    # ---- 1 import, and Continue from the native store ----
    game = launch(out, "first", env)
    try:
        checkpoints._drive(game, "save_room", at)
        log = (out / "first.log").read_text(errors="replace")
        check("imported" in log and "native saves in" in log, "1: the log says the card was imported into the native store")
        check(imported.read_bytes() == original, "1: the card file is as it was")
        check((slot1 / "imported.txt").exists(), "1: the import is marked")
        for n, name in sorted(pinned.items()):
            path = slot1 / f"{name}.rsav"
            check(path.exists(), f"1: file {n} is a native file")
            if not path.exists():
                continue
            header, data = parse(path)
            want = cf.read_file(image, name)
            check(header["magic"] == b"RSAV" and header["version"] == 1 and header["name"] == name, f"1: file {n} header")
            check(data == want and header["size"] == len(want) and header["digest"] == fnv(want),
                  f"1: file {n}: the game's bytes, identical, and their digest")
            stats = cf.stats(cf.decode(want))
            check(header["flags"] & 1 and header["time"] == stats["time"] and header["saves"] == stats["saves"]
                  and header["hp"] == stats["hp"] and header["mp"] == stats["mp"] and header["location"] == stats["location"]
                  and header["map"] == stats["map"] and header["clear"] == stats["clear"],
                  f"1: file {n}: the header's play time, HP, MP, location, counts are the save's ({header['time']}, {stats['time']})")
        times = {cf.stats(cf.decode(cf.read_file(image, n)))["time"] for n in pinned.values()}
        h, m, s = (game.data("vs_main_gametime", 4)[i] for i in (3, 2, 1))
        check(any((h, m) == t[:2] for t in times), f"1: Continue loaded a save ({h}:{m:02d}:{s:02d} of {sorted(times)})")
        before1 = (slot1 / f"{pinned[min(pinned)]}.rsav").read_bytes()

        # ---- 2 save through the original DATA screen ----
        s = menu7_driver(game, "N", out, modern=False)
        s.open_data()
        w0 = s.writes()
        s.chooser(0)
        s.card_rows(1)
        s.file_rows(1)
        s.confirm_pad()
        s.wait(lambda: s.writes() > w0, "the save written")
        s.g.run(30)
        s.press("circle", settle=10)
        s.back_out()
        s.close_menu()
        path = slot1 / f"{cf.save_name(2)}.rsav"
        check(path.exists(), "2: file 2 is a native file")
        if path.exists():
            header, data = parse(path)
            plain = cf.decode(data)
            check(cf.checksums_ok(plain), "2: the saved data's own checksums hold")
            check(header["time"] == (GAMETIME[3], GAMETIME[2], GAMETIME[1]) and (header["flags"] & 1),
                  f"2: the header's play time is the save's ({header['time']})")
            check(abs(time.time() - header["saved_at"]) < 600, "2: saved at now")
            check(header["digest"] == fnv(data) and len(data) == cf.SAVE_BLOCKS * cf.BLOCK, "2: three blocks, digest holds")
        check(not any(p.name.startswith(cf.TEMPLATE + "A") or p.suffix == ".tmp" for p in slot1.iterdir()),
              "2: no temp file left")
        check((slot1 / f"{pinned[min(pinned)]}.rsav").read_bytes() == before1, "2: file 1 is untouched")

        # ---- 3 export ----
        export = work / "export.mcd"
        r = game.call("card", slot=0, export=str(export))
        check(r["done"] == 1 and export.exists(), f"3: exported ({r['message']})")
        if export.exists():
            exported = bytearray(export.read_bytes())
            check(len(exported) == cf.CARD_SIZE and sorted(cf.saves(exported)) == sorted(set(pinned) | {2}),
                  f"3: a 128 KiB card image with files {sorted(cf.saves(exported))}")
            for n, name in cf.saves(exported).items():
                _, data = parse(slot1 / f"{name}.rsav")
                check(cf.read_file(exported, name) == data, f"3: file {n}: the native bytes")
        again = game.call("card", slot=0, export=str(export))
        check(again["done"] == -1, "3: an existing file is not replaced")
    finally:
        game.close()

    # ---- 4 a second start loads the new save ----
    before = {p.name: p.read_bytes() for p in slot1.glob("*.rsav")}
    game = launch(out, "second", env)
    try:
        checkpoints.title(game)
        game.press("start", vsyncs=4, settle=90)
        game.press("circle", vsyncs=3, settle=90)  # Continue
        game.press("circle", vsyncs=3, settle=90)  # slot 1
        game.press("circle", vsyncs=3, settle=90)  # the cursor starts on the newest save: file 2
        game.run(400)
        h, m = game.data("vs_main_gametime", 4)[3], game.data("vs_main_gametime", 4)[2]
        check((h, m) == (GAMETIME[3], GAMETIME[2]), f"4: Continue > file 2 loaded the new save ({h}:{m:02d})")
        check("imported" not in (out / "second.log").read_text(errors="replace").split("native saves in")[0],
              "4: the card is not imported again")
    finally:
        game.close()
    after = {p.name: p.read_bytes() for p in slot1.glob("*.rsav")}
    check(before == after, "4: loading changed no save file")
    check(imported.read_bytes() == original, "4: the card file is still as it was")


if __name__ == "__main__":
    sys.exit(main())
