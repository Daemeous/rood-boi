#!/usr/bin/env python3
"""Check a disc image against the files the game was written for, writing nothing: each file of
pc/names/import_files.tsv (the ones the game checks at start-up, import_data.c) is read from the image
by its place in pc/names/disc_files.tsv and compared by size and SHA-256. The builders' disc check.

    python3 pc/tools/check_disc.py [--image disks/SLUS-01040.bin]
"""
import argparse
import hashlib
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from extract_disc import ROOT, SECTOR, entries, file_bytes  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--image", type=pathlib.Path, default=ROOT / "disks/SLUS-01040.bin")
    args = parser.parse_args()
    if not args.image.exists():
        raise SystemExit(f"{args.image}: no such file")
    if args.image.stat().st_size % SECTOR:
        raise SystemExit(f"{args.image}: not a raw image of {SECTOR}-byte sectors (use the .bin of a BIN/CUE rip)")
    places = {path: (first, sectors) for path, first, sectors, _ in entries()}
    wanted = []
    for line in (ROOT / "pc/names/import_files.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            path, size, sha = line.split("\t")
            wanted.append((path, int(size), sha))
    bad = []
    with open(args.image, "rb") as image:
        for path, size, sha in wanted:
            first, sectors = places[path]
            try:
                data = file_bytes(image, first, sectors, size)
            except SystemExit as e:
                bad.append(f"{path}: {e}")
                continue
            if len(data) != size or hashlib.sha256(data).hexdigest() != sha:
                bad.append(f"{path} differs")
    if bad:
        print("\n".join(bad[:10]) + (f"\n... and {len(bad) - 10} more" if len(bad) > 10 else ""))
        print(f"{len(bad)} of {len(wanted)} files differ from Vagrant Story (USA), SLUS-01040")
        return 1
    print(f"All {len(wanted)} checked files match Vagrant Story (USA), SLUS-01040")
    return 0


if __name__ == "__main__":
    sys.exit(main())
