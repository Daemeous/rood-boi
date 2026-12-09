#!/usr/bin/env python3
"""The modern menus (pc/src/ui) with the bigger bag (build_boot.py --callo --big-inventory container).

Continues the save big_inventory_journey_check.py leaves (its "again" folder: a weapon with its blade and grip and
an armour in the bag's second half, tagged) with the modern menus on, and checks the Items screen's model:

  - every category's capacity is the bigger bag's (16 weapons and shields, 32 blades, grips and armour, 96 gems,
    64 misc) and its count is the bag's own
  - the second half's records are listed: the tagged weapon (record 9 and up), its blade and grip, the armour
  - the list of each category names every record the bag lists, once

Run big_inventory_journey_check.py first (or pass --saves with such a folder).

    ROOD_BINARY=pc/build/boot64_callo_biginv/rood_battle_probe \\
        python3 pc/tests/big_inventory_menus_check.py [--saves DIR]"""
import argparse
import pathlib
import shutil
import struct
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, Game  # noqa: E402
import checkpoints  # noqa: E402

CAPS = {"weapons": 16, "blades": 32, "grips": 32, "shields": 16, "armor": 32, "gems": 96, "misc": 64}
# vs_main_inventory_t / vs_main_inventoryIndices_t with the doubled counts (func_8006B57C_t.h)
OFFSETS = {"weapons": (0x0, 0x20), "shields": (0x200, 0x30), "blades": (0x500, 0x2C), "grips": (0xA80, 0x10),
           "armor": (0xC80, 0x28), "gems": (0x1180, 0x1C), "misc": (0x1C00, 4)}
ORDER = {"weapons": (0, 16), "blades": (16, 32), "grips": (48, 32), "shields": (80, 16), "armor": (96, 32),
         "gems": (128, 96), "misc": (224, 64)}
BAG_BYTES, ORDER_BYTES = 0x1D00, 288


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--saves", default=str(OUT / "big_inventory_journey" / "again"))
    args = parser.parse_args()
    src = pathlib.Path(args.saves)
    if not (src / "slot1").exists():
        print("SKIP: no save folder", src, "(run big_inventory_journey_check.py first)")
        return 77
    out = OUT / "big_inventory_menus"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    saves = out / "saves"
    shutil.copytree(src, saves)
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what, flush=True)
        if not ok:
            failures.append(what)

    env = {"ROOD_CARD1": "", "ROOD_CARD2": "", "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": "",
           "ROOD_SAVE_IMPORT2": "", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_WINDOW": "960x720"}
    g = Game.launch(fast=True, log=out / "game.log", extra_env=env)
    try:
        g.call("ui_menu", modern=False)
        checkpoints._drive(g, "save_room", checkpoints.CHECKPOINTS["save_room"][1])
        g.call("graphics", interpolate=False)
        inv = g.data("vs_main_inventory", BAG_BYTES)
        order = g.data("vs_main_inventoryIndices", ORDER_BYTES)

        def records(cat):
            """The bag's records of a category (0-based) and its listed order."""
            at, size = OFFSETS[cat]
            used = []
            for i in range(CAPS[cat]):
                rec = inv[at + i * size:at + (i + 1) * size]
                key = rec[1] if cat == "weapons" else struct.unpack_from("<H", rec, 0)[0]
                if key:
                    used.append(i)
            lo, n = ORDER[cat]
            listed = [k - 1 for k in order[lo:lo + n] if k]
            return used, listed

        weapon = next((i for i in range(8, 16) if inv[OFFSETS["weapons"][0] + i * 0x20 + 8:][:4] == b"BBag"), None)
        armour = next((i for i in range(16, 32)
                       if struct.unpack_from("<H", inv, OFFSETS["armor"][0] + i * 0x28 + 36)[0] == 0x7B7B), None)
        check(weapon is not None and armour is not None,
              f"the save's second half is in the bag (weapon record {weapon}, armour record {armour})")

        def ui(**p):
            return g.call("ui_menu", **p)

        def wait(pred, polls, what):
            for _ in range(polls):
                if pred():
                    return
                g.run(2)
            raise TimeoutError(what)

        ui(modern=True)
        for _ in range(6):
            if ui().get("visible"):
                break
            g.press("triangle", vsyncs=3, settle=6)
            g.run(30)
        wait(lambda: ui().get("visible"), 200, "the modern menu opens")
        for _ in range(8):
            if ui().get("tab") == "items":
                break
            g.press("r1", vsyncs=3, settle=6)
        wait(lambda: ui().get("tab") == "items" and (ui().get("items") or {}).get("valid"), 100, "the Items tab")
        it = ui()["items"]
        cats = {c["id"]: c for c in it["categories"]}
        for cat, cap in CAPS.items():
            got = cats.get(cat, {})
            used, listed = records(cat)
            check(got.get("capacity") == cap, f"Items: {cat} capacity {got.get('capacity')} (want {cap})")
            want = len([i for i in listed if i in used]) if cat != "misc" else None
            if want is not None:
                check(got.get("count") == want, f"Items: {cat} shows {got.get('count')} rows (the bag lists {want})")
        seen = {}
        for _ in range(8):
            m = ui()["items"]
            if "list" not in m:
                print("    (items model without a list:", {k: v for k, v in m.items() if k != "categories"}, ")")
                break
            c = m["category"]
            if c in seen:
                break
            seen[c] = [row["inventory"] for row in m["list"]]
            g.press("r2", vsyncs=3, settle=6)
            time.sleep(0.05)
            g.run(4)
        for cat in ("weapons", "blades", "grips", "armor"):
            rows = seen.get(cat)
            if rows is None:
                check(False, f"Items: the {cat} list was not reached ({sorted(seen)})")
                continue
            check(len(rows) == len(set(rows)), f"Items: each {cat} record listed once ({rows})")
            _, listed = records(cat)
            check(sorted(rows) == sorted(i for i in listed if i in records(cat)[0]),
                  f"Items: the {cat} list is the bag's ({rows})")
        if weapon is not None:
            check(weapon in seen.get("weapons", []), f"Items: the second half's weapon (record {weapon}) is listed")
            w = inv[OFFSETS["weapons"][0] + weapon * 0x20:][:0x20]
            check(w[1] - 1 in seen.get("blades", []) and w[2] - 1 in seen.get("grips", []),
                  f"Items: its blade {w[1] - 1} and grip {w[2] - 1} are listed")
        if armour is not None:
            check(armour in seen.get("armor", []), f"Items: the second half's armour (record {armour}) is listed")
        g.call("present_dump", path=str(out / "items.ppm"))
    finally:
        g.close()
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
