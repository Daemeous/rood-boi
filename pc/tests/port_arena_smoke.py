#!/usr/bin/env python3
"""The port arena (memory lane S6: game/common/port_arena.zig; decoded file objects, never the game heap).

    python3 pc/tests/port_arena_smoke.py [--card pc/build/test-saves]

In the save room (the battle overlay has loaded Ashley's weapon file, which decodes into the arena):
  - the snapshot range list names "port" (so snapshots, the Oracle digest and the in-process rewind carry it)
  - the header is sound: the bump offset and the high-water mark are past the header (the weapon file was decoded) and
    equal (nothing was released out of order), and every root slot is empty (the decoder released its record)
  - a word written into the arena after the in-process checkpoint comes back at rewind (the range is restored)
The arena is named like the rest of the game's memory (psx_types.h rood_port_arena, the layout port_arena.zig checks):
rood_port_base->header, and its units at an offset."""
import argparse
import pathlib
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

HEADER = 0x130  # psx_types.h ROOD_PORT_HEADER: top, high, 8 roots, 64 free-list heads, rounded to 16


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="port-arena-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=out / "game.log",
                     extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0"})
    try:
        ranges = game.call("snapshot", action="ranges")["ranges"]
        port = [r for r in ranges if r["name"] == "port"]
        check(len(port) == 1 and port[0]["size"] >= 0x10000, f"the snapshot ranges hold 'port': {port}")
        check(game.value("rood_port_base") == port[0]["start"], "rood_port_base names the range's start")
        units = game.info("rood_port_base->units")
        check(HEADER + units["size"] == port[0]["size"],
              f"the arena's record covers the range (header {HEADER:#x}, units {units['size']:#x})")
        top, high = game.value("rood_port_base->header.top"), game.value("rood_port_base->header.high")
        roots = struct.unpack("<8I", game.data("rood_port_base->header.roots"))
        check(top > HEADER and top == high, f"the weapon file was decoded (top {top:#x}, high {high:#x})")
        check(not any(roots), f"every root slot is empty (the decoder released its record): {roots}")
        game.mark()
        spot = units["size"] - 16  # (the arena's last 16 bytes, past anything decoded)
        before = game.data("rood_port_base->units", 16, spot)
        game.store_data("rood_port_base->units", b"\xa5" * 16, offset=spot)
        check(game.data("rood_port_base->units", 16, spot) == b"\xa5" * 16,
              "a write into the arena's units by name lands")
        game.run(2)
        game.rewind()
        after = game.data("rood_port_base->units", 16, spot)
        check(after == before, "a write into the arena after the checkpoint is undone by the rewind")
    finally:
        game.close()
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
