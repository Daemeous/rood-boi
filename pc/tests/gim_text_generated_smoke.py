#!/usr/bin/env python3
"""The opening quote as real text for a player who has only their own disc files: no pack of their own, no ROOD_GIM_TEXT, no manual tool step.

    python3 pc/tests/gim_text_generated_smoke.py [--out DIR]

The build (pc/tools/build_boot.py, which runs pc/tools/gim_text_pack.py --generate) writes the text packs of JO and NOWLOADING from the disc files into
pc/build/gim_text, which the game reads for a file the player's own pc/user/gim_text has none of. This runs the game as a player does (ui_text font, the game's own pack
lookup) and checks, at 1280 x 960:
  the generated pack     JO.txt has the quote's eight lines, each of whose words is the checked ones (their hashes: pc/tools/gim_text_verified.json), and NOWLOADING.txt exists
  drawn as text          the quote's lines are drawn as text (RPC gim_text: pc_gim_text_drawn), and its frames differ from the original text's in one band of rows per line
  no residue            with the words drawn black on the quote's black ground, no pixel of the picture is left (the dim edge rows of the glyphs are cleared too)
  a player's pack wins   with ROOD_GIM_TEXT naming a directory that has a JO pack (placeholder words), that one is drawn instead (its frames differ from the generated pack's);
                         one that has none of JO leaves the generated one in use, file by file
The game's text is not in the repository: the words are checked by hash, the placeholder words are made up."""
import argparse
import pathlib
import shutil
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
import gim_text_smoke as base  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out")
    args = ap.parse_args()
    if not (ROOT / "data/GIM/JO.GIM").exists():
        print("SKIP: no data/GIM/JO.GIM")
        return 77
    if (ROOT / "pc/user/gim_text/JO.txt").exists():
        print("SKIP: the player's own pack of JO is in pc/user/gim_text (this checks what they get without one)")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "gim_text_generated"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = 0

    def check(ok, what):
        nonlocal failures
        print(("ok:   " if ok else "FAIL: ") + what)
        failures += not ok

    import gim_text_pack
    gen = ROOT / "pc/build/gim_text"
    jo = gen / "JO.txt"
    boxes = [(l.split("|")[0].split()[1:5], l.rpartition("|")[2].strip()) for l in (jo.read_text().splitlines() if jo.exists() else []) if l.startswith("line ")]
    known = set(gim_text_pack.VERIFIED["JO"]["1"])
    right = sum(gim_text_pack.line_hash(tuple(int(v) for v in b), w) in known for b, w in boxes)
    check(len(boxes) == 8 and right == 8, f"the build's pack of JO has {len(boxes)} lines, {right} with the checked words")
    check((gen / "NOWLOADING.txt").exists() or not (ROOT / "data/SLUS_010.40").exists(), "the build's pack of NOWLOADING exists")

    original = base.quote_frames(out / "orig", "original", None)
    modern = base.quote_frames(out / "modern", "font", None)
    drawn = base.QUOTE_DRAWN[str(out / "modern")]
    check(base.QUOTE_DRAWN[str(out / "orig")] == 0, "original text draws no line as text")
    check(drawn >= 8, f"the quote's lines are drawn as text with no pack of the player's: pc_gim_text_drawn {drawn}")
    last = len(original) - 1
    diff = (base.load(original[last]) != base.load(modern[last])).any(axis=2)
    found = base.bands(diff.any(axis=1))
    check(len(found) == 8, f"the last frame differs from the original's in {len(found)} bands of rows, one per line (8)")
    check(int(diff.sum()) > 20000, f"and the words are there: {int(diff.sum())} pixels differ")

    # Nothing of the picture may be left outside the words: with the words drawn black (a forced flat fill, no glow) on the quote's black ground, the frame holds only what the
    # picture still draws. The dim edge rows of the glyphs (below the baseline, under the line's box) used to stay: short dark-blue dashes.
    hidden = base.quote_frames(out / "hidden", "font", None, live={"gim_text_fill": "flat | 000000", "gim_text_fill_force": True, "gim_text_glow": 0})
    left = base.load(hidden[last]).max(axis=2)
    ys, xs = np.nonzero(left > 1)
    check(base.QUOTE_DRAWN[str(out / "hidden")] >= 8 and len(ys) == 0,
          f"no ink of the picture is left outside the words (words drawn black): {len(ys)} pixels above black" + (f", rows {ys.min()}..{ys.max()}" if len(ys) else ""))

    mine = out / "mine"
    mine.mkdir()
    text = jo.read_text() if jo.exists() else ""
    (mine / "JO.txt").write_text("\n".join(l.rpartition("|")[0] + "| ~Lorem ipsum dolor sit amet" if l.startswith("line ") else l for l in text.splitlines()) + "\n")
    own = base.quote_frames(out / "own", "font", mine, generated=True)
    sample = base.load(own[last])
    check(int((sample != base.load(modern[last])).any(axis=2).sum()) > 20000, "a player's pack of JO (ROOD_GIM_TEXT) is drawn instead of the generated one")
    empty = out / "empty"
    empty.mkdir()
    (empty / "STAFF004.txt").write_text("[0]\nline 0 0 10 10 | x\n")  # (a directory of the player's with no JO: the generated one stays in use)
    other = base.quote_frames(out / "other", "font", empty, generated=True)
    check(int((base.load(other[last]) != base.load(modern[last])).any(axis=2).sum()) == 0, "a player's directory with no pack of JO leaves the generated one drawn, per file")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
