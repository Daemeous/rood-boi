#!/usr/bin/env python3
"""The resident container follows a loaded save (pc/src/ui/container_resident.c, MENU7 / TITLE hooks).

The game loads the test card's first save through the title (checkpoint save_room) and holds that journey's
storage container in the resident store (container_store.h). Each case puts a native sidecar next to the card
(container_store.c's format: written here field by field, not with the game's code) and asks the RPC `resident`
what the game holds after the load:

  no sidecar              the card's container imported (the card's own save: empty)
  a matching sidecar      the sidecar's store whole: 3 weapons, 300 blades, 400 armor, 999 misc (past what the card
                          section holds), references past a byte
  a stale sidecar         its digest names other card bytes: the card wins (imported, empty)
  an unknown version      ignored: imported
  a damaged sidecar       a reference past its array: ignored, imported

Card safety as the other save tests (card_fixtures.card_guard; the player's cards hashed before and after).
Skipped (77) without a card.

    python3 pc/tests/container_resident_check.py [--card pc/build/test-saves]"""
import argparse
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import card_fixtures as cf  # noqa: E402

CONTAINER_BYTES = 0x3C00


def sidecar(counts, section, refs=None, version=1, bad_ref=False):
    """card_fixtures.store_sidecar for counts per category of blank items (a first byte that differs between them); refs:
    {(category, index): (ref0..ref4, parent, shield)}; bad_ref: weapon 0's first reference points past the blades."""
    refs = refs or {}
    categories = []
    for category, n in enumerate(counts):
        items = []
        for i in range(n):
            rec = bytearray(64)
            rec[8] = 1 + i % 200
            r = refs.get((category, i), (0, 0, 0, 0, 0, 0, 0))
            items.append((rec, list(r[:5]), r[5], r[6]))
        categories.append(items)
    if bad_ref:
        categories[0][0] = (categories[0][0][0], [0x7FFF, 0, 0, 0, 0], 0, 0)
    return cf.store_sidecar(categories, section, version)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=None)
    args = parser.parse_args()
    card = cf.card_source(args.card or cf.default_save())  # (a card image: the import is the subject)
    if not card.exists():
        print("SKIP: no memory card", card)
        return 77
    # Each case must load the save through the title (that load reads the sidecar): never resume a cached
    # save_room snapshot, which another suite may have made for this card.
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = OUT / "container_resident"
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    failures = []

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what)
        if not ok:
            failures.append(what)

    section = bytes(cf.decode(cf.first_save(card))[cf.CONTAINER_AT:cf.CONTAINER_AT + CONTAINER_BYTES])
    wide = {(0, 0): (300, 0, 0, 0, 0, 0, 0)}  # weapon 0 names blade 300 (past a byte; the blade has no parent)
    big = (3, 300, 0, 0, 400, 0, 999)
    cases = [
        ("no sidecar", None, [0] * 7, False, 0),
        ("a matching sidecar", sidecar(big, section, wide), list(big), True, 300),
        ("a stale sidecar", sidecar(big, b"\1" + section[1:]), [0] * 7, False, 0),
        ("an unknown version", sidecar(big, section, version=9), [0] * 7, False, 0),
        ("a damaged sidecar", sidecar(big, section, bad_ref=True), [0] * 7, False, 0),
    ]
    with cf.card_guard(out / "cards", source=card) as cards:
        for name, data, counts, from_sidecar, max_ref in cases:
            path = out / f"case-{len(name)}-{name.split()[0]}.mcd"
            save_copy(cards.card1, path)
            side = pathlib.Path(str(path) + ".container1")
            if data is not None:
                side.write_bytes(data)
            g = launch_at("save_room", card=path, fast=True, log=out / f"{name.replace(' ', '_')}.log",
                          extra_env={"ROOD_LIGHTS": str(out / "lights"), "ROOD_GI": "0"})
            try:
                held = g.call("resident")
            finally:
                g.close()
            check(held["valid"] and held["held"], f"{name}: the game holds the journey's container ({held})")
            check(held["counts"] == counts, f"{name}: counts {held['counts']} (want {counts})")
            if from_sidecar:
                check(held["max_ref"] == max_ref, f"{name}: a reference to {held['max_ref']} survived (want {max_ref})")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
