#!/usr/bin/env python3
"""Extract the disc image's files into data/ (the tree the build and ROOD_ASSETS=files read), from pc/names/disc_files.tsv: the files' places (path, first sector,
sectors, bytes). Nothing of the disc is kept in the repository; this reads the user's image (disks/SLUS-01040.bin: raw 2352-byte sectors) and writes the user's tree.

    python3 pc/tools/extract_disc.py [--image disks/SLUS-01040.bin] [--out data] [--verify]
"""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
SECTOR = 2352


def entries():
    for line in (ROOT / "pc/names/disc_files.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            path, kind, first, sectors, size = line.split("\t")
            if kind == "File":  # (the XA streams stay on the image: the game plays them from it)
                yield path, int(first), int(sectors), int(size)


def file_bytes(image, first, sectors, size):
    out = bytearray()
    for i in range(sectors):
        image.seek((first + i) * SECTOR)
        raw = image.read(SECTOR)
        if len(raw) != SECTOR or raw[15] not in (1, 2):
            raise SystemExit(f"sector {first + i}: not a data sector (is this the retail disc image?)")
        out += raw[24 if raw[15] == 2 else 16:][:2048]
    return bytes(out[:size])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--image", type=pathlib.Path, default=ROOT / "disks/SLUS-01040.bin")
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "data")
    parser.add_argument("--verify", action="store_true", help="write nothing: compare the extracted tree with the image and list the differences")
    args = parser.parse_args()
    if not args.image.exists():
        print(f"no disc image at {args.image}: pass --image, or put the image at disks/SLUS-01040.bin", file=sys.stderr)
        return 1
    bad = count = 0
    with args.image.open("rb") as image:
        for path, first, sectors, size in entries():
            data = file_bytes(image, first, sectors, size)
            target = args.out / path
            count += 1
            if args.verify:
                if not target.exists() or target.read_bytes() != data:
                    print("differs:", path)
                    bad += 1
                continue
            if target.exists() and target.stat().st_size == size and target.read_bytes() == data:
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
    print(f"{count} files, {bad} differ" if args.verify else f"{count} files in {args.out}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
