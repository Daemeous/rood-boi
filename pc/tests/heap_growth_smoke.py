#!/usr/bin/env python3
"""The game heap grows when a request does not fit (T12 C3, owner decision D1).

    python3 pc/tests/heap_growth_smoke.py [--card pc/build/test-card1.mcd] [--shots DIR]

In the save room, with ROOD_HEAP_CHECK on (a free of a block the heap did not hand out stops the game), over RPC heap:
  - the heap starts at the original's capacity (0xF2000) in a 256 MB reservation, never grown;
  - every free block taken whole (the original's heap at its end) leaves no free block and the capacity as it was;
  - a request then grows it by a step past its end (the log says so) instead of failing, the heap's range in a save
    state follows the capacity, and a walk of its blocks and its free list finds them whole to the new end;
  - released, the blocks join one free block again, and the game runs on;
  - the Ashley tab's model, with the heap full, is built (no "no heap"), the heap grown for it;
  - a rewind to a mark from before the growth puts back the original's capacity and the marked state; the same holds
    and release from there grow it the same way to the same state (the grown space starts zeroed whatever was there);
  - a save state of the grown heap records its capacity in the header; a new process resumes it with that capacity
    and the same heap and statics;
  - a soft reset (vs_main_initHeap at the title) starts the heap over at the original's capacity.
A request past the reservation is refused as before: ui_ashley_smoke's model_heap_extra."""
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
from rood_rpc import Game  # noqa: E402
import snapshot_diff  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402

ORIGINAL = 0xF2000  # psx_types.h ROOD_HEAP_ORIGINAL
RESERVE = 0x10000000  # ROOD_HEAP_RESERVE
STEP = 0x10000  # main.c HEAP_GROWTH_STEP
PAGE = 0x1000
ALL_KEYS = ("heap", "state", "overlays", "vsync")
RESUME_KEYS = ("heap", "overlays", "vsync")  # (the statics hold the last vsync's wall-clock time: snapshot_resume_smoke)

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def hashes(g, keys=ALL_KEYS):
    h = g.call("snapshot", action="hash")
    return {k: h[k] for k in keys}


def walk(g):
    """The heap's blocks from its base and its free list, read over RPC: (ok, what)."""
    h = g.call("heap")
    base, capacity, unit = h["base"], h["capacity"], h["unit"]
    mem = b"".join(g.read(base + at, min(0x8000, capacity - at)) for at in range(0, capacity, 0x8000))
    starts, at = set(), 0
    while at < capacity - unit:
        size = struct.unpack_from("<I", mem, at + 16)[0]
        if size == 0 or at + size * unit > capacity:
            break
        starts.add(base + at)
        at += size * unit
    head = g.field("heapA").address
    node, seen = struct.unpack("<Q", g.data("heapA", 16)[8:16])[0], 0
    while node != head and seen < 100000:
        if node not in starts:
            return False, f"a free-list entry {node:#x} is not a block start"
        node = struct.unpack_from("<Q", mem, node - base + 8)[0]
        seen += 1
    end = (capacity // unit - 1) * unit
    return at == end and node == head, f"blocks end at {at:#x} (the layout's end {end:#x} of {capacity:#x}), {seen} free blocks"


def grow(g):
    """Take every free block whole, then ask for 128 KB more: the heap grows. The heap's status after each."""
    full = g.call("heap", action="hold", fill=True)
    grown = g.call("heap", action="hold", bytes=0x20000)
    return full, grown


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--shots", default=os.environ.get("ROOD_OUT"),
                        help="a directory for the Ashley tab's picture with the heap full (default: $ROOD_OUT, run.py's)")
    args = parser.parse_args()
    if os.environ.get("ROOD_ARCH", "64") != "64":
        print("SKIP: the 64-bit build only")
        return 77
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="heap-growth-"))
    shutil.copyfile(args.card, out / "card1.mcd")
    env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_HEAP_CHECK": "1"}
    log = out / "game.log"
    g = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log, extra_env=env)
    try:
        h = g.call("heap")
        check(h["capacity"] == h["original"] == ORIGINAL and h["reserve"] == RESERVE and h["committed"] >= ORIGINAL
              and h["grows"] == 0, f"the heap starts at the original's capacity in its reservation: {h}")
        g.mark()
        marked = hashes(g)

        full, grown = grow(g)
        check(full["free_blocks"] == 0 and full["capacity"] == ORIGINAL and full["grows"] == 0,
              f"every free block taken: none left, nothing grown ({full['held']} held)")
        check(grown["capacity"] > ORIGINAL and grown["capacity"] % STEP == 0 and grown["grows"] == 1
              and grown["held"] == full["held"] + 1,
              f"a request past the original's end grows the heap: {ORIGINAL:#x} -> {grown['capacity']:#x}")
        check(f"[heap] grew from {ORIGINAL:#x} to {grown['capacity']:#x}" in log.read_text(errors="replace"),
              "the log says the heap grew")
        ranges = {r["name"]: r for r in g.call("snapshot", action="ranges")["ranges"]}
        check(ranges["heap"]["size"] == (grown["capacity"] + PAGE - 1) // PAGE * PAGE,
              f"the save state's heap range follows the capacity ({ranges['heap']['size']:#x})")
        ok, what = walk(g)
        check(ok, f"grown, the heap's blocks and free list are whole: {what}")
        released = g.call("heap", action="release")
        ok, what = walk(g)
        check(ok and released["held"] == 0 and released["free"] >= grown["capacity"] - ORIGINAL,
              f"released, the blocks are free again: {what}, {released['free']} bytes free")
        g.run(60)
        check(g.call("heap")["capacity"] == grown["capacity"], "the game runs on with the grown heap")
        after_growth = hashes(g)

        # rewind across the growth, then the same steps again
        g.rewind()
        g.call("heap", action="forget")
        back = g.call("heap")
        check(back["capacity"] == ORIGINAL and hashes(g) == marked,
              f"a rewind to before the growth: the original's capacity ({back['capacity']:#x}) and the marked state")
        grow(g)
        g.call("heap", action="release")
        g.run(60)
        again = hashes(g)
        check(again == after_growth, f"the same steps after the rewind grow it to the same state: {again} == {after_growth}")

        # a save state of the grown heap, resumed by a new process
        state_path = out / "grown.snap"
        g.call("snapshot", action="save", path=str(state_path))
        saved, capacity = hashes(g, RESUME_KEYS), g.call("heap")["capacity"]
        data = state_path.read_bytes()
        recorded = struct.unpack_from("<Q", data, snapshot_diff.chunks_start(data) - 8)[0]
        check(recorded == capacity, f"the save state's header records the capacity ({recorded:#x})")
    finally:
        g.close()

    g = Game.launch(fast=True, card=str(out / "card1.mcd"), log=out / "resumed.log", extra_env=env, snapshot=state_path)
    try:
        h = g.call("heap")
        check(h["capacity"] == capacity and hashes(g, RESUME_KEYS) == saved,
              f"a new process resumes the grown heap: capacity {h['capacity']:#x}, the same heap and overlays")
        ok, what = walk(g)
        check(ok, f"resumed, the heap is whole: {what}")
        g.run(60)

        # the Ashley tab's model with the heap full
        g.call("heap", action="hold", fill=True)
        before = g.call("heap")
        g.call("ui_menu", modern=True)
        g.press("triangle", vsyncs=3, settle=2)
        model = None
        for _ in range(240):
            a = (g.call("ui_menu").get("ashley") or {})
            if a.get("model") == 2 or a.get("model_blocked"):
                model = a
                break
            g.run(1)
        model = model or (g.call("ui_menu").get("ashley") or {})
        after = g.call("heap")
        check(model.get("model") == 2 and model.get("model_blocked") == "" and after["capacity"] > before["capacity"],
              f"with the heap full the Ashley tab builds its model (model {model.get('model')}, blocked "
              f"'{model.get('model_blocked')}'), the heap grown {before['capacity']:#x} -> {after['capacity']:#x}")
        if args.shots:
            shots = pathlib.Path(args.shots)
            shots.mkdir(parents=True, exist_ok=True)
            g.run(10)
            g.present_screenshot(shots / "ashley-tab-heap-full.png")
        g.press("triangle", vsyncs=3, settle=30)
        g.run(30)
        g.call("heap", action="release")
        ok, what = walk(g)
        check(ok, f"the tab closed and the holds released, the heap is whole: {what}")

        # a soft reset starts the heap over
        g.call("input", buttons=["l1", "l2", "r1", "r2", "start", "select"], vsyncs=6)
        titled = False
        for _ in range(100):
            g.run(30)
            if "TITLE MENU READY" in (out / "resumed.log").read_text(errors="replace"):
                titled = True
                break
        h = g.call("heap")
        check(titled and h["capacity"] == ORIGINAL, f"a soft reset starts the heap over at the original's capacity "
              f"({h['capacity']:#x})")
        continue_game(g)
        state = g.state()
        ok, what = walk(g)
        check((state["zone"], state["room"]) == (9, 17) and ok, f"Continue plays on: zone {state['zone']} room "
              f"{state['room']}, {what}")
    finally:
        g.close()
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    if not failures:
        shutil.rmtree(out, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
