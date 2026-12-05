#!/usr/bin/env python3
"""The table of which weapon exists in which game material (pc/assets/materials/weapon_materials.json) and the plan that follows it.

    python3 pc/tests/weapon_materials_test.py

Disc-free: the table lists every weapon the studio lists (the 90 blades, WEP files 01 to 5A, and the 16 shields, 60 to 6F; the studio's weapon id is the file's
number), each with its own file name and group, materials in the game's order and none twice; no blade is Wood or Leather and no shield Leather (the game's
forge never gives them and no data carries them); `plan_pairs` makes exactly the pairs of the table, keeps the state of a pair it knows, and refuses a weapon
the table lacks. With the disc (ROOD_DISC or disks/SLUS-01040.bin) the table
is also derived again from the game's data and must be the same."""
import json
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import weapon_materials as wm  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    data = json.loads(wm.TABLE.read_text())
    check(data["source"].strip() and set(data) == {"source", "weapons"}, "the table has its source and its weapons")
    table = wm.load_table()
    blades, shields = {i for i, v in table.items() if v["group"] == "blade"}, {i for i, v in table.items() if v["group"] == "shield"}
    check(blades == set(range(0x01, 0x5B)) and shields == set(range(0x60, 0x70)), f"90 blades (WEP 01 to 5A) and 16 shields (60 to 6F): {len(blades)} and {len(shields)}")
    check(all(v["file"] == f"OBJ/{i:02X}.WEP" for i, v in table.items()), "each weapon's file is its number's")
    ok = True
    for i, v in table.items():
        mats = v["materials"]
        ok &= mats and len(set(mats)) == len(mats) and set(mats) <= set(wm.MATERIALS) and mats == [m for m in wm.MATERIALS if m in mats]
    check(ok, "every weapon has at least one material, each named once, in the game's order")
    check(all("Wood" not in v["materials"] and "Leather" not in v["materials"] for v in table.values() if v["group"] == "blade"), "no blade is Wood or Leather")
    check(all("Leather" not in v["materials"] and "Wood" in v["materials"] for v in table.values() if v["group"] == "shield"), "every shield is Wood and none Leather")
    check(sum(len(v["materials"]) for v in table.values()) == 540, "540 pairs")

    # ---- the plan follows the table
    items = [{"id": i, "name": f"Weapon {i:02X}", "file": v["file"], "group": v["group"]} for i, v in table.items()]
    pairs = wm.plan_pairs(items, table, {})
    check({(p["weapon_id"], p["material"]) for p in pairs} == {(i, m) for i, v in table.items() for m in v["materials"]} and len(pairs) == 540,
          "plan_pairs makes exactly the table's pairs")
    check(all(p["state"] == "todo" and p["group"] == table[p["weapon_id"]]["group"] for p in pairs), "a new pair is todo, in its weapon's group")
    known = {pairs[0]["slug"]: {**pairs[0], "state": "done"}}
    check(wm.plan_pairs(items, table, known)[0]["state"] == "done", "a pair already planned keeps its state")
    try:
        wm.plan_pairs(items + [{"id": 0x7F, "name": "Extra", "file": "OBJ/7F.WEP", "group": "blade"}], table, {})
        check(False, "a weapon missing from the table is refused")
    except SystemExit as e:
        check("not in" in str(e), "a weapon missing from the table is refused")

    # ---- derived again from the game's data
    disc = os.environ.get("ROOD_DISC") or str(ROOT / "disks/SLUS-01040.bin")
    if os.path.exists(disc):
        sys.path.insert(0, str(ROOT / "pc/tools"))
        import fixture_lib
        check(wm.derive_table(fixture_lib.Disc(disc)) == {"source": data["source"], "weapons": data["weapons"]}, "the table is what the game's data gives")
    else:
        print("skip: no disc, the table is not derived again")
    if failures:
        print(f"{len(failures)} failed")
        return 1
    print("weapon_materials_test OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
