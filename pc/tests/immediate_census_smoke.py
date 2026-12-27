#!/usr/bin/env python3
"""The draws made at once into a frame buffer, by the game code that makes them (the B7 plan, pc/docs/plans/2026-12-22-off-the-ps1-remaining.md).

    python3 pc/tests/immediate_census_smoke.py [--out DIR] [--json FILE]

The RPC immediate_census (draw_items.c) counts each draw made at once (pc_frame_immediate: vs_now_end; pc_frame_immediate_run: rood.classic's
draws at once; pc_frame_immediate_words) by the callers that made it: draws, items, the vsyncs it drew in, its subtractive and additive items,
the draws rood.classic's claim took, and the box of VRAM it drew in. It marks that VRAM, and counts each game read of VRAM (StoreImage, a
frame read) with the marked blocks it touched: a read that touches them reads what a draw at once put there.

Three games: the title (its screen, its menu, LOAD's list of saves walked, the first save loaded), the title's LOAD drawn by the game
(rood.classic's file-screen claim off: every file-menu draw the game's own) and the save room (MENU7's Data list of
saves, left, then the soft reset's fade). Each site is named by the function that made the draw (the draw's own return address: exact, not a word found on the
stack), a game function or the host's. Every site must be one of
SITES (what B7 moves off the frame buffer, one by one), and drawn as SITES says (KEPT: none into VRAM at once; NOW: some); a site not in it fails, as does a site of SITES the routes never reach (named, so
the list stays the census). The reads that touch drawn blocks are listed with their callers (READS: what B7 replaces with the picture the
game really reads for). SKIP (77) without the pinned test card."""
import argparse
import json
import os
import re
import pathlib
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


# The callers that are the census's own plumbing (the draw at once and its helpers), never a site's name.
PLUMBING = ("imm_", "census_", "pc_frame_immediate", "pc_draw_immediate", "vs_now_", "pc_frame_rewind", "pc_ui_window_now",
            "classic_packets", "immediate_packets", "pc_hud_", "pc_classic_", "classic_finish", "lua", "Lua", "luaV_", "luaD_", "?")

# The sites the routes reach (filled from the census on the B7 base, 8779e1a3d), each with what B7 has made of it: KEPT, its draws are drawn
# as items (pc_frame_immediate_keep: every draw kept, or taken by rood.classic's claim; none lowered to a packet drawn at once); NOW, still drawn
# at once (a later step).
KEPT, NOW = "kept", "now"
SITES = {
    # TITLE 22C.c: the title's menu over the two pictures it copies, in the frame buffer drawn (x 512 up), and its subtractive fade there
    # (vs_title_exec): the frame's items (B7 S3)
    "_drawTitleMenuBuffer": KEPT, "vs_title_exec": KEPT,
    # the file menu (TITLE 22C.c and MENU7 260.c: one code): the frame's items (B7 S2)
    "_drawFileMenu": KEPT, "_drawFileMenuBg": KEPT, "_drawFileMenuElement": KEPT, "_drawHPMP": KEPT, "_drawInteger": KEPT,
    "_renderInteger": KEPT, "_printCharacter": KEPT,
    # main.c: the soft reset's fade (subtracting from the frame buffer, B7 S4)
    "_drawResetFade": KEPT,
    # the host: rood.classic's own draws at once (hud_bridge.c), on these routes its file-screen claim's alone
    "(host) immediate_packets_drawn": KEPT,
}

# The game reads of VRAM that touch what a draw at once drew, by their nearest game function (none on the B7 base).
READS = {}


# A game function: the decomp's (vs_*, func_*, and a program's own statics, _name). The stack scan also finds stale host return addresses
# (the renderer, the shader compiler, the overlay): never a site's name.
GAME = re.compile(r"^(vs_|func_|_[a-z][A-Za-z0-9]*$)")


def name(table, chain):
    """A site's name: the function that made the draw at once (its return address into the draw's entry, exact): a game function, else
    "(host) " and the host's function (rood.classic's draws at once: hud_bridge.c's)."""
    import effect_census as EC
    first = (EC.name_of(table, chain[0]) if chain else "?").split(".")[0]  # (less a compiler's clone suffix: .constprop.0, .isra.0)
    return first if GAME.match(first) and not any(first.startswith(p) for p in PLUMBING) else "(host) " + first


def census(g):
    return g.call("immediate_census")


def route_title(out, card):
    """The title: its screen, Start (the menu), Continue (LOAD's list of saves, walked past the last page and back), the first save loaded."""
    from checkpoints import launch_at
    g = launch_at("title", card=str(card), fast=True, log=out / "game-title.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("immediate_census", on=True, reset=True)
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for b in ("down",) * 17 + ("up",) * 17:
            g.press(b, vsyncs=3, settle=4)
        g.press("circle", vsyncs=3, settle=0)
        g.until(lambda: g.state().get("zone") is not None, step=2, guard=600, what="the save loaded")
        g.run(200)
        return census(g)
    finally:
        g.close()


def route_title_game(out, card):
    """The title's LOAD drawn by the game (rood.classic's file-screen claim off: hud_classic_file_menu, hud_classic_file_element), its list
    walked: the file menu's own draws, none taken by a claim."""
    from checkpoints import launch_at
    g = launch_at("title", card=str(card), fast=True, log=out / "game-title-game.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("settings", apply=["hud_classic_file_menu 0", "hud_classic_file_element 0"])
        g.call("immediate_census", on=True, reset=True)
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for b in ("down",) * 4 + ("up",) * 4:
            g.press(b, vsyncs=3, settle=6)
        g.run(40)
        reply = census(g)
        g.call("settings", apply=["hud_classic_file_menu 1", "hud_classic_file_element 1"])
        return reply
    finally:
        g.close()


def route_room(out, card):
    """The save room: MENU7's Data list of saves, left; then the soft reset's fade out of the room."""
    from checkpoints import launch_at
    import classic_parity as cp
    from title_fade_smoke import RESET_CHORD
    g = launch_at("save_room", card=str(card), fast=True, log=out / "game-room.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("immediate_census", on=True, reset=True)
        cp.data_files_open(g)
        g.run(20)
        g.call("input", buttons=["cross"], vsyncs=3)
        g.run(80)
        g.call("input", buttons=["triangle"], vsyncs=3)  # (out of the menus to the room)
        g.run(60)
        g.call("input", buttons=RESET_CHORD, vsyncs=2)
        g.run(40)
        return census(g)
    finally:
        g.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out", help="the games' directory (default: a temporary one)")
    ap.add_argument("--json", help="write the census here")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no test card")
        return 77
    from rood_rpc import BINARY
    import effect_census as EC
    table = EC.symbols(BINARY)
    out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="immediate-census-"))
    out.mkdir(parents=True, exist_ok=True)
    seen, reads, report = set(), {}, {}
    for route, run in (("title", route_title), ("title_game", route_title_game), ("room", route_room)):
        reply = run(out, args.card)
        check(not reply.get("lost"), f"{route}: every draw at once has its site (lost {reply.get('lost')})")
        rows = {}
        for s in reply["sites"]:  # (one row a site's name: its call chains folded)
            site = name(table, s["at"])
            row = rows.setdefault(site, {"draws": 0, "items": 0, "vsyncs": 0, "subtract": 0, "add": 0, "claimed": 0, "kept": 0,
                                         "box": [1 << 20, 1 << 20, -(1 << 20), -(1 << 20)]})
            for k in ("draws", "items", "subtract", "add", "claimed", "kept"):
                row[k] += s[k]
            row["vsyncs"] = max(row["vsyncs"], s["vsyncs"])
            if s["items"]:
                row["box"] = [min(row["box"][0], s["box"][0]), min(row["box"][1], s["box"][1]),
                              max(row["box"][2], s["box"][2]), max(row["box"][3], s["box"][3])]
        for site, row in sorted(rows.items()):
            seen.add(site)
            print(f"  {route}: {site}: draws {row['draws']} items {row['items']} vsyncs {row['vsyncs']} subtract {row['subtract']} "
                  f"add {row['add']} claimed {row['claimed']} kept {row['kept']} box {row['box']}", flush=True)
            if check(site in SITES, f"{route}: {site} is a known site"):
                now = row["draws"] - row["claimed"] - row["kept"]
                check((now == 0) == (SITES[site] == KEPT), f"{route}: {site} is {SITES[site]} ({now} of {row['draws']} draws at once into VRAM)")
        for r in reply["reads"]:
            site = name(table, r["at"])
            print(f"  {route}: read {site}: reads {r['reads']} touching {r['touching']} blocks {r['blocks']} last {r['last']}", flush=True)
            if r["touching"]:
                reads[site] = reads.get(site, 0) + r["touching"]
        report[route] = {"vsyncs": reply["vsyncs"], "sites": rows, "raw": reply}
    for site in sorted(set(SITES) - seen):
        check(False, f"{site}: a known site the routes reach")
    for site, n in sorted(reads.items()):
        check(site in READS, f"read {site} touches what a draw at once drew ({n} reads): a known read")
    if args.json:
        pathlib.Path(args.json).write_text(json.dumps(report, indent=1))
    print(f"\n{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
