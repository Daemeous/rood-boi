#!/usr/bin/env python3
"""Exact checkpoint rewind, input replay and per-tick digests."""
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import Game, OUT, RpcError
from checkpoints import title


def check(condition, message):
    if not condition:
        raise AssertionError(message)
    print(f"ok:   {message}")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="oracle-", dir=OUT) as directory:
        out = pathlib.Path(directory)
        g = Game.launch(fast=True, log=out / "game.log", extra_env={
                "ROOD_INTERPOLATE": "0",
                "ROOD_CARD1": str(out / "absent-card.mcd"),
                "ROOD_CARD2": str(out / "absent-card2.mcd")})
        try:
            title(g)
            g.call("graphics", interpolate=False)
            try:
                g.rewind()
                raise AssertionError("rewind without mark succeeded")
            except RpcError:
                pass
            marked = g.mark()["vsync"]
            g.run(300)
            first = g.call("snapshot", action="hash")
            g.rewind()
            check(g.status()["vsync"] == marked, "rewind returns to marked vsync")
            g.run(300)
            second = g.call("snapshot", action="hash")
            # snapshot hash includes host wall time in its monolithic state
            # hash; the page-digest proof below compares that region with only
            # the timestamp masked, rather than ignoring native state.
            check({k: v for k, v in first.items() if k != "state"} ==
                  {k: v for k, v in second.items() if k != "state"},
                  f"rewind guest/overlay/VRAM hashes are exact: {first} vs {second}")
            g.rewind()
            g.rewind()
            check(g.status()["vsync"] == marked, "mark survives repeated rewinds")
            rec = out / "pad.rec"
            # Only host monotonic time is excluded, just as snapshot_diff does.
            masks = []
            for params in ({"action": "unknown"}, {"action": "record", "ticks": -1},
                           {"action": "compare"}, {"action": "record", "masks": [[1, -1]]},
                           {"action": "record", "masks": [[1, 1], "bad"]}):
                try:
                    g.call("digest", **params)
                    raise AssertionError(f"invalid digest request accepted: {params}")
                except RpcError:
                    pass
            g.digest("record", ticks=600, masks=masks)
            g.record(rec)
            g.hold(["up"], 90)
            g.press("down", vsyncs=3, settle=30)
            g.run(477)
            g.record(None)
            recorded = g.call("snapshot", action="hash")
            check(g.digest("stop")["recorded"] == 600, "exactly 600 digest samples recorded")
            g.rewind()
            g.replay(rec)
            g.digest("compare")
            g.run(600)
            replayed = g.call("snapshot", action="hash")
            check({k: v for k, v in replayed.items() if k != "state"} ==
                  {k: v for k, v in recorded.items() if k != "state"},
                  "600-vsync input replay reproduces guest/overlay/VRAM state")
            same = g.digest("result")
            check(same["error"] == 0 and same["first_tick"] == -1 and same["ticks"] == 600,
                  f"600-vsync digests bit-identical: {same}")
            g.replay(None)
            g.rewind()
            g.replay(rec)
            g.digest("compare")
            g.run(10)
            # a byte of game state the title does not touch, by name: the first differing page is the range that
            # holds it, at the page of its offset ("<range>+<offset>@<address>", state_diff.c page_name)
            poke = "vs_state_savedEntryDoor"
            at = g.field(poke, length=0).address
            holder = next(r for r in g.call("snapshot", action="ranges")["ranges"]
                          if r["start"] <= at < r["start"] + r["size"])
            page = f"{holder['name']}+{(at - holder['start']) // 4096 * 4096:#x}@"
            original = g.data(poke, 1)
            g.store_data(poke, bytes([original[0] ^ 0x5a]))
            g.run(590)
            poked = g.digest("result")
            check(poked["error"] == 0 and poked["first_tick"] == 10 and
                  any(p.startswith(page) for p in poked["first_pages"]),
                  f"perturbed byte detected with range and offset ({page}): {poked}")
            g.replay(None)
        finally:
            g.close()
    print("PASS oracle checkpoint, replay and digests")
    return 0


if __name__ == "__main__":
    sys.exit(main())
