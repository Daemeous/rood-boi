#!/usr/bin/env python3
"""The draws at once kept as items stay in their game frame (B7, pc/docs/plans/2026-12-22-off-the-ps1-remaining.md).

    python3 pc/tests/kept_runs_smoke.py [--out DIR]

A draw at once (vs_now_end; rood.classic's own draws at once) leaves its items in the frame as a run, drawn by the item walk before anything
else reaches the frame buffer or VRAM, and at the latest where the game frame closes (draw_items.c pc_frame_kept_close, from the game's
vblank wait, before the renderer takes the frame). The display presents several images a game frame: a run must never be drawn in another
game frame than its own, nor leak into the next one. The RPC kept_runs counts the runs made, the game frames closed, the runs drawn in a
later game frame than their own (late) and the runs still open when the game began a frame (open, dropped).

Three games: the title (its screen, its menu, LOAD's list of saves walked, the first save loaded; then a Game Over, its LOAD, the first
save loaded through the phase jump into the game's load, whose waits are not slept until the loading picture shows), the title's LOAD drawn by the game
(rood.classic's file-screen claim off: every file-menu draw the game's own) and the save room (MENU7's Data list of saves, left, then the
soft reset's fade). In each, runs are made, and none is late or open. At rest on the title's LOAD (no frame of its own begins there: the
title has no field frame) the item list is empty where the game frame closed: the kept items were given back. SKIP (77) without the pinned
test card."""
import argparse
import os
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


def runs_checked(route, g):
    r = g.call("kept_runs")
    print(f"  {route}: {r}", flush=True)
    check(r["made"] > 0, f"{route}: draws at once kept as runs ({r['made']} made over {r['closes']} game frames closed)")
    check(r["late"] == 0, f"{route}: every run drawn in its own game frame ({r['late']} drawn in a later one)")
    check(r["open"] == 0, f"{route}: no run open when a game frame begins ({r['open']} dropped)")


def given_back(route, g):
    n = g.value("pc_item_frame.count")
    check(n == 0, f"{route}: the kept items given back where the game frame closed (the title's item list holds {n})")


def route_title(out, card):
    """The title: its screen, Start (the menu), Continue (LOAD's list of saves, walked past the last page and back), the first save loaded."""
    from checkpoints import launch_at
    g = launch_at("title", card=str(card), fast=True, log=out / "game-title.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("kept_runs", reset=True)
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for b in ("down",) * 17 + ("up",) * 17:
            g.press(b, vsyncs=3, settle=4)
        given_back("title", g)
        g.press("circle", vsyncs=3, settle=0)
        g.until(lambda: g.state().get("zone") is not None, step=2, guard=600, what="the save loaded")
        g.run(200)
        runs_checked("title", g)
        # the game over's LOAD (MENU7), its first save loaded: the phase jump into the game's load (main.c vs_main_... _phaseBattleLoad),
        # its waits unslept until the loading picture shows
        from classic_parity import ASHLEY
        from rood_rpc import RpcError

        def ashley():
            try:
                return g.value(ASHLEY) != 0 if g.value("vs_battle_actors[0]") else 0
            except RpcError:
                return 0
        g.until(ashley, step=10, guard=600, what="Ashley in the room")
        g.run(60)
        g.call("kept_runs", reset=True)
        g.store(ASHLEY + ".currentHP", 0)  # (his HP: the game's own Game Over follows)
        g.until(lambda: g.state()["game_over"], step=10, guard=200, what="Game Over")
        g.run(240)
        for _ in range(12):  # Continue, then its LOAD's first save (Circle once each screen takes it)
            g.press("circle", vsyncs=3, settle=60)
            if not g.state().get("game_over"):
                break
        check(not g.state().get("game_over"), "game_over: a save loaded from the game over's LOAD")
        g.run(300)
        runs_checked("game_over", g)
    finally:
        g.close()


def route_title_game(out, card):
    """The title's LOAD drawn by the game (rood.classic's file-screen claim off: hud_classic_file_menu, hud_classic_file_element), its list
    walked: the file menu's own draws, none taken by a claim."""
    from checkpoints import launch_at
    g = launch_at("title", card=str(card), fast=True, log=out / "game-title-game.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("settings", apply=["hud_classic_file_menu 0", "hud_classic_file_element 0"])
        g.call("kept_runs", reset=True)
        g.run(60)
        g.press("start", vsyncs=4, settle=90)
        g.press("circle", vsyncs=3, settle=90)
        for b in ("down",) * 4 + ("up",) * 4:
            g.press(b, vsyncs=3, settle=6)
        g.run(40)
        given_back("title_game", g)
        runs_checked("title_game", g)
        g.call("settings", apply=["hud_classic_file_menu 1", "hud_classic_file_element 1"])
    finally:
        g.close()


def route_room(out, card):
    """The save room: MENU7's Data list of saves, left; then the soft reset's fade out of the room."""
    from checkpoints import launch_at
    import classic_parity as cp
    from title_fade_smoke import RESET_CHORD
    g = launch_at("save_room", card=str(card), fast=True, log=out / "game-room.log", extra_env={"ROOD_OUT": str(out)})
    try:
        g.call("kept_runs", reset=True)
        cp.data_files_open(g)
        g.run(20)
        g.call("input", buttons=["cross"], vsyncs=3)
        g.run(80)
        g.call("input", buttons=["triangle"], vsyncs=3)  # (out of the menus to the room)
        g.run(60)
        g.call("input", buttons=RESET_CHORD, vsyncs=2)
        g.run(40)
        runs_checked("room", g)
    finally:
        g.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out", help="the games' directory (default: a temporary one)")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no test card")
        return 77
    out = pathlib.Path(args.out or tempfile.mkdtemp(prefix="kept-runs-"))
    out.mkdir(parents=True, exist_ok=True)
    for run in (route_title, route_title_game, route_room):
        run(out, args.card)
    print(f"\n{len(failures)} failure(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
