#!/usr/bin/env python3
"""The bigger bag's second half through an ordinary save and a load (pc/src/bigbag.h), in the game.

A --big-inventory build at the save room: a weapon (with a blade and grip) and an armour are put in the bag's
second half (copies of items the bag holds, tagged), and an armour of the first half is sent to storage (the
player's own stored item). The game is saved over file 2 by the original Data menu (MENU7), then:

  - the journey's container is unchanged by the save (the second half is not the player's storage)
  - the sidecar next to the card holds the player's items and then the second half; the bag file
    <card>.bigbag2 names the same counts, in the store
  - a new process (the bigger bag) Continues: the second half is back in its slots, whole, listed in the
    bag's order, and the container is the player's items only
  - a new process of a build without the bigger bag (--plain-exe) Continues: the container holds the
    second half too (nothing is lost without the mod)
  - native saves (save_store.h): that card is imported into a new save folder (its sidecar and bag file come
    along as BASLUS-01040VAG2.container / .bigbag); Continue restores the second half as above, and a save over
    file 2 writes both files beside the .rsav again

Card safety as the other save tests (card_fixtures.card_guard). Skipped (77) without a card.

    ROOD_BINARY=pc/build/boot64_callo_biginv/rood_battle_probe \\
        python3 pc/tests/big_inventory_journey_check.py --card CARD [--plain-exe pc/build/boot64_callo/rood_battle_probe]"""
import argparse
import pathlib
import shutil
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game  # noqa: E402
import checkpoints  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import card_fixtures as cf  # noqa: E402
from ui_data_smoke import Session, menu7_driver  # noqa: E402

# vs_main_inventory_t and vs_main_inventoryIndices_t with the doubled counts (func_8006B57C_t.h)
WEAPONS, SHIELDS, BLADES, GRIPS, ARMOR, GEMS, MISC, BAG_BYTES = 0x0, 0x200, 0x500, 0xA80, 0xC80, 0x1180, 0x1C00, 0x1D00
W_REC, B_REC, G_REC, A_REC = 0x20, 0x2C, 0x10, 0x28
ORDER = {"weapons": (0, 16), "blades": (16, 32), "grips": (48, 32), "shields": (80, 16), "armor": (96, 32), "gems": (128, 96)}
ORDER_BYTES = 288
TAIL = [1, 1, 1, 0, 1, 0]  # weapon, blade, grip, shield, armor, gem


def save_file2(s, g, stuck):
    """Saves over file 2 of slot 1 by the original Data menu (MENU7)."""
    s.open_data()
    w0 = s.writes()
    s.chooser(0)
    s.card_rows(1)
    s.file_rows(1)
    s.confirm_pad()
    g.run(60)
    if s.writes() == w0:  # file 2 holds a save: "Overwrite the file?" (No by default): Yes
        g.press("up", vsyncs=3, settle=10)
        g.call("input", buttons=["circle"], vsyncs=4)
    try:
        s.wait(lambda: s.writes() > w0, "the save written")
    except Exception:
        g.call("present_dump", path=str(stuck))
        raise
    g.run(30)


def saved_files(side, bigbag, before, check, tag):
    """The sidecar holds the storage, then the second half; the bag file names the same counts, in the store."""
    check(side.exists() and bigbag.exists(), f"{tag}the save wrote {side.name} and {bigbag.name}")
    if side.exists():
        digest, items = cf.parse_store(side.read_bytes())
        counts = [len(c) for c in items]
        want = [before[c] + (TAIL[c] if c < 6 else 0) for c in range(7)]
        check(counts == want and not cf.store_problems(items), f"{tag}the sidecar holds the storage then the second half ({counts}, want {want})")
    if bigbag.exists():
        raw = bigbag.read_bytes()
        magic, version, in_store = raw[:4], *struct.unpack_from("<II", raw, 4)
        counts = list(struct.unpack_from("<6I", raw, 20))
        check(magic == b"RBAG" and version == 1 and in_store == 1 and counts == TAIL,
              f"{tag}the bag file: {magic} v{version}, in the store {in_store}, counts {counts}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    parser.add_argument("--plain-exe", default=None, help="a build without the bigger bag, for the revert check")
    parser.add_argument("--dismiss", action="store_true",
                        help="the save loads with a message box up (a save point at a workbench): close it first")
    args = parser.parse_args()
    card = pathlib.Path(args.card) if args.card else cf.default_save()
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    out = OUT / "big_inventory_journey"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what, flush=True)
        if not ok:
            failures.append(what)

    with cf.card_guard(out / "cards", source=card) as cards:
        s = Session("bigbag", out, cards.card1, modern=False)
        try:
            g = s.g
            bag_at = g.symbols_like("vs_main_inventory")["vs_main_inventory"]
            order_at = g.symbols_like("vs_main_inventoryIndices")["vs_main_inventoryIndices"]
            inv = bytearray(g.data("vs_main_inventory", BAG_BYTES))
            order = bytearray(g.data("vs_main_inventoryIndices", ORDER_BYTES))
            w = next((i for i in range(8) if inv[WEAPONS + i * W_REC + 1]), None)
            a = next((i for i in range(16) if inv[ARMOR + i * A_REC] and not inv[ARMOR + i * A_REC + 38]), None)
            sent = next((i for i in range(16) if i != a and inv[ARMOR + i * A_REC] and not inv[ARMOR + i * A_REC + 38]), None)
            if w is None or a is None:
                print("SKIP: the bag has no weapon or no armour off")
                return 77
            ws = next(i for i in range(8, 16) if not inv[WEAPONS + i * W_REC + 1])
            bs = next(i for i in range(16, 32) if not inv[BLADES + i * B_REC])
            gs = next(i for i in range(16, 32) if not struct.unpack_from("<H", inv, GRIPS + i * G_REC)[0])
            as_ = next(i for i in range(16, 32) if not inv[ARMOR + i * A_REC])
            wrec = bytearray(inv[WEAPONS + w * W_REC:WEAPONS + (w + 1) * W_REC])
            brec = bytearray(inv[BLADES + (wrec[1] - 1) * B_REC:BLADES + wrec[1] * B_REC])
            grec = bytearray(inv[GRIPS + (wrec[2] - 1) * G_REC:GRIPS + wrec[2] * G_REC])
            arec = bytearray(inv[ARMOR + a * A_REC:ARMOR + (a + 1) * A_REC])
            wrec[0], wrec[1], wrec[2], wrec[3] = ws + 1, bs + 1, gs + 1, 0
            wrec[4:7] = b"\0\0\0"
            wrec[8:12] = b"BBag"
            brec[42], brec[43] = ws + 1, bs + 1
            struct.pack_into("<HH", grec, 12, ws + 1, gs + 1)
            arec[38], arec[39] = 0, as_ + 1
            struct.pack_into("<H", arec, 36, 0x7B7B)  # the tag: a material no armour has
            g.write(bag_at + WEAPONS + ws * W_REC, wrec)
            g.write(bag_at + BLADES + bs * B_REC, brec)
            g.write(bag_at + GRIPS + gs * G_REC, grec)
            g.write(bag_at + ARMOR + as_ * A_REC, arec)
            for name, slot in (("weapons", ws), ("blades", bs), ("grips", gs), ("armor", as_)):
                at, n = ORDER[name]
                k = next(i for i in range(n) if order[at + i] == 0)
                order[at + k] = slot + 1
            g.write(order_at, order)
            print(f"second half: weapon {ws + 1} (blade {bs + 1}, grip {gs + 1}), armour {as_ + 1}")
            if sent is not None:
                r = g.call("resident", send_category=4, send_slot=sent)
                check(r["sent"] == 0, f"an armour of the first half sent to storage ({r['sent']})")
            before = g.call("resident")["counts"]
            # an ordinary save over file 2 (the original Data menu)
            if args.dismiss:
                g.press("triangle", vsyncs=3, settle=40)
                g.run(60)
            save_file2(s, g, out / "save-stuck.ppm")
            after = g.call("resident")["counts"]
            check(after == before, f"the save left the journey's container as it was ({before} -> {after})")
            now = g.data("vs_main_inventory", BAG_BYTES)
            check(now[WEAPONS + ws * W_REC:WEAPONS + ws * W_REC + 12] == wrec[:12], "the bag kept its second half")
            side = pathlib.Path(str(s.card1) + ".container2")
            bigbag = pathlib.Path(str(s.card1) + ".bigbag2")
            saved_files(side, bigbag, before, check, "")
            saved = out / "bigbag-saved.mcd"
            shutil.copyfile(s.card1, saved)
            for ext in (".container2", ".bigbag2"):
                if pathlib.Path(str(s.card1) + ext).exists():
                    shutil.copyfile(str(s.card1) + ext, str(saved) + ext)
        finally:
            s.close()

        def continued(g, tag):
            loaded = g.call("resident")["counts"]
            check(loaded == before, f"{tag}: the container is the player's items ({loaded}, want {before})")
            inv = g.data("vs_main_inventory", BAG_BYTES)
            order = g.data("vs_main_inventoryIndices", ORDER_BYTES)
            wr = inv[WEAPONS + ws * W_REC:WEAPONS + (ws + 1) * W_REC]
            check(wr[8:12] == b"BBag" and wr[0] == ws + 1, f"{tag}: the weapon is back in slot {ws + 1}")
            check(wr[1] == bs + 1 and wr[2] == gs + 1, f"{tag}: its blade and grip are slots {wr[1]}, {wr[2]}")
            check(inv[BLADES + bs * B_REC + 42] == ws + 1 and struct.unpack_from("<H", inv, GRIPS + gs * G_REC + 12)[0] == ws + 1,
                  f"{tag}: the blade and grip name the weapon")
            check(struct.unpack_from("<H", inv, ARMOR + as_ * A_REC + 36)[0] == 0x7B7B, f"{tag}: the armour is back in slot {as_ + 1}")
            for name, slot in (("weapons", ws), ("blades", bs), ("grips", gs), ("armor", as_)):
                at, n = ORDER[name]
                check(list(order[at:at + n]).count(slot + 1) == 1, f"{tag}: {name} slot {slot + 1} is listed once")

        # a new process with the bigger bag: Continue loads the newest save
        g = launch_at("save_room", card=saved, fast=True, log=out / "loaded.log", extra_env={"ROOD_GI": "0"})
        try:
            continued(g, "Continue")
        finally:
            g.close()

        # native saves: the card is imported into a new save folder, then Continue and a save there
        native = out / "native"
        slot1 = native / "saves" / "slot1"
        native.mkdir()
        imported = native / "import1.mcd"
        shutil.copyfile(saved, imported)
        for ext in (".container2", ".bigbag2"):
            shutil.copyfile(str(saved) + ext, str(imported) + ext)
        env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(native / "saves"),
               "ROOD_SAVE_IMPORT1": str(imported), "ROOD_SAVE_IMPORT2": "", "ROOD_GI": "0"}
        side, bigbag = slot1 / "BASLUS-01040VAG2.container", slot1 / "BASLUS-01040VAG2.bigbag"
        g = Game.launch(fast=True, log=out / "native.log", extra_env=env)
        try:
            g.call("ui_menu", modern=False)
            checkpoints._drive(g, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
            check((slot1 / "BASLUS-01040VAG2.rsav").exists() and side.exists() and bigbag.exists(),
                  "native: the import brought file 2, its sidecar and its bag file")
            continued(g, "native Continue")
            side.unlink(missing_ok=True)
            bigbag.unlink(missing_ok=True)
            if args.dismiss:
                g.press("triangle", vsyncs=3, settle=40)
                g.run(60)
            s = menu7_driver(g, "native", out, modern=False)
            save_file2(s, g, out / "native-save-stuck.ppm")
            check(g.call("resident")["counts"] == before, "native: the save left the journey's container as it was")
            saved_files(side, bigbag, before, check, "native: ")
        finally:
            g.close()

        if args.plain_exe:
            rood_rpc.BINARY = pathlib.Path(args.plain_exe).resolve()
            plain = out / "plain.mcd"
            shutil.copyfile(saved, plain)
            shutil.copyfile(str(saved) + ".container2", str(plain) + ".container2")
            g = launch_at("save_room", card=plain, fast=True, log=out / "plain.log", extra_env={"ROOD_GI": "0"})
            try:
                counts = g.call("resident")["counts"]
                want = [before[c] + (TAIL[c] if c < 6 else 0) for c in range(7)]
                check(counts == want, f"without the bigger bag the container holds the second half ({counts}, want {want})")
            finally:
                g.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
