#!/usr/bin/env python3
"""The port arena (memory lane S6: game/common/port_arena.zig; decoded file objects, never the game heap).

    python3 pc/tests/port_arena_smoke.py [--card pc/build/test-saves]

In the save room (the battle overlay has loaded Ashley's weapon file, which decodes into the arena):
  - the snapshot range list names "port" (so snapshots, the Oracle digest and the in-process rewind carry it)
  - the header is sound: the bump offset and the high-water mark are past the header (the weapon file was decoded) and
    equal (nothing was released out of order), and every root slot is empty (the decoder released its record)
  - a word written into the arena after the in-process checkpoint comes back at rewind (the range is restored)
The arena is raw memory by design (it has no symbol), so this test reads it by address: through RPC raw, the one method
that takes one, which the game answers only when launched with ROOD_RPC_RAW=1 (it also checks raw's refusals, and that
it is off without the switch)."""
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
from rood_rpc import RpcError  # noqa: E402

HEADER = 0x130  # port_arena.zig: top, high, 8 roots, 64 free-list heads, rounded to 16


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
                     extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0", "ROOD_RPC_RAW": "1"})
    try:
        ranges = game.call("snapshot", action="ranges")["ranges"]
        port = [r for r in ranges if r["name"] == "port"]
        check(len(port) == 1 and port[0]["size"] >= 0x10000, f"the snapshot ranges hold 'port': {port}")
        base, size = port[0]["start"], port[0]["size"]
        head = game.raw_read(base, 0x40)
        top, high = struct.unpack_from("<II", head, 0)
        roots = struct.unpack_from("<8I", head, 8)
        check(top > HEADER and top == high, f"the weapon file was decoded (top {top:#x}, high {high:#x})")
        check(not any(roots), f"every root slot is empty (the decoder released its record): {roots}")
        game.mark()
        spot = base + size - 16
        before = game.raw_read(spot, 16)
        game.raw_write(spot, b"\xa5" * 16)
        game.run(2)
        game.rewind()
        after = game.raw_read(spot, 16)
        check(after == before, "a write into the arena after the checkpoint is undone by the rewind")
        # raw's refusals: an address in no range it serves, a write into code, a range past its 64 KiB
        code = game.field("main", length=0).address
        for what, params in [("unmapped", {"address": 0x1000, "length": 4}), ("code", {"address": code, "hex": "00"}),
                             ("too long", {"address": base, "length": 0x10001})]:
            try:
                game.call("raw", **params)
                check(False, f"raw refuses {what}")
            except RpcError:
                check(True, f"raw refuses {what}")
    finally:
        game.close()
    # off without ROOD_RPC_RAW=1, at an address it would serve: only the switch refuses it
    game = launch_at("title", card=out / "card1.mcd", fast=True, log=out / "game-off.log", extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0"})
    try:
        game.call("raw", address=game.field("randIndex", length=0).address, length=4)
        check(False, "raw is off without ROOD_RPC_RAW=1")
    except RpcError as error:
        check("off" in str(error), f"raw is off without ROOD_RPC_RAW=1 ({error})")
    finally:
        game.close()
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
