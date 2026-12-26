#!/usr/bin/env python3
"""A crate that falls keeps its object id, and the crates that share its model free that model once (internal issue #88).

    python3 pc/tests/gimmick_fall_heap_smoke.py [--card pc/build/test-saves]

Zone 9 room 12 holds two crates of one kind: the second shares the first's model (vs_field_createGimmickInstance), and
a crate's release frees the model only when no other live crate has its object id (vs_field_releaseGimmickInstance).
A crate's fall, bounce and break steps count their frames in the object info's fifth byte. On a 64-bit build the views
those steps use (44F14.c objectAnimationState, objectMotionContext) once took the model pointer for 4 bytes, so the
frame count landed in the info's first byte, the object id: a crate that had fallen no longer matched its partner, its
release freed the shared model while the partner still drew it (the "invalid actor vertex group extent" stop), and the
partner's release freed it again, which broke the heap's free list (a crash in the next allocation).

From the card's save room, in 9/12 with its scripts:
  - both crates have object id 4 and one model;
  - the second crate, lifted 384 units and set falling (mode 0xFC), lands, bounces and settles (mode 0) with object id 4;
  - leaving for 9/11 releases both: the game runs on with ROOD_HEAP_CHECK=1 (a free of a block that is not handed out
    stops it), and a walk of the heap's blocks and free list over RPC finds every free block at a block start;
  - back in 9/12, both crates made kind 1 and the second given one fall left: it breaks on landing (mode 0xF8) and
    releases its slot, the first keeps the model, and leaving removes the broken crate's actor (its slot empty) with
    the heap sound (the kind and the fall count were read from the wrong bytes before the views were fixed)."""
import argparse
import os
import pathlib
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

UNIT = 24  # main.c VS_HEAP_UNIT: a block header (prev, next, blockSz, unkC)
LIFT = 384  # three stack steps above its tile
FALLING = 0xFC
# D_800F45E0_t (3A1A0.h; the layout table types vs_field_gimmickInstances' entries as opaque): mode, positionY, the model
# pointer, then modelData, whose object info (byte 0: the object id in bits 0-2) is 8 records of 32 bytes in.
PTR = 8 if os.environ.get("ROOD_ARCH", "64") == "64" else 4
MODE, POSITION_Y, MODEL = 0x1A, 0x1E, 0x68
INFO = MODEL + PTR + 8 * 32

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="gimmick-fall-"))
    save_copy(args.card, out / "card1.mcd")
    g = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log",
                  extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_HEAP_CHECK": "1"})

    def record(slot):
        return g.value(f"vs_field_gimmickInstances[{slot}]")

    def object_id(slot):
        return g.read(record(slot) + INFO, 1)[0] & 7

    def model(slot):
        return struct.unpack("<Q" if PTR == 8 else "<I", g.read(record(slot) + MODEL, PTR))[0]

    def mode(slot):
        return struct.unpack("<h", g.read(record(slot) + MODE, 2))[0]

    def y(slot):
        return struct.unpack("<h", g.read(record(slot) + POSITION_Y, 2))[0]

    def goto(zone, room):
        g.call("room_goto", zone=zone, room=room, enemies=False, scripts=True)
        for _ in range(120):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(60)

    def heap_intact():
        base = g.value("rood_heap_base")
        HEAP_SIZE = g.value("vs_main_heapCapacity")  # the heap's current capacity (game state, main.c)
        mem = b"".join(g.read(base + at, min(0x8000, HEAP_SIZE - at)) for at in range(0, HEAP_SIZE, 0x8000))
        starts, at = set(), 0
        while at < HEAP_SIZE - UNIT:
            size = struct.unpack_from("<I", mem, at + 16)[0]
            if size == 0 or at + size * UNIT > HEAP_SIZE:
                break
            starts.add(base + at)
            at += size * UNIT
        head = g.field("heapA").address
        node, seen = struct.unpack("<Q", g.data("heapA", 16)[8:16])[0], 0
        while node != head and seen < 1000:
            if node not in starts:
                return False, f"a free-list entry {node:#x} is not a block start"
            node = struct.unpack_from("<Q", mem, node - base + 8)[0]
            seen += 1
        return at >= HEAP_SIZE - 2 * UNIT and node == head, f"blocks end at {at:#x} of {HEAP_SIZE:#x}, {seen} free blocks"

    try:
        g.run(300)
        for _ in range(2):
            g.press("cross", vsyncs=3, settle=30)
        goto(9, 12)
        live = [s for s in range(16) if record(s)]
        check(live == [4, 5], f"9/12 has crates in slots 4 and 5: {live}")
        ids = [object_id(s) for s in (4, 5)]
        models = [model(s) for s in (4, 5)]
        check(ids == [4, 4] and models[0] == models[1], f"they have object id 4 and one model: ids {ids}, models {models}")

        def drop(slot):
            """Lifts the crate and lets it fall back onto its place; True once it has settled there (mode 0)."""
            rest = y(slot)
            g.write(record(slot) + POSITION_Y, struct.pack("<h", rest - LIFT))
            g.write(record(slot) + MODE, struct.pack("<h", FALLING))
            modes = set()
            for _ in range(60):
                g.run(4)
                if not record(slot):
                    return modes
                modes.add(mode(slot) & 0xFF)
                if mode(slot) == 0 and y(slot) == rest:
                    break
            check(mode(slot) == 0 and y(slot) == rest,
                  f"the lifted crate fell back to its place and settled: y {y(slot)} (was {rest}), modes {sorted(map(hex, modes))}")
            return modes

        def leave(what):
            try:
                goto(9, 11)
            except Exception as e:  # the heap check (or a stop) ended the game: its log names the place
                check(False, f"the game runs on after leaving for 9/11 {what}: {e}; see {out / 'game.log'}")
                return False
            ok, detail = heap_intact()
            check(ok, f"the heap is sound after leaving {what}: {detail}")
            return True

        drop(5)
        ids = [object_id(s) for s in (4, 5)]
        check(ids == [4, 4], f"after the fall both crates still have object id 4: {ids}")
        ok, detail = heap_intact()
        check(ok, f"the heap is sound after the fall: {detail}")
        if not leave("(both crates release the shared model once)"):
            return 1

        # A crate of kind 1 breaks when its fall count (the info's second byte) runs out: the break releases its slot
        # and leaves its actor, which leaving the room then removes with no crate in its slot.
        goto(9, 12)
        for s in (4, 5):
            info = g.read(record(s) + INFO, 2)
            g.write(record(s) + INFO, bytes([(info[0] & ~7) | 1, 1 if s == 5 else info[1]]))
        modes = drop(5)
        check(not record(5) and 0xF8 in modes, f"the kind 1 crate broke on landing and left its slot: modes {sorted(map(hex, modes))}")
        check(record(4) and model(4) == models[0], "the other crate keeps the shared model")
        ok, detail = heap_intact()
        check(ok, f"the heap is sound after the break: {detail}")
        leave("(a broken crate's actor removed)")
    finally:
        g.close()
    if failures:
        print(f"see {out / 'game.log'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
