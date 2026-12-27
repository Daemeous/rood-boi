#!/usr/bin/env python3
"""The classic menus' text is the typography's, drawn by native presenters at rest as in motion (pc/docs/plans/2026-12-21-text-census.md).

    python3 pc/tests/text_native_smoke.py [--screens command,items_misc,...] [--out DIR]

The text census (pc/tools/text_census.py, the RPC item_census) tells each frame's glyphs of the game's font pages and word pictures apart:
free (the game's own quad is drawn, at the game's rate in PS1 screen space: the PS1 way) or claimed (a native presenter's record holds it and
draws it from data at the display's rate). Each screen of the tour (one game a screen, from the save room, the classic menus, ui_text font)
opens to rest and is counted over 60 vsyncs; every site of a CHECKED group that draws a free glyph fails, named by its group below (what the player sees), its
game functions (the printer and its two callers) and its text's length. The sites with no free glyph are listed (INFO) with what holds them.

Each screen's glyphs are also its printers' (B8): every glyph item carries the tag its printer set (draw_items.h pc_item_text), naming the
character and style the texels show (the census's tags: none untagged, no code point or style other than the font page's). And the game's
state does not depend on the typography: from a mark at rest, 120 vsyncs of state digests with ui_text font are compared with the same
vsyncs under ui_text original (the frame's draw items and their tags included: they are saved state). What the host draws through the
game's printers does not move that state either: on the command menu and the status screen, the same with rood.classic claiming every
kind as with the game drawing them, and with the parity gate's copy as without (the draw items left out: the host's own). The time
attack's timer, claimed and drawn by the game, has one owner: the text record holds its 8 glyphs by their printer's tags; the same
state proofs run on it.

Game text is never printed in full: a site's text is shown as its length. SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import re
import sys
import tempfile

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


# The groups of text sites (what the player sees), by the site's name "printer < caller < caller": the first that matches names a site.
GROUPS = [
    ("menu rows", re.compile(r"(vs_battle_printVariableWidthFontChar|vs_battle_renderTextRawColor) < vs_battle_renderMenuItem")),
    ("numbers", re.compile(r"vs_mainMenu_renderIntColor|render_digit|renderDigit")),
    ("small capitals (stat and class words, headings, limb names, captions, clock, NEXT, SORT)", re.compile(r"^vs_battle_renderTextRawColor")),
    ("font text (info box lines, slider numbers, info lines)", re.compile(r"vs_battle_printVariableWidthFontChar")),
]


# The groups the smoke holds to no free glyph (all of them); one left out is listed (LEFT) until a presenter holds it.
CHECKED = {name for name, _ in GROUPS} | {"other text (word pictures, markers)"}


def group_of(site):
    for name, pattern in GROUPS:
        if pattern.search(site):
            return name
    return "other text (word pictures, markers)"


def tour():
    """(screen, opener) of the menus the census found PS1-style text on."""
    import text_census as TC
    import classic_parity as cp
    import menu_edges_tour_smoke as T
    os.environ.pop("ROOD_TEST_SNAPSHOTS", None)  # (the tour's import turns save states off: the checkpoints resume theirs here)
    steps = [(name, T.SCREENS[name][0]) for name in (
        "command", "items_misc", "items_weapons", "items_status_view", "equip_list", "status", "status_equipment", "status_detail",
        "abilities", "abilities_list", "data", "option_list", "option_page", "quick_list")]

    def map_(g):
        cp.map_open(g)
        g.run(40)

    def score(g):
        cp.score_open(g)
        g.run(30)

    def manual(g):
        cp.manual_open(g)
        g.run(30)
    steps += [("map", map_), ("score", score), ("manual", manual),
              ("container", lambda g: (cp.storage_open(g), g.run(30))), ("loot", lambda g: (cp.loot_open(g), g.run(30))),
              ("workshop", lambda g: (cp.workshop_setup_open(g), g.run(30)))]

    def sphere(g):
        """Zone 9 room 18's enemies, the weapon drawn, one brought near, the targeting sphere opened: its limb list beside the enemy."""
        import present_steps as PS
        TC.warp(g, 9, 18, enemies=True)
        g.press("circle", 3, 30)
        g.run(560)
        PS.enemy_near(g)
        g.store("randIndex", 0)
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(40)
    steps.append(("target sphere", sphere))

    def timer(claimed):
        """The time attack's timer (5BF94.c _renderTimer) at 12:34:56 over the save room's field: drawn by rood.classic's claim (the
        host re-emitting it through the game's printer) or by the game."""
        def open_(g):
            if not claimed:
                g.call("settings", apply=["hud_classic_timer 0"])
            cp.timer_fixture(g, 12, 34, 56)
            g.run(30)
        return open_
    steps += [("timer", timer(True)), ("timer_game", timer(False))]
    return TC, steps


def state_proof(TC, out, name, opener):
    """From a mark at rest on the screen: 120 vsyncs' state digests under ui_text font, then the same under ui_text original."""
    import classic_parity as cp
    game = TC.Game(out, "state", "save_room")
    try:
        g = game.g
        opener(g)
        g.run(10)
        g.mark()
        masks = [m for m in cp.state_masks(g) if m.get("path") != "pc_item_frame"] + [{"path": "help.since"}]
        g.digest("record", ticks=120, masks=masks)
        g.until(lambda: g.digest("result")["recorded"] >= 120, guard=120, what="the digest recorded")
        g.rewind()
        g.call("settings", apply=["ui_text original"])
        g.digest("compare")
        g.until(lambda: g.digest("result")["ticks"] >= 120, guard=120, what="the digest compared")
        r = g.digest("result")
        check(r.get("error") == 0 and r.get("first_tick") == -1 and r.get("ticks") == r.get("recorded"),
              f"{name}: state under ui_text original is the state under font ({r.get('ticks')} of {r.get('recorded')} vsyncs; first "
              f"difference {r.get('first_tick')} {r.get('first_pages')})")
    finally:
        game.close()


def host_proof(TC, out, name, opener, what, before, after):
    """From a mark at rest: 120 vsyncs' state digests with `before` applied, then the same with `after` (each a function of the game),
    the frame's draw items left out (what the host draws is its items: they differ by design); the game's printers' text state (the
    string serial, the pen: saved state) must not move for what the host draws."""
    import classic_parity as cp
    game = TC.Game(out, "host", "save_room")
    try:
        g = game.g
        opener(g)
        g.run(10)
        before(g)
        g.run(2)
        g.mark()
        masks = cp.state_masks(g) + [{"path": "help.since"}]
        g.digest("record", ticks=120, masks=masks)
        g.until(lambda: g.digest("result")["recorded"] >= 120, guard=120, what="the digest recorded")
        g.rewind()
        after(g)
        g.digest("compare")
        g.until(lambda: g.digest("result")["ticks"] >= 120, guard=120, what="the digest compared")
        r = g.digest("result")
        check(r.get("error") == 0 and r.get("first_tick") == -1 and r.get("ticks") == r.get("recorded"),
              f"{name}: state {what} is the same ({r.get('ticks')} of {r.get('recorded')} vsyncs; first difference {r.get('first_tick')} "
              f"{r.get('first_pages')})")
    finally:
        game.close()


def classic_kinds(g):
    return sorted(g.call("hud", action="stats")["kinds"])


def host_proofs(TC, out, name, opener):
    """The game's text state with rood.classic claiming every kind and with the game drawing them; with the parity gate's shadow copy
    and without."""
    host_proof(TC, out, name, opener, "with rood.classic's claims and with the game drawing",
               lambda g: None, lambda g: g.call("settings", apply=[f"hud_classic_{k} 0" for k in classic_kinds(g)]))
    host_proof(TC, out, name, opener, "with the parity gate's copy and without",
               lambda g: g.call("classic", parity=True, reset=True), lambda g: g.call("classic", parity=False))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--screens", help="comma-separated (default: all)")
    ap.add_argument("--out", help="the games' directories (default: a temporary one)")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no test card")
        return 77
    TC, steps = tour()
    if args.screens:
        want = args.screens.split(",")
        steps = [s for s in steps if s[0] in want]
    from rood_rpc import BINARY
    import effect_census as EC
    table = EC.symbols(BINARY)
    out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="text-native-"))
    out.mkdir(parents=True, exist_ok=True)
    for name, opener in steps:
        got = TC.screens(out, "menus", "save_room", [(name, opener, 60)])
        if not check(name in got, f"{name}: the screen opens"):
            continue
        frames, rows = TC.text_rows(got[name], table)
        check(frames > 0, f"{name}: {frames} frames counted")
        tags = got[name].get("tags", {})
        check(tags.get("glyphs", 0) > 0 and tags.get("tagged") == tags.get("glyphs") and not tags.get("cp_differ") and not tags.get("style_differ"),
              f"{name}: every glyph is its printer's ({tags.get('tagged')} of {tags.get('glyphs')} tagged; code points other than the page's "
              f"{tags.get('cp_differ')}, styles {tags.get('style_differ')}; first {tags.get('cp_samples', [])[:3]})")
        for r in rows:
            if r.get("untagged"):
                check(False, f"{name}: {r['site']}: {r['untagged']} glyphs no printer tagged")
        check(not got[name].get("lost") and not got[name].get("untold_glyphs"),
              f"{name}: every site that drew glyphs is told (lost {got[name].get('lost')}, untold {got[name].get('untold_glyphs')})")
        for r in rows:
            group = group_of(r["site"])
            line = (f"{name}: {r['site']} free {r['free_per_frame']} claimed {r['claimed_per_frame']} a frame "
                    f"(share {r['share']}, text {len(r['text'])} chars)")
            if r["free_per_frame"] and group in CHECKED:
                check(False, f"[{group}] {line}")
            elif r["free_per_frame"]:
                print(f"LEFT: [{group}] {line}", flush=True)
            else:
                print(f"INFO: [{group}] {line} (record: {TC.CLAIMS.get(abs(r['claim']), r['claim'])})", flush=True)
        if name.startswith("timer"):  # (one owner of the timer's glyphs, claimed or not: the text record, by its printer's tags)
            held = [r for r in rows if r["site"] in ("vs_battle_renderTextRawColor",  # (the claim's draw: the host calls the printer)
                                                     "vs_battle_renderTextRawColor < vs_menu_updateTextBoxes < vs_battle_exec")]
            check(held and all(TC.CLAIMS.get(abs(r["claim"]), r["claim"]) == "text" and r["claimed_per_frame"] == 8 for r in held),
                  f"{name}: the timer's 8 glyphs are held by the text record "
                  f"({[(TC.CLAIMS.get(abs(r['claim']), r['claim']), r['claimed_per_frame']) for r in held]})")
        if name != "option_page":  # (our Graphics page shows the typography's own row: under ui_text original it reads otherwise, by design)
            state_proof(TC, out, name, opener)
    for name, opener in steps:
        if name in ("command", "status", "timer"):  # (the field's HUD and a menu's: the claimed kinds' printers, the panels)
            host_proofs(TC, out, name, opener)
    print(f"\n{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
