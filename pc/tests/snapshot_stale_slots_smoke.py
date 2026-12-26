#!/usr/bin/env python3
"""Stale slots hold no places: a save never meets one (C6 review).

    python3 pc/tests/snapshot_stale_slots_smoke.py [--card pc/build/test-saves]

Some slots would keep a place after their owner is done with it: the draw book's markers past the frame's count (a
dropped HUD phase list leaves host packets there), a free disc-queue slot's destination, and the heap past its
blocks' end after vs_main_initHeap starts a grown heap over. Their owners clear them when they drop them (the frame's
start, a rewind of the frame and a phase list's end; vs_main_freeCdQueueSlot; vs_main_initHeap), so a save, a process
resumed from it and the one that saved it agree byte for byte, and a save checks they are clear (a place put there
by RPC, as a missed clear would leave it, makes the save refuse). In the save room:
  - after its frames, a save works, and the encoded hash and the census (0 moved) too;
  - a marker past the count holding host packets (a missed clear) makes the save refuse, rather than save a raw place;
  - with the heap full, the map's files, the Ashley tab's model and Game Over's picture are read into the grown heap
    (the menus free them there); after a soft reset (vs_main_initHeap) the heap is its original size, nothing is left
    past the blocks' end, every free disc-queue slot is clear and no owner's pointer slot holds a place in the old
    heap (vs_main_initHeap clears them; the menus clear theirs where they free), at the title and after Continue,
    and the saves, encoded hashes and censuses work;
  - every save made resumes in a new process;
  - the title's music and sounds, then New Game's room music and scripted sounds, play after that soft reset as after
    a fresh boot (vs_main_initHeap clears the sound files and the channels' cursors in the old heap).
"""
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
from checkpoints import launch_at  # noqa: E402
from rood_rpc import Game, RpcError, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from heap_growth_smoke import ORIGINAL  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402
from map_present_smoke import open_map  # noqa: E402
import classic_parity as cp  # noqa: E402

ITEMS = 8192  # draw_items.h PC_FRAME_ITEMS
SLOTS = 32  # game_cd_queue.h: the disc queue's slots

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def saves(g, path, what):
    """A save, the encoded hash and the census work with the stale slots in place."""
    try:
        g.call("snapshot", action="save", path=str(path))
        encoded = g.call("snapshot", action="hash")["encoded"]
        census = g.call("snapshot", action="census", limit=4)
        return check(path.is_file() and encoded and census["moved"] == 0,
                     f"{what}: saved, the encoded hash encodes, the census counts 0 moved ({census['moved']}"
                     + (f": {census}" if census["moved"] else "") + ")")
    except RpcError as e:
        return check(False, f"{what}: {e}")


def clear_slots(g):
    """Every free disc-queue slot's destination is zero (vs_main_freeCdQueueSlot)."""
    return all(g.value(f"_cdQueue[{i}].dest") == 0 for i in range(SLOTS) if g.value(f"_cdQueue[{i}].state") == 0)


def grow_and_reset(g, log):
    """The heap held full; the map, the Ashley tab's model and Game Over read into the grown heap; a soft reset."""
    g.call("heap", action="hold", fill=True)
    open_map(g)
    mapped = g.value("vs_battle_menuState.currentMenu") & 0x3F
    for _ in range(12):
        if g.value("vs_battle_menuState.currentMenu") & 0x3F == 0x3F:
            break
        g.press("triangle", vsyncs=3, settle=60)
    check(mapped == 6 and g.value("vs_battle_menuState.currentMenu") & 0x3F == 0x3F and g.call("heap")["capacity"] > ORIGINAL,
          f"the map opened (menu {mapped}) and closed with the heap grown ({g.call('heap')['capacity']:#x})")
    g.call("ui_menu", modern=True)
    g.press("triangle", vsyncs=3, settle=2)
    for _ in range(240):
        if (g.call("ui_menu").get("ashley") or {}).get("model") == 2:
            break
        g.run(1)
    g.press("triangle", vsyncs=3, settle=30)
    g.run(30)
    g.call("ui_menu", modern=False)
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    g.until(lambda: cp.data_state(g) == 2 and cp.ovl(g, "menu7", "color1") == 128, step=1, what="Game Over choices")
    g.run(30)
    g.call("heap", action="release")
    grown = g.call("heap")["capacity"]
    check(grown > ORIGINAL, f"the heap grew for the map, the Ashley tab's model and Game Over ({grown:#x})")
    g.call("input", buttons=["l1", "l2", "r1", "r2", "start", "select"], vsyncs=6)
    titled = False
    for _ in range(100):
        g.run(30)
        if "TITLE MENU READY" in log.read_text(errors="replace"):
            titled = True
            break
    return grown, titled


def resumes(card, path, out, env, what):
    try:
        g = Game.launch(fast=True, card=str(card), log=out / f"{path.stem}.log", extra_env=env, snapshot=path)
    except Exception as e:
        return check(False, f"{what} resumes in a new process: {e}")
    try:
        g.run(30)
        return check(g.state() is not None, f"{what} resumes in a new process")
    finally:
        g.close()


def level(game, wav, vsyncs, act=None):
    """The RMS of the PCM recorded over `vsyncs` (with `act` run first in it)."""
    import array
    import math
    first, start = game.call("system")["audio_recorded"], game.status()["vsync"]
    if act:
        act(game)
    game.run(start + vsyncs - game.status()["vsync"])
    last = game.call("system")["audio_recorded"]
    with open(wav, "rb") as recording:
        recording.seek(44 + first * 4)
        pcm = array.array("h", recording.read((last - first) * 4))
    return math.sqrt(sum(x * x for x in pcm) / len(pcm)) if pcm else 0.0


def title_sounds(game):
    for button in ("down", "up"):  # (the cursor's sound)
        game.press(button, vsyncs=4, settle=56)


def new_game(game):
    if game.value("pc_title_cursor") != 0:
        game.press("up", vsyncs=4, settle=24)
    game.press("start", vsyncs=4, settle=90)
    game.press("circle", vsyncs=3, settle=60)


def opening_sounds(game):
    for _ in range(5):  # (the prologue's dialogue, with its scripted sounds and music)
        game.press("circle", vsyncs=4, settle=56)


def sound_legs(out, env):
    """The title's music and sounds, then New Game's room music and scripted sounds: after a fresh boot, and after the
    soft reset that starts a grown heap over (the sound files and the channels' cursors in it cleared there)."""
    levels = {}
    for leg in ("fresh", "reset"):
        wav = out / f"{leg}.wav"
        options = dict(card=str(out / "card1.mcd"), fast=True, headless="null", audio=f"wav:{wav}",
                       log=out / f"{leg}-sound.log", extra_env={k: v for k, v in env.items() if k != "ROOD_AUDIO"})
        g = launch_at("title" if leg == "fresh" else "save_room", **options)
        try:
            if leg == "reset":
                _, titled = grow_and_reset(g, out / f"{leg}-sound.log")
                check(titled, "sound: the soft reset reached the title")
                g.run(120)
            levels[leg] = [level(g, wav, 300, title_sounds)]
            new_game(g)
            state = g.state()
            check((state["zone"], state["room"]) == (1, 0), f"sound ({leg}): New Game reached the first room ({state['zone']}, {state['room']})")
            levels[leg].append(level(g, wav, 400, opening_sounds))
        finally:
            g.close()
        wav.unlink(missing_ok=True)
    for i, what in enumerate(("the title's music and cursor sounds", "New Game's room music and scripted sounds")):
        fresh, reset = levels["fresh"][i], levels["reset"][i]
        check(fresh > 100 and 0.5 < reset / fresh < 2.0,
              f"sound: {what} play after the soft reset as after a fresh boot (RMS {reset:.0f}, fresh {fresh:.0f})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if os.environ.get("ROOD_ARCH", "64") != "64":
        print("SKIP: the 64-bit build only")
        return 77
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="stale-slots-"))
    save_copy(args.card, out / "card1.mcd")
    env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_AUDIO": "none",
           "ROOD_TEST_SNAPSHOT_RELOCATE": "1"}  # (the arenas where the system places them, for the census: snapshot_census_smoke)
    log = out / "game.log"
    last = f"book.markers[{ITEMS - 1}]"
    g = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log, extra_env=env)
    try:
        # 1. markers past the count are clear; a missed clear (host packets left there) is refused, not saved
        g.run(30)
        saves(g, out / "room.snap", "in the save room after its frames")
        kept = g.data(last)
        host = g.field("menu_shadow").address  # (host memory, in no saved region)
        g.store_data(last, struct.pack("<QQ", host, host))
        try:
            g.call("snapshot", action="save", path=str(out / "refused.snap"))
            refused = False
        except RpcError:
            refused = True
        check(refused and "invalid frame draw links" in log.read_text(errors="replace"),
              "a marker past the count holding host packets: the save is refused (the clear was missed)")
        g.store_data(last, kept)

        # 3. the heap full: the map's files, the Ashley tab's model and Game Over's picture read into the grown heap,
        # then a soft reset starts it over
        grown, titled = grow_and_reset(g, log)
        check(titled and g.call("heap")["capacity"] == ORIGINAL, "a soft reset starts the heap over")
        h = g.call("heap")
        check(h["committed"] >= grown and h["past_end_nonzero"] == 0,
              f"nothing of the old layout is left past the blocks' end, up to the old capacity and all that is committed "
              f"({h['past_end_nonzero']} nonzero bytes in {h['committed'] - h['blocks_end']:#x})")
        check(clear_slots(g), "at the title, every free disc-queue slot holds no place")
        saves(g, out / "title.snap", "at the title after the soft reset")
        continue_game(g)
        check(clear_slots(g), "after Continue, every free disc-queue slot holds no place")
        saves(g, out / "continued.snap", "after Continue")
    finally:
        g.close()
    sound_legs(out, env)
    for name in ("room", "title", "continued"):
        if (out / f"{name}.snap").is_file():
            resumes(out / "card1.mcd", out / f"{name}.snap", out, env, f"the {name} save")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    if not failures:
        shutil.rmtree(out, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
