#!/usr/bin/env python3
"""Write pc/names/asset_digests.tsv: the size and SHA-256 of every file of the retail disc as the extracted tree (data/) holds it: a
file's bytes, a stream (XA) as its sectors' 2336 bytes after the sync and header. The build compiles them in (asset_ids.py,
pc_asset_digests[]) and the first-run setup checks what it unpacks against them. Developers only, and only when disc_files.tsv changes;
digests and sizes, nothing of the disc.

    python3 pc/tools/asset_digests.py [--image disks/SLUS-01040.bin | --tree data] [--check]
"""
import argparse
import hashlib
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from extract_disc import ROOT, entries, file_bytes, stream_bytes  # noqa: E402

TABLE = ROOT / "pc/names/asset_digests.tsv"


def rows():
    """(path, stream?, first sector, sectors, bytes) of the disc's files and streams, in its order."""
    return sorted([(p, False, *place) for p, *place in entries()] + [(p, True, *place) for p, *place in entries("XA")],
                  key=lambda r: r[2])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("--image", type=pathlib.Path, default=ROOT / "disks/SLUS-01040.bin")
    source.add_argument("--tree", type=pathlib.Path)
    parser.add_argument("--check", action="store_true", help="write nothing: compare with the committed table")
    args = parser.parse_args()
    lines = ["# path\tbytes\tSHA-256"]
    image = None if args.tree else args.image.open("rb")
    for path, stream, first, sectors, size in rows():
        data = (args.tree / path).read_bytes() if args.tree \
            else stream_bytes(image, first, sectors) if stream else file_bytes(image, first, sectors, size)
        if len(data) != size:
            raise SystemExit(f"{path}: {len(data)} bytes, disc_files.tsv says {size}")
        lines.append(f"{path}\t{size}\t{hashlib.sha256(data).hexdigest()}")
    text = "\n".join(lines) + "\n"
    if args.check:
        same = TABLE.exists() and TABLE.read_text(encoding="utf-8") == text
        print(f"{len(lines) - 1} digests: " + ("the committed table's" if same else f"not what {TABLE.relative_to(ROOT)} says"))
        return 0 if same else 1
    TABLE.write_text(text, encoding="utf-8")
    print(f"{len(lines) - 1} digests in {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
