#!/usr/bin/env python3
"""The renderer counts a draw that reads palette colours their owner gave up (render_stats `palette_reads_released`; boot_sdk.c
pc_image_gone, gpu_hw.c palette_released): made to fire on purpose, so a run where it stays 0 means something.

    python3 pc/tests/palette_release_smoke.py [--card pc/build/test-saves]

In the save room (the card's newest save), through RPC `images {place, unplace}`:

- nothing given up: the count does not move over 60 vsyncs;
- an image placed over a palette row no draw reads (row 244) and freed: the count does not move (a release alone is not a read);
- an image placed over the room's first palette row (row 224, the room's polygons read it every frame) and freed: the count moves, and
  keeps moving while the row is drawn;
- the row written again (an image placed there with the colours the row held, read before): the count stops moving.

Frame-based waits only (RPC step counts).
"""
import argparse
import os
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.pop("ROOD_TEST_SNAPSHOT_DIR", None)  # (the room's own draws from its load, never a resumed picture)
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402
from rood_rpc import save_copy  # noqa: E402

PALETTE = 2  # PC_IMAGE_PALETTE (upload_mode.h)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="palette-release-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log")
    try:
        def reads():
            return game.call("render_stats")["palette_reads_released"]

        def release(name, y):
            """An image placed over palette row y and freed: the row's colours as they were (read through it)."""
            handle = game.call("images", place={"name": name, "w": 256, "h": 1, "kind": PALETTE, "depth": 0, "x": 768, "y": y})["handle"]
            colours = game.call("images", read={"name": name, "x": 0, "y": 0, "w": 256, "h": 1})["words"]
            game.call("images", unplace=handle)
            return colours

        game.run(30)
        before = reads()
        game.run(60)
        check(reads() == before, f"nothing given up: no read counted ({before} then {reads()})")

        release("test.unread_palette", 244)
        game.run(60)
        check(reads() == before, f"a row no draw reads given up: no read counted ({before} then {reads()})")

        colours = release("test.room_palette", 224)
        game.run(30)
        fired = reads()
        check(fired > before, f"the room's palette row given up while the room is drawn: its reads counted ({before} then {fired})")
        game.run(30)
        check(reads() > fired, f"... and counted for as long as it is drawn ({fired} then {reads()})")

        handle = game.call("images", place={"name": "test.room_palette", "w": 256, "h": 1, "kind": PALETTE, "depth": 0, "x": 768, "y": 224,
                                            "words": colours})["handle"]
        game.run(10)
        held = reads()
        game.run(60)
        check(reads() == held, f"the row written again: no read counted from then on ({held} then {reads()})")
    finally:
        game.close()
    print("PASS" if not failures else f"FAIL: {len(failures)} check(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
