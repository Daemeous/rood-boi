#!/usr/bin/env python3
"""The crafting plugin's effects (pc/src/ui/workshop_bridge.c pc_workshop_commit_combine / _assemble, menu_effects.c,
equip_bridge.c; pc/docs/Extensions.md "Menu extensions"): rood.game.effect workshop.combine, container.fetch,
workshop.assemble and equip.weapon, each the game's own step or a refusal that changes nothing.

    python3 pc/tests/crafting_smoke.py [--card pc/build/test-saves] [--out DIR]

Parity, two processes from one card in the workshop (zone 47: every material), after the same set-up (an unassembled copy of
a weapon's blade and grip, a free weapon slot):
  B  the effects, run as a menu action's run does (RPC lua eval {acting}), no menu open;
  A  the original screens by pad: Setup > Assemble, Items > Equip, Setup > Combine (MENUC).
The same steps in both, the bag (vs_main_inventory, its lists) and Ashley's record compared after each (ui_workshop_smoke's
diff and MASKS):
  assemble_parity         the copy of the blade and grip with a gem (name left blank)
  equip_weapon_parity     that weapon equipped (Items > Equip)
  combine_parity_armour   two unworn armour pieces
  combine_parity_blades   the blades of two weapons (both taken apart)
  fetch_then_combine      a loose blade sent to the container and fetched (rood.game.storage lists it while stored), then
                          combined with the worn weapon's blade: ok, the next effect busy while the models reload, then
                          Ashley's weapon unequipped exactly as the original leaves it (A starts from the bag B's fetch
                          left; the fetch itself is checked below)
  combine_parity_shields  the worn shield and a loose one (unequipped, models reloaded)
Fetch parity (container.fetch against the original Container screen, MENUD by pad, ui_container_smoke's Session): a card
whose container holds a weapon (blade, grip, two gems) and a loose blade. A removes the weapon, then the blade (Remove, End,
Yes); B fetches the weapon, then the blade. Compared: the bag and its lists, vs_main_settings.containerEmpty (saved: set
when the container is empty, so after the last item), and the container's counts per category (A: MENUD's working container). The weapon alone leaves the container not empty; the blade after it empties it.
Also B's refusals: not in a workshop, the same record twice, a missing record, an assembled blade, no container, workshop 4's
materials, a run outside an action.

craft_screens: the rood.crafting screens (pc/plugins/rood.crafting/main.lua, screens.lua), in the classic look (ui_menus off) and
the modern one, the plugin enabled, a route's blade copy stored in the container; three sessions (classic at 16:9, which holds
4:3's pixels too, and modern at 4:3 and at 16:9), each Make, Any weapon, Confirm with After and the route in one. Its own suite
(run.py crafting_screens_smoke; the default run does not include it): `--only craft_screens`; --shots DIR keeps the pictures
(all four look and size pairs: Make, the modern sort card and Details, Any weapon (its picker, modern), Confirm with After, the
finished route):
  cursor_on_row           classic: the hand is 8 game pixels above the focused row's text, as the game's own lists place it
  make_lists_rows         the names of the first rows (the planner's, by steps) are in the panel's commands (classic: panel_last,
                          modern: the modern pass's last frame)
  classic_is_menu_pieces  classic: the panel's commands are the menus' rows (d.menu_item), the hand and the information box's words;
                          no text box window, no loose text, no gauges or numbers of its own (the DP / PP gauges, the class /
                          affinity / type page and the ORG / EQP numbers are the game's, set from the focused result's record);
                          no packet in the text boxes' CLUT (0x373e), the text in the menu font's (0x37b8); the modern pass empty
  game_panels             classic: the item category strip with the section's icon lit (orange), the class / affinity / type
                          page's title (yellow) and the ORG / EQP panel are on the screen (pixels of the picture)
  sort_is_the_games       classic: Select opens the game's sort list (its menu rows are on the screen, its criteria), Cross
                          leaves it and the screen stays on Make; By name (the list's row after its criteria) puts the rows in
                          name order; the screen's own row (last) puts them back in the steps order
  modern_rows             modern: an icon command per drawn row (a blade's on Blades), the first rows' names in the name style
  modern_layout           modern: the first row's name starts inside the frame's margin (the theme's margin_x times the frame's
                          unit) and no command of the page runs past the right one
  modern_theme            modern, 4:3: launched with ROOD_UI_THEME a copy of theme.json with `bone` changed: the focused row's
                          name has that colour (the colours are read, not copied)
  modern_sections         modern: R2 lights Shields, Armor, Any weapon, L2 Blades again, all four names are drawn
  modern_empty_section    modern: with the planner's Shields left out after Done and Continue, the Shields section says so and Select,
                          Circle and Square change nothing there; L2 leaves it
  strip_counts_after_done modern: the strip shows no kind's count on the Done page (the plan is stale), and after Continue its counts
                          are a fresh plan's
  modern_sort             modern: Select draws the sort card (Steps, the game's first criterion, Category; Up wraps to Name), Circle
                          puts the rows in name order; Select, Down (wraps to Steps), Circle puts the steps order back; a game criterion
                          reorders the rows (the fixture's steps and name orders coincide, so the criterion proves a sort does something)
  modern_details          modern: Square draws the first two class labels (the game's), a second Square removes them
  requires_icons          each Requires row's icon is its own part's (a bag part too: its record's category)
  unavailable_dim         the unavailable Reassemble row is marked unselectable (the game's dim words), colour 0
  soft_reset_closes_screen / soft_reset_no_draws
                          a soft reset to the title closes the screen (the fixture's close ran); the crafting screen draws no
                          rows or information at the title, and workshop_screen.open() is false
  edges_hold              classic: the title bar holds the left edge and the list's rows run to the right edge, at 4:3 and at 16:9
  one_press_route         Make, the two-step route's row (Right opens a row's other routes), Circle (Confirm: Requires,
                          (Storage)), Circle (craft): the bag, its lists and Ashley's record equal the runner's own run of
                          that route (route_parity_two_step), which equals the original screens by hand (routes above)

plan_unit: the rood.crafting planner's Lua tests (pc/plugins/rood.crafting/tests/plan_test.lua), plugin enabled
(--only plan_unit runs just these).

The route runner (pc/plugins/rood.crafting/run.lua; plan_unit also runs its Lua tests, run_test.lua), on the live game: a route
planned from the card, run one effect a tick by the plugin's runner (copies of a weapon's blade and grip stored in the
container), then the same by hand in the original screens (the fetch as the runner's left it, Combine, Assemble and Equip by
pad), the bag, its lists and Ashley's record equal under MASKS (--only routes):
  route_parity_two_step    two combines, one input from the container (After: leave loose)
  route_through_equipped   a route through the worn weapon and an assembled one, After: Reassemble: the new blade assembled
                           with the old grip and gem, and equipped; the runner waited out the model reloads
  route_twin_blades        two stored copies of one blade, both used
  route_fetch_into_freed_slot  a combine, then a fetch that lands in the slot the combine freed (checked independently as
                           the first empty slot of the bag before it)
  route_stored_weapon      a whole stored weapon (a gem set in it) fetched for its blade, After: Reassemble puts its grip
                           and gem back (the fetch against MENUD's take-out is the fetch parity above)

The menu.workshop_screen hook (pc/src/ui/workshop_screen.c, MENUC state 12, ui_workshop.cpp's PLUGIN mode; the fixture
pc/tests/lua/plugins/test.workshop_screen), in the classic look (ui_menus off) and the modern one, from one workshop:
  screen_opens_on_combine   Setup > Combine (modern: the Workshop's Combine command) opens the fixture: its label is in RPC hud
                            {stats} (panel_last / last), MENUC's rows are cleared (modern: the sub-tab is in its plugin mode)
  screen_gets_buttons       Cross twice reaches the fixture's counter as 2, and the game's menu does not move
  screen_frame              modern: the hand-off's frame (unit > 0, w 960 or 1280, 0 < top < h)
  screen_prompts            modern: the plugin's two footer prompts are counted; prompts_cleared_on_close: none after a back and reopen
  sort_criteria             modern: the blade sort list's 24 criteria, the first named
  screen_back               Circle: back on the Setup list with the cursor on Combine (modern: the commands, Combine)
  screen_classic            Square: the original Combine top menu (its three category rows)
  plugin_off_is_original    the fixture off (not enabled yet, and turned off again), Combine's menu items equal a run with no
                            plugins at all (modern: the sub-tab's state, which is the original flow's)
  close_mid_route_stops     a two-step route of effects one step a tick; the menu closed after the first step calls the
                            fixture's close, no effect runs after it, and the bag equals the original's after that one step"""
import argparse
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from ui_workshop_smoke import (Bag, BLADE, BLADES, GRIP, GRIPS, SUB, Session, TOP, WORKSHOP, WORKSHOP_4,  # noqa: E402
                               describe, diff)
from ui_equip_smoke import list_row  # noqa: E402
import card_fixtures as cf  # noqa: E402
import save_fixtures as sf  # noqa: E402
import ui_container_smoke as uc  # noqa: E402

GEM = 1  # the gem record the assemble uses (ui_workshop_smoke's: prepare() sets three)


def effect(g, verb, name, args):
    """rood.game.effect.check / run (as a menu action's run: acting) -> (ok, code)."""
    r = g.call("lua", action="eval", acting=True,
               code=f'local ok, code = rood.game.effect.{verb}("{name}", {{{args}}}); return ok, code')
    if not r.get("ok"):
        raise RuntimeError(f"effect {name}: {r.get('error')}")
    return tuple(r["results"])


def settle(s, limit=400):
    """Until the models reload is over: an effect no longer says busy."""
    for _ in range(limit // 10):
        if effect(s.g, "check", "container.fetch", "category = 1, index = 9999")[1] != "busy":
            return True
        s.g.run(10)
    return False


def o_equip(s, record):
    """Items > Equip > the weapon row > `record` (MENU3 16C.c, as ui_equip_smoke), then Triangle out."""
    s.press("triangle", settle=10)
    s.wait_ready(want=2)
    s.nav(range(2, 10), 3, "Items")
    s.press("circle", settle=10)
    s.wait(lambda: s.menu() != 0, 200, "MENU3 starts")
    s.wait_ready(want=20)
    s.nav([20, 21], 20, "Equip")
    s.press("circle", settle=10)
    s.wait_ready(want=17)
    s.nav(range(10, 18), 10, "the weapon row")
    s.press("circle", settle=10)
    s.wait_ready(want=20)
    row = list_row(s.inv(), s.idx(), 0, record)
    s.nav(range(20, 26), 20 + row, "the weapon")
    s.press("circle", settle=10)
    s.wait_ready(want=17, limit=800)
    s.o_close()


def records(bag):
    """The card's records this test works on (0-based), None when it lacks them."""
    weapons = bag.listed(0)
    eq = [w for w in weapons if bag.weapon(w)["equipped"]]
    free = [w for w in weapons if not bag.weapon(w)["equipped"]]
    shields = [x for x in range(8) if bag.shield(x)["id"]]
    eq_shield = [x for x in shields if bag.shield(x)["equipped"]]
    free_shield = [x for x in shields if not bag.shield(x)["equipped"]]
    unworn = [a for a in range(16) if bag.armor(a)["id"] and not bag.armor(a)["limb"] and bag.armor(a)["category"] != 7]
    spare = [i for i in range(8) if not bag.weapon(i)["blade"]]
    blades = [i for i in range(16) if not bag.blade(i)["id"]]
    grips = [i for i in range(16) if not bag.grip(i)["id"]]
    if len(eq) != 1 or len(free) < 2 or not eq_shield or not free_shield or len(unworn) < 2 or not spare or not blades \
            or not grips:
        return None
    src = free[0]
    return {"armor": (unworn[0], unworn[1]),
            "blades": (bag.weapon(free[0])["blade"] - 1, bag.weapon(free[1])["blade"] - 1),
            "shields": (eq_shield[0], free_shield[0]), "weapon": spare[0], "new_blade": blades[0], "new_grip": grips[0],
            "src_blade": bag.weapon(src)["blade"] - 1, "src_grip": bag.weapon(src)["grip"] - 1}


def clone_pieces(s, rec):
    """An unassembled copy of a weapon's blade and grip in free slots and in their lists (the same in both processes)."""
    g, bag = s.g, s.bag()
    blade = bytearray(bag.inv[BLADES + rec["src_blade"] * BLADE:BLADES + (rec["src_blade"] + 1) * BLADE])
    blade[42], blade[43] = 0, rec["new_blade"] + 1
    grip = bytearray(bag.inv[GRIPS + rec["src_grip"] * GRIP:GRIPS + (rec["src_grip"] + 1) * GRIP])
    grip[12:14] = bytes(2)
    grip[14:16] = (rec["new_grip"] + 1).to_bytes(2, "little")
    g.store_data(f"vs_main_inventory.blades[{rec['new_blade']}]", bytes(blade))
    g.store_data(f"vs_main_inventory.grips[{rec['new_grip']}]", bytes(grip))
    idx = bytearray(s.idx())
    idx[8 + idx[8:24].index(0)] = rec["new_blade"] + 1
    idx[24 + idx[24:40].index(0)] = rec["new_grip"] + 1
    g.store_data("vs_main_inventoryIndices", bytes(idx))
    g.run(2)


STEPS = ["assemble_parity", "equip_weapon_parity", "combine_parity_armour", "combine_parity_blades", "fetch_then_combine",
         "combine_parity_shields"]


def process_b(card, out, env, check):
    """The effects. Returns (the dumps after each step, the records, the bag after the fetch, the fetched record) or None."""
    b = Session("effects", out, card, env, False)
    dumps = []
    try:
        g = b.g
        g.call("ui_menu", modern=False)
        b.prepare()
        rec = records(b.bag())
        if rec is None:
            return None
        clone_pieces(b, rec)
        a0, a1 = rec["armor"]
        check(effect(g, "check", "workshop.combine", f"category = 4, a = {a0}, b = {a1}") == (False, "not_workshop"),
              "refusal: not in a workshop (the save room) is not_workshop")
        b.warp(*WORKSHOP)
        # the original screens' own opening (MAINMENU's initInventory: the lists rebuilt, the battle record copied over the
        # bag's) happens once in this process, as it does before each step in the other
        b.o_setup()
        b.o_close()
        start = b.dump()
        check(effect(g, "check", "workshop.combine", f"category = 4, a = {a0}, b = {a0}")[1] == "no_item",
              "refusal: the same record twice is no_item")
        check(effect(g, "check", "workshop.combine", "category = 1, a = 15, b = 14")[1] == "no_item",
              "refusal: records that are not there are no_item")
        check(effect(g, "check", "workshop.combine", f"category = 4, a = {a0}, b = {a1}") == (True, "ok"),
              "check: two unworn armour pieces are ok")
        check(effect(g, "check", "workshop.assemble", f"blade = {rec['src_blade']}, grip = {rec['new_grip']}, gems = 0")
              == (False, "assembled"), "refusal: an assembled blade is assembled")
        check(effect(g, "check", "equip.weapon", "record = 7") == (False, "no_item"),
              "refusal: an empty weapon slot is no_item")
        check(not diff(start, b.dump()), "check: nothing changed")
        r = g.call("lua", action="eval", code='rood.game.effect.run("workshop.combine", {category = 4, a = 0, b = 1})')
        check(not r.get("ok"), "run outside an action raises")

        # 1. assemble the copies with a gem
        args = f"blade = {rec['new_blade']}, grip = {rec['new_grip']}, gems = {GEM + 1}"
        check(effect(g, "check", "workshop.assemble", args) == (True, "ok"), "assemble: check ok")
        r = effect(g, "run", "workshop.assemble", args)
        check(r == (True, "ok"), f"assemble: {r}")
        check(b.bag().blade(rec["new_blade"])["asm"] == rec["weapon"] + 1, "assemble: the weapon is in the first free slot")
        dumps.append(b.dump())
        # 2. equip it
        w = rec["weapon"]
        r = effect(g, "run", "equip.weapon", f"record = {w}")
        check(r == (True, "ok"), f"equip.weapon: {r}")
        again = effect(g, "check", "equip.weapon", f"record = {w}")
        check(again == (False, "busy"), f"equip.weapon: busy while the models reload ({again})")
        check(settle(b), "equip.weapon: the reload settles")
        bag = b.bag()
        check([x for x in bag.listed(0) if bag.weapon(x)["equipped"]] == [w], "equip.weapon: only the new weapon is worn")
        rec["worn"] = rec["new_blade"]
        dumps.append(b.dump())
        # 3. armour
        r = effect(g, "run", "workshop.combine", f"category = 4, a = {a0}, b = {a1}")
        check(r == (True, "ok"), f"combine armour: {r}")
        dumps.append(b.dump())
        # 4. blades
        x, y = rec["blades"]
        r = effect(g, "run", "workshop.combine", f"category = 1, a = {x}, b = {y}")
        check(r == (True, "ok"), f"combine blades: {r}")
        settle(b)
        dumps.append(b.dump())
        # 5. a loose blade stored, fetched, combined with the worn weapon's blade
        counts = g.call("resident")["counts"]
        sent = g.call("resident", send_category=1, send_slot=x)["sent"]
        after = g.call("resident")["counts"]
        check(sent == 0 and after[1] == counts[1] + 1, f"fetch: the blade stored ({sent}, {counts[1]} -> {after[1]})")
        r = g.call("lua", action="eval", code=(
            "local out = {}; for i, p in ipairs(rood.game.storage()) do out[#out + 1] = p.category .. ',' .. "
            "(p.weapon or 0) end; return table.concat(out, ';')"))["results"][0]
        check(r.split(";")[-1] == "1,0", f"fetch: rood.game.storage lists the stored blade, loose ({r})")
        index = after[1] - 1
        r = effect(g, "check", "container.fetch", f"category = 1, index = {index}")
        check(r == (True, "ok"), f"fetch: check ok {r}")
        before = set(b.bag().listed(1))
        r = effect(g, "run", "container.fetch", f"category = 1, index = {index}")
        check(r == (True, "ok"), f"fetch: run {r}")
        gained = [i for i in b.bag().listed(1) if i not in before]
        check(g.call("resident")["counts"][1] == counts[1] and len(gained) == 1, f"fetch: back in the bag ({gained})")
        fetched = gained[0] if gained else x
        fetched_bag = (b.inv(), b.idx())
        r = effect(g, "check", "container.fetch", f"category = 1, index = {index}")
        check(r[1] == "no_item", f"fetch: nothing left to fetch {r}")
        r = effect(g, "run", "workshop.combine", f"category = 1, a = {fetched}, b = {rec['worn']}")
        check(r == (True, "ok"), f"combine_equipped_waits_busy: the worn weapon's blade combined {r}")
        again = effect(g, "check", "workshop.combine", f"category = 4, a = {a0}, b = {a1}")
        check(again == (False, "busy"), f"combine_equipped_waits_busy: the next effect is busy {again}")
        run_again = effect(g, "run", "container.fetch", "category = 1, index = 0")
        check(run_again == (False, "busy"), f"combine_equipped_waits_busy: a run is refused too {run_again}")
        check(settle(b), "combine_equipped_waits_busy: the reload settles")
        dumps.append(b.dump())
        # 6. shields
        s0, s1 = rec["shields"]
        r = effect(g, "run", "workshop.combine", f"category = 3, a = {s0}, b = {s1}")
        check(r == (True, "ok"), f"combine shields: {r}")
        settle(b)
        dumps.append(b.dump())

        # no container
        g.call("resident", invalidate=True)
        g.run(2)
        r = effect(g, "check", "container.fetch", "category = 1, index = 0")
        check(r == (False, "no_store"), f"fetch: no container is no_store {r}")
        # a workshop of silver and damascus only
        b.warp(*WORKSHOP_4)
        seen = set()
        bag = b.bag()
        for c, items in ((1, bag.listed(1)), (4, [a for a in bag.listed(4) if bag.armor(a)["category"] != 7])):
            for p in items:
                for q in items:
                    if p != q:
                        seen.add(effect(g, "check", "workshop.combine", f"category = {c}, a = {p}, b = {q}")[1])
        check("material" in seen and seen <= {"ok", "material", "no_combine"},
              f"refusal: workshop 4 refuses the bronze records with material ({seen})")
    finally:
        b.close()
    return dumps, rec, fetched_bag, fetched


def process_a(card, out, env, rec, fetched_bag, fetched):
    """The original screens: the same steps by pad. Returns the dumps."""
    a = Session("original", out, card, env, False)
    got = []
    try:
        g = a.g
        g.call("ui_menu", modern=False)
        a.prepare()
        clone_pieces(a, rec)
        a.warp(*WORKSHOP)
        a.o_assemble(rec["new_blade"], rec["new_grip"], GEM)
        got.append(a.dump())
        o_equip(a, rec["weapon"])
        got.append(a.dump())
        a0, a1 = rec["armor"]
        a.o_combine(4, a0, a1)
        got.append(a.dump())
        x, y = rec["blades"]
        a.o_combine(1, x, y)
        got.append(a.dump())
        # the bag as B's fetch left it, then the combine
        g.store_data("vs_main_inventory", fetched_bag[0])
        g.store_data("vs_main_inventoryIndices", fetched_bag[1])
        g.run(2)
        a.o_combine(1, fetched, rec["worn"])
        got.append(a.dump())
        s0, s1 = rec["shields"]
        a.o_combine(3, s0, s1)
        got.append(a.dump())
    finally:
        a.close()
    return got


# ---- the fetch against the Container screen ----
def container_saves(out, base):
    """Saves (from `base`'s first save) whose container holds one weapon (blade, grip, two gems) and a loose blade."""
    save = sf.read(base)
    entries, _ = sf.container_entries(save)
    entries.update(shields=[], armor=[], misc=[], gems=entries["gems"][:2])
    loose = dict(entries["blades"][0], assembledWeaponIndex=0, index=2)
    entries["blades"].append(loose)
    sf.set_container(save, entries)
    return sf.write(out / "container-fixture", save)


def fetch_a(card, out):
    """MENUD by pad: the weapon removed, then the loose blade; End, Yes. (bag, indices, containerEmpty, the container's counts)."""
    s = uc.Session("fetch-original", out, card, "A")
    try:
        s.open()
        s.answer(True)
        s.to_top()
        s.press("circle")  # Remove
        for tab in (0, 1):  # weapons, then blades
            for _ in range(8):
                if ((s.g.data("vs_menu_frameworkMenuMemory", 1, offset=0xA0)[0] - 1) & 7) == tab:
                    break
                s.press("r1")
            for button in ("circle", "circle", "circle"):  # pick, actions, Remove
                s.press(button)
        s.settle()
        fields = {"weapons": "weapon_index", "blades": "blade_index", "grips": "grip_index", "shields": "shield_index",
                  "armor": "armor_index", "gems": "gem_index", "misc": "misc_index"}
        counts = [len(s.source(kind, fields[kind], "<h" if kind == "gems" else "<H" if kind == "grips" else "<B"))
                  for kind in cf.INDEX_ORDER]
        s.press("cross")  # End: the commit asked
        s.press("circle")  # Yes
        s.top_to(2)
        d = s.exit_s1("circle")[0]
        return d["inventory"], d["indices"], d["containerEmpty"][0], counts
    finally:
        s.close()


def fetch_b(card, out, env, check):
    b = Session("fetch-effects", out, card, env, False)
    try:
        g = b.g
        g.call("ui_menu", modern=False)
        b.o_setup()  # (the original's own opening, as in the other process: MAINMENU rebuilds the lists)
        b.o_close()
        counts = g.call("resident")["counts"]
        check(counts[0] == 1 and counts[1] == 2, f"fetch parity: the saves' container holds the weapon and two blades ({counts})")
        r = effect(g, "check", "container.fetch", "category = 1, index = 1")
        check(r == (True, "ok"), f"fetch parity: the loose blade can be fetched ({r})")
        r = effect(g, "check", "container.fetch", "category = 1, index = 0")
        check(r == (False, "assembled"), f"fetch parity: the stored weapon's blade is not fetched alone ({r})")
        r = effect(g, "run", "container.fetch", "category = 0, index = 0")
        check(r == (True, "ok"), f"fetch parity: the weapon fetched {r}")
        counts = g.call("resident")["counts"]
        empty = g.data("vs_main_settings", 1)[0] & 0x10
        check(counts[0] == 0 and counts[1] == 1 and not empty,
              f"fetch parity: the weapon's blade went with it, the container is not empty ({counts}, {empty})")
        r = effect(g, "run", "container.fetch", "category = 1, index = 0")
        check(r == (True, "ok"), f"fetch parity: the loose blade fetched {r}")
        return b.inv(), b.idx(), g.data("vs_main_settings", 1)[0] & 0x10, g.call("resident")["counts"]
    finally:
        b.close()


# ---- the menu.workshop_screen hook ----
SCREEN = "test.workshop_screen"
FIXTURE = ROOT / "pc/tests/lua/plugins" / SCREEN
LABEL = "WORKSHOP SCREEN FIXTURE"


def fixture(g, code):
    """`code` in the fixture's Lua state (its globals: opened, closed, cross, shown, done, ran, ...)."""
    r = g.call("lua", action="eval", plugin=SCREEN, code=code)
    if not r.get("ok"):
        raise RuntimeError(f"fixture {code}: {r.get('error')}")
    return r["results"][0] if r.get("results") else None


def fixture_state(g):
    text = fixture(g, "opened .. ',' .. closed .. ',' .. cross .. ',' .. tostring(shown) .. ',' .. done .. ',' .. ran "
                      ".. ',' .. (looks[#looks] or '') .. ',' .. ticks")
    opened, closed, cross, shown, done, ran, look, ticks = text.split(",")
    return {"opened": int(opened), "closed": int(closed), "cross": int(cross), "shown": shown == "true",
            "done": int(done), "ran": int(ran), "look": look, "ticks": int(ticks)}


def enable(g, enabled):
    r = g.call("lua", action="enable", plugin=SCREEN, enabled=enabled)
    state = [p["state"] for p in r.get("plugins", []) if p["id"] == SCREEN]
    return bool(state) and state[0] == ("loaded" if enabled else "off"), state


def label_drawn(g, look):
    """The fixture's label in the last frame's panel commands (classic: the game's frame, modern: the modern pass)."""
    g.run(10)
    g.wait_presents(4)
    stats = g.call("hud", action="stats")
    if look == "classic":
        return LABEL in json.dumps([c.get("text") for c in stats["panel_last"]])
    return LABEL in json.dumps(stats["last"])


def shown_rows(s):
    """The menu items on the screen: in use and not slid off its right edge."""
    if not s.g.value("vs_battle_menuItems"):
        return set()
    rows = s.g.table("vs_battle_menuItems[0]", 40, "state", "x")
    return {i for i, row in enumerate(rows) if row["state"] and row["x"] < 320}


def setup_list(s):
    """MENUC's Setup list is up again (its six rows on the screen, at rest; rows slid off the edge also count as present)."""
    s.wait(lambda: set(range(TOP, TOP + 6)) <= shown_rows(s), 600, "the Setup list is back")
    s.wait_ready(want=TOP + 5)


def screen_env(env, out, plugins):
    """The sessions' environment: the plugins folder and its settings are the test's own (nothing of pc/user)."""
    out.mkdir(parents=True, exist_ok=True)
    mine = out / "plugins"
    shutil.rmtree(mine, ignore_errors=True)
    shutil.rmtree(out / "plugin_data", ignore_errors=True)
    (out / "settings.cfg").unlink(missing_ok=True)
    mine.mkdir()
    if plugins:
        shutil.copytree(FIXTURE, mine / SCREEN)
    return dict(env, ROOD_PLUGINS=str(mine), ROOD_PLUGIN_DATA=str(out / "plugin_data"),
                ROOD_SETTINGS=str(out / "settings.cfg"), ROOD_PLUGINS_SHIPPED=str(out / "no-shipped"))


def titled_items(s):
    """The menu items with their place and the first bytes of their text: the titles (SETUP, COMBINE) are part of what the
    original Setup > Combine shows, and menu_items() alone does not see them."""
    g = s.g
    rows = g.table("vs_battle_menuItems[0]", 40, "state", "selected", "x", "y", "targetPosition0")
    out = {}
    for i, row in enumerate(rows):
        if row["state"]:
            text = tuple(g.value(f"vs_battle_menuItems[{i}].text[{k}]") for k in range(8))
            # (item 31 is no title; its slide target differs by path and is not drawn)
            out[i] = (row["state"], row["selected"], 0 if i == 31 else row["targetPosition0"], row["y"], text)
    return out


def original_screens(card, out, env, rec):
    """No plugins: Combine's menu items and the bag after the original's armour combine (one step of the route)."""
    s = Session("screen-original", out, card, screen_env(env, out / "screen-original", False), False)
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        s.prepare()
        s.warp(*WORKSHOP)
        s.o_setup()
        s.o_command(5)
        s.wait_ready(want=SUB + 2, limit=900)
        classic_items = titled_items(s)
        s.press("cross", settle=10)
        s.wait_ready(want=TOP + 5)
        s.o_close()
        a0, a1 = rec["armor"]
        s.o_combine(4, a0, a1)
        classic_dump = s.dump()
    finally:
        s.close()
    s = Session("screen-original-modern", out, card, screen_env(env, out / "screen-original-modern", False), False)
    try:
        g = s.g
        g.call("ui_menu", modern=True)
        s.prepare()
        s.warp(*WORKSHOP)
        s.s_open()
        s.s_command(5)
        modern_ws = s.ws()
    finally:
        s.close()
    return classic_items, classic_dump, modern_ws


def soft_reset(s, at_title=None):
    """The game's soft reset (Start + Select + L1 + R1 + L2 + R2, by the default keys), then Continue the card's first save
    (as fast_travel_smoke does): the field again."""
    g = s.g
    log = pathlib.Path(g.log)
    titles = log.read_text(errors="replace").count("TITLE MENU READY")
    chord = ["1", "2", "q", "w", "tab"]  # L2, R2, L1, R1, Select
    for k in chord:
        g.call("system", key=k, down=True)
    g.run(6)
    g.call("system", key="return", down=True)
    g.run(6)
    for k in chord + ["return"]:
        g.call("system", key=k, down=False)
    for _ in range(60):
        if log.read_text(errors="replace").count("TITLE MENU READY") > titles:
            break
        g.run(30)
    else:
        raise TimeoutError("the soft reset did not reach the title menu")
    g.run(60)
    if at_title:
        at_title()
    g.press("start", vsyncs=4, settle=90)
    for _ in range(2):
        g.press("circle", vsyncs=3, settle=90)
    s.wait(lambda: s.menu() == 0x3F and g.value("vs_battle_execMode") == 1, 2400, "Continue: in the field again", step=8)
    g.run(30)


def screen_session(look, card, out, env, rec, original, check):
    """The fixture's checks in one look. original: original_screens()'s."""
    classic_items, classic_dump, modern_ws = original
    modern = look == "modern"
    s = Session(f"screen-{look}", out, card, screen_env(env, out / f"screen-{look}", True), False)
    try:
        g = s.g
        g.call("ui_menu", modern=modern)
        s.prepare()
        s.warp(*WORKSHOP)
        a0, a1 = rec["armor"]
        x, y = rec["blades"]

        def to_combine():
            """From closed (or the commands) to the Combine command's circle."""
            if modern:
                s.s_open()
                s.s_command(5)
            else:
                s.o_setup()
                s.o_command(5)

        def combine_items():
            if modern:
                return s.ws()
            s.wait_ready(want=SUB + 2, limit=900)
            return titled_items(s)

        def close():
            s.s_close() if modern else s.o_close()

        def opened(n):
            s.wait(lambda: fixture_state(g)["opened"] == n, 300, f"the screen opens ({n})")
            s.g.run(10)

        def mode():
            return s.ws().get("mode")

        # off: the original's (the fixture loads on by default, as lua_smoke wants every fixture loaded: turned off here)
        ok, state = enable(g, False)
        check(ok, f"the fixture is turned off ({state})")
        to_combine()
        before = combine_items()
        check(before == (modern_ws if modern else classic_items),
              f"plugin_off_is_original ({look}): the fixture off, Combine's items are a no-plugin run's")
        if modern:
            s.press("cross", settle=6)
        else:
            s.press("cross", settle=10)
            setup_list(s)
        close()
        ok, state = enable(g, True)
        check(ok, f"the fixture is enabled ({state})")

        # screen_opens_on_combine
        to_combine()
        opened(1)
        if modern:
            check(mode() == "plugin", f"screen_opens_on_combine ({look}): the Workshop is in its plugin mode ({mode()})")
        else:
            s.wait(lambda: not shown_rows(s), 300, "the rows are cleared", quiet=True)
            items = shown_rows(s)
            check(not items,
                  f"screen_opens_on_combine ({look}): MENUC's rows are cleared, the titles too (the screen draws its own: {sorted(items)})")
        check(label_drawn(g, look), f"screen_opens_on_combine ({look}): the fixture's label is drawn")
        st = fixture_state(g)
        check(st["look"] == look and st["opened"] == 1 and st["shown"], f"screen_opens_on_combine ({look}): open({st['look']})")

        # screen_theme_primitives (modern: the theme, its fonts, d.circle and d.item_icon)
        if modern:
            fixture(g, "probe = true")
            g.run(4)
            g.wait_presents(2)
            last = g.call("hud", action="stats")["last"]
            circles = [c for c in last if c.get("type") == "circle"]
            icons = [c for c in last if c.get("type") == "icon"]
            check(len(circles) == 1 and len(icons) == 1 and icons[0].get("kind") == "armor" and icons[0].get("sub") == "Helm",
                  f"screen_theme_primitives: one circle and one armor icon in the modern pass ({circles}, {icons})")
            check(any(c.get("type") == "text" and c.get("font") == "theme_label" for c in last),
                  "screen_theme_primitives: a fit in a theme_label style is drawn")
            got = fixture(g, "string.format('%06x', theme.colors.ash) .. ',' .. string.format('%06x', theme.colors.rule) "
                             ".. ',' .. theme.sizes.row_height .. ',' .. theme.fonts.label .. ',' .. theme.alpha.panel")
            ash, rule, row_h, font, _ = got.split(",")
            shown_theme = s.ui().get("theme") or {}
            check(ash == shown_theme.get("ash", "?")[1:7] and rule == shown_theme.get("rule", "?")[1:7],
                  f"screen_theme_primitives: the theme's ash and rule are the menus' ({ash}, {rule} vs {shown_theme})")
            check(float(row_h) > 0 and font == "theme_label",
                  f"screen_theme_primitives: row_height {row_h}, fonts.label {font}")
            fixture(g, "probe = false")

        # screen_frame / screen_prompts / sort_criteria / the pad's other buttons (modern: the hand-off's frame, footer prompts,
        # the game's criteria; every button but Triangle reaches the plugin)
        if modern:
            g.run(4)
            g.wait_presents(2)
            fr = fixture(g, "(function() local f = rood.game.workshop_screen.frame() if not f then return 'nil' end "
                            "return f.unit .. ',' .. f.w .. ',' .. f.h .. ',' .. f.top .. ',' .. f.prompts end)()")
            check(fr != "nil", f"screen_frame (modern): the hand-off has a frame ({fr})")
            if fr != "nil":
                unit, w, h, top, nprompts = (float(v) for v in fr.split(","))
                check(unit > 0 and w in (960, 1280) and 0 < top < h and nprompts == 0,
                      f"screen_frame (modern): unit {unit}, w {w} (960 or 1280), 0 < top {top} < h {h}, no prompts yet ({nprompts})")
            fixture(g, "prompt_now = true")
            g.run(4)
            g.wait_presents(2)
            got = fixture(g, "rood.game.workshop_screen.frame().prompts")
            check(got == 2, f"screen_prompts (modern): the two plugin prompts reach the footer ({got})")
            # a click on a prompt is its button's press, once; of two buttons the icon clicked, the text the second
            edges = ("(function() local n = 0 for _, v in pairs(presses) do n = n + v end "
                     "return (presses.l2 or 0) .. ',' .. (presses.r2 or 0) .. ',' .. n end)()")
            hints = {(h[0], h[1]): h[2:] for h in s.ui()["layout"]["hints"]}
            check((0, 1) in hints and (5, -1) in hints, f"prompt_clicks (modern): the footer has both prompts ({hints})")
            x0, split, x1, hy = hints[(0, 1)]
            for where, x, want in (("the L2 icon", x0 + 2, "1,0,1"), ("the R2 icon", split + 4, "1,1,2"), ("the text", x1 - 4, "1,2,3")):
                g.call("ui_menu", pointer={"x": x, "y": hy, "click": True})
                g.run(4)
                g.wait_presents(2)
                g.run(4)
                got = fixture(g, edges)
                check(got == want and mode() == "plugin", f"prompt_clicks (modern): {where}: l2, r2, all edges {got}, want {want}")
            # the Items strip's L2 / R2 icons are gone while the pair is the plugin's: a click there presses nothing
            f = s.ui()["layout"]
            edge = f["w"] - float(fixture(g, "theme.sizes.margin_x"))
            for x in (edge - 8, edge - 34):
                g.call("ui_menu", pointer={"x": x, "y": top - 31, "click": True})
                g.run(4)
                g.wait_presents(2)
                g.run(4)
            got = fixture(g, edges)
            check(got == "1,2,3" and mode() == "plugin" and s.ui().get("items", {}).get("category") == "workshop",
                  f"strip_icons_off (modern): no press, no category change ({got}, {mode()})")
            g.call("ui_menu", pointer={"x": -1, "y": -1})
            fixture(g, "presses = {}")
            fixture(g, "many_now = true")  # five three-element prompts and three crumb parts: the Lua stack stays bounded
            g.run(4)
            g.wait_presents(2)
            got = fixture(g, "tostring(many) .. ',' .. rood.game.workshop_screen.frame().prompts")
            check(got == "true,5", f"screen_prompts (modern): five three-element prompts and three crumb parts are taken ({got})")
            fixture(g, "criteria_now = true")
            g.run(4)
            got = fixture(g, "criteria and (criteria[1] .. '|' .. criteria[2]) or 'none'")
            check(got != "none" and int(got.split("|")[0]) == BLADE_CRITERIA and got.split("|", 1)[1] != "",
                  f"sort_criteria (modern): the blade list has the game's {BLADE_CRITERIA} criteria, the first named ({got})")
            for name in ("l1", "r1", "l2", "r2", "select", "start"):
                s.press(name, settle=4)
            seen = fixture(g, "(presses.l1 or 0) .. ',' .. (presses.r1 or 0) .. ',' .. (presses.l2 or 0) .. ',' .. "
                              "(presses.r2 or 0) .. ',' .. (presses.select or 0) .. ',' .. (presses.start or 0)")
            check(seen == "1,1,1,1,1,1" and mode() == "plugin" and s.ui().get("items", {}).get("category") == "workshop",
                  f"screen_gets_buttons (modern): l1 r1 l2 r2 select start reach the fixture once each ({seen}), the Workshop stays "
                  f"({mode()}, {s.ui().get('items', {}).get('category')})")

        # screen_gets_buttons
        still = None if modern else (shown_rows(s), s.menu() & 0x3F)
        s.press("cross", 2, settle=6)
        st = fixture_state(g)
        moved = mode() != "plugin" if modern else (shown_rows(s), s.menu() & 0x3F) != still
        check(st["cross"] == 2 and not moved,
              f"screen_gets_buttons ({look}): Cross twice is {st['cross']} for the fixture, the menu stays ({mode() if modern else ''})")

        # screen_back
        s.press("circle", settle=10)
        if modern:
            s.wait(lambda: mode() == "rows", 100, "back to the commands")
            check(s.ws().get("row") == 5, f"screen_back ({look}): back on the commands with Combine ({s.ws().get('row')})")
        else:
            setup_list(s)
            check(s.selected(range(TOP, TOP + 6)) == TOP + 5,
                  f"screen_back ({look}): back on the Setup list, the cursor on Combine ({s.selected(range(TOP, TOP + 6))})")
        st = fixture_state(g)
        check(st["closed"] == 1 and not st["shown"], f"screen_back ({look}): the fixture was closed ({st})")

        # screen_classic
        s.press("circle", settle=10)
        opened(2)
        if modern:
            g.run(4)
            g.wait_presents(2)
            got = fixture(g, "(function() local f = rood.game.workshop_screen.frame() return f and f.prompts or -1 end)()")
            check(got == 0, f"prompts_cleared_on_close (modern): a reopen without the call has no prompts ({got})")
        s.press("square", settle=10)
        if modern:
            s.wait(lambda: mode() == "target", 100, "the original Combine")
            lst = s.ws().get("list") or []
            check(s.ws().get("flow") == "combine" and len(lst) == 3,
                  f"screen_classic ({look}): the original Combine's three categories ({s.ws().get('flow')}, {len(lst)})")
            s.press("cross", settle=6)
        else:
            s.wait_ready(want=SUB + 2, limit=900)
            items = titled_items(s)
            check({SUB, SUB + 1, SUB + 2} <= set(items),
                  f"screen_classic ({look}): the original Combine top menu's three rows ({sorted(items)})")
            check(items == original[0],
                  f"screen_classic ({look}): the hand-off's menu items, titles included, equal the original Setup > Combine's "
                  f"(differing: { {k: (items.get(k), original[0].get(k)) for k in set(items) | set(original[0]) if items.get(k) != original[0].get(k)} })")
            s.press("cross", settle=10)
            setup_list(s)
        check(fixture_state(g)["closed"] == 2, f"screen_classic ({look}): the fixture was closed")

        # close_mid_route
        s.press("circle", settle=10)
        opened(3)
        fixture(g, f"route = {{{{'workshop.combine', {{category = 4, a = {a0}, b = {a1}}}}}, "
                   f"{{'workshop.combine', {{category = 1, a = {x}, b = {y}}}}}}}; go = 1")
        s.wait(lambda: fixture_state(g)["done"] == 1, 300, "the first step ran")
        st = fixture_state(g)
        check(st["ran"] == 1, f"close_mid_route_stops ({look}): one step ran ({st})")
        s.g.run(30)
        close()
        st = fixture_state(g)
        check(st["closed"] == 3 and not st["shown"], f"close_mid_route_stops ({look}): close was called by the menu closing ({st})")
        fixture(g, "go = 5")
        s.g.run(60)
        st2 = fixture_state(g)
        check(st2["ran"] == 1 and st2["done"] == 1, f"close_mid_route_stops ({look}): no effect ran after the close ({st2})")
        rest = diff(classic_dump, s.dump())
        check(not rest, f"close_mid_route_stops ({look}): the bag equals the original's after the one step reported done"
              + (f" ({describe(classic_dump, s.dump(), rest)})" if rest else ""))

        # a reload the screen's effect starts is serviced while the screen is open: the next step sees busy clear
        s0, s1 = rec["shields"]
        to_combine()
        opened(4)
        fixture(g, f"route = {{{{'workshop.combine', {{category = 3, a = {s0}, b = {s1}}}}}}}; done = 0; ran = 0; go = 1")
        s.wait(lambda: fixture_state(g)["done"] == 1, 300, "the shields step ran")
        settled = s.wait(lambda: effect(g, "check", "container.fetch", "category = 1, index = 9999")[1] != "busy", 900,
                         "", quiet=True)
        check(settled is not None, f"screen_reload_settles ({look}): the equipped shield's models reload and busy clears "
              "while the screen is open")
        check(fixture_state(g)["shown"], f"screen_reload_settles ({look}): the screen is still open")
        close()

        # one tick a frame: Cross (a back in the modern look) and a route running do not tick twice in one vsync
        to_combine()
        opened(5)
        fixture(g, "route = {{'container.fetch', {category = 1, index = 9999}}}; done = 0; ran = 0; go = 1000")
        g.call("input", buttons=["cross"], vsyncs=3)
        worst = 0
        for _ in range(10):
            before = fixture_state(g)["ticks"]
            g.run(1)
            worst = max(worst, fixture_state(g)["ticks"] - before)
        fixture(g, "go = 0")
        check(worst == 1, f"one_tick_a_frame ({look}): the screen ticks once in each vsync, Cross included ({worst})")
        s.g.run(10)
        close()

        # a reload an effect starts is not dropped by an exit: Triangle on the frame after the step, models and busy settle
        bag = s.bag()
        free = [w for w in bag.listed(0) if not bag.weapon(w)["equipped"]]
        if free:
            to_combine()
            opened(6)
            fixture(g, f"route = {{{{'equip.weapon', {{record = {free[0]}}}}}}}; done = 0; ran = 0; go = 1")
            s.wait(lambda: fixture_state(g)["done"] == 1, 300, "the equip step ran")
            g.press("triangle", vsyncs=2, settle=0)
            close()
            settled = s.wait(lambda: effect(g, "check", "container.fetch", "category = 1, index = 9999")[1] != "busy", 900,
                             "", quiet=True)
            g.run(10)
            slots = g.value("vs_battle_objectDataSlots[0].dataType")
            load = g.value("vs_battle_loadObjectDataState")
            check(settled is not None and slots == 0 and load == 0 and fixture_state(g)["closed"] >= 6,
                  f"close_with_reload_pending ({look}): Triangle on the frame after an equip step, busy clears, the load "
                  f"queue is drained (slot {slots}, state {load})")
            bag = s.bag()
            check([w for w in bag.listed(0) if bag.weapon(w)["equipped"]] == [free[0]],
                  f"close_with_reload_pending ({look}): the new weapon is worn")

        # a screen left open by a path that never closed it ends before the next one opens
        if not modern:
            to_combine()
            opened(7)
            leaked = fixture_state(g)
            at_title = {}
            soft_reset(s, lambda: at_title.update(fixture_state(g)))  # (the menu is gone without MENUC leaving the screen)
            s.warp(*WORKSHOP)
            mid = fixture_state(g)
            check(at_title["closed"] == leaked["closed"] + 1 and not at_title["shown"],
                  f"soft_reset_closes_screen ({look}): the game closed the screen when it went to the title ({leaked} -> {at_title})")
            to_combine()
            s.wait(lambda: fixture_state(g)["opened"] == leaked["opened"] + 1, 300, "the screen opens again")
            now = fixture_state(g)
            check(now["closed"] == leaked["closed"] + 1 and now["opened"] == leaked["opened"] + 1 and now["shown"],
                  f"leaked_open_closes_first ({look}): the leaked screen was closed, then opened anew "
                  f"({leaked} -> {now})")
            close()

        # off again: the original's
        ok, state = enable(g, False)
        check(ok, f"the fixture is disabled again ({state})")
        to_combine()
        if modern:
            ws = s.ws()
            same = ws.get("mode") == "target" and ws.get("flow") == "combine" and len(ws.get("list") or []) == 3
        else:
            s.wait_ready(want=SUB + 2, limit=900)
            same = {SUB, SUB + 1, SUB + 2} <= set(s.menu_items()) and not shown_rows(s) & {1}
        check(same, f"plugin_off_is_original ({look}): the fixture turned off, Combine is the original's again")
        s.press("cross", settle=10)
        close()
    finally:
        s.close()


def screens(cards, card, out, env, rec, check):
    """The menu.workshop_screen hook, each look from a fresh copy of the card."""
    save_copy(cards.card1, card)
    original = original_screens(card, out, env, rec)
    for look in ("classic", "modern"):
        save_copy(cards.card1, card)
        screen_session(look, card, out, env, rec, original, check)


def plan_env(env, out):
    """The shipped plugins, with the test's own settings and plugin data (nothing of pc/user)."""
    shutil.rmtree(out / "plugin_data", ignore_errors=True)
    (out / "settings.cfg").unlink(missing_ok=True)
    return dict(env, ROOD_PLUGIN_DATA=str(out / "plugin_data"), ROOD_SETTINGS=str(out / "settings.cfg"))


def modern_literals(src):
    """The lines of modern.lua with `<number> * u` / `* lay.unit` or a fractional literal (comments left out)."""
    bad = []
    for n, line in enumerate(src.splitlines(), 1):
        code = line.split("--")[0]
        if re.search(r"(?<![\w.])\d+(\.\d+)? \* (u|lay\.unit)\b", code) or re.search(r"\* 0\.\d+", code):
            bad.append(f"{n}: {line.strip()}")
    return bad


def plan_unit(card, out, env, check):
    """The rood.crafting planner's Lua unit tests (pc/plugins/rood.crafting/tests/plan_test.lua), plugin enabled."""
    g = launch_at("save_room", card=card, fast=True, log=out / "plan_unit.log", extra_env=plan_env(env, out))
    try:
        g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
        run = g.lua_test(plugin="rood.crafting")
        check(run["failed"] == 0 and run["passed"] >= 40,
              f"plan_unit: the planner's Lua tests ({run['passed']} passed, {run['failed']} failed"
              f"{'' if not run['failed'] else ': ' + json.dumps(run['results'])})")
    finally:
        g.close()
    # modern.lua holds no size literal: a number times the unit, or a fractional multiplier, belongs in look.lua
    root = pathlib.Path(__file__).resolve().parent.parent
    bad = modern_literals((root / "plugins/rood.crafting/modern.lua").read_text())
    check(not bad, f"plan_unit: modern.lua has no size literal ({bad[:3]})")
    # every code the game's effects give has words in the screens' look (not "Stopped: <code>")
    root = pathlib.Path(__file__).resolve().parent.parent
    src = (root / "src/ui/menu_effects.c").read_text().split("pc_effect_code(int result)")[1].split("\n}")[0]
    codes = set(re.findall(r'return "([a-z_]+)";', src)) - {"ok"}
    look = (root / "plugins/rood.crafting/look.lua").read_text()
    stops = look.split("stops = {")[1].split("\n  },")[0]
    unknown = sorted(c for c in codes if not re.search(rf"\b{c}\s*=", stops))
    check(len(codes) >= 10 and not unknown, f"plan_unit: every effect code has a string in look.stops ({len(codes)} codes; "
          f"missing {unknown})")


def lua(g, code):
    r = g.call("lua", action="eval", plugin="rood.crafting", code=code)
    if not r.get("ok"):
        raise RuntimeError(f"lua {code[:60]}: {r.get('error')}")
    return r["results"][0] if r.get("results") else None


PICK = """
local rows = smoke_job.result
local seen = 0
for _, row in ipairs(rows) do
  local list = { row.best }
  for _, o in ipairs(row.others) do list[#list + 1] = o end
  for _, r in ipairs(list) do
    if r.storage == 1 and #r.steps == 1 then
      local s = r.steps[1]
      local x = s.result -- (its numbers are asked of the game when read: plan.lua's lean items)
      return table.concat({ tostring(s.a.storage or false), s.a.record, tostring(s.b.storage or false), s.b.record,
        x.name, x.material or "", x.dp or 0, x.pp or 0, x.str or 0, x.int or 0, x.agl or 0, x.raw, #rows }, ",")
    end
  end
end
return "none," .. #rows
"""

STAND_IN = """
local partial = 0
for _, r in ipairs(smoke_job.result) do if #r.missing > 0 then partial = partial + 1 end end
return #smoke_job.result .. "," .. partial
"""

REACHABLE = 'plan.start("reachable", plan.live_env())'
ROUTES_TO_DAGGERS = 'plan.start("routes_to", plan.live_env(), { kind = "blade", type = rood.game.item_catalog("names")[14] })'


def plan_job(g, start, read):
    """A planner query run the way the plugin runs it: a job (`start`, a plan.start call) stepped a few slices per call,
    each call well inside a test step's budget however loaded the machine is, then `read` over its answer (smoke_job)."""
    lua(g, f'local plan = require("plan"); smoke_job = {start}; return true')
    for _ in range(20000):
        if lua(g, "for _ = 1, 4 do if smoke_job:step() then return true end end return false"):
            return lua(g, read)
    raise RuntimeError(f"plan job {start} did not finish")


def plan_live(card, out, env, check):
    """The planner on the live game, in a workshop: a route that needs one stored blade is listed with storage 1 and its
    predicted result equals what a fetch and the game's combine make; routes_to lists a partial route (stand-ins from the
    workshop catalog) for a target type with no material."""
    s = Session("plan_live", out, card, plan_env(env, out), False)
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        s.prepare()
        rec = records(s.bag())
        if rec is None:
            check(False, "plan_live: the saves have the records (records(): the tests' pinned saves have them)")
            return
        clone_pieces(s, rec)
        s.warp(*WORKSHOP)
        s.o_setup()
        s.o_close()
        g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
        g.run(2)
        got = plan_job(g, ROUTES_TO_DAGGERS, STAND_IN).split(",")
        check(int(got[0]) >= 1 and int(got[1]) >= 1,
              f"plan_live: a target type with no material lists a partial route with stand-ins ({got})")
        # the clone, unassembled, stored loose: the one stored blade
        sent = g.call("resident", send_category=1, send_slot=rec["new_blade"])["sent"]
        g.run(2)
        check(sent == 0, f"plan_live: the blade copy is stored ({sent})")
        pick = plan_job(g, REACHABLE, PICK).split(",")
        if not check(pick[0] != "none", f"plan_live: a route with one stored blade is listed with storage == 1 ({pick})"):
            return
        a_stored, a_rec, b_stored, b_rec = pick[0] == "true", int(pick[1]), pick[2] == "true", int(pick[3])
        raw = pick[11]
        stored_rec = a_rec if a_stored else b_rec
        before = set(s.bag().listed(1))
        r = effect(g, "run", "container.fetch", f"category = 1, index = {stored_rec - 1}")
        check(r == (True, "ok"), f"plan_live: the stored blade fetched {r}")
        gained = [i for i in s.bag().listed(1) if i not in before]
        if not check(len(gained) == 1, f"plan_live: back in the bag ({gained})"):
            return
        a = gained[0] if a_stored else a_rec - 1
        b = gained[0] if b_stored else b_rec - 1
        r = effect(g, "run", "workshop.combine", f"category = 1, a = {a}, b = {b}")
        check(r == (True, "ok"), f"plan_live: the combine runs {r}")
        settle(s)
        bag = s.bag()
        made = bytes(bag.inv[BLADES + a * BLADE:BLADES + (a + 1) * BLADE])
        want = bytes.fromhex(raw)
        # the result's own record number (its index, byte 43) is the one thing a prediction made before the fetch cannot know
        differ = [i for i in range(BLADE) if i >= len(want) or (i != 43 and made[i] != want[i])]
        check(not differ and len(want) == BLADE and made[43] == a + 1,
              f"plan_live: the predicted record equals the fetch and combine's, but its index (differing bytes {differ})")
    finally:
        s.close()


ROUTE_LUA = """
local plan, run = require("plan"), require("run")
local rows = plan.reachable(plan.live_env())
local cands = {}
for _, row in ipairs(rows) do
  cands[#cands + 1] = row.best
  for _, o in ipairs(row.others) do cands[#cands + 1] = o end
end
local function count(r, f)
  local n = 0
  for _, l in ipairs(r.leaves) do if f(l) then n = n + 1 end end
  return n
end
local function stored(l) return l.storage end
local function worn(l) return l.equipped end
local function twin(r)
  local seen = {}
  for _, l in ipairs(r.leaves) do
    if l.storage then
      if seen[l.name] then return true end
      seen[l.name] = true
    end
  end
  return false
end
local function locked(l) return l.storage and l.weapon ~= nil and l.weapon ~= 0 end
local function loose_bag_weapon(l) return not l.storage and l.weapon ~= nil and l.weapon ~= 0 end
local function late(r)
  for i, st in ipairs(r.steps) do
    local has = (st.a.storage or st.b.storage) and true or false
    if i == 1 and has then return false end
    if i > 1 and has then return true end
  end
  return false
end
local function fits(r)
  local o = run.after_options(run.live_env(), r)
  return o and o.reassemble
end
local function want(r) return WANT end
local best
for _, r in ipairs(cands) do
  if r.result.kind == "blade" and want(r) and (not best or #r.steps < #best.steps) then best = r end
end
if not best then return "none" end
ROUTE = best
local idx = {}
for i, st in ipairs(best.steps) do idx[st.result] = i end
local function tok(op)
  if op.predicted then return "r" .. idx[op] end
  return (op.storage and "s" or "b") .. op.record
end
local out = {}
for _, st in ipairs(best.steps) do out[#out + 1] = tok(st.a) .. "+" .. tok(st.b) end
local opts = run.after_options(run.live_env(), best)
local pf, why = run.preflight(run.live_env(), best, "AFTER")
return table.concat(out, ";") .. "|" .. tostring(pf) .. "|" .. tostring(why) .. "|" .. tostring(opts and opts.reassemble)
"""

GRIP_FITS_LUA = """
local plan = require("plan")
local seen = {}
local grips = rood.game.inventory().grips
for _, row in ipairs(plan.reachable(plan.live_env())) do
  if row.best.result.kind == "blade" then
    for _, g in ipairs(grips) do seen[tostring(rood.game.grip_fits(g, row.best.result))] = true end
  end
end
local out = {}
for _, k in ipairs({ "true", "false" }) do if seen[k] then out[#out + 1] = k end end
return table.concat(out, ",") .. "," .. tostring(rood.game.grip_fits(99, { raw = "00" }))
"""

START_LUA = """
LOG = {}
EFF = { check = rood.game.effect.check, run = function(n, a)
  local ok, c = rood.game.effect.run(n, a)
  if ok then LOG[#LOG + 1] = n end
  return ok, c
end }
R = require("run").start(ROUTE, "AFTER")
"""

TICK_LUA = "local st, why = R:tick(EFF); return st, tostring(why), table.concat(LOG, ';')"

# name: (what the route must be, After, copies of a blade and grip, a gem in the worn weapon, a weapon with a gem stored,
#        the copies stored)
ROUTES = {
    "route_parity_two_step": ("#r.steps == 2 and count(r, stored) == 1 and count(r, worn) == 0", "loose", 1, False, False, True),
    "route_through_equipped": ("count(r, worn) > 0 and count(r, stored) == 0 and fits(r)", "reassemble", 1, True, False,
                               False),
    "route_twin_blades": ("count(r, stored) == 2 and twin(r) and count(r, worn) == 0", "loose", 2, False, False, True),
    "route_fetch_into_freed_slot": ("late(r) and count(r, stored) == 1 and count(r, worn) == 0", "loose", 1, False, False,
                                    True),
    "route_stored_weapon": ("count(r, locked) == 1 and count(r, loose_bag_weapon) == 0 and count(r, worn) == 0 and fits(r)",
                            "reassemble", 1, False, True, False),
}


def route_setup(s, rec, copies, gem, weapon=False):
    """The set-up both processes share: the copies of a weapon's blade and grip, a gem set in the worn weapon, the workshop."""
    g = s.g
    clone_pieces(s, rec)
    slots = [rec["new_blade"]]
    if copies > 1:
        bag = s.bag()
        free_b = [i for i in range(16) if not bag.blade(i)["id"]]
        free_g = [i for i in range(16) if not bag.grip(i)["id"]]
        clone_pieces(s, dict(rec, new_blade=free_b[0], new_grip=free_g[0]))
        slots.append(free_b[0])
    if gem:
        bag = s.bag()
        worn = [w for w in bag.listed(0) if bag.weapon(w)["equipped"]][0]
        g.store(f"vs_main_inventory.weapons[{worn}].gems[0]", 1)
        g.store("vs_main_inventory.gems[0].setItemIndex", worn + 1)
        g.run(2)
        s.ui(reequip=True)
    kept = None
    if weapon:  # a free weapon with a gem set in it, to be stored whole
        bag = s.bag()
        kept = [w for w in bag.listed(0) if not bag.weapon(w)["equipped"]][0]
        g.store(f"vs_main_inventory.weapons[{kept}].gems[0]", 2)
        g.store("vs_main_inventory.gems[1].setItemIndex", kept + 1)
        g.run(2)
    s.warp(*WORKSHOP)
    s.o_setup()
    s.o_close()
    return slots, kept


def route_b(card, out, env, name, check):
    """The runner on the live game: (the route, the effects it ran, the bag after each, the start, the end) or None."""
    want, after, copies, gem, weapon, store = ROUTES[name]
    s = Session(name + "-run", out, card, plan_env(env, out), False)
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        s.prepare()
        rec = records(s.bag())
        if rec is None:
            check(False, f"{name}: the saves have the records (records(): the tests' pinned saves have them)")
            return None
        slots, kept = route_setup(s, rec, copies, gem, weapon)
        sent = [g.call("resident", send_category=1, send_slot=slot)["sent"] for slot in slots] if store else []
        if weapon:
            sent.append(g.call("resident", send_category=0, send_slot=kept)["sent"])
        if not check(all(x == 0 for x in sent), f"{name}: the copies are stored ({sent})"):
            return None
        g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
        g.run(2)
        picked = lua(g, ROUTE_LUA.replace("WANT", want).replace("AFTER", after))
        if not check(picked != "none", f"{name}: a route of the kind is planned ({picked})"):
            return None
        if name == "route_through_equipped":
            fits = lua(g, GRIP_FITS_LUA)
            check(fits.startswith("true") and "false" in fits and fits.endswith("nil"),
                  f"{name}: rood.game.grip_fits tells fitting grips from others, and nil for what is not a grip ({fits})")
        steps, preflight, why, reassemble = picked.split("|")
        check(preflight == "true", f"{name}: pre-flight passes ({preflight}, {why})")
        start = s.dump()
        lua(g, START_LUA.replace("AFTER", after))
        dumps, seen, state, reason, waits = [], [], "running", "", 0
        for _ in range(3000):
            r = g.call("lua", action="eval", plugin="rood.crafting", acting=True, code=TICK_LUA)
            if not r.get("ok"):
                raise RuntimeError(f"tick: {r.get('error')}")
            state, reason, log = r["results"]
            names = log.split(";") if log else []
            g.run(1)
            if len(names) > len(seen):
                dumps.append((names[-1], s.dump()))
                seen = names
            elif state == "running":
                waits += 1
            if state != "running":
                break
        check(state == "done", f"{name}: the route ends done ({state}, {reason})")
        settle(s)
        final = s.dump()
        return {"steps": steps.split(";"), "after": after, "log": seen, "dumps": dumps, "start": start, "final": final,
                "rec": rec, "name": name, "waits": waits, "reassemble": reassemble}
    finally:
        s.close()


def route_a(card, out, env, name, b, check):
    """The original screens: the route's fetches (the bag as the runner's left it) and combines by pad, then Assemble and
    Equip; the final dump."""
    want, after, copies, gem, weapon, store = ROUTES[name]
    a = Session(name + "-original", out, card, plan_env(env, out), False)
    try:
        g = a.g
        g.call("ui_menu", modern=False)
        a.prepare()
        route_setup(a, b["rec"], copies, gem, weapon)
        start = b["start"]
        g.store_data("vs_main_inventory", start["inventory"])
        g.store_data("vs_main_inventoryIndices", start["indices"])
        g.run(2)
        bag0 = Bag(start["inventory"], start["indices"])
        old = None if weapon else [w for w in bag0.listed(0) if bag0.weapon(w)["equipped"]][0]
        fetched_weapon = None

        def blades(d):
            bg = Bag(d["inventory"], d["indices"])
            return {i for i in range(16) if bg.blade(i)["id"]}

        ref, k, prev = {}, 0, start
        log = b["log"]
        for n, step in enumerate(b["steps"], 1):
            toks = step.split("+")
            for tok in toks:
                if tok[0] == "s":
                    if log[k] != "container.fetch":
                        check(False, f"{name}: the effects ran as {log}")
                        return None
                    dump = b["dumps"][k][1]
                    new = blades(dump) - blades(prev)
                    if len(new) != 1:
                        check(False, f"{name}: a fetch brought {sorted(new)} blades")
                        return None
                    ref[tok] = new.pop()
                    empty = sorted(set(range(16)) - blades(prev))
                    check(ref[tok] == empty[0], f"{name}: the fetch landed in the first empty blade slot, "
                          f"{empty[0]} ({ref[tok]})")
                    if name == "route_fetch_into_freed_slot":
                        check(ref[tok] in blades(start), f"{name}: that slot was freed by the earlier combine "
                              f"({ref[tok]} held a blade before the route)")
                    if weapon:
                        before = Bag(prev["inventory"], prev["indices"])
                        after_bag = Bag(dump["inventory"], dump["indices"])
                        gone = [i for i in range(8) if after_bag.weapon(i)["blade"] and not before.weapon(i)["blade"]]
                        fetched_weapon = after_bag.weapon(gone[0]) if len(gone) == 1 else None
                    g.store_data("vs_main_inventory", dump["inventory"])
                    g.store_data("vs_main_inventoryIndices", dump["indices"])
                    g.run(2)
                    prev = dump
                    k += 1
                elif tok[0] == "b":
                    ref[tok] = int(tok[1:]) - 1
            ra, rb = ref[toks[0]], ref[toks[1]]
            a.o_combine(1, ra, rb)
            if log[k] != "workshop.combine":
                check(False, f"{name}: the effects ran as {log}")
                return None
            prev = b["dumps"][k][1]
            ref[f"r{n}"] = ra
            k += 1
        if after == "reassemble" and b["reassemble"] == "true":
            wk = fetched_weapon if weapon else bag0.weapon(old)
            a.o_assemble(ref[f"r{len(b['steps'])}"], wk["grip"] - 1, wk["gems"][0] - 1)
            bag = a.bag()
            slot = [i for i in range(8) if bag.weapon(i)["blade"] and bag.weapon(i)["blade"] - 1 == ref[f"r{len(b['steps'])}"]]
            if slot and old is not None:
                o_equip(a, slot[0])
        return a.dump()
    finally:
        a.close()


def expected_effects(b):
    """The effects a route's steps and After make, in the order the runner runs them."""
    names = []
    for step in b["steps"]:
        names += ["container.fetch" for tok in step.split("+") if tok[0] == "s"] + ["workshop.combine"]
    if b["after"] == "reassemble" and b["reassemble"] == "true":
        names += ["workshop.assemble"] + ([] if b["name"] == "route_stored_weapon" else ["equip.weapon"])
    return names


def routes(cards, card, out, env, check, only=None):
    """The route runner on the live game: each route is the effects of the runner, then the same by hand in the original
    screens (the fetch is checked against MENUD above: A starts from the bag the runner's fetch left), the memory equal
    under MASKS."""
    for name in ROUTES:
        if only and name != only:
            continue
        save_copy(cards.card1, card)
        b = route_b(card, out, env, name, check)
        if b is None:
            continue
        got = b["log"]
        check(got == expected_effects(b), f"{name}: the effects ran in the route's order ({got})")
        check(bool(diff(b["start"], b["final"])), f"{name}: the route changed the bag")
        save_copy(cards.card1, card)
        a = route_a(card, out, env, name, b, check)
        if a is None:
            continue
        rest = diff(b["final"], a)
        check(not rest, f"{name}: the bag, its lists and Ashley's record equal the original screens' by hand"
              + (f" ({describe(b['final'], a, rest)})" if rest else ""))
        if name == "route_through_equipped":
            check(got[-2:] == ["workshop.assemble", "equip.weapon"] and b["waits"] > 0,
                  f"{name}: Assemble and Equip ran after the combines, the runner waited for the reloads ({b['waits']} ticks)")


# ---- the screens ---------------------------------------------------------------------------------------------------------

CRAFT_SESSIONS = (("classic", "1920x1080"), ("modern", "960x720"), ("modern", "1920x1080"))  # (classic's 16:9 holds 4:3's pixels too)
CRAFT_SHOT_SESSIONS = (("classic", "960x720"),) + CRAFT_SESSIONS  # (--shots: both looks at both sizes)

NAMES_LUA = """
local plan, screens, look = require("plan"), require("screens"), require("look")
local rows = {}
for _, r in ipairs(plan.reachable(plan.live_env())) do if r.kind == "blade" then rows[#rows + 1] = r end end -- (Make opens on its Blades section)
local sorted = screens.order_sort(screens.order_new("steps"), rows, plan.sort, function() end)
local out = {}
for i = 1, math.min(#sorted, 5) do out[#out + 1] = screens.item_name(look, sorted[i].best.result) end
return table.concat(out, "|")
"""

# where the route the runner's parity run picked (ROUTE_LUA's rule for route_parity_two_step) is on the Make screen: the
# position of its row in the steps order and its place among the row's routes (0: the best)
POSITION_LUA = """
local plan, screens, run = require("plan"), require("screens"), require("run")
local all, rows = plan.reachable(plan.live_env()), {}
for _, r in ipairs(all) do if r.kind == "blade" then rows[#rows + 1] = r end end -- (the Blades section: where Make opens)
local function count(r, f)
  local n = 0
  for _, l in ipairs(r.leaves) do if f(l) then n = n + 1 end end
  return n
end
local want, at, nth
for _, row in ipairs(rows) do
  local cands = { row.best }
  for _, o in ipairs(row.others) do cands[#cands + 1] = o end
  for j, r in ipairs(cands) do
    if not want and r.result.kind == "blade" and #r.steps == 2 and count(r, function(l) return l.storage end) == 1
      and count(r, function(l) return l.equipped end) == 0 then
      want, at, nth = row, row.key, j - 1
    end
  end
end
if not want then return "none" end
local sorted = screens.order_sort(screens.order_new("steps"), rows, plan.sort, function() end)
for i, row in ipairs(sorted) do
  if row.key == at then return i .. "," .. nth end
end
return "none"
"""

AFTER_LUA = """
local plan, screens, run = require("plan"), require("screens"), require("run")
local rows = {}
for _, r in ipairs(plan.reachable(plan.live_env())) do if r.kind == "blade" then rows[#rows + 1] = r end end
local sorted = screens.order_sort(screens.order_new("steps"), rows, plan.sort, function() end)
for i, row in ipairs(sorted) do
  if run.after_options(run.live_env(), row.best) then return tostring(i) end
end
return "none"
"""


ICONS_LUA = """
local out = {}
local function add(list)
  for _, p in ipairs(list or {}) do
    if p.kind == "blade" and p.raw then out[p.material .. " " .. p.name] = tonumber(p.raw:sub(7, 8), 16) end
  end
end
add(rood.game.inventory() and rood.game.inventory().blades)
add(rood.game.storage())
local keys = {}
for k, v in pairs(out) do keys[#keys + 1] = k .. "=" .. v end
return table.concat(keys, "|")
"""


def craft_icons(s, look, size, check, tag):
    """requires_icons: each Requires row (classic) has its own part's icon: a blade's category, from its record."""
    g = s.g
    want = dict(kv.rsplit("=", 1) for kv in lua(g, ICONS_LUA).split("|") if kv)
    rows = [c for c in g.call("hud", action="stats")["panel_last"] if c["type"] == "menu_item" and c.get("text") in want]
    check(len(rows) >= 2, f"requires_icons ({look}, {size}, {tag}): the Requires rows are drawn ({[c.get('text') for c in rows]})")
    wrong = [(c["text"], c.get("word", 0) & 255, want[c["text"]]) for c in rows if str(c.get("word", 0) & 255) != want[c["text"]]]
    check(not wrong, f"requires_icons ({look}, {size}, {tag}): each row's icon is its own part's (wrong {wrong})")


def craft_text(g, look):
    """The text of the panel's last frame (classic: the game's frame, the first 16 commands; modern: the modern pass)."""
    g.run(10)
    g.wait_presents(4)
    stats = g.call("hud", action="stats")
    if look == "classic":
        return json.dumps([c.get("text") for c in stats["panel_last"]])
    return json.dumps([c["text"] for c in stats["last"] if c["type"] == "text"])


def craft_wait_rows(s, look, names, limit=900):
    """Until the planner's job is done and the list is drawn (the first row's name is in the panel)."""
    first = names.split("|")[0]
    for _ in range(limit // 30):
        if first in craft_text(s.g, look):
            return True
        s.g.run(20)
    return False


def craft_columns(image, row, level=150):
    """(first, last) column of the lit pixels (a window's stone or the panel's edge) on `row`, or None."""
    lit = image[row].sum(axis=1) > level
    cols = lit.nonzero()[0]
    return (int(cols[0]), int(cols[-1])) if len(cols) else None


def craft_edges(size, image, check):
    """classic: the category strip holds the left edge and the list's rows run to the right edge: 4:3's pixels per game pixel are
    3, 16:9's 4.5 with the 4:3 picture in the middle (an offset of a quarter of the window's width). (The modern look's edges
    are craft_modern's modern_layout.)"""
    w = int(size.split("x")[0])
    h = int(size.split("x")[1])
    scale = h / 240
    offset = (w - 4 * h / 3) / 2
    yscale = h / 224  # (the classic picture is 224 lines high)
    # the category strip (the game's own, in the left layer) holds the left edge, the list's blue rows run to the right edge: at 16:9
    # both are at the screen's edges, not the 4:3 picture's (whose left edge is `offset` in)
    title = craft_columns(image, int(26 * yscale))
    rows = craft_columns(image, int(42 * yscale), level=40)  # (the rows' gradient ends dark)
    ok_head = title is not None and title[0] <= 20 * scale
    ok_list = rows is not None and w - 1 - rows[1] <= 2 * scale
    check(ok_head, f"edges_hold (classic, {size}): the category strip holds the left edge ({title}, wanted <= {20 * scale:.0f}; the 4:3 picture's edge is at {offset:.0f})")
    check(ok_list, f"edges_hold (classic, {size}): the list's rows run to the right edge ({rows}, wanted >= {w - 1 - 2 * scale:.0f})")


def craft_pieces(size, image, check):
    """game_panels: the game's own stat panels and category strip are on the picture (classic)."""
    w = int(size.split("x")[0])
    h = int(size.split("x")[1])
    yscale = h / 224
    r, g, b = image[:, :, 0], image[:, :, 1], image[:, :, 2]
    orange = (r > 200) & (g > 120) & (g < 200) & (b < 90)
    yellow = (r > 200) & (g > 200) & (b < 90)
    lit = int(orange[int(14 * yscale):int(34 * yscale), :].sum())
    check(lit > 40, f"game_panels (classic, {size}): the category strip's lit icon is on the screen ({lit} orange pixels)")
    title = int(yellow[int(52 * yscale):int(66 * yscale), : int(w * 0.5)].sum())
    check(title > 60, f"game_panels (classic, {size}): the class / affinity / type page's title is on the screen ({title} yellow pixels)")
    panel = int((image[int(126 * yscale):int(176 * yscale), int(w * 0.72):].sum(axis=2) > 450).sum())
    check(panel > 200, f"game_panels (classic, {size}): the ORG / EQP panel is on the screen ({panel} bright pixels)")


MENU_FONT_PAGE = 0x2D  # (the draw mode the game's font printer sets: print_variable_width_font_char.zig)
MENU_FONT_CLUT = 0x37B8  # (its palette in colour 0, the next colour's the next palette: render_menu_item.zig)
MENU_DIM_COLOUR = 3  # (an unselectable row's)


def textured_pieces(records):
    """(palette, page, y) of each textured record of RPC items: a polygon's page is its own, a sprite's the draw mode's in force."""
    page, pieces = None, []
    for r in records:
        if r["prim"] == "mode":
            page = int(r["value"], 16) & 0x1FF
        page = r.get("page", page)
        if "clut" in r:
            pieces.append((r["clut"], page, r["xy"][0][1]))
    return pieces


def menu_row_palettes(cmds):
    """{y: (palette, letters)} of the menu rows' text, from their commands: each row's own colour (the heading's is not the list's)."""
    rows = {}
    for c in cmds:
        if c["type"] == "menu_item":
            colour = (c["fields"] & 0xFF) or (MENU_DIM_COLOUR if c["unselectable"] else 0)
            rows[c["y"]] = (MENU_FONT_CLUT + colour, len(c["text"].replace(" ", "")))
    return rows


def craft_draw(look, size, s, check, names):
    """make_lists_rows and classic_is_game_draw."""
    g = s.g
    text = craft_text(g, look)
    missing = [n for n in names.split("|") if n not in text]
    check(not missing, f"make_lists_rows ({look}, {size}): the first rows' names are drawn ({names}; missing {missing})")
    stats = g.call("hud", action="stats")
    panel_items = stats["panel_items"]
    if look == "modern":
        check(panel_items == 0, f"classic_is_game_draw ({look}, {size}): the modern look draws no classic "
              f"items ({panel_items})")
        return
    cmds = stats["panel_last"]
    types = [c["type"] for c in cmds]
    # the menus' own pieces: their rows (the heading, the list), the hand, the information box's words; the stats are the game's
    check("menu_item" in types and "cursor" in types and "information" in types,
          f"classic_is_menu_pieces ({look}, {size}): the panel is the menus' rows, hand and information box " + json.dumps(sorted(set(types))))
    check(not {"window", "text", "stat_bar", "menu_int", "text_raw", "value"} & set(types),
          f"classic_is_menu_pieces ({look}, {size}): no text box window, loose text or gauges of its own (the game's panels show the stats)")
    check(not stats["last"], f"classic_is_menu_pieces ({look}, {size}): the classic look draws nothing in the modern pass")
    # the hand is where the game puts its own: 8 above the row's text (58EC.c `menuItem->y - 8`)
    hand = [c for c in cmds if c["type"] == "cursor"]
    row = [c for c in cmds if c["type"] == "menu_item" and names.split("|")[0] in (c.get("text") or "")]
    check(len(hand) == 1 and len(row) >= 1 and abs(row[0]["y"] - hand[0]["y"] - 8) <= 1,
          f"cursor_on_row ({look}, {size}): the hand is 8 game pixels above the focused row, as the game's lists place it "
          f"(hand {[(c['x'], c['y']) for c in hand]}, row {[(c['x'], c['y']) for c in row[:1]]})")
    pieces = textured_pieces(g.call("items", kind="panels")["records"])
    check(pieces and not any(clut == 0x373E for clut, _, _ in pieces), f"classic_is_menu_pieces ({look}, {size}): none of the "
          f"{len(pieces)} textured pieces has the text boxes' window CLUT (0x373e)")
    # each row's letters are the menu font's, in that row's own palette: the heading's and the list's are not interchangeable
    want = {y: [(clut, MENU_FONT_PAGE)] * letters for y, (clut, letters) in menu_row_palettes(cmds).items()}
    got = {y: [(clut, page) for clut, page, at in pieces if at == y] for y in want}
    wrong = {y: sorted({(hex(c), hex(p)) for c, p in got[y]}) for y in want if got[y] != want[y]}
    check(len({w[0] for w in want.values()}) >= 2 and not wrong, f"classic_is_menu_pieces ({look}, {size}): every row's letters are the "
          f"menu font's in the row's own palette ({ {y: (hex(w[0][0]), len(w)) for y, w in want.items()} }; wrong {wrong})")


# the words Confirm draws, read from the look: the classic look's heads and storage tag; the modern look's heads (drawn in capitals)
# and its storage tag
CONFIRM_WORDS_LUA = {
    "classic": 'local l = require("look"); return l.requires .. "|" .. l.after .. "|" .. l.storage',
    "modern": 'local l = require("look"); return l.requires:upper() .. "|" .. l.after:upper() .. "|" .. l.modern.words.storage_tag',
}

FRESH_COUNTS_LUA = """
local plan = require("plan")
local c = { blade = 0, shield = 0, armor = 0 }
for _, r in ipairs(plan.reachable(plan.live_env())) do c[r.kind] = c[r.kind] + 1 end
return c.blade .. "|" .. c.shield .. "|" .. c.armor
"""

# the planner's answer without its Shields: replans from here have an empty Shields section (restored by RESTORE_PLAN_LUA)
NO_SHIELDS_LUA = """
local plan = require("plan")
plan.kept_start = plan.kept_start or plan.start
local real = plan.kept_start
plan.start = function(kind, ...)
  local job = real(kind, ...)
  if kind ~= "reachable" then return job end
  return setmetatable({}, { __index = function(_, k)
    local v = job[k]
    if k == "result" and v then
      local out = {}
      for _, row in ipairs(v) do if row.kind ~= "shield" then out[#out + 1] = row end end
      return out
    end
    if type(v) == "function" then return function(_, ...) return v(job, ...) end end
    return v
  end })
end
return "ok"
"""
# the planner of Make held back until RELEASE_PLAN_LUA (the Any picker is used while it works)
STALL_PLAN_LUA = """
local plan = require("plan")
plan.kept_start = plan.kept_start or plan.start
local real = plan.kept_start
plan.start = function(kind, ...)
  local job = real(kind, ...)
  if kind ~= "reachable" then return job end
  return setmetatable({}, { __index = function(_, k)
    local v = job[k]
    if k == "step" then return function(_, ...) return plan.smoke_go and v(job, ...) end end
    if type(v) == "function" then return function(_, ...) return v(job, ...) end end
    return v
  end })
end
return "ok"
"""
RELEASE_PLAN_LUA = 'require("plan").smoke_go = true; return "ok"'
RESTORE_PLAN_LUA = 'local plan = require("plan"); plan.start, plan.smoke_go = plan.kept_start or plan.start, nil; return "ok"'

MODERN_LUA = """
local look, ws, theme = require("look").modern, rood.game.workshop_screen, rood.draw.theme()
local f = ws.frame()
return string.format("%.4f|%.4f|%.4f|%.4f|%.4f|%.4f|%d|%s", f.x, f.y, f.w, f.h, f.unit, theme.sizes.margin_x, theme.colors.bone,
  table.concat(look.section_names, "|"))
"""

SORT_LABEL_LUA = """
local look = require("look").modern
return look.sort_stat_labels[0] .. "|" .. look.words.sort_steps .. "|" .. look.words.sort_name .. "|" .. look.words.nothing
"""

CLASS_LABELS_LUA = """
local labels = rood.game.labels()
return labels.classes[1] .. "|" .. labels.classes[2]
"""


def modern_cmds(g):
    """The modern pass's last frame (stats `last`: the plugin's commands in the panel's pixels)."""
    g.wait_presents(4)
    return g.call("hud", action="stats")["last"]


def modern_texts(cmds):
    return [c["text"] for c in cmds if c["type"] == "text"]


def modern_signature(cmds, first):
    """(x, font, size) of the list's name text: the row named `first`."""
    f = next((c for c in cmds if c["type"] == "text" and c["text"] == first), None)
    return None if f is None else (f["x"], f["font"], f["size"])


def modern_names(cmds, sig):
    """The list's row names top to bottom: the texts in the name style at the name column."""
    if sig is None:
        return []
    rows = [c for c in cmds if c["type"] == "text" and abs(c["x"] - sig[0]) < 0.01 and (c["font"], c["size"]) == sig[1:]]
    return [c["text"] for c in sorted(rows, key=lambda c: c["y"])]


def modern_lit(cmds, section_names, bone):
    """The section strip's lit chip (its name in bone)."""
    lit = [c["text"] for c in cmds if c["type"] == "text" and c["text"] in section_names and c["color"] == bone]
    return lit[0] if lit else None


def craft_modern(s, size, names, shot, check, theme):
    """The modern look's Make screen: modern_rows, modern_layout, modern_theme (`theme`: the theme file's path, its stock text and the
    changed bone, or None), modern_sort, modern_details, modern_sections. The theme file is put back before the pictures."""
    g = s.g
    first = names.split("|")[0]
    frame_x, frame_y, frame_w, frame_h, unit, margin, bone, section_names = lua(g, MODERN_LUA).split("|", 7)
    frame_x, frame_w, unit, margin, bone = float(frame_x), float(frame_w), float(unit), float(margin), int(bone)
    section_names = section_names.split("|")
    cmds = modern_cmds(g)
    sig = modern_signature(cmds, first)
    rows = modern_names(cmds, sig)
    icons = [c for c in cmds if c["type"] == "icon"]
    check(len(rows) >= 5 and len(icons) == len(rows) and all(c["kind"] == "blade" for c in icons),
          f"modern_rows (modern, {size}): an icon per drawn row, a blade's on Blades ({len(icons)} icons, {len(rows)} rows, "
          f"kinds {sorted(set(c['kind'] for c in icons))})")
    # the frame's margins: the first row's name inside the left one, nothing past the right one
    left = frame_x + margin * unit
    right = frame_x + frame_w - margin * unit
    ends = [c["x"] + c.get("w", 0) for c in cmds if c["type"] in ("text", "rect", "glyph")]
    check(sig is not None and sig[0] >= left - 0.01 and ends and max(ends) <= right + 1,
          f"modern_layout (modern, {size}): the rows start inside the frame's margin and nothing runs past the right one "
          f"(name x {sig and sig[0]}, wanted >= {left:.1f}; rightmost {max(ends) if ends else None}, wanted <= {right + 1:.1f})")
    if theme is not None:
        path, stock, file_bone = theme
        focus = next((c for c in cmds if c["type"] == "text" and c["text"] == first and (c["x"], c["font"], c["size"]) == sig), None)
        check(focus is not None and focus["color"] == file_bone == bone,
              f"modern_theme (modern, {size}): the focused row's name is in the theme file's bone, not a copy "
              f"({focus and focus['color']:#x} drawn, {bone:#x} live, {file_bone:#x} in the file)")
        path.write_text(stock)  # (the pictures are in the stock theme: the menus poll the file)
        stock_bone = int(re.search(r'"bone":\s*"#([0-9a-fA-F]{6})"', stock).group(1), 16)
        for _ in range(60):
            g.run(30)
            if int(lua(g, MODERN_LUA).split("|", 7)[6]) == stock_bone:
                break
        bone = stock_bone
        check(int(lua(g, MODERN_LUA).split("|", 7)[6]) == stock_bone, f"modern_theme (modern, {size}): the stock theme is back for the pictures")
    g.run(30)
    shot("1-make")
    # the sort card (Items' own): Steps, a game criterion, Name; Up wraps to Name, Circle sorts by it; the second pass back
    criterion, steps_word, name_word, nothing = lua(g, SORT_LABEL_LUA).split("|")
    s.press("select", settle=10)
    g.run(30)
    text = modern_texts(modern_cmds(g))
    check(steps_word in text and criterion in text,
          f"modern_sort (modern, {size}): Select draws the sort card, its Steps and the game's first criterion ({criterion})")
    shot("1b-sort")
    s.press("up", settle=6)  # (wraps to Name, the card's last row: scrolled in)
    g.run(20)
    check(name_word in modern_texts(modern_cmds(g)), f"modern_sort (modern, {size}): Up wraps to Name, the card scrolls to it")
    s.press("circle", settle=10)
    g.run(30)
    by_name = modern_names(modern_cmds(g), sig)
    check(len(by_name) >= 3 and by_name == sorted(by_name, key=str.lower),
          f"modern_sort (modern, {size}): Circle puts the rows in name order ({by_name})")
    s.press("select", settle=10)
    g.run(30)
    s.press("down", settle=6)
    s.press("circle", settle=10)
    g.run(30)
    back = modern_names(modern_cmds(g), sig)
    check(back[:1] == [first] and back == rows,
          f"modern_sort (modern, {size}): Down wraps to Steps and Circle puts the steps order back ({back[:3]})")
    # a game criterion whose order is not the steps order: the first of the first few that moves the rows (the fixture's steps and name
    # orders coincide, so a sort that does nothing would pass the name check above)
    moved = None
    for k in range(1, 6):
        s.press("select", settle=10)
        g.run(20)
        s.press("down", k, settle=6)
        s.press("circle", settle=10)
        g.run(30)
        got = modern_names(modern_cmds(g), sig)
        s.press("select", settle=10)
        g.run(20)
        s.press("up", k, settle=6)
        s.press("circle", settle=10)
        g.run(30)
        if got != rows:
            moved = (k, got)
            break
    check(moved is not None and sorted(moved[1]) == sorted(rows),
          f"modern_sort (modern, {size}): a game criterion reorders the rows (criterion {moved and moved[0]}: {moved and moved[1]}, "
          f"steps order {rows})")
    check(modern_names(modern_cmds(g), sig) == rows, f"modern_sort (modern, {size}): Steps again puts the steps order back")
    # Details: the class bars' first two words
    classes = lua(g, CLASS_LABELS_LUA).split("|")
    s.press("square", settle=10)
    g.run(30)
    text = modern_texts(modern_cmds(g))
    check(all(c in text for c in classes), f"modern_details (modern, {size}): Square draws the class bars ({classes})")
    shot("1c-details")
    s.press("square", settle=10)
    g.run(30)
    text = modern_texts(modern_cmds(g))
    check(not any(c in text for c in classes), f"modern_details (modern, {size}): a second Square puts the card back")
    # the sections: R2 through Shields, Armor, Any weapon; L2 back to Blades; Select on an empty one changes nothing
    ok, seen = True, []
    for step, want in (("r2", 1), ("r2", 2), ("r2", 3), ("l2", 2), ("l2", 1), ("l2", 0)):
        s.press(step, settle=10)
        g.run(20)
        cmds = modern_cmds(g)
        lit = modern_lit(cmds, section_names, bone)
        seen.append(lit)
        ok = ok and lit == section_names[want]
    check(ok and all(n in modern_texts(cmds) for n in section_names),
          f"modern_sections (modern, {size}): R2 shows Shields, Armor, Any weapon and L2 back to Blades; all four names are drawn "
          f"({seen}, of {section_names})")


def modern_strip_counts(cmds, section_names):
    """The section strip's counts by section name: the digits drawn after a name."""
    texts = modern_texts(cmds)
    return {t: int(texts[i + 1]) for i, t in enumerate(texts[:-1]) if t in section_names and texts[i + 1].isdigit()}


NOTHING_LUA = 'return require("look").modern.words.nothing'


def modern_focus(cmds, section_names, bone):
    """The picker's focused row: the texts in bone that are not the strip's names (the row's name, the card's heading and material)."""
    return sorted(set(c["text"] for c in cmds if c["type"] == "text" and c["color"] == bone and c["text"] not in section_names))


def craft_modern_picker_while_planning(s, size, check):
    """picker_survives_the_plan: L2 to Any weapon and Down a few rows while the planner still works; when its plan lands the lit
    row is the same one."""
    g = s.g
    parts = lua(g, MODERN_LUA).split("|", 7)
    bone, section_names = int(parts[6]), parts[7].split("|")
    s.press("l2", settle=4)
    for _ in range(100):  # (its list is scanned a piece a tick, as the plugin's budget allows: a Down before it has rows moves nothing)
        if modern_focus(modern_cmds(g), section_names, bone):
            break
        g.run(4)
    for _ in range(7):  # (past the five Blades rows a plan will bring)
        s.press("down", settle=4)
    g.run(10)
    cmds = modern_cmds(g)
    before = modern_focus(cmds, section_names, bone)
    early = modern_strip_counts(cmds, section_names)
    check(section_names[0] not in early and len(before) >= 1 and "Battle Knife" not in before,
          f"picker_survives_the_plan (modern, {size}): the planner is still working (no Blades count: {early}) and the lit row is not the first ({before})")
    lua(g, RELEASE_PLAN_LUA)
    for _ in range(100):
        g.run(20)
        if section_names[0] in modern_strip_counts(modern_cmds(g), section_names):
            break
    g.run(20)
    cmds = modern_cmds(g)
    after = modern_focus(cmds, section_names, bone)
    check(section_names[0] in modern_strip_counts(cmds, section_names) and after == before,
          f"picker_survives_the_plan (modern, {size}): when the plan lands the picker's lit row is the same ({before} then {after})")
    s.press("r2", settle=10)  # (Blades: Make, resorted for the plan)


def craft_modern_after(s, size, check):
    """strip_counts_after_done and modern_empty_section: from the Done page: the strip has no stale counts, Continue replans and the
    counts are a fresh plan's; with the planner's Shields left out (the plugin's own planner module, put back after) the Shields
    section is empty and Select, Circle and Square change nothing there."""
    g = s.g
    section_names = lua(g, MODERN_LUA).split("|", 7)[7].split("|")
    counts = modern_strip_counts(modern_cmds(g), section_names)
    check(not set(counts) & set(section_names[:3]),
          f"strip_counts_after_done (modern, {size}): the strip shows no kind's count over a finished route's stale plan ({counts})")
    lua(g, NO_SHIELDS_LUA)
    try:
        s.press("circle", settle=10)  # Continue: the plan is made anew
        want = None
        for _ in range(100):
            g.run(20)
            counts = modern_strip_counts(modern_cmds(g), section_names)
            if all(n in counts for n in section_names[:3]):
                break
        fresh = [int(n) for n in lua(g, FRESH_COUNTS_LUA).split("|")]
        want = [fresh[0], 0, fresh[2]]  # (the stub leaves the Shields out of the replan)
        got = [counts.get(n) for n in section_names[:3]]
        check(got == want, f"strip_counts_after_done (modern, {size}): after Continue the strip's counts are a fresh plan's "
              f"({got}, wanted {want})")
        nothing = lua(g, NOTHING_LUA)
        s.press("r2", settle=10)
        g.run(30)
        before = modern_texts(modern_cmds(g))
        check(nothing in before, f"modern_sections (modern, {size}): an empty section says so ({nothing})")
        for name in ("select", "circle", "square"):
            s.press(name, settle=8)
            g.run(20)
        after = modern_texts(modern_cmds(g))
        check(after == before, f"modern_sections (modern, {size}): Select, Circle and Square on an empty section change nothing "
              f"({[t for t in after if t not in before][:4]})")
        s.press("l2", settle=10)
        g.run(20)
        check(nothing not in modern_texts(modern_cmds(g)),
              f"modern_sections (modern, {size}): L2 leaves the empty section")
    finally:
        lua(g, RESTORE_PLAN_LUA)


def craft_session(look, size, card, out, env, shots, b, check):
    """One look at one size: the draw checks, the edges, the other screens (pictures), then the route through the screen."""
    modern = look == "modern"
    name = f"craft-{look}-{size}"
    env = plan_env(dict(env, ROOD_WINDOW=size), out)
    theme = None
    if modern and size == "960x720":  # modern_theme: a theme file of its own, bone changed: the plugin draws what it reads
        theme = (pathlib.Path(__file__).resolve().parent.parent / "assets/ui/theme.json").read_text()
        changed, n = re.subn(r'"bone":\s*"#[0-9a-fA-F]{6}"', '"bone": "#a6d8c2"', theme)
        assert n == 1, "theme.json: bone"
        path = out / f"{name}-theme.json"
        path.write_text(changed)
        env["ROOD_UI_THEME"] = str(path)
        theme = (path, theme, 0xA6D8C2)
    s = Session(name, out, card, env, False)
    try:
        g = s.g
        g.call("ui_menu", modern=False)  # (the set-up goes by the original screens)
        if shots:  # (the pictures are taken in the owner's text settings: the upgraded font from its fields)
            g.call("settings", apply="ui_text font")
            g.call("settings", apply="ui_text_field sdf")
        if size == "1920x1080":
            g.call("settings", apply="aspect 16:9")
            g.call("graphics", view_aspect="16:9")
        s.prepare()
        rec = records(s.bag())
        if rec is None:
            check(False, f"{look} {size}: the saves have the records (records(): the tests' pinned saves have them)")
            return
        slots, _ = route_setup(s, rec, 1, False, False)
        sent = g.call("resident", send_category=1, send_slot=slots[0])["sent"]
        check(sent == 0, f"{name}: the blade copy is stored ({sent})")
        g.call("ui_menu", modern=modern)
        g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
        g.run(2)
        if modern:
            lua(g, STALL_PLAN_LUA)
            s.s_open()
            s.s_command(5)
            craft_modern_picker_while_planning(s, size, check)
            lua(g, RESTORE_PLAN_LUA)
        else:
            s.o_setup()
            s.o_command(5)
        names = lua(g, NAMES_LUA)
        words = tuple(lua(g, CONFIRM_WORDS_LUA[look]).split("|"))  # (the look's own words, as it draws them)
        if not check(craft_wait_rows(s, look, names), f"{name}: the Make screen lists its rows ({names})"):
            return
        craft_draw(look, size, s, check, names)
        shot = lambda tag: g.present_screenshot(str(shots / f"{look}-{size}-{tag}.png")) if shots else None  # noqa: E731
        g.run(4)
        image = np.asarray(Image.open(g.present_screenshot(str(out / f"{name}-make.png"))).convert("RGB")).astype(int)
        if modern:
            craft_modern(s, size, names, shot, check, theme)  # (it takes the Make picture, once the stock theme is back)
        else:
            shot("1-make")
            craft_edges(size, image, check)
            craft_pieces(size, image, check)
            craft_sort(s, look, size, names, shot, check)
        # Any weapon: a target (the second: the first may be a stand-in's), its routes
        s.press("l2" if modern else "r2", settle=10)  # (Any weapon: L2 wraps from Blades to it; classic: inside the Blades section)
        if modern:
            g.run(30)
            shot("2a-any-picker")
        s.press("down", settle=6)
        s.press("circle", settle=6)
        ready = None
        for _ in range(400):  # (the planner works on real time a tick: a busy machine takes more frames)
            g.run(20)
            text = craft_text(g, look)
            if re.search(r"\d+ of \d+ ready", text):
                ready = text
                break
        if not check(ready is not None, f"any_weapon_routes ({look}, {size}): the routes to a target are listed with how far "
                     f"each is (the screen says: {text[:160]!r})"):
            return
        shot("2-any-weapon")
        s.press("cross", settle=8)
        if modern:
            s.press("r2", settle=10)  # (back to Blades)
        else:
            s.press("cross", settle=8)
        # Confirm with the After line: a row whose route takes apart the worn weapon
        at = lua(g, AFTER_LUA)
        if not check(at != "none", f"confirm_after ({look}, {size}): the fixture has a route through the worn weapon (a row "
                     f"with an After pick: {at})"):
            return
        s.press("down", int(at) - 1, settle=4)
        s.press("circle", settle=8)
        text = craft_text(g, look)
        check(words[0] in text and words[1] in text, f"confirm_after ({look}, {size}): Requires and the After line "
              f"are drawn for a route through the worn weapon ({text[:600]})")
        if not modern:
            craft_icons(s, look, size, check, "after")
        shot("3-confirm-after")
        s.press("cross", settle=8)
        s.press("up", int(at) - 1, settle=4)
        # one_press_route: the stored two-step route, its Confirm, and one more press
        pos = lua(g, POSITION_LUA)
        if not check(pos != "none", f"one_press_route ({look}, {size}): the route is on the Make screen ({pos})"):
            return
        row, nth = (int(x) for x in pos.split(","))
        s.press("down", row - 1, settle=4)
        if nth:
            s.press("right", settle=6)
            s.press("down", nth, settle=4)
        s.press("circle", settle=8)
        text = craft_text(g, look)
        check(words[0] in text and words[2] in text, f"one_press_route ({look}, {size}): Confirm lists Requires and the "
              f"stored item's (Storage) tag ({text[:600]})")
        if not modern:
            craft_icons(s, look, size, check, "storage")
            dim_rows = [c for c in g.call("hud", action="stats")["panel_last"]
                        if c["type"] == "menu_item" and "Reassemble" in (c.get("text") or "")]
            check(dim_rows and all(c.get("unselectable") == 1 and (c.get("fields", 0) & 255) == 0 for c in dim_rows),
                  f"unavailable_dim ({look}, {size}): the unavailable Reassemble row is marked unselectable, as the game marks one "
                  f"(Setup outside a workshop) ({dim_rows})")
        shot("4-confirm")
        s.press("circle", settle=8)
        done = None
        for _ in range(100):
            g.run(30)
            rest = diff(b["final"], s.dump())
            if not rest:
                done = True
                break
        check(done is not None, f"one_press_route ({look}, {size}): the bag, its lists and Ashley's record equal the "
              "runner's own run of the route (route_parity_two_step)"
              + ("" if done else f" ({describe(b['final'], s.dump(), rest)})"))
        settle(s)
        g.run(30)
        shot("5-done")
        if modern:
            craft_modern_after(s, size, check)
        else:
            # the screen is open on Make: a soft reset to the title ends it, and the plugin draws nothing over the title
            def at_title():
                opened = lua(g, 'return tostring(rood.game.workshop_screen.open())')
                path = g.present_screenshot(str(out / f"{name}-title.png"))
                img = np.asarray(Image.open(path).convert("RGB")).astype(int)
                h, w = img.shape[:2]
                area = img[int(h * 0.15):int(h * 0.52), int(w * 0.5):]  # (where Make's rows and their teal icons were)
                teal = int(((area[:, :, 0] < 110) & (area[:, :, 1] > 150) & (area[:, :, 2] > 140) & (abs(area[:, :, 1] - area[:, :, 2]) < 40)).sum())
                check(opened == "false" and teal < 30,
                      f"soft_reset_no_draws ({look}, {size}): at the title after a soft reset the crafting screen is closed "
                      f"(open {opened}) and no row of it is on the picture ({teal} teal icon pixels)")
                shot("6-title-after-reset")
            soft_reset(s, at_title)
    finally:
        s.close()


L_REQUIRES, L_AFTER, L_STORAGE = "Requires", "After", "(Storage)"

SORTING_LUA = 'return tostring(rood.game.workshop_screen.sorting())'
BLADE_CRITERIA = 24  # the bag's blade sort list's rows (its ITEMHELP criteria); By name and the screen's own follow


def list_texts(g):
    """The Make list's row texts, top to bottom, from the panel's last frame."""
    cmds = g.call("hud", action="stats")["panel_last"]
    rows = [c for c in cmds if c["type"] == "menu_item" and c["x"] >= 160 and c["y"] >= 34]
    return [c.get("text") or "" for c in sorted(rows, key=lambda c: c["y"])]


def craft_sort(s, look, size, names, shot, check):
    """sort_is_the_games: the sort list is the game's (its menu rows), Cross leaves it, By name and the screen's own row sort."""
    g = s.g
    s.press("select", settle=10)
    s.wait(lambda: len(shown_rows(s)) >= 6, 300, "the sort list", quiet=True)
    check(len(shown_rows(s)) >= 6, f"sort_is_the_games ({look}, {size}): Select opens the game's sort list, its criteria are menu rows "
          f"({sorted(shown_rows(s))})")
    g.run(60)  # (the rows slide in first; the list takes the pad when they are in)
    shot("1b-sort")
    image = np.asarray(Image.open(g.present_screenshot(str(s.out / f"craft-{look}-{size}-sort.png"))).convert("RGB")).astype(int)
    yscale = int(size.split("x")[1]) / 224
    yellow = (image[:, :, 0] > 200) & (image[:, :, 1] > 200) & (image[:, :, 2] < 90)
    left = int(yellow[int(52 * yscale):int(66 * yscale), : int(image.shape[1] * 0.5)].sum())
    check(left < 60, f"sort_is_the_games ({look}, {size}): the stat panels are out while the game's sort list is open ({left} yellow pixels of the class page's title)")
    s.press("cross", settle=10)
    s.wait(lambda: lua(g, SORTING_LUA) == "false", 300, "the sort list is gone", quiet=True)
    check(lua(g, SORTING_LUA) == "false" and names.split("|")[0] in craft_text(g, look),
          f"sort_is_the_games ({look}, {size}): Cross leaves the list and the screen stays on Make")
    # By name: the row after the criteria
    s.press("select", settle=10)
    g.run(40)
    s.press("down", BLADE_CRITERIA, settle=4)
    s.press("circle", settle=10)
    g.run(30)
    texts = list_texts(g)
    check(len(texts) >= 3 and texts == sorted(texts, key=str.lower),
          f"sort_is_the_games ({look}, {size}): By name puts the rows in name order ({texts})")
    # the screen's own row (the last): the steps order again, which the rest of the run counts on
    s.press("select", settle=10)
    g.run(40)
    s.press("down", BLADE_CRITERIA + 1, settle=4)
    s.press("circle", settle=10)
    g.run(30)
    check(names.split("|")[0] in craft_text(g, look),
          f"sort_is_the_games ({look}, {size}): the screen's own row sorts by steps again ({names.split('|')[0]} first)")


def craft_screens(cards, card, out, env, shots, check):
    """The plugin's screens in both looks at both sizes; the runner's own run of the route is the reference."""
    save_copy(cards.card1, card)
    b = route_b(card, out, env, "route_parity_two_step", check)
    if b is None:
        return
    for look, size in (CRAFT_SHOT_SESSIONS if shots else CRAFT_SESSIONS):
        save_copy(cards.card1, card)
        craft_session(look, size, card, out, env, shots, b, check)


# ---- a large inventory: the search's speed, cache and stream, the screen kept live; a full bag's overflow ----------------

BIG = {"blade": 48, "shield": 16, "armor": 40}  # stored records per kind (the bag's free slots are filled too)
BIG_KINDS = {  # kind: (bag array, record size, its index byte, store category, (offset, n) of its list in the indices)
    "blade": ("blades", 44, 43, 1, (8, 16)),
    "shield": ("shields", 48, 0, 3, (40, 8)),
    "armor": ("armor", 40, 39, 4, (48, 16)),
}
TEMPLATES_LUA = r"""
local plan = require("plan")
local cat, names = plan.catalogs()
local out = {}
for _, kind in ipairs({ "blade", "shield", "armor" }) do
  local lay = plan.layout[kind]
  for id = (lay.first == 0 and 1 or lay.first), lay.first + lay.width - 1 do
    local nm = names[id + lay.names]
    if nm and nm ~= "" then
      for m = 1, 7 do
        local p = rood.game.template(kind, id, m)
        if p and p.raw and p.kind == kind then out[#out + 1] = kind .. ":" .. p.raw end
      end
    end
  end
end
return table.concat(out, ";")
"""


def big_record(kind, raw, n):
    """A workshop template (every stat zero) worn in: DP, PP (blades) and their maxima varied by n."""
    r = bytearray(raw)
    if kind == "blade":
        dp = 900 + (n * 37) % 1400
        r[4:6], r[8:10] = (dp + 300).to_bytes(2, "little"), dp.to_bytes(2, "little")
        r[6:8], r[10:12] = (40 + n % 60).to_bytes(2, "little"), (20 + n % 40).to_bytes(2, "little")
        r[42] = 0
    elif kind == "armor":
        dp = 600 + (n * 29) % 900
        r[4:6], r[8:10] = (dp + 200).to_bytes(2, "little"), dp.to_bytes(2, "little")
        r[38] = 0
    else:
        dp = 700 + (n * 31) % 900
        r[8:10], r[12:14] = (dp + 200).to_bytes(2, "little"), dp.to_bytes(2, "little")
        r[1] = 0
    return r


def big_free(g, kind):
    arr, size, index, cat, (io, ic) = BIG_KINDS[kind]
    if kind == "shield":
        return [i for i in range(ic) if not any(g.data(f"vs_main_inventory.{arr}[{i}]", 8)[4:6])]
    return [i for i in range(ic) if not any(g.data(f"vs_main_inventory.{arr}[{i}]", 4)[:1 if kind == "blade" else 2])]


def big_put(s, kind, slot, raw, n):
    arr, size, index, cat, (io, ic) = BIG_KINDS[kind]
    r = big_record(kind, raw, n)
    r[index] = slot + 1
    s.g.store_data(f"vs_main_inventory.{arr}[{slot}]", bytes(r[:size]))
    idx = bytearray(s.idx())
    lst = idx[io:io + ic]
    if slot + 1 not in lst:
        lst[lst.index(0)] = slot + 1
        idx[io:io + ic] = lst
        s.g.store_data("vs_main_inventoryIndices", bytes(idx))


def big_fill(s, stored, bag_full=True):
    """`stored` {kind: n} records of the game's templates sent to the storage, then (bag_full) the bag's free slots of
    each kind filled: a large inventory made of real records."""
    g = s.g
    by = {"blade": [], "shield": [], "armor": []}
    for t in lua(g, TEMPLATES_LUA).split(";"):
        k, raw = t.split(":")
        by[k].append(bytes.fromhex(raw))
    n = 0
    for kind, want in stored.items():
        sent = 0
        while sent < want:
            slots = big_free(g, kind)[:want - sent]
            if not slots:
                raise RuntimeError(f"no free {kind} slot")
            for slot in slots:
                big_put(s, kind, slot, by[kind][(n * 7) % len(by[kind])], n)
                n += 1
            g.run(2)
            for slot in slots:
                r = g.call("resident", send_category=BIG_KINDS[kind][3], send_slot=slot)["sent"]
                if r != 0:
                    raise RuntimeError(f"store {kind} {slot}: {r}")
                sent += 1
            g.run(2)
    if bag_full:
        for kind in ("blade", "shield", "armor"):
            for slot in big_free(g, kind):
                big_put(s, kind, slot, by[kind][(n * 11) % len(by[kind])], n)
                n += 1
        g.run(2)


STATS_LUA = """
local s = require("plan").stats.reachable
if not s then return "none" end
return string.format("%s,%s,%d,%s,%.4f,%.4f,%s,%s,%.4f,%.4f", tostring(s.first), tostring(s.total), s.ticks, tostring(s.total_ticks),
  s.work, s.longest or 0, tostring(s.rows), tostring(s.cached), s.work_wall or 0, s.longest_wall or 0)
"""


def plugin_stats(g):
    for p in g.call("lua", action="plugins")["plugins"]:
        if p["id"] == "rood.crafting":
            return p
    return {}


TIGHT_BUDGET_MS = 2  # plan_search's search_tight_budget: half the plugin budget (4 ms)


def search_open(s, look, limit=12000):
    """Make opened on Blades (classic: Setup > the plugin's row; modern: the Workshop tab's), until the planner's search is
    done: its stats {first, total, ticks, total_ticks, work, longest, rows, cached}, the frames drawn meanwhile, the vsyncs.
    work and longest are on the plugin budget's clock (its thread's CPU time, the host's excluded; Windows: real time), as
    the budget counts them; work_wall and longest_wall the real time, which takes in time the thread was off the CPU."""
    g = s.g
    lua(g, 'require("plan").stats = {}; return true')
    if look == "classic":
        s.o_setup()
        s.o_command(5)
    else:
        s.s_open()
        s.s_command(5)
    f0 = g.status()["presents"]
    n = 0
    orders = set()
    while n < limit:
        g.run(30)
        n += 30
        got = lua(g, STATS_LUA)
        orders.add(lua(g, ORDER_LUA))
        if got != "none" and got.split(",")[1] != "nil":
            break
    f1 = g.status()["presents"]
    first, total, ticks, total_ticks, work, longest, rows, cached, work_wall, longest_wall = got.split(",")
    return {"first": None if first == "nil" else float(first), "total": None if total == "nil" else float(total),
            "ticks": int(ticks), "work": float(work), "longest": float(longest), "work_wall": float(work_wall),
            "longest_wall": float(longest_wall),
            "rows": None if rows == "nil" else int(rows), "cached": cached == "true", "frames": f1 - f0, "vsyncs": n,
            "orders": sorted(orders)}


# The list's order (main.lua's plan.screen_order): "ok" where the rows shown are in the order a sort of them all gives,
# "pending" while its sort runs, "none" off Make, "out <place>" where not. ORDER_SET_LUA picks a sort first.
ORDER_LUA = 'local f = require("plan").screen_order return f and f() or "none"'
ORDER_SET_LUA = 'return require("plan").screen_order("%s")'


STATE_LUA = 'local f = require("plan").screen_state return f and f() or "none"'


def screen_state(g):
    page, cur, top, pending, key = lua(g, STATE_LUA).split("|")
    return {"page": page, "cur": int(cur), "top": int(top), "pending": pending == "pending", "key": key}


def pending_sort(s, check):
    """search_pending_focus / search_pending_page (classic Make, its list shown): a new sort held pending (the order's sort one
    piece a call); the cursor moved meanwhile stays on the row it was moved to once the sort ends; Any weapon opened while
    it runs: the sort is dropped there (the picker's cursor is left alone), and Make sorts again once back."""
    g = s.g
    lua(g, 'require("plan").order_one_piece = true; return true')
    try:
        lua(g, ORDER_SET_LUA % "name")
        g.run(3)
        held = screen_state(g)
        for _ in range(3):
            s.press("down", settle=4)
        moved = screen_state(g)
        lua(g, 'require("plan").order_one_piece = nil; return true')
        got = "pending"
        for _ in range(60):
            g.run(1)
            got = lua(g, ORDER_LUA)
            if got != "pending":
                break
        after = screen_state(g)
        check(held["pending"] and moved["pending"] and moved["key"] != held["key"] and after["key"] == moved["key"] and got == "ok",
              f"search_pending_focus: a sort pending ({held['pending']}, {moved['pending']}), the cursor moved from row {held['key']} "
              f"to {moved['key']}; once sorted the focus is on {after['key']} (the order {got})")
        lua(g, 'require("plan").order_one_piece = true; return true')
        lua(g, ORDER_SET_LUA % "stat")
        g.run(3)
        held = screen_state(g)
        s.press("r2", settle=6)
        g.run(4)
        away = screen_state(g)
        lua(g, 'require("plan").order_one_piece = nil; return true')
        g.run(20)
        still = screen_state(g)
        s.press("cross", settle=6)
        got = "pending"
        for _ in range(60):
            g.run(1)
            got = lua(g, ORDER_LUA)
            if got != "pending":
                break
        back = screen_state(g)
        check(held["pending"] and away["page"] == "any" and not still["pending"] and (still["cur"], still["top"]) == (away["cur"], away["top"])
              and back["page"] == "make" and got == "ok",
              f"search_pending_page: a sort pending ({held['pending']}), Any weapon opened ({away['page']}): the sort dropped there "
              f"({still['pending']}), the picker's cursor left alone ({away['cur']},{away['top']} -> {still['cur']},{still['top']}); "
              f"Make again ({back['page']}): the list in order ({got})")
    finally:
        lua(g, 'require("plan").order_one_piece = nil; return true')


ROUTES_LUA = 'local f = require("plan").screen_routes return f and f() or "none"'


def screen_routes(g):
    """The row open (its key), the other routes listed, the focused row's other routes, whether the row open is one of the
    rows now, and the focused row's key."""
    open_, subs, others, now, key = lua(g, ROUTES_LUA).split("|")
    return {"open": open_, "subs": int(subs), "others": int(others), "now": now == "true", "key": key}


def pending_right(s, check):
    """search_pending_right (classic Make, its list shown): a snapshot with every row a new table and more than look.merge_few
    of them changed (the order sorts them anew, held pending one piece a call); Right on a row with other routes meanwhile:
    once the sort ends its routes are listed under it, the row open is one of the rows now; Left closes them, Right opens them
    again."""
    g = s.g
    r = screen_routes(g)
    for _ in range(40):
        if r["others"] > 0:
            break
        s.press("down", settle=4)
        r = screen_routes(g)
    lua(g, 'require("plan").order_one_piece = true; return true')
    try:
        n = lua(g, 'return require("plan").screen_snapshot()')
        g.run(3)
        held = screen_state(g)
        s.press("right", settle=4)
        lua(g, 'require("plan").order_one_piece = nil; return true')
        st = held
        for _ in range(60):
            g.run(1)
            st = screen_state(g)
            if not st["pending"]:
                break
        after = screen_routes(g)
        s.press("left", settle=4)
        closed = screen_routes(g)
        s.press("right", settle=4)
        again = screen_routes(g)
        s.press("left", settle=4)
    finally:
        lua(g, 'require("plan").order_one_piece = nil; return true')
    check(isinstance(n, int) and n > 64 and r["others"] > 0 and held["pending"] and not st["pending"] and after["open"] == r["key"]
          and after["subs"] == r["others"] and after["now"] and closed["open"] == "none" and closed["subs"] == 0
          and again["subs"] == r["others"],
          f"search_pending_right: a snapshot of {n} new rows sorted pending ({held['pending']}), Right on row {r['key']} "
          f"({r['others']} other routes): once sorted ({not st['pending']}) row {after['open']} open, {after['subs']} routes "
          f"listed, one of the rows now ({after['now']}); Left: {closed['open']}, {closed['subs']}; Right again: {again['subs']}")


def order_after(g, pick):
    """The list's order once the sort `pick` ("name", "stat", "steps") is picked and its sort has ended."""
    got = lua(g, ORDER_SET_LUA % pick)
    for _ in range(60):
        g.run(1)
        got = lua(g, ORDER_LUA)
        if got != "pending":
            return got
    return got


def search_close(s, look):
    if look == "classic":
        s.o_close()
    else:
        s.s_close()


# A job's whole answer in words (each row's key, its best route's steps and its other routes' count), to compare two runs.
ANSWER_LUA = """
local out = {}
for _, row in ipairs(smoke_job.result) do
  local steps = {}
  for _, st in ipairs(row.best.steps) do
    steps[#steps + 1] = tostring(st.a.record) .. (st.a.storage and "s" or "") .. "+" .. tostring(st.b.record)
      .. (st.b.storage and "s" or "")
  end
  out[#out + 1] = row.key .. "=" .. table.concat(steps, ";") .. "#" .. #row.others
end
return table.concat(out, "|")
"""


def search_job(g, opts):
    """The reachable query run as a job a few small steps a call, the host's frames between (its collector runs there)."""
    lua(g, f'local plan = require("plan"); smoke_job = plan.start("reachable", plan.live_env(), {opts}); return true')
    for _ in range(40000):
        if lua(g, "for _ = 1, 2 do if smoke_job:step() then return true end end return false"):
            return lua(g, ANSWER_LUA), lua(g, "return smoke_job.version")
        g.run(1)
    raise RuntimeError("the search job did not finish")


def plan_search(card, out, env, check, shots=None):
    """The planner on a large inventory (the storage holding 104 blades, shields and armour, the bag's free slots filled):
      search_first_and_done   classic Make: the first rows are listed within a second of real time and the search ends
                              (search_done); every tick of it stays inside the plugin's budget (the longest under 4 ms), the
                              frames kept being drawn (one a vsync), no fault, and the host's collections of the plugin's
                              heap stay short (gc_max_ms)
      search_order            the list shown is in the order a sort of all its rows gives, at every look while the snapshots
                              come (each merged into the order kept, or sorted anew a piece at a time) and once By name, a
                              stat and the steps order are each picked
      search_pending_focus    a new sort held pending: the cursor moved meanwhile stays on its row once the sort ends
      search_pending_page     Any weapon opened while a sort is pending: the sort is dropped there, Make sorts again once back
      search_pending_right    Right while a snapshot of many changed rows is sorted pending: the routes open once it ends
      gc_step_after_reload    the reloaded plugin's collector steps at the host's size (gc_step_log2)
      search_cached           Make again, nothing changed: the answer is the cache's, at once, the same rows
      cursor_off_faded_rows   on that list, down past the rows shown and back: the focused row never carries a scroll mark
      info_parens             the words under INFORMATION seen on the way, and every row's route words, tags and their cuts: balanced,
                              unnested parentheses
      search_modern           the modern Workshop tab's Make, after the cache and what was learned are forgotten: the same
      search_streamed_whole   a job publishing snapshots often ends with the answer of one that publishes none, and
                              both with the screen's (a search's answer depends only on what it is asked of)
      search_tight_budget     classic Make again, cold, with the plugin budget halved (TIGHT_BUDGET_MS: a machine twice as slow,
                              or busy): the search ends with the same rows, no tick killed (the tick bounds its work by its budget)
      search_slow_piece       one 3 ms piece of the planner and of the order's sort (plan.slow_job_ms, slow_sort_ms): the room they
                              ask for decays and the search still ends, its list in order
    The timings are printed (run.py's log keeps them)."""
    s = Session("plan_search", out, card, plan_env(env, out), False)
    try:
        g = s.g
        g.call("ui_menu", modern=False)
        s.warp(*WORKSHOP)
        g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
        g.run(2)
        # (a reload makes the plugin's Lua state anew: its collector must take the host's step size again)
        g.call("lua", action="reload", plugin="rood.crafting")
        g.run(4)
        step = g.call("lua", action="budget")["config"].get("gc_step_log2")
        check(step is not None and plugin_stats(g).get("gc_step_log2") == step,
              f"gc_step_after_reload: the reloaded plugin's collector steps at the host's size ({plugin_stats(g).get('gc_step_log2')}, "
              f"the host's {step})")
        big_fill(s, BIG)
        lua(g, 'local plan = require("plan"); plan.forget(); plan.clear_cache(); return true')
        p0 = plugin_stats(g)
        cold = search_open(s, "classic")
        p1 = plugin_stats(g)
        print(f"search (classic, cold): {cold}", flush=True)
        check(cold["first"] is not None and cold["first"] < 1.0,
              f"search_first_and_done: the first rows within a second ({cold['first']} s)")
        check(cold["total"] is not None and (cold["rows"] or 0) > 500,
              f"search_done: the search ends with the list ({cold['total']} s, {cold['rows']} rows)")
        # (the budget is the game thread's CPU time; the stats' longest tick is real time, a loaded machine's included)
        check(cold["longest"] < 0.008 and p1.get("faults") == p0.get("faults") and p1.get("kills") == p0.get("kills"),
              f"search_first_and_done: every tick inside the budget (longest {cold['longest'] * 1000:.1f} ms on the budget's clock, "
              f"{cold['longest_wall'] * 1000:.1f} ms real; faults "
              f"{p0.get('faults')} -> {p1.get('faults')}, kills {p0.get('kills')} -> {p1.get('kills')})")
        check(cold["frames"] >= cold["vsyncs"] * 0.9,
              f"search_first_and_done: the frames kept coming ({cold['frames']} in {cold['vsyncs']} vsyncs)")
        check(p1.get("gc_max_ms", 99) < 8,
              f"search_first_and_done: the host's collections of the heap stay short (longest {p1.get('gc_max_ms')} ms)")
        picked = {pick: order_after(g, pick) for pick in ("name", "stat", "steps")}
        check("ok" in cold["orders"] and not [o for o in cold["orders"] if o not in ("ok", "pending", "none")]
              and all(v == "ok" for v in picked.values()),
              f"search_order: the list in a whole sort's order at every look while the snapshots came ({cold['orders']}) "
              f"and after each sort picked ({picked})")
        pending_sort(s, check)
        pending_right(s, check)
        search_close(s, "classic")
        again = search_open(s, "classic")
        print(f"search (classic, cached): {again}", flush=True)
        check(again["cached"] and again["rows"] == cold["rows"] and again["total"] < 0.5,
              f"search_cached: the cache answers ({again['cached']}, {again['rows']} rows, {again['total']} s)")
        list_edges(s, check)
        info_parens(g, check)
        search_close(s, "classic")
        lua(g, 'local plan = require("plan"); plan.forget(); plan.clear_cache(); return true')
        g.call("ui_menu", modern=True)
        g.run(4)
        p2 = plugin_stats(g)
        modern = search_open(s, "modern")
        p3 = plugin_stats(g)
        print(f"search (modern, cold): {modern}", flush=True)
        check(modern["first"] is not None and modern["first"] < 1.0 and modern["rows"] == cold["rows"]
              and modern["longest"] < 0.008 and p3.get("kills") == p2.get("kills") and p3.get("faults") == p2.get("faults")
              and modern["frames"] >= modern["vsyncs"] * 0.9,
              f"search_modern: the same search in the modern look ({modern})")
        search_close(s, "modern")
        g.call("ui_menu", modern=False)
        g.run(4)
        lua(g, 'require("plan").clear_cache(); return true')
        streamed, versions = search_job(g, "{ slice = 200, stream_s = 0.01, stream_growth = 1.2 }")
        lua(g, 'require("plan").clear_cache(); return true')
        whole, whole_versions = search_job(g, "{ slice = 200, stream_s = 1e9 }")
        check(streamed == whole and versions > whole_versions and len(whole.split("|")) == cold["rows"],
              f"search_streamed_whole: {versions} snapshots end in the answer of {whole_versions} "
              f"({len(streamed.split('|'))} and {len(whole.split('|'))} rows)")
        # (a slower or busier machine: each instruction costs more of the budget. Halving the budget is the same tick on a machine
        # twice as slow: the tick bounds its own work by what is left of its budget (rood.clock.budget), so it does fewer pieces a
        # tick and the search still ends, no handler killed)
        tight = TIGHT_BUDGET_MS
        normal = g.call("lua", action="budget")["config"]["budget_ms"]
        lua(g, 'local plan = require("plan"); plan.forget(); plan.clear_cache(); return true')
        p4 = plugin_stats(g)
        g.call("lua", action="budget", budget_ms=tight)
        try:
            slow = search_open(s, "classic", limit=30000)
        finally:
            g.call("lua", action="budget", budget_ms=normal)
        p5 = plugin_stats(g)
        print(f"search (classic, cold, a {tight} ms budget): {slow}", flush=True)
        check(slow["rows"] == cold["rows"] and p5.get("kills") == p4.get("kills") and p5.get("faults") == p4.get("faults"),
              f"search_tight_budget: with the budget {tight} ms (a machine {normal / tight:.0f} times as slow) the search ends with the "
              f"same rows, no tick killed ({slow['rows']} rows, kills {p4.get('kills')} -> {p5.get('kills')}, faults "
              f"{p4.get('faults')} -> {p5.get('faults')})")
        search_close(s, "classic")
        # (one slow piece, of a planner job and of the order's sort: the room they ask for decays, the search ends)
        lua(g, 'local plan = require("plan"); plan.forget(); plan.clear_cache(); plan.slow_job_ms, plan.slow_sort_ms = 3, 3; '
               'plan.slow_job_seen, plan.slow_sort_seen = nil, nil; return true')
        p6 = plugin_stats(g)
        slowed = search_open(s, "classic")
        p7 = plugin_stats(g)
        seen = lua(g, 'local plan = require("plan"); return tostring(plan.slow_job_seen) .. "," .. tostring(plan.slow_sort_seen)')
        order = order_after(g, "steps")
        print(f"search (classic, cold, a slow piece of each): {slowed}", flush=True)
        check(slowed["rows"] == cold["rows"] and seen == "true,true" and order == "ok" and p7.get("kills") == p6.get("kills"),
              f"search_slow_piece: one 3 ms piece of the planner and of the sort, and the search still ends, its list in order "
              f"({slowed['rows']} rows, slowed {seen}, order {order}, kills {p6.get('kills')} -> {p7.get('kills')})")
        search_close(s, "classic")
    finally:
        s.close()
    if shots:
        search_shots(card, out, env, shots, check)


def classic_list(g):
    """The classic Make list's rows in the panel's last frame: (y, selected, scroll mark (1 more above, 2 more below)), and the
    information box's words."""
    cmds = g.call("hud", action="stats")["panel_last"]
    rows = sorted((c["y"], (c.get("word", 0) >> 16) & 255, (c.get("fields", 0) >> 16) & 255)
                  for c in cmds if c["type"] == "menu_item" and c["y"] >= 34)
    info = [c.get("text") or "" for c in cmds if c["type"] == "information"]
    return rows, info


def parens_ok(text):
    """Balanced and never nested."""
    depth = 0
    for ch in text:
        if ch in "()":
            depth += 1 if ch == "(" else -1
            if depth < 0 or depth > 1:
                return False
    return depth == 0


def list_edges(s, check, moves=12):
    """cursor_off_faded_rows (classic Make, a list longer than its rows): down past the rows shown and back up, the focused row is never
    the faded first row (more above) or the faded last one (more below): the list scrolls first. The words under INFORMATION seen
    on the way are checked too (info_parens)."""
    g = s.g
    bad, seen, texts = [], 0, set()
    for button in ("down",) * moves + ("up",) * moves:
        s.press(button, settle=6)
        g.run(4)
        rows, info = classic_list(g)
        texts.update(info)
        cur = [r for r in rows if r[1] == 1]
        seen += 1 if any(r[2] for r in rows) else 0
        if len(cur) != 1 or cur[0][2] != 0:
            bad.append((button, rows))
    check(not bad and seen > moves, f"cursor_off_faded_rows (classic): the cursor never on a row with a scroll mark "
          f"({seen} frames with marks; bad {bad[:2]})")
    wrong = [t for t in texts if not parens_ok(t)]
    check(texts and not wrong, f"info_parens (classic): the words under INFORMATION on the way ({len(texts)}) have balanced, "
          f"unnested parentheses (wrong {wrong[:3]})")


# Every Make row's words the screens can write (the route, its tags, the cut line of the INFORMATION box): balanced, unnested.
PARENS_LUA = """
local plan, S, L = require("plan"), require("screens"), require("look")
local CL = setmetatable({}, { __index = function(_, k) local v = L.classic[k]; if v == nil then v = L[k] end; return v end })
local ML = setmetatable({}, { __index = function(_, k) local v = L.modern[k]; if v == nil then v = L[k] end; return v end })
local hit = plan.cached(plan.digest(plan.live_env(), "reachable"))
if not hit then return "no answer" end
local bad, n = {}, 0
local function test(text)
  n = n + 1
  if not S.parens_ok(text) and #bad < 3 then bad[#bad + 1] = text end
end
for _, row in ipairs(hit.result) do
  local list = { row.best }
  for _, o in ipairs(row.others) do list[#list + 1] = o end
  for _, r in ipairs(list) do
    test(S.route_text(CL, r))
    test(S.route_text(ML, r))
    local tag = S.tag_of(CL, r) .. ", " .. string.format(CL.others_info, #row.others)
    test(tag)
    -- the box's cut inside each parenthesis (a cut elsewhere leaves none open), then what close_cut leaves of it
    local words = S.route_text(CL, r) .. " " .. tag
    local k = words:find("(", 1, true)
    while k do
      local lines = { words:sub(1, k + 2) .. CL.ellipsis }
      S.close_cut(lines, CL.ellipsis)
      test(table.concat(lines, " "))
      k = words:find("(", k + 1, true)
    end
  end
end
return n .. "|" .. table.concat(bad, "|")
"""


def info_parens(g, check):
    """info_parens: every Make row's route words (classic and modern), its tags and any cut of them close_cut leaves."""
    got = lua(g, PARENS_LUA)
    n, _, bad = got.partition("|")
    check(n.isdigit() and int(n) > 1000 and not bad, f"info_parens: every row's words ({n}) have balanced, unnested parentheses "
          f"(wrong: {bad[:300]})")


def search_shots(card, out, env, shots, check):
    """The cue while the list fills, at 4K, both looks (pictures: crafting-search-classic.png, crafting-search-modern.png):
    the first rows are listed and the search still runs."""
    for look in ("classic", "modern"):
        s = Session(f"search_shot_{look}", out, card, plan_env(dict(env, ROOD_WINDOW="3840x2160"), out), False)
        try:
            g = s.g
            g.call("ui_menu", modern=False)
            g.call("settings", apply="ui_text font")
            g.call("settings", apply="ui_text_field sdf")
            s.warp(*WORKSHOP)
            g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
            g.run(2)
            big_fill(s, BIG)
            g.call("ui_menu", modern=look == "modern")
            g.run(4)
            lua(g, 'local plan = require("plan"); plan.forget(); plan.clear_cache(); plan.stats = {}; return true')
            if look == "classic":
                s.o_setup()
                s.o_command(5)
            else:
                s.s_open()
                s.s_command(5)
            for _ in range(200):
                g.run(4)
                got = lua(g, STATS_LUA)
                if got != "none" and got.split(",")[0] != "nil":
                    break
            g.run(30)
            busy = lua(g, STATS_LUA).split(",")[1] == "nil"
            path = shots / f"crafting-search-{look}.png"
            g.present_screenshot(path)
            check(busy and path.exists(), f"search_cue_{look}: a picture while the list fills ({path.name}, searching {busy})")
        finally:
            s.close()


ROOM_LUA = """
local plan, run = require("plan"), require("run")
local best
for _, row in ipairs(smoke_job.result) do
  local list = { row.best }
  for _, o in ipairs(row.others) do list[#list + 1] = o end
  for _, r in ipairs(list) do
    if r.result.kind == "blade" and r.storage == 1 and #r.steps == 1 and r.special == 0 and r.missing == 0
      and #r.fetch_weapons == 0 then best = best or r end
  end
end
if not best then return "none" end
ROUTE = best
local ok, why, kind = run.preflight(run.live_env(), best, "loose")
return tostring(ok) .. "," .. tostring(why) .. "," .. tostring(kind)
"""

COUNTS_LUA = """
local c = rood.game.inventory().counts.blades
local s = rood.game.storage_counts()
return c.count .. "," .. c.capacity .. "," .. (s and (s.blades.count .. "," .. s.blades.capacity) or "nil,nil")
"""


def route_overflow(card, out, env, check):
    """A route that fetches a stored blade, with the bag's blades full (pc/plugins/rood.crafting/run.lua's overflow):
      overflow_to_storage     the pre-flight passes; the runner sends a blade the route does not use to storage, fetches,
                              combines: done, one blade record free (the combine's second), the storage's count the same
      storage_full_refused    the same with the container's blades at its capacity (setting container_capacity): the
                              pre-flight says the bag and the storage are full (storage_full), and so does the runner, having
                              changed nothing"""
    for case in ("overflow", "full"):
        s = Session(f"route_{case}", out, card, plan_env(env, out), False)
        try:
            g = s.g
            g.call("ui_menu", modern=False)
            s.warp(*WORKSHOP)
            g.call("lua", action="enable", plugin="rood.crafting", enabled=True)
            g.run(2)
            big_fill(s, {"blade": 4})
            before = lua(g, COUNTS_LUA).split(",")
            if case == "full":
                g.call("settings", apply=f"container_capacity {before[2]}")
                g.run(2)
                before = lua(g, COUNTS_LUA).split(",")
            if not check(before[0] == before[1], f"route_{case}: the bag's blades are full ({before})"):
                continue
            plan_job(g, REACHABLE, "return true")
            got = lua(g, ROOM_LUA).split(",")
            if not check(got[0] != "none", f"route_{case}: a one-step route with a stored blade is listed ({got})"):
                continue
            lua(g, START_LUA.replace("AFTER", "loose"))
            states = []
            for _ in range(200):
                g.run(2)
                st = g.call("lua", action="eval", plugin="rood.crafting", acting=True, code=TICK_LUA)["results"]
                states.append(st)
                if st[0] != "running":
                    break
            after = lua(g, COUNTS_LUA).split(",")
            log = states[-1][2] if states else ""
            stored = lua(g, "return R.stored or 0")
            if case == "overflow":
                check(got[0] == "true", f"overflow_to_storage: the pre-flight passes on a full bag ({got})")
                check(states and states[-1][0] == "done" and log.startswith("container.store_bag_item;container.fetch;workshop.combine")
                      and stored == 1,
                      f"overflow_to_storage: stored, fetched, combined ({states[-1] if states else None}, {stored} stored)")
                # (one sent, one fetched, the combine clears its second: a record free; the storage gave one, took one)
                check(int(after[0]) == int(before[1]) - 1 and int(after[2]) == int(before[2]),
                      f"overflow_to_storage: one blade record free, the storage's count the same ({before} -> {after})")
            else:
                check(got[0] == "nil" and got[2] == "storage_full",
                      f"storage_full_refused: the pre-flight says both are full ({got})")
                check(states and states[-1][0] == "stopped" and states[-1][1] == "storage_full" and log == "",
                      f"storage_full_refused: the runner stops, nothing run ({states[-1] if states else None})")
                check(after == before, f"storage_full_refused: the bag and storage unchanged ({before} -> {after})")
        finally:
            s.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep logs here")
    parser.add_argument("--shots", help="keep the craft_screens pictures here (not committed: the captures are scratch)")
    parser.add_argument("--only", choices=("screens", "plan_unit", "plan_live", "routes", "craft_screens", "search",
                                            "overflow"),
                        help="screens: only the menu.workshop_screen hook's checks; plan_unit: only the planner's and "
                             "runner's Lua tests; routes: only the route runner's live checks; craft_screens: only the "
                             "crafting screens'; search: the planner on a large inventory (--shots: its 4K pictures); "
                             "overflow: a full bag's route through the storage")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "crafting").resolve()
    out.mkdir(parents=True, exist_ok=True)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(lights), "ROOD_GI": "0"}
    if not os.environ.get("ROOD_OUT"):
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []
    t0 = time.monotonic()

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    # rood.crafting replaced rood.craftbook: nothing of the old plugin is left in the code, tests or user docs
    # (the design and plan docs under pc/docs/plans name it historically and stay as they are)
    hunt = subprocess.run(["grep", "-rIil", "craftbook", "pc/src", "pc/plugins", "pc/tests", "pc/docs/Extensions.md",
                           "README.md", "--exclude=crafting_smoke.py"], cwd=ROOT, capture_output=True, text=True)
    left = hunt.stdout.split()
    # (grep ends 1 when it found nothing, 0 when it did, 2 when it could not read a path: that is no answer, not a pass)
    check(hunt.returncode == 1 and not left,
          f"no craftbook anywhere in pc/src, pc/plugins, pc/tests, Extensions.md, README (grep {hunt.returncode}: {left or hunt.stderr.strip()})")

    with cf.card_guard(out / "cards", source=args.card) as cards:
        card = out / "card1.mcd"
        save_copy(cards.card1, card)
        if args.only == "routes":
            routes(cards, card, out, env, check)
            print(f"FAIL: {len(failures)} check(s)" if failures else "PASS")
            return 1 if failures else 0
        if args.only == "craft_screens":
            shots = pathlib.Path(args.shots).resolve() if args.shots else None
            if shots:
                shots.mkdir(parents=True, exist_ok=True)
            craft_screens(cards, card, out, env, shots, check)
            print(f"FAIL: {len(failures)} check(s)" if failures else "PASS")
            return 1 if failures else 0
        if args.only in ("search", "overflow"):
            if args.only == "search":
                shots = pathlib.Path(args.shots).resolve() if args.shots else None
                if shots:
                    shots.mkdir(parents=True, exist_ok=True)
                plan_search(card, out, env, check, shots)
            else:
                route_overflow(card, out, env, check)
            print(f"FAIL: {len(failures)} check(s)" if failures else "PASS")
            return 1 if failures else 0
        if args.only in ("plan_unit", "plan_live"):
            (plan_unit if args.only == "plan_unit" else plan_live)(card, out, env, check)
            print(f"FAIL: {len(failures)} check(s)" if failures else "PASS")
            return 1 if failures else 0
        if args.only == "screens":
            probe = Session("records", out, card, env, False)
            try:
                probe.g.call("ui_menu", modern=False)
                probe.prepare()
                rec = records(probe.bag())
            finally:
                probe.close()
            if rec is None:
                print("SKIP: the card lacks the records")
                return 77
            screens(cards, card, out, env, rec, check)
            print(f"total {time.monotonic() - t0:.0f} s")
            print(f"FAIL: {len(failures)} check(s)" if failures else "PASS")
            return 1 if failures else 0
        plan_unit(card, out, env, check)
        plan_live(card, out, env, check)
        save_copy(cards.card1, card)
        plan_search(card, out, env, check)
        save_copy(cards.card1, card)
        route_overflow(card, out, env, check)
        save_copy(cards.card1, card)
        routes(cards, card, out, env, check)
        save_copy(cards.card1, card)
        result = process_b(card, out, env, check)
        if result is None:
            print("SKIP: the card needs an equipped weapon and shield, two more weapons, a second shield, two unworn armor "
                  "pieces and free blade, grip and weapon slots")
            return 77
        want, rec, fetched_bag, fetched = result
        print(f"effects: {time.monotonic() - t0:.0f} s", flush=True)
        save_copy(cards.card1, card)
        got = process_a(card, out, env, rec, fetched_bag, fetched)
        for name, w, d in zip(STEPS, want, got):
            rest = diff(w, d)
            check(not rest, f"{name}: the bag, its lists and Ashley's record equal the original's"
                  + (f" ({describe(w, d, rest)})" if rest else ""))
        print(f"parity: {time.monotonic() - t0:.0f} s", flush=True)

        # container.fetch against MENUD
        probe = out / "container_ops_probe"
        cf.build_probe(probe)
        uc.PROBE[:] = [probe]
        layout = cf.container_layout(probe=probe)
        uc.LAYOUT.update(layout)
        uc.storage_map(layout)
        fixture = container_saves(out, cards.card1)
        wb = fetch_b(fixture, out, env, check)
        wa = fetch_a(fixture, out)
        rest = diff({"inventory": wa[0], "indices": wa[1]}, {"inventory": wb[0], "indices": wb[1]})
        check(not rest, "fetch parity: the bag and its lists equal MENUD's take-out"
              + (f" ({describe({'inventory': wa[0], 'indices': wa[1]}, {'inventory': wb[0], 'indices': wb[1]}, rest)})"
                 if rest else ""))
        check(wa[2] == wb[2] and wb[2] != 0, f"fetch parity: containerEmpty set after the last item, as MENUD ({wa[2]:#x}, {wb[2]:#x})")
        check(wa[3] == wb[3], f"fetch parity: the container's counts equal MENUD's ({wa[3]}, {wb[3]})")
        screens(cards, card, out, env, rec, check)
        print(f"screens: {time.monotonic() - t0:.0f} s", flush=True)
    print(f"total {time.monotonic() - t0:.0f} s")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
