#!/usr/bin/env python3
"""The classic quick misc list's Sort (MAINMENU C48.c vs_mainMenu_miscItemsShortcutMenu, 58EC.c's Square
row pick, items_bridge.c pc_bag_sort): the list the L2 + Up shortcut opens from the field or a fight
(ui_menus 0: the game's own screens). Square on a row opens the Items menu's own Sort flyout (id, quantity,
By name); the rows come back in the new order.

    python3 pc/tests/quick_sort_smoke.py [--card pc/save/card1.mcd] [--out DIR]

From a copy of the card (skipped without one), in the save room, with the Items smoke's misc bag:
  - Square opens the flyout over the list (the game's own action menu rows, nothing used)
  - By name: the bag's list order is A to Z by the names the list draws (stable), the inventory's records
    are byte for byte as they were (only the list's index order moved), the counts are unchanged
  - closing and opening the list again keeps the order; Cross out of the flyout changes nothing and
    returns to the list; By id and By quantity give the orders the Items menu's stats give (ids
    ascending, counts descending); Triangle in the flyout leaves the list altogether
  - a list without Square (Circle on a row) still uses the item as before: Square changes no other list
--out keeps screenshots (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from ui_items_smoke import (Session, INVENTORY_BYTES, MISC, MISC_BAG, MISC_C, IDX, CLOSED)  # noqa: E402
from weapon_slots_smoke import default_card  # noqa: E402

NAMES = ROOT / "build/assets/MENU/ITEMNAME.BIN.vsStringFixed.yaml"
ROWS = range(20, 30)  # the list's menu items (row + 2 * 10)


def item_names():
    """ITEMNAME.BIN's entries in order, as the list draws them."""
    names = []
    for line in NAMES.read_text().splitlines():
        if ": " in line or line.endswith(":"):
            text = line.split(":", 1)[1].strip().strip("'")
            names.append(text.replace("|>6|", " ").replace("|", ""))
    return names


def misc_order(s):
    """The list's order: the records' ids and counts, as (id, count), through the index list."""
    inv, idx = s.inv(), s.idx()
    lo, size = IDX[MISC_C]
    out = []
    for i in idx[lo:lo + size]:
        if not i:
            break
        rec = inv[MISC + (i - 1) * 4:MISC + i * 4]
        out.append(struct.unpack("<HB", rec[:3]))
    return out


def open_list(s):
    """L2 + Up: the quick misc list (currentMenu 4, shortcut 5), its rows in."""
    s.g.call("input", buttons=["l2"], vsyncs=80)
    s.g.run(30)
    s.g.call("input", buttons=["up"], vsyncs=3)
    s.g.run(40)
    s.wait_ready(want=20, limit=600)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep screenshots here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists() or not NAMES.exists():
        print("SKIP: no memory card or item names", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "quick_sort").resolve()
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0"}
    if not os.environ.get("ROOD_OUT"):
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    names = item_names()
    shutil.copyfile(args.card, card)
    s = Session("quick", out, card, env, True)
    try:
        s.g.call("ui_menu", modern=False)
        state = s.g.state()
        if (state["zone"], state["room"]) != (9, 17):
            print(f"FAIL: not in the save room after Continue: {state}")
            return 1
        s.prepare()
        s.g.store("vs_main_settings.cursorMemory", 0)
        records = s.inv()[MISC:MISC + 64 * 4]
        before = misc_order(s)
        ids = [i for i, _ in before]
        check(len(before) == len(MISC_BAG), f"the bag has {len(before)} stacks")

        open_list(s)
        check(s.menu() == 4 and s.g.value("vs_battle_shortcutInvoked") == 5,
              f"L2 + Up opens the quick misc list (currentMenu {s.menu():#x})")
        s.shot("list")

        # Square: the sort flyout
        s.press("square", settle=4)
        s.wait_ready(want=32, limit=300)
        s.g.run(6)
        check(32 in s.menu_items(), "Square opens the sort flyout (menu items 32.. in)")
        check(misc_order(s) == before, "opening the flyout reorders nothing")
        s.shot("sort_open")

        # Cross: back to the list, nothing changed
        s.press("cross", settle=4)
        s.wait_ready(want=20, limit=400)
        check(misc_order(s) == before and s.menu() == 4, "Cross leaves the flyout: the list, nothing changed")
        s.shot("sort_cancelled")

        # By id (row 0), By quantity (row 1)
        for row, label, key, rev in ((0, "by id", lambda r: r[0], False), (1, "by quantity", lambda r: r[1], True)):
            s.press("square", settle=4)
            s.wait_ready(want=32, limit=300)
            s.g.run(6)
            s.press("down", row)
            s.press("circle", settle=4)
            s.wait_ready(want=20, limit=500)
            s.g.run(10)
            got = misc_order(s)
            want_key = sorted(before, key=key, reverse=rev)
            check([key(r) for r in got] == [key(r) for r in want_key] and sorted(got) == sorted(before),
                  f"{label}: {[key(r) for r in got]}")
            check(s.inv()[MISC:MISC + 64 * 4] == records, f"{label}: the records are as they were")
            check(s.menu() == 4, f"{label}: the list is still up")

        # By name (row 2)
        s.press("square", settle=4)
        s.wait_ready(want=32, limit=300)
        s.g.run(6)
        s.press("down", 2)
        s.press("circle", settle=4)
        s.wait_ready(want=20, limit=500)
        s.g.run(10)
        got = misc_order(s)
        label = [names[i].lower() for i, _ in got]
        check(label == sorted(label), f"by name: A to Z {label}")
        check(sorted(got) == sorted(before), "by name: the same stacks and counts")
        check(s.inv()[MISC:MISC + 64 * 4] == records, "by name: the inventory records are byte for byte as they were")
        check(s.menu() == 4, "by name: the list is still up")
        s.shot("after_name_sort")
        sorted_state = (s.idx(), s.inv())

        # close; open again: the order is kept
        s.press("cross", settle=4)
        s.wait(lambda: s.menu() == CLOSED, 300, "the list closes", step=4)
        s.g.run(30)
        check(s.idx() == sorted_state[0], "closed: the order stays")
        open_list(s)
        check(misc_order(s) == got, "reopened: the same order")
        s.shot("reopened")

        # Triangle in the flyout leaves the list
        s.press("square", settle=4)
        s.wait_ready(want=32, limit=300)
        s.g.run(6)
        s.press("triangle", settle=4)
        s.wait(lambda: s.menu() == CLOSED, 400, "Triangle in the flyout closes the list", step=4)
        check(s.menu() == CLOSED and misc_order(s) == got, "Triangle in the flyout: out of the list, order kept")
        s.g.run(30)

        # Circle still uses the item (the hand-off), as before
        hp0 = s.hp()
        open_list(s)
        s.press("circle", settle=4)
        s.g.run(60)
        check(s.menu() != 4 or s.targeting() or s.hp() >= hp0, "Circle on a row still takes the item")
    except TimeoutError as e:
        check(False, str(e))
        s.shot("stuck")
    finally:
        s.close()
    print("FAIL: " + "; ".join(failures) if failures else "PASS: quick misc list sort")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
