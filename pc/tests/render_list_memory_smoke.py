#!/usr/bin/env python3
"""The draw lists' arrays follow the lists being drawn, not the largest lists the ring ever held (render.c trim_list).

The renderer keeps a ring of 1024 draw lists (one room list and one list per drawn model a frame). A slot's arrays used to keep the
capacity of the largest list that had ever used the slot, and a big room's room list lands in another slot each frame, so the heap grew
at every big room toward 1024 times the largest list (71 MB of arrays after 22 room changes). Now a slot's arrays are cut, when the slot
is reused, to at most 4 times what its last list used (or 64 entries).

From the save room, with no enemies (a fight in a long settle ends in the game over screen, which draws no lists): a small room settles
(RPC render_stats list_bytes: the bytes the lists' arrays hold), then rooms of several sizes, among them 29/0 twice (its room list is
the largest of the rooms the tests visit), then the small room again; each for long enough that every slot of the ring is reused
twice. The
check: back in the small room the figure is within RETURN of its first, a bound set by the lists of the current room whatever came
before. A slot is cut by what its last list used, so the figure reflects only the current room once every
slot has been reused twice over (the first round still sizes from the room before). Measured: 28.4 MB, 36.1 at most between, 28.4 again; without the trim 35.7, 43.0 and 43.0 (the figure stays at the largest
lists' and grows with every big room: 71 MB after 22 room changes).

    python3 pc/tests/render_list_memory_smoke.py [--card pc/build/test-card1.mcd]

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402

SMALL = (9, 18)
BIG = (29, 0)
BETWEEN = [BIG, (9, 16), (51, 1), (45, 0), BIG]  # rooms of several sizes before the small room again
SETTLE = 1600  # vsyncs in a room (800 game frames): every slot of the 1024 is reused twice (these rooms begin 3 to 11 lists a
# frame; the trim sizes a slot by its last list, so the first round still carries the room before)
RETURN = 1.15  # the small room again, against its first figure
failures = []


def check(ok, what):
    print(f"{'PASS' if ok else 'FAIL'}: {what}", flush=True)
    if not ok:
        failures.append(what)


def goto(g, room):
    """Warp to `room` and settle there; (the lists' arrays in MB, lists begun a frame, whether the room was reached and drawn)."""
    for _ in range(3):  # (a warp out of 29/0 now and then waits for the field and never comes: asked again, it goes)
        g.call("room_goto", zone=room[0], room=room[1], enemies=False, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        state = g.state()
        if (state["zone"], state["room"]) == room:
            break
    before = g.call("render_stats")
    g.run(SETTLE)
    stats = g.call("render_stats")
    state = g.state()
    frames = stats["frame_serial"] - before["frame_serial"]
    lists = ((stats["lists_begun"] - before["lists_begun"]) & 0xffffff) / max(frames, 1)
    check((state["zone"], state["room"]) == room and frames > 0 and lists * frames > 2048,
          f"room {room[0]}/{room[1]} reached and drawn: {frames} game frames, {lists:.1f} lists a frame (every slot of the ring reused twice over)")
    return stats["list_bytes"] / 1048576, lists


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    g = checkpoints.launch_at("save_room", card=args.card, fast=True)
    try:
        small, small_lists = goto(g, SMALL)
        big, big_lists = max(goto(g, room) for room in BETWEEN)
        again, again_lists = goto(g, SMALL)
    finally:
        g.close()
    print(f"list arrays: small room {small:.1f} MB ({small_lists:.1f} lists a frame), big room {big:.1f} MB ({big_lists:.1f}), "
          f"small room again {again:.1f} MB ({again_lists:.1f})", flush=True)
    check(again < small * RETURN, f"back in the small room the lists hold what its lists need ({again:.1f} MB, its first {small:.1f}, "
          f"bound {small * RETURN:.2f}; the big room's {big:.1f})")
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: render_list_memory_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
