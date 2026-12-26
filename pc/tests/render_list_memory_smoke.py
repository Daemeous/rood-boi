#!/usr/bin/env python3
"""The draw lists' arrays follow the lists being drawn: each list kind keeps and sizes its own (render.c "the lists' arrays, by kind").

The renderer keeps a ring of 1024 draw lists (one room list and one list per drawn model a frame). A slot's arrays used to be cut by
what the slot's last list used; with N lists a frame the slot's kind changes every round, so a slot held the union of two kinds' arrays
(about 52 MB in 32/0) and freed and regrew them every round. Now a reused slot's arrays go back to their kind's pool and the incoming list
takes a set fitted to its own kind's recent need.

From the save room, with no enemies (a fight in a long settle ends in the game over screen, which draws no lists): a small room settles
(RPC render_stats list_bytes: the bytes the lists' arrays hold), then rooms of several sizes, among them 29/0 twice (its room list is
the largest of the rooms the tests visit), then the small room again; each for long enough that every slot of the ring is reused
twice. Checks, in every room: no list holds arrays its kind does not use (list_bytes_unneeded 0), the kinds' pools hold at most POOLED
of the arrays (list_bytes_pooled: a kind's sets no list took for a round of the ring are freed, so a kind the room no longer draws
keeps none), and once settled STEADY more vsyncs allocate, reallocate or free none of the lists' arrays (list_array_events). Then: back
in the small room the figure is within RETURN of its first, a bound set by the lists of the current room whatever came before. Last,
the small room with MIXED spawned passive (blended actors among opaque ones: a kind whose lists use an array only some of the time,
whose need must not fall to 0 and free it between them) and the big room after it, with the same checks. Measured: 11.0 MB, 13.4 at most between, 12.2 again
(by slot before: 28.4, 36.1, 28.4; without any trim 35.7, 43.0 and 43.0, growing with every big room: 71 MB after 22 room changes).

The frame recordings' arrays (gpu_hw.c: the draws of the three frames kept for replays and composing, render_stats recording_bytes)
follow the frames' measured need the same way (render_list_need.h): in every room no frame closed has lost draws (recording_overflows
0: they grow while filled), STEADY more vsyncs in the settled room do not reallocate them (recording_array_events), and back in the
small room they hold within RETURN of their first figure.

    python3 pc/tests/render_list_memory_smoke.py [--card pc/build/test-saves]

SKIP (77) without the pinned test card."""
import argparse
import math
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import checkpoints  # noqa: E402

SMALL = (9, 18)
BIG = (29, 0)
BETWEEN = [BIG, (9, 16), (51, 1), (45, 0), BIG]  # rooms of several sizes before the small room again
SETTLE = 1600  # vsyncs in a room (800 game frames): every slot of the 1024 is reused twice (these rooms begin 3 to 11 lists a
# frame; the trim sizes a slot by its last list, so the first round still carries the room before)
RETURN = 1.15  # the small room again, against its first figure
STEADY = 600  # vsyncs more in the settled room, over which the lists' arrays are not reallocated at all
MIXED = ["Ghost", "Ghast", "Wraith"]  # spawned passive in the small room: blended actors among opaque ones (actor lists that use the
# translucent array and lists that do not, about 1 in 7)
POOLED = 0.01  # in the room after, the pools hold at most this share of the lists' arrays (measured 0.3%; a vanished kind's sets
# kept idle were about a tenth)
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
    settled(g, f"room {room[0]}/{room[1]}", stats)
    return stats["list_bytes"] / 1048576, lists, stats["recording_bytes"] / 1048576


def settled(g, where, stats):
    """No list holds arrays its kind does not use, and STEADY more vsyncs allocate, reallocate or free none of them."""
    check(stats["list_bytes_unneeded"] == 0,
          f"{where}: no list holds arrays its kind does not use ({stats['list_bytes_unneeded']} bytes)")
    pooled = stats["list_bytes_pooled"] / max(stats["list_bytes"], 1)
    check(pooled <= POOLED, f"{where}: the kinds' pools hold {stats['list_bytes_pooled']} bytes, {100 * pooled:.2f}% of the lists' "
          f"arrays (at most {100 * POOLED:.0f}%: sets no list took for a round of the ring are freed)")
    g.run(STEADY)
    steady = g.call("render_stats")
    events = steady["list_array_events"] - stats["list_array_events"]
    steady_frames = steady["frame_serial"] - stats["frame_serial"]
    check(steady_frames > 0 and events == 0,
          f"{where} settled: the lists' arrays are not reallocated ({events} allocations, reallocations or frees "
          f"over {steady_frames} game frames)")
    check(steady["recording_overflows"] == 0, f"{where}: no frame recorded so far has lost draws ({steady['recording_overflows']} did)")
    events = steady["recording_array_events"] - stats["recording_array_events"]
    check(steady_frames > 0 and events == 0,
          f"{where} settled: the frame recordings' arrays ({stats['recording_bytes'] / 1048576:.2f} MB) are not reallocated "
          f"({events} allocations, reallocations or frees over {steady_frames} game frames)")


def mixed(g):
    """The small room with MIXED spawned passive around Ashley: actor lists with and without blended polygons."""
    table = g.call("spawn_enemy", action="table")["table"]
    r = "vs_actors_actorRecords[0]->instance."
    ax, az, facing = g.value(r + "position.vx"), g.value(r + "position.vz"), g.value(r + "facing")
    spawned = 0
    for k, name in enumerate(MIXED):
        entry = [e["entry"] for e in table if e["name"] == name]
        if not entry:
            continue
        a = (0xC00 - facing) * 2 * math.pi / 4096 + k * 2 * math.pi / len(MIXED)
        g.call("spawn_enemy", entry=entry[0], passive=True, position=[int(ax + 300 * math.cos(a)), int(az + 300 * math.sin(a))])
        for _ in range(40):
            g.run(2)
            status = g.call("spawn_enemy", action="status")
            if status["phase"] == 0:
                spawned += status["message"].startswith("spawned")
                break
    check(spawned == len(MIXED), f"{', '.join(MIXED)} spawned passive in the small room ({spawned} of {len(MIXED)})")
    before = g.call("render_stats")
    g.run(SETTLE)
    stats = g.call("render_stats")
    lists = ((stats["lists_begun"] - before["lists_begun"]) & 0xffffff) / max(stats["frame_serial"] - before["frame_serial"], 1)
    check(lists >= 5 + len(MIXED), f"the spawned are drawn: {lists:.1f} lists a frame")
    settled(g, "the small room with blended actors", stats)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    g = checkpoints.launch_at("save_room", card=args.card, fast=True)
    try:
        small, small_lists, small_rec = goto(g, SMALL)
        between = [goto(g, room) for room in BETWEEN]
        big, big_lists, _ = max(between)
        big_rec = max(b[2] for b in between)
        again, again_lists, again_rec = goto(g, SMALL)
        mixed(g)
        goto(g, BIG)  # (its pools: the actor sets of the spawned, a kind's lists this room draws fewer of)
    finally:
        g.close()
    print(f"list arrays: small room {small:.1f} MB ({small_lists:.1f} lists a frame), big room {big:.1f} MB ({big_lists:.1f}), "
          f"small room again {again:.1f} MB ({again_lists:.1f})", flush=True)
    check(again < small * RETURN, f"back in the small room the lists hold what its lists need ({again:.1f} MB, its first {small:.1f}, "
          f"bound {small * RETURN:.2f}; the big room's {big:.1f})")
    print(f"frame recordings: small room {small_rec:.2f} MB, at most {big_rec:.2f} between, small room again {again_rec:.2f}", flush=True)
    check(again_rec < small_rec * RETURN, f"back in the small room the frame recordings hold what its frames need ({again_rec:.2f} MB, "
          f"its first {small_rec:.2f}, bound {small_rec * RETURN:.2f}; at most {big_rec:.2f} between)")
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: render_list_memory_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
