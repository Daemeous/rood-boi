#!/usr/bin/env python3
"""The built game holds none of the original's bytes (T11 P4): the starting data of the data imports is read from the disc at start-up.

    python3 pc/tests/import_data_absent_check.py [BINARY]

Takes a 64-byte window every 4 KiB of each original program file the game reads its data from (the executable, BATTLE, ENDING, TITLE, the effect plug-ins),
leaves out the windows that are mostly one byte value (zero fills, a repeated colour: they occur anywhere), and searches the built binary for the rest.
More than TABLES_IN_SOURCE hits fails: two windows (one of the executable at 0x31000, one of TITLE.PRG at 0xe000) are tables the decompiled C source defines itself
(they are in the source tree and compiled into the program like any constant; they are not the imports' bytes). A binary built before P4 (-DOLD) is full of them, which is how the check shows it can see: --expect-hits N asserts at least N.
Skips without the files or the binary."""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
FILES = ["SLUS_010.40", "BATTLE/BATTLE.PRG", "BATTLE/INITBTL.PRG", "ENDING/ENDING.PRG", "TITLE/TITLE.PRG"]
WINDOW, STRIDE, VARIETY = 64, 4096, 16
TABLES_IN_SOURCE = 2


def windows(blob):
    for at in range(0, len(blob) - WINDOW, STRIDE):
        chunk = blob[at:at + WINDOW]
        if len(set(chunk)) >= VARIETY:
            yield chunk


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("binary", nargs="?")
    parser.add_argument("--expect-hits", type=int, default=0, help="the control: a binary that holds the bytes must show at least this many")
    args = parser.parse_args()
    import rood_rpc
    binary = pathlib.Path(args.binary) if args.binary else rood_rpc.BINARY
    files = [ROOT / "data" / f for f in FILES] + sorted((ROOT / "data/EFFECT").glob("PLG*.BIN"))
    files = [f for f in files if f.is_file()]
    if not binary.is_file() or not files:
        print(f"skip: no binary {binary} or no extracted files")
        return 0
    image = binary.read_bytes()
    checked = hits = 0
    for path in files:
        for chunk in windows(path.read_bytes()):
            checked += 1
            if image.find(chunk) >= 0:
                hits += 1
                if hits <= 5:
                    print(f"  a window of {path.name} is in the binary")
    print(f"{checked} windows of {len(files)} original files; {hits} found in {binary.name} ({len(image)} bytes)")
    if args.expect_hits:
        ok = hits >= args.expect_hits
        print("PASS (the control sees them)" if ok else f"FAIL: expected at least {args.expect_hits} hits")
        return 0 if ok else 1
    print("PASS" if hits <= TABLES_IN_SOURCE else "FAIL: the built game holds the original's bytes")
    return 1 if hits > TABLES_IN_SOURCE else 0


if __name__ == "__main__":
    sys.exit(main())
