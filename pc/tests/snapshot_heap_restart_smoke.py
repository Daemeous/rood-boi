#!/usr/bin/env python3
"""A heap started over leaves no link into the old one: a save at the title after a soft reset encodes (pc/src/snapshot.c
pc_snapshot_heap_restarted).

    python3 pc/tests/snapshot_heap_restart_smoke.py [--card pc/build/test-saves]

From the save room the heap is filled (RPC heap hold fill) and the game warps (room_goto, held, no enemies or scripts) to
the Snowfly Forest's 15-7: the room's loads grow the heap, so the room props' model roster, the navigation, the actors'
roster and model records and the room's parts land in its grown part. After a soft reset (vs_main_initHeap: the heap
back at its original size) every one of those words names a place in a heap that is gone. Their owners set them again
when a room loads; until then a save must not meet them:
  - at the title, 60 encoded hashes (one every 5 vsyncs) all encode (before: every one refused, the props' roster
    first, then the navigation, then the actors);
  - after Continue, in the field, the encoded hash encodes and the game is in a room.
"""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT, RpcError  # noqa: E402
from test_saves import default_save  # noqa: E402
from heap_growth_smoke import ORIGINAL  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402

failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print(f"skip: no saves {card}: the save room is needed")
        return 0
    out = OUT / "snapshot_heap_restart"
    out.mkdir(parents=True, exist_ok=True)
    log = out / "game.log"
    g = launch_at("save_room", card=str(card), fast=True, log=log)
    try:
        g.run(10)
        g.call("heap", action="hold", fill=True)
        g.call("room_goto", hold=True, zone=15, room=7, enemies=False, scripts=False)
        for _ in range(80):
            g.run(10)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(60)
        st = g.state()
        grown = g.call("heap")["capacity"]
        check((st["zone"], st["room"]) == (15, 7) and grown > ORIGINAL,
              f"15-7 loaded into the grown heap (in {st['zone']}-{st['room']}, capacity {grown:#x})")
        g.call("heap", action="release")
        g.call("input", buttons=["l1", "l2", "r1", "r2", "start", "select"], vsyncs=6)
        refused, first = 0, None
        for _ in range(60):
            g.run(5)
            try:
                g.state_hash()
            except RpcError as e:
                refused += 1
                first = first or str(e)
        reasons = sorted({line.split("] ", 1)[1] for line in log.read_text(errors="replace").splitlines()
                          if line.startswith("[snapshot] invalid")})
        check(g.call("heap")["capacity"] == ORIGINAL, "a soft reset starts the heap over")
        check(refused == 0, f"at the title every save encodes: {refused} of 60 refused" + (f" ({reasons})" if reasons else ""))
        continue_game(g)
        st = g.state()
        try:
            g.state_hash()
            encoded = True
        except RpcError:
            encoded = False
        check(st.get("zone", 0) != 0 and encoded, f"after Continue, in {st.get('zone')}-{st.get('room')}, a save encodes")
    finally:
        g.close()
    text = log.read_text(errors="replace")
    bad = [line for line in text.splitlines() if "[crash]" in line or "validation:" in line]
    check(not bad, "no crash or validation message" + (f": {bad[:3]}" if bad else ""))
    if failures:
        print(f"FAIL: {len(failures)} checks failed")
        return 1
    print("PASS: a heap started over leaves no link into the old one")
    return 0


if __name__ == "__main__":
    sys.exit(main())
