#!/usr/bin/env python3
"""The journey's container through an ordinary save and a load (pc/src/ui/container_resident.c, menu_effects.c).

The game holds the container of the journey being played. Here: an armor and a misc stack of the bag are sent to storage as
the menus' Send to storage does (RPC resident, send_category / send_slot), the game is saved over a file by the original
Data menu (MENU7, an ordinary save, not the container menu's), and then a new process Continues from that card:

  - after the send the game holds them (counts); the bag lost them (the armor's record, the stack's)
  - the save writes the file's sidecar next to the card, with those items (parsed here, sound), and the card's own
    container section is the window of it (the digest the sidecar names)
  - the new process's Continue loads the newest save: the same container, from the sidecar
  - the settings' containerEmpty is clear in both (the container menu would skip an empty one)

Card safety as the other save tests (card_fixtures.card_guard). Skipped (77) without a card.

    python3 pc/tests/container_journey_check.py [--card pc/build/test-card1.mcd]"""
import argparse
import pathlib
import shutil
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import card_fixtures as cf  # noqa: E402
from ui_data_smoke import Session  # noqa: E402

ARMOR, ARMOR_REC, ARMOR_LIMB, MISC = 0x640, 40, 38, 0xE00  # vs_main_inventory_t (container_ops_probe --layout)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = OUT / "container_journey"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what, flush=True)
        if not ok:
            failures.append(what)

    with cf.card_guard(out / "cards", source=card) as cards:
        s = Session("journey", out, cards.card1, modern=False)
        try:
            inv = s.g.data("vs_main_inventory", 0xF00)
            armor = next((i for i in range(16) if inv[ARMOR + i * ARMOR_REC] and not inv[ARMOR + i * ARMOR_REC + ARMOR_LIMB]), None)
            stack = next((i for i in range(64) if struct.unpack_from("<H", inv, MISC + i * 4)[0]), None)
            if armor is None or stack is None:
                print("SKIP: the bag has no armor off and no misc stack")
                return 77
            before = s.g.call("resident")
            check(before["held"] and before["counts"] == [0] * 7, f"the journey's container is held, empty ({before['counts']})")
            r = s.g.call("resident", send_category=4, send_slot=armor)
            r2 = s.g.call("resident", send_category=6, send_slot=stack)
            check(r["sent"] == 0 and r2["sent"] == 0 and r2["counts"] == [0, 0, 0, 0, 1, 0, 1],
                  f"an armor and a misc stack sent ({r['sent']}, {r2['sent']}): {r2['counts']}")
            now = s.g.data("vs_main_inventory", 0xF00)
            check(now[ARMOR + armor * ARMOR_REC] == 0 and struct.unpack_from("<H", now, MISC + stack * 4)[0] == 0,
                  "the bag let go of them")
            check(s.g.data("vs_main_settings", 1)[0] & 0x10 == 0, "containerEmpty is clear")
            # an ordinary save over file 2 (the original Data menu)
            s.open_data()
            w0 = s.writes()
            s.chooser(0)
            s.card_rows(1)
            s.file_rows(1)
            s.confirm_pad()
            s.wait(lambda: s.writes() > w0, "the save written")
            s.g.run(30)
            side = pathlib.Path(str(s.card1) + ".container2")
            check(side.exists(), f"the save wrote file 2's sidecar ({side.name})")
            if side.exists():
                digest, items = cf.parse_store(side.read_bytes())
                check([len(c) for c in items] == [0, 0, 0, 0, 1, 0, 1] and not cf.store_problems(items),
                      f"the sidecar holds them ({[len(c) for c in items]})")
                plain = cf.decode(cf.read_file(bytearray(s.card1.read_bytes()), cf.save_name(2)))
                section = bytes(plain[cf.CONTAINER_AT:cf.CONTAINER_AT + 0x3C00])
                check(digest == cf.store_digest(section), "the sidecar names the saved container section")
                check(section.count(b"\0") < len(section), "the card's own section carries them too (the window)")
            saved = pathlib.Path(out / "journey-saved.mcd")
            shutil.copyfile(s.card1, saved)
            shutil.copyfile(side, str(saved) + ".container2")
        finally:
            s.close()
        # a new process: Continue loads the newest save
        g = launch_at("save_room", card=saved, fast=True, log=out / "loaded.log", extra_env={"ROOD_GI": "0"})
        try:
            loaded = g.call("resident")
            check(loaded["held"] and loaded["counts"] == [0, 0, 0, 0, 1, 0, 1],
                  f"Continue holds the same container ({loaded['counts']})")
            check(g.data("vs_main_settings", 1)[0] & 0x10 == 0, "containerEmpty is clear after the load")
        finally:
            g.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
