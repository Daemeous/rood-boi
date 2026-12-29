#!/usr/bin/env python3
"""The pointer census (T17-S1, S3): no raw pointer is left in a save state.

    python3 pc/tests/snapshot_census_smoke.py [--card pc/build/test-saves] [--only NAME,...] [--limit N]

At each test checkpoint (checkpoints.py), and again FRAMES vsyncs and a field menu open and close later,
RPC snapshot census lists the 4-aligned 8-byte words of the state, as a file would hold it after the link codecs,
whose value is an address in a saved region, the game stack or the game image (snapshot.c
pc_snapshot_census). Each is a pointer no codec encodes: a resume elsewhere would leave it pointing at the
old place. The words into the image and its statics count too: an image loaded elsewhere (position-independent,
T17-S3) leaves them pointing at the old place. The game boots to each checkpoint (no save state) with the heap, port arena and stack where the
system places them (ROOD_TEST_SNAPSHOT_RELOCATE=1), so a pointer's value is nothing like the small numbers
near the fixed addresses that a pair of 32-bit fields can spell.
A free heap block's payload is saved as zero (it is not state: blocks are handed out zeroed), so it holds none.
Names come from the binary's layout table (snapshot_diff.Symbols). PASS when the count (moved and pinned) is 0 everywhere.
"""
import argparse
import collections
import os
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402
import snapshot_diff  # noqa: E402


def name(symbols, word, bias=0):
    if word["region"] in ("heap", "port"):  # (heap objects have no names here: the region)
        return word["region"]
    return symbols.name(word["at"] - bias)


def target(symbols, word, bias=0):
    if word["to"] in ("heap", "port", "stack"):
        return word["to"]
    at = word["to_at"] - bias
    named = symbols.code_name(at) if word["to"] == "image" else symbols.name(at)
    return f"{word['to']} {re.sub(r'[+]0x[0-9a-f]+$', '', named)}"  # (the object pointed at)


def census(game, symbols, label, limit, results=None):
    """The census's lines and its count of raw words: those into the heap, port arena or stack (moved), and those into
    the image and its statics (pinned), which a resume of the image loaded elsewhere would leave pointing at the old
    place. Names by the binary's link addresses, where this process loaded it taken off (snapshot_diff.load_bias).
    The result is appended to `results`, if given."""
    result = game.call("snapshot", action="census", limit=limit)
    if results is not None:
        results.append(result)
    if "error" in result:
        return [f"{label}: {result['error']}"], 1
    listed = result["count"] - result["moved"]
    pinned_words = {"words": []}
    while len(pinned_words["words"]) < listed:  # (pages: a reply holds some hundreds)
        page = game.call("snapshot", action="census", skip=len(pinned_words["words"]), limit=listed, pinned=True)
        if "error" in page or not page["words"]:
            return [f"{label}: the census's pinned words did not list ({page.get('error', 'none')})"], 1
        pinned_words["words"] += page["words"]
    bias = snapshot_diff.load_bias(game, symbols)
    # (a word the layout table types as an integer only looks like an address: not counted; nor, while the image is
    # pinned, a heap word, which nothing types: the pinned image sits low, where a heap's colours and packed fields
    # land. A position-independent image sits where no such number reaches, and every word into it counts.)
    pinned_list = [w for w in pinned_words.get("words", [])
                   if (symbols.position_independent if w["region"] in ("heap", "port")
                       else not symbols.holds_integer(w["at"] - bias))]
    pinned = len(pinned_list)
    lines = [f"{label}: {result['moved']} raw pointers into the heap, port arena or stack and {pinned} into the image "
             f"and its statics ({listed - pinned} more that only look like addresses), resume kind {result['kind']}"]
    for kind, words in (("moved", result["words"]), ("pinned", pinned_list)):
        shown = collections.Counter()
        for word in words:
            shown[f"{re.sub(r'\[\d+\]', '[]', name(symbols, word, bias))} -> {target(symbols, word, bias)}"] += 1  # (array elements together)
        lines += [f"    {kind}: {where}" + (f" (x{n})" if n > 1 else "") for where, n in shown.most_common(40)]
        if len(shown) > 40:
            lines.append(f"    {kind}: ... {len(shown) - 40} more")
    return lines, result["moved"] + pinned


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path, default=default_save())
    parser.add_argument("--only", default="", help="comma-separated checkpoint names")
    parser.add_argument("--limit", type=int, default=400, help="words listed per census")
    args = parser.parse_args()
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # boot: a resumed state's stale words would hold the old addresses
    symbols = snapshot_diff.Symbols(rood_rpc.BINARY)
    names = [n for n in checkpoints.CHECKPOINTS if not args.only or n in args.only.split(",")]
    total = 0
    for checkpoint in names:
        needs_card = checkpoints.CHECKPOINTS[checkpoint][0]
        game = checkpoints.launch_at(checkpoint, card=args.card if needs_card else None, fast=True,
                                     extra_env={"ROOD_TEST_SNAPSHOT_RELOCATE": "1"})
        try:
            game.call("graphics", interpolate=False)
            lines, count = census(game, symbols, f"{checkpoint} at the checkpoint", args.limit)
            game.run(checkpoints.FRAMES)
            checkpoints._menu_probe(game)
            more, later = census(game, symbols, f"{checkpoint} {checkpoints.FRAMES} vsyncs and a menu later", args.limit)
        finally:
            game.close()
        total += count + later
        print("\n".join(lines + more), flush=True)
    print("PASS" if not total else "FAIL", f"({total} raw pointers in {len(names)} checkpoints' states)")
    return 1 if total else 0


if __name__ == "__main__":
    sys.exit(main())
