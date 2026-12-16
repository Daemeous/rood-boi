#!/usr/bin/env python3
"""L1 / R1 page through lists (list_page_step; pc/src/list_paging.h): on a list whose menu gives L1 / R1 no other
use, a press moves the cursor list_page_step rows by the menu's own one-row steps, stopping at the first and last
rows; 0 leaves L1 / R1 doing nothing there, as the original.

    python3 pc/tests/list_paging_smoke.py [--card pc/save/card1.mcd] [--out DIR]

From a copy of the card (skipped without one), in the save room, one process:
  - the classic quick misc list (L2 + Up; MAINMENU 58EC.c's list, the one most of the game's lists use) over a
    30-stack misc bag, step 4: R1 moves 4 rows a press, scrolls as Down does (the window's page), stops on the last
    row (no wrap; a further press stays); L1 back the same way to the first row; step 0: R1 and L1 move nothing
  - by default (list_page_step 0, the original) R1 / L1 move nothing on that list
  - the classic workshop's gem picker (Items > Setup > Gems, MENUC _navigateItemsList: a pinned first row and a
    scrolling window) over 12 unset gems: R1 / L1 by the step, both ends, the window scrolled to the end
  - the classic Items menu: R1 still changes the category (its own use of L1 / R1), the list's row untouched
  - the classic loot list (MENUB's own list, RPC loot: 18 rows): R1 / L1 by the step, clamped at both ends, step 0
    nothing
  - the modern Loot screen (ui_loot.cpp): the same on its cursor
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
from weapon_slots_smoke import default_card  # noqa: E402
from ui_loot_smoke import Session, Loot, LOOT_MENU, CLOSED  # noqa: E402
import ui_workshop_smoke as WS  # noqa: E402
import classic_parity as CP  # noqa: E402

STEP = 4
BAG = [(323 + k, 1 + k % 9) for k in range(30)]  # 30 misc stacks: more rows than the quick list's 8
LOOT_ROWS = [(323 + k, 1) for k in range(18)]   # 6 lists of 3 misc drops each


class Paging(Session):
    """The loot smoke's session, with the workshop smoke's way through the original Setup screen."""
    bag, selected, nav, o_setup, o_command = WS.Session.bag, WS.Session.selected, WS.Session.nav, \
        WS.Session.o_setup, WS.Session.o_command

    def inv(self):
        return self.g.data("vs_main_inventory", WS.INVENTORY_BYTES)

    def idx(self):
        return self.g.data("vs_main_inventoryIndices", WS.INDICES_BYTES)


GEMS = 12  # unset gems in the bag: the picker's rows past its first (the slot's own, empty)


def picker_abs(s):
    return CP.ovl(s.g, "menuc", "_itemsListSelection") + CP.ovl(s.g, "menuc", "_itemsListWindow", 1)


def workshop_picker(s, check):
    """Items > Setup > Gems on an unworn weapon (its grip given two slots), its first slot: the gem picker."""
    g = s.g
    for k in range(GEMS):
        rec = struct.pack("<HBBBbbb8b8bHh", 261 + k % 3, 1 + k % 3, 0, 0, 1, 0, -1, *([4, 0, 0, 0, 0, -2, 0, 0]),
                          *([0, 3, 0, 0, 0, 0, 0, 0]), 0, k + 1)
        g.store_data(f"vs_main_inventory.gems[{k}]", rec)
    g.store_data("vs_main_inventoryIndices.gems", bytes(range(1, GEMS + 1)) + bytes(48 - GEMS))
    bag = s.bag()
    weapons = bag.listed(0)
    free = [i for i in weapons if not bag.weapon(i)["equipped"]]
    if not free:
        check(False, "workshop: the card has no unworn weapon")
        return
    w = free[0]
    g.store(f"vs_main_inventory.grips[{bag.weapon(w)['grip'] - 1}].gemSlots", 2)
    g.run(2)
    s.o_setup()
    s.o_command(1)
    s.wait_ready(want=WS.SUB + 1)
    s.nav([WS.SUB, WS.SUB + 1], WS.SUB, "Weapons")
    s.press("circle", settle=8)
    s.wait_ready(want=WS.LIST)
    s.nav(range(WS.LIST, WS.LIST + 8), WS.LIST + weapons.index(w), "the weapon")
    s.press("circle", settle=8)
    s.wait_ready(want=13)
    s.nav(range(13, 16), 13, "gem slot")
    s.press("circle", settle=8)
    s.wait_ready(want=WS.PICK)
    g.run(10)
    n = CP.ovl(g, "menuc", "_itemCount", 1)
    check(n == GEMS + 1 and picker_abs(s) == 0, f"workshop: the gem picker has {n} rows, on row {picker_abs(s)}")
    s.press("r1", settle=4)
    check(picker_abs(s) == STEP, f"workshop: R1 {STEP} rows ({picker_abs(s)})")
    s.press("r1", n, settle=4)
    window = CP.ovl(g, "menuc", "_itemsListWindow", 1)
    check(picker_abs(s) == n - 1 and window == n - 6,
          f"workshop: R1 stops on the last row, the window at the end ({picker_abs(s)}, window {window})")
    s.shot("workshop_end")
    s.press("l1", settle=4)
    check(picker_abs(s) == n - 1 - STEP, f"workshop: L1 {STEP} rows up ({picker_abs(s)})")
    s.press("l1", n, settle=4)
    check(picker_abs(s) == 0, f"workshop: L1 stops on the first row ({picker_abs(s)})")
    for _ in range(6):
        if s.menu() == CLOSED:
            break
        s.press("triangle", settle=10)
        s.wait(lambda: s.menu() == CLOSED, 600, "", step=4, quiet=True)
    s.wait(lambda: s.menu() == CLOSED, 2, "the Setup screen closes")
    g.run(60)


def set_step(s, n):
    s.g.call("settings", apply=f"list_page_step {n}")


def quick_abs(s):
    return CP.ovl(s.g, "mainmenu", "_selectedRow") + CP.ovl(s.g, "mainmenu", "_subMenuPage", 2)


def quick_page(s):
    return CP.ovl(s.g, "mainmenu", "_subMenuPage", 2)


def quick_count(s):
    return CP.ovl(s.g, "mainmenu", "_subMenuRowCount", 2, signed=False)


def open_quick(s):
    """L2 + Up: the quick misc list, its rows in."""
    s.g.call("input", buttons=["l2"], vsyncs=80)
    s.g.run(30)
    s.g.call("input", buttons=["up"], vsyncs=3)
    s.g.run(40)
    s.wait_ready(want=20, limit=600)
    s.g.run(10)


def close_menu(s):
    for _ in range(4):
        if s.menu() == CLOSED:
            break
        s.press("triangle", settle=10)
        s.g.run(30)
    s.wait(lambda: s.menu() == CLOSED, 400, "the menu closes", step=4)
    s.g.run(30)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="keep screenshots here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "list_paging").resolve()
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

    shutil.copyfile(args.card, card)
    s = Paging("paging", out, card, env, bool(args.out))
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        g.run(60)
        g.store_data("vs_main_inventory.misc", b"".join(struct.pack("<HBB", i, n, k + 1) for k, (i, n) in enumerate(BAG))
                     + b"".join(struct.pack("<HBB", 0, 0, k + 1) for k in range(len(BAG), 64)))
        g.store_data("vs_main_inventoryIndices.misc", bytes(range(1, len(BAG) + 1)) + bytes(64 - len(BAG)))
        g.store("vs_main_settings.cursorMemory", 0)

        # ---- the classic quick misc list (58EC.c) ----
        open_quick(s)
        n = quick_count(s)
        check(s.menu() == 4 and n == len(BAG), f"the quick misc list is up with {n} rows")
        check(quick_abs(s) == 0, f"it opens on the first row ({quick_abs(s)})")
        s.press("r1", settle=4)
        s.press("l1", settle=4)
        s.press("r1", settle=4)
        check(quick_abs(s) == 0, f"by default (list_page_step 0) L1 / R1 move nothing ({quick_abs(s)})")
        set_step(s, STEP)
        want = 0
        for _ in range((n + STEP - 1) // STEP + 1):
            s.press("r1", settle=4)
            want = min(want + STEP, n - 1)
            if not check(quick_abs(s) == want, f"R1: row {quick_abs(s)} (want {want}, page {quick_page(s)})"):
                break
        s.shot("quick_end")
        check(quick_abs(s) == n - 1 and quick_page(s) == n - 8,
              f"R1 stops on the last row, the window scrolled to the end (page {quick_page(s)})")
        s.press("r1", settle=4)
        check(quick_abs(s) == n - 1, "R1 on the last row: no wrap")
        s.press("l1", settle=4)
        check(quick_abs(s) == n - 1 - STEP, f"L1: {STEP} rows up ({quick_abs(s)})")
        check(quick_page(s) == n - 8, f"L1 within the window: no scroll (page {quick_page(s)})")
        for _ in range(n // STEP + 2):
            s.press("l1", settle=4)
        check(quick_abs(s) == 0 and quick_page(s) == 0, f"L1 stops on the first row ({quick_abs(s)}, page {quick_page(s)})")
        s.press("down", 2, settle=4)
        set_step(s, 0)
        s.press("r1", settle=4)
        s.press("l1", settle=4)
        check(quick_abs(s) == 2, f"step 0: L1 / R1 move nothing ({quick_abs(s)})")
        close_menu(s)

        # ---- the classic workshop's gem picker (MENUC) ----
        set_step(s, STEP)
        workshop_picker(s, check)

        # ---- the classic Items menu keeps L1 / R1 for its categories ----
        set_step(s, STEP)
        CP.items_open(g)
        CP.items_ready(g)
        cat = s.o_category()
        s.press("r1", settle=10)
        g.run(20)
        CP.items_ready(g)
        check(s.o_category() == (cat + 1) % 8, f"Items: R1 changes the category ({cat} -> {s.o_category()})")
        close_menu(s)

        # ---- the classic loot list (MENUB) ----
        loots = [Loot().misc(*LOOT_ROWS[k:k + 3]) for k in range(0, len(LOOT_ROWS), 3)]
        s.open(loots)
        s.o_input()
        n = s.o_count()
        check(n == len(LOOT_ROWS), f"the classic loot list has {n} rows")
        start = s.o_cursor()
        s.press("r1", settle=4)
        check(s.o_cursor() == min(start + STEP, n - 1), f"loot: R1 {STEP} rows ({start} -> {s.o_cursor()})")
        s.press("r1", n, settle=4)
        check(s.o_cursor() == n - 1 and g.value("_lootListOffset") == n - 8,
              f"loot: R1 stops on the last row ({s.o_cursor()}, offset {g.value('_lootListOffset')})")
        s.shot("loot_end")
        s.press("l1", settle=4)
        check(s.o_cursor() == n - 1 - STEP, f"loot: L1 {STEP} rows up ({s.o_cursor()})")
        s.press("l1", n, settle=4)
        check(s.o_cursor() == 0, f"loot: L1 stops on the first row ({s.o_cursor()})")
        set_step(s, 0)
        s.press("r1", settle=4)
        check(s.o_cursor() == 0, f"loot, step 0: R1 moves nothing ({s.o_cursor()})")
        s.press("cross")
        s.o_pick(30)
        s.closed()

        # ---- the modern Loot screen ----
        set_step(s, STEP)
        g.call("ui_menu", modern=True)
        s.open(loots)
        s.s_input()
        lt = s.lt()
        n = lt.get("rows", 0)
        check(n == len(LOOT_ROWS) and lt.get("cursor") == 0, f"the Loot screen: {n} rows, cursor {lt.get('cursor')}")
        s.press("r1", settle=4)
        check(s.lt().get("cursor") == STEP, f"Loot screen: R1 {STEP} rows ({s.lt().get('cursor')})")
        s.press("r1", n, settle=4)
        check(s.lt().get("cursor") == n - 1, f"Loot screen: R1 stops on the last row ({s.lt().get('cursor')})")
        s.shot("modern_end")
        s.press("l1", settle=4)
        check(s.lt().get("cursor") == n - 1 - STEP, f"Loot screen: L1 {STEP} rows up ({s.lt().get('cursor')})")
        s.press("l1", n, settle=4)
        check(s.lt().get("cursor") == 0, f"Loot screen: L1 stops on the first row ({s.lt().get('cursor')})")
        set_step(s, 0)
        s.press("r1", settle=4)
        check(s.lt().get("cursor") == 0, f"Loot screen, step 0: R1 moves nothing ({s.lt().get('cursor')})")
        s.press("cross", settle=4)
        s.s_mode("confirm")
        s.s_yes()
        s.closed()
        check(s.menu() == CLOSED, "the Loot screen closes")
    except TimeoutError as e:
        check(False, str(e))
        s.shot("stuck")
    finally:
        s.close()
    print("FAIL: " + "; ".join(failures) if failures else "PASS: list paging")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
