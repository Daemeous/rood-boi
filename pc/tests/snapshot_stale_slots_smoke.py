#!/usr/bin/env python3
"""Stale slots hold no places: a save never meets one (C6 review).

    python3 pc/tests/snapshot_stale_slots_smoke.py [--card pc/build/test-card1.mcd]

Some slots would keep a place after their owner is done with it: the draw book's markers past the frame's count (a
dropped HUD phase list leaves host packets there), a free disc-queue slot's destination, and the heap past its
blocks' end after vs_main_initHeap starts a grown heap over. Their owners clear them when they drop them (the frame's
start, a rewind of the frame and a phase list's end; vs_main_freeCdQueueSlot; vs_main_initHeap), so a save, a process
resumed from it and the one that saved it agree byte for byte, and a save checks they are clear (a place put there
by RPC, as a missed clear would leave it, makes the save refuse). In the save room:
  - after its frames, a save works, and the encoded hash and the census (0 moved) too;
  - a marker past the count holding host packets (a missed clear) makes the save refuse, rather than save a raw place;
  - with the heap full, the Ashley tab's model is read into the grown heap; after a soft reset (vs_main_initHeap)
    nothing is left past the blocks' end and every free disc-queue slot is clear, at the title and after Continue,
    and the saves work;
  - every save made resumes in a new process.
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
from rood_rpc import Game, RpcError, symbols  # noqa: E402
from heap_growth_smoke import ORIGINAL  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402

MARKER = 32  # draw_items.c: a marker's packet, entry, first, count, tail, cells
ITEMS = 8192  # draw_items.h PC_FRAME_ITEMS
SLOT, SLOTS, DEST = 24, 32, 16  # game_cd_queue.h vs_main_CdQueueSlot: its size, the queue's slots, dest's offset
UNIT = 24  # game_heap.h VS_HEAP_UNIT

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
        encoded = g.call("snapshot", action="hash", encoded=True)["encoded"]
        census = g.call("snapshot", action="census", limit=4)
        return check(path.is_file() and encoded and census["moved"] == 0,
                     f"{what}: saved, the encoded hash encodes, the census counts 0 moved ({census['moved']}"
                     + (f": {census}" if census["moved"] else "") + ")")
    except RpcError as e:
        return check(False, f"{what}: {e}")


def clear_slots(g, queue):
    """Every free disc-queue slot's destination is zero (vs_main_freeCdQueueSlot)."""
    slots = [g.read(queue + i * SLOT, SLOT) for i in range(SLOTS)]
    return all(struct.unpack_from("<Q", b, DEST)[0] == 0 for b in slots if struct.unpack_from("<h", b, 0)[0] == 0)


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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    args = parser.parse_args()
    if os.environ.get("ROOD_ARCH", "64") != "64":
        print("SKIP: the 64-bit build only")
        return 77
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="stale-slots-"))
    shutil.copyfile(args.card, out / "card1.mcd")
    env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_AUDIO": "none",
           "ROOD_TEST_SNAPSHOT_RELOCATE": "1"}  # (the arenas where the system places them, for the census: snapshot_census_smoke)
    log = out / "game.log"
    sym = symbols()
    book, host, queue = sym["book"], sym["menu_shadow"], sym["_cdQueue"]
    last = book + (ITEMS - 1) * MARKER
    g = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log, extra_env=env)
    try:
        # 1. markers past the count are clear; a missed clear (host packets left there) is refused, not saved
        g.run(30)
        saves(g, out / "room.snap", "in the save room after its frames")
        kept = g.read(last, 16)
        g.write(last, struct.pack("<QQ", host, host))
        try:
            g.call("snapshot", action="save", path=str(out / "refused.snap"))
            refused = False
        except RpcError:
            refused = True
        check(refused and "invalid frame draw links" in log.read_text(errors="replace"),
              "a marker past the count holding host packets: the save is refused (the clear was missed)")
        g.write(last, kept)

        # 3. the heap full, the Ashley tab's model read into the grown heap, then a soft reset starts it over
        g.call("heap", action="hold", fill=True)
        g.call("ui_menu", modern=True)
        g.press("triangle", vsyncs=3, settle=2)
        for _ in range(240):
            if (g.call("ui_menu").get("ashley") or {}).get("model") == 2:
                break
            g.run(1)
        g.press("triangle", vsyncs=3, settle=30)
        g.run(30)
        g.call("heap", action="release")
        grown = g.call("heap")["capacity"]
        check(grown > ORIGINAL, f"the heap grew for the Ashley tab's model ({grown:#x})")
        heap = {r["name"]: r for r in g.call("snapshot", action="ranges")["ranges"]}["heap"]
        g.call("input", buttons=["l1", "l2", "r1", "r2", "start", "select"], vsyncs=6)
        titled = False
        for _ in range(100):
            g.run(30)
            if "TITLE MENU READY" in log.read_text(errors="replace"):
                titled = True
                break
        check(titled and g.call("heap")["capacity"] == ORIGINAL, "a soft reset starts the heap over")
        end = (ORIGINAL // UNIT - 1) * UNIT
        check(g.read(heap["start"] + end, grown - end) == bytes(grown - end),
              f"nothing is left past the blocks' end, up to the old capacity ({grown - end:#x} bytes)")
        check(clear_slots(g, queue), "at the title, every free disc-queue slot holds no place")
        saves(g, out / "title.snap", "at the title after the soft reset")
        continue_game(g)
        check(clear_slots(g, queue), "after Continue, every free disc-queue slot holds no place")
        saves(g, out / "continued.snap", "after Continue")
    finally:
        g.close()
    for name in ("room", "title", "continued"):
        if (out / f"{name}.snap").is_file():
            resumes(out / "card1.mcd", out / f"{name}.snap", out, env, f"the {name} save")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    if not failures:
        shutil.rmtree(out, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
