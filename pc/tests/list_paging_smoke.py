#!/usr/bin/env python3
"""L1 / R1 page through lists (list_page_step; pc/src/list_paging.h): a press moves the cursor list_page_step rows by
the menu's own one-row steps, stopping at the first and last rows; 0 leaves L1 / R1 as the original. An item list whose
menu switches its category with L1 / R1 (classic Items and Storage, the modern Container) switches it with L2 / R2
while paging is on.

    python3 pc/tests/list_paging_smoke.py [--card pc/save/card1.mcd] [--out DIR]

From a copy of the card (skipped without one), in the save room, one process:
  - the classic quick misc list (L2 + Up; MAINMENU 58EC.c's list, the one most of the game's lists use) over a
    30-stack misc bag, step 4: R1 moves 4 rows a press, scrolls as Down does (the window's page), stops on the last
    row (no wrap; a further press stays); L1 back the same way to the first row; step 0: R1 and L1 move nothing
  - by default (list_page_step 0, the original) R1 / L1 move nothing on that list
  - the classic workshop's gem picker (Items > Setup > Gems, MENUC _navigateItemsList: a pinned first row and a
    scrolling window) over 12 unset gems: R1 / L1 by the step, both ends, the window scrolled to the end
  - the classic Items list (MENU3, misc, 30 rows): paging off: R1 / L1 change the category, L2 / R2 nothing (the
    category, the row); paging on: R1 / L1 by the step, clamped at both ends, R2 / L2 change the category
  - the classic Storage list (MENUD, Store, misc): the same, the category its tab
  - the classic loot list (MENUB's own list, RPC loot: 18 rows): R1 / L1 by the step, clamped at both ends, step 0
    nothing
  - the modern Loot screen (ui_loot.cpp): the same on its cursor
  - the modern Container (container_bridge.c), the split view (the default) and the original's steps
    (ui_container_split 0), the bag's misc: as classic Storage, and the footer's category prompt L1 / R1 with paging
    off, L2 / R2 (no L1 / R1 one) with it on
(The modern Items screen is not here: its L2 / R2 already change the category and L1 / R1 the menu's tabs.)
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


def rest(g, limit=300):
    """The menu's rows at rest (classic_parity.items_ready's wait, without its raise: an empty list has no rows)."""
    calm = 0
    for _ in range(limit):
        live = [row["state"] for row in CP.item_rows(g, "state") if row["state"]]
        calm = calm + 1 if all(st <= 1 for st in live) else 0
        if calm >= 3:
            break
        g.run(1)
    g.run(10)


def press(s, button, n=1):
    """A press on a classic list, the menu at rest after it (a category change rebuilds the list)."""
    for _ in range(n):
        s.press(button, settle=4)
        rest(s.g)


def page_checks(check, where, press_, row, count):
    """L1 / R1 page a list of count() rows from its first row (row() its cursor): by STEP, clamped at both ends."""
    n = count()
    check(row() == 0 and n == len(BAG), f"{where}: {n} rows, on row {row()}")
    press_("r1")
    check(row() == STEP, f"{where}: R1 {STEP} rows ({row()})")
    press_("r1", n // STEP + 1)
    check(row() == n - 1, f"{where}: R1 stops on the last row ({row()})")
    press_("r1")
    check(row() == n - 1, f"{where}: R1 on the last row: no wrap ({row()})")
    press_("l1")
    check(row() == n - 1 - STEP, f"{where}: L1 {STEP} rows up ({row()})")
    press_("l1", n // STEP + 1)
    check(row() == 0, f"{where}: L1 stops on the first row ({row()})")


def switch_checks(check, where, press_, category, row, prev, nxt, count, paging):
    """The category's buttons: L1 / R1 (paging off) or L2 / R2 (on) change it (R the next, L back); the other pair
    with paging off leaves the category and the row as they are. From category `prev`."""
    switch = ("l2", "r2") if paging else ("l1", "r1")
    c0, r0 = category(), row()
    press_(switch[1])
    check(category() == nxt, f"{where}: {switch[1].upper()} changes the category ({c0} -> {category()})")
    press_(switch[0])
    check(category() == prev, f"{where}: {switch[0].upper()} changes it back ({category()})")
    if not paging:
        press_("l2")
        press_("r2")
        check(category() == prev and row() == r0 and count() == len(BAG),
              f"{where}: paging off: L2 / R2 change nothing (category {category()}, row {row()})")


def storage_tab(g):
    return (g.data("vs_menu_frameworkMenuMemory", 1, offset=0xA0)[0] - 1) & 7  # containerCursors[0]: the tab + 1


def modern_hints(s):
    return {(h[0], h[1]) for h in s.ui().get("layout", {}).get("hints", [])}


L1R1, L2R2 = (2, 3), (0, 1)  # the footer's hints by their buttons (button_prompts.h PC_PROMPT_L2 ...)


def container_open(s, split):
    """The modern Container (RPC container), the check's Yes: the native session at its first screen."""
    g = s.g
    g.call("settings", apply=f"ui_container_split {split}")
    if not g.call("container").get("opened"):
        raise TimeoutError("the container did not open")
    s.wait(lambda: ((s.ui().get("container") or {}).get("phase") or "").startswith("prompt"), 1200, "the prompt", step=2)
    g.run(10)
    if not s.ui()["container"]["prompt_yes"]:
        s.press("up", settle=6)
    s.press("circle", settle=6)
    s.wait(lambda: (s.ui().get("container") or {}).get("session") == 1 and not s.ui()["container"]["settling"], 2400,
           "the native session", step=2)
    g.run(10)


def container_checks(s, check, split):
    """The bag's misc in the modern Container (split: the split view's bag side; else Store's list), paging off then
    on."""
    g = s.g
    where = "Container (split)" if split else "Container (list)"
    ctr = lambda: s.ui()["container"]  # noqa: E731
    tabs = 7 if split else 8  # (the split view has no transfer list)

    def press_(button, n=1):
        for _ in range(n):
            s.press(button, settle=8)
            g.run(8)
    set_step(s, 0)
    container_open(s, split)
    if split:
        press_("left")  # the bag's side
        check(ctr()["mode"] == "split" and ctr()["dir"] == 1, f"{where}: the bag's side ({ctr()['mode']}, dir {ctr()['dir']})")
    else:
        for _ in range(3):
            if ctr()["top"] == 1:
                break
            press_("down")
        press_("circle")  # Store: the bag's lists
        check(ctr()["mode"] == "list", f"{where}: Store's list ({ctr()['mode']})")
    for _ in range(tabs):
        if ctr()["tab"] == 6:
            break
        press_("r1")
    tab = lambda: ctr()["tab"]  # noqa: E731
    row = lambda: ctr()["cursor"]  # noqa: E731
    count = lambda: ctr()["rows_n"]  # noqa: E731
    check(tab() == 6, f"{where}: the misc tab ({tab()})")
    while row() > 0:  # (the tab's remembered row)
        press_("up")
    hints = modern_hints(s)
    check(L1R1 in hints and L2R2 not in hints, f"{where}: paging off: the category prompt is L1 / R1 ({sorted(hints)})")
    s.shot("container_split_off" if split else "container_list_off")
    switch_checks(check, where, press_, tab, row, 6, 7 % tabs, count, False)
    set_step(s, STEP)
    g.run(4)
    hints = modern_hints(s)
    check(L2R2 in hints and L1R1 not in hints, f"{where}: paging on: the category prompt is L2 / R2 ({sorted(hints)})")
    s.shot("container_split" if split else "container_list")
    page_checks(check, where, press_, row, count)
    switch_checks(check, where, press_, tab, row, 6, 7 % tabs, count, True)
    for _ in range(4):
        if s.menu() == CLOSED:
            break
        s.press("triangle", settle=10)
        s.wait(lambda: s.menu() == CLOSED, 600, "", step=4, quiet=True)
    s.wait(lambda: s.menu() == CLOSED, 2, f"{where}: the container closes")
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

        # ---- the classic Items list: L1 / R1 its categories, or (paging) L2 / R2 while L1 / R1 page ----
        set_step(s, 0)
        CP.items_open(g)
        CP.items_ready(g)
        for _ in range(8):
            if s.o_category() == 6:
                break
            press(s, "right")
        check(s.o_category() == 6, f"Items: the misc category ({s.o_category()})")
        for _ in range(len(BAG)):
            if quick_abs(s) == 0:
                break
            press(s, "up")
        switch_checks(check, "Items", lambda b, n=1: press(s, b, n), s.o_category, lambda: quick_abs(s), 6, 7,
                      lambda: quick_count(s), False)
        set_step(s, STEP)
        s.shot("items_paging")
        page_checks(check, "Items", lambda b, n=1: press(s, b, n), lambda: quick_abs(s), lambda: quick_count(s))
        switch_checks(check, "Items", lambda b, n=1: press(s, b, n), s.o_category, lambda: quick_abs(s), 6, 7,
                      lambda: quick_count(s), True)
        close_menu(s)

        # ---- the classic Storage list (Store, the bag's misc): its tabs as the Items list's categories ----
        set_step(s, 0)
        CP.storage_store(g)
        for _ in range(8):
            if storage_tab(g) == 6:
                break
            press(s, "left")
        check(storage_tab(g) == 6, f"Storage: the misc tab ({storage_tab(g)})")
        for _ in range(len(BAG)):
            if quick_abs(s) == 0:
                break
            press(s, "up")
        switch_checks(check, "Storage", lambda b, n=1: press(s, b, n), lambda: storage_tab(g), lambda: quick_abs(s), 6,
                      7, lambda: quick_count(s), False)
        set_step(s, STEP)
        page_checks(check, "Storage", lambda b, n=1: press(s, b, n), lambda: quick_abs(s), lambda: quick_count(s))
        s.shot("storage_paging")
        switch_checks(check, "Storage", lambda b, n=1: press(s, b, n), lambda: storage_tab(g), lambda: quick_abs(s), 6,
                      7, lambda: quick_count(s), True)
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

        # ---- the modern Container: the split view (default), then the original's steps ----
        container_checks(s, check, 1)
        container_checks(s, check, 0)
    except TimeoutError as e:
        check(False, str(e))
        s.shot("stuck")
    finally:
        s.close()
    print("FAIL: " + "; ".join(failures) if failures else "PASS: list paging")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
