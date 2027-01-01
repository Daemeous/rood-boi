#!/usr/bin/env python3
"""A save walks the heap by kind (snapshot.c heap_kinds_saved) and a load does too (heap_kinds_loaded), in a real game.

    ROOD_ARCH=64 python3 pc/tests/snapshot_heap_kinds_smoke.py [--card card.mcd]

In the save room:
- raw address: the address of Ashley's own actor block written, by its path, into a zero word of his stats (in his
  block, of a pointers kind; no codec knows that word, and his stats' type does not declare it as numbers): the save refuses, naming the block's kind and the word's place,
  the census counts it, and once the word is put back the save as the game is works; in a word his stats declare as numbers the
  same address saves, and the census counts it apart;
- a state whose file says a live block is of the retired kind 52 is loaded as a player loads one (F9): the load refuses
  it, naming the kind, and the game plays on.
The walk's other cases (a block of no kind or an unknown one, a word into each moved range, a word into the statics, a
plain or a free block) are heap_kinds_walk_probe's, on made-up heap images (ctest).
"""
import argparse
import os
import pathlib
import re
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
import snapshot_diff  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from snapshot_pointer_lint import HEAP_NUMBERS, heap_kinds_table  # noqa: E402
from test_saves import default_save  # noqa: E402

UNIT, RETIRED = 24, 52


def blocks(heap):
    """(offset of the header, units, kind) of each block of a heap image, to its used extent's end."""
    at = 0
    while at + UNIT <= len(heap):
        units, kind = struct.unpack_from("<II", heap, at + 16)
        if not units:
            return
        yield at, units, kind
        at += units * UNIT


def number_words(kind):
    """The words of a kind's type that hold only numbers (pc/src/heap_kind_numbers.h), which the walk lets be."""
    runs = re.findall(rf"X\({kind}, (\d+), (\d+)\)", HEAP_NUMBERS.read_text().split("define VS_HEAP_NUMBER_RUNS")[1])
    return {at for start, size in runs for at in range(int(start), int(start) + int(size), 8)}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    os.environ.update(ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    kinds = heap_kinds_table()
    ids = {kid: (name, holds) for name, (kid, holds, _) in kinds.items()}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    with tempfile.TemporaryDirectory(prefix="heap-kinds-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        card = rood_rpc.save_copy(args.card, work / "saves")
        env = {"ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work), "ROOD_STATES_DIR": str(work / "states")}
        g = launch_at("save_room", card=str(card), fast=True, log=work / "game.log", extra_env=env)
        try:
            base = next(r for r in g.call("snapshot", action="ranges")["ranges"] if r["name"] == "heap")["start"]
            good = work / "good.snap"
            g.call("snapshot", action="save", path=str(good))
            heap = snapshot_diff.read(good)["regions"][snapshot_diff.region_id("heap")]
            live = [(at, units, kind) for at, units, kind in blocks(heap) if kind]

            def refused(what, want):
                log = pathlib.Path(g.log)
                seen = len(log.read_text(errors="replace").splitlines())
                try:
                    g.call("snapshot", action="save", path=str(work / "refused.snap"))
                    check(False, f"{what}: the save refuses")
                    return
                except rood_rpc.RpcError:
                    pass
                said = [x for x in log.read_text(errors="replace").splitlines()[seen:] if x.startswith("[snapshot]")]
                check(any(want in x for x in said), f"{what}: the save refuses, saying {want!r} ({said[-1:] or 'nothing'})")

            # Ashley's stats, in his actor's block: a zero word of them, by its path.
            actor, stats = g.value("vs_battle_actors[0]"), g.value("vs_battle_actors[0]->stats")
            at, units, kind = next(b for b in live if base + b[0] + UNIT <= stats < base + b[0] + b[1] * UNIT)
            name, holds = ids[kind]
            check(holds == "pointers", f"Ashley's stats are in a block of a pointers kind ({name}: {holds})")
            data = g.data("vs_battle_actors[0]->stats[0]")
            start = stats - (base + at + UNIT)
            word = next(o for o in range(0, len(data) - 7, 8)
                        if data[o:o + 8] == bytes(8) and start + o not in number_words(name))
            census = g.call("snapshot", action="census")
            typed = next(o for o in range(0, len(data) - 7, 8) if data[o:o + 8] == bytes(8) and start + o in number_words(name))
            g.store_data("vs_battle_actors[0]->stats[0]", struct.pack("<Q", actor), offset=typed)
            read = g.call("snapshot", action="census")
            check((read["moved"], read["numbers"]) == (census["moved"], census["numbers"] + 1),
                  f"the same address in a word his stats declare as numbers: the census counts it apart ({read['moved']} moved, {read['numbers']} numbers)")
            try:
                g.call("snapshot", action="save", path=str(work / "numbers.snap"))
                check(True, "and the save works")
            except rood_rpc.RpcError as e:
                check(False, f"and the save works: {e}")
            g.store_data("vs_battle_actors[0]->stats[0]", bytes(8), offset=typed)
            g.store_data("vs_battle_actors[0]->stats[0]", struct.pack("<Q", actor), offset=word)
            read = g.call("snapshot", action="census")
            check((read["moved"], read["numbers"]) == (census["moved"] + 1, census["numbers"]),
                  f"in a word they do not: it counts as a raw pointer ({read['moved']} moved, {read['numbers']} numbers)")
            place = stats + word - (base + at + UNIT)
            refused(f"the address of Ashley's actor in a zero word of his stats (a {name} block)",
                    f"a {name} block (unit {at // UNIT}) holds a raw address at +{place:#x}")
            g.store_data("vs_battle_actors[0]->stats[0]", bytes(8), offset=word)

            try:
                g.call("snapshot", action="save", path=str(work / "again.snap"))
                check(True, "the save as the game is works again")
            except rood_rpc.RpcError as e:
                check(False, f"the save as the game is works again: {e}")

            # A state of a block of the retired kind, loaded as a player loads one (F9 on slot 1).
            data = bytearray(good.read_bytes())
            heap_at = data.find(heap)
            at, _, kind = live[0]
            struct.pack_into("<I", data, heap_at + at + 20, RETIRED)
            slot = work / "states/slot1.snap"
            slot.parent.mkdir(parents=True, exist_ok=True)
            slot.write_bytes(bytes(data))
            log = pathlib.Path(g.log)
            seen = len(log.read_text(errors="replace").splitlines())
            vsync = g.status()["vsync"]
            g.call("settings", apply="save_states 1")
            g.call("system", key="f9", down=True)
            g.call("system", key="f9", down=False)
            g.run(10)
            said = [x for x in log.read_text(errors="replace").splitlines()[seen:] if x.startswith(("[snapshot]", "[savestate]"))]
            check(any(f"unknown kind {RETIRED}" in x for x in said),
                  f"a state with a block of the retired kind {RETIRED} is refused ({said or 'nothing'})")
            check(not any(x.startswith("[snapshot] loaded ") for x in said) and g.status()["vsync"] >= vsync + 10,
                  "the game plays on, nothing loaded")
            shutil.rmtree(slot.parent, ignore_errors=True)
        finally:
            g.close()
    print("FAIL" if failures else "PASS", f"({len(failures)} failed)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
