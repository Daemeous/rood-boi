#!/usr/bin/env python3
"""The string tables' headers and placeholders the C units are built against.

    python3 pc/tools/string_assets.py [--out DIR]    write the build's include/build/assets/** from the committed pc/names (no disc)
    python3 pc/tools/string_assets.py --export       from the user's disc: write pc/names/string_headers/** and the words column of string_assets.tsv
    python3 pc/tools/string_assets.py --check        compare the committed headers and sizes with what the user's disc makes (a different disc fails)

The menus and the battle's text code include build/assets/<stem>.h (the VS_<table>_OFFSET and _INDEX enums) and <stem>.vsString (the table as 16-bit words).
The decompilation's make wrote them from the disc's files; here the same tools (tools/etc/vsString*.py, the committed assets/<stem>.yaml key lists) make them
from the files' bytes, at the places pc/names/string_assets.tsv gives. The headers hold only the names (assets/<stem>.yaml keys) and numeric offsets, so they are
committed under pc/names/string_headers (export_ps1_symbols.py writes them); the text itself is never committed: the table says where, the disc says what."""
import argparse
import hashlib
import json
import re
import pathlib
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]


def rows():
    out = []
    for line in (ROOT / "pc/names/string_assets.tsv").read_text(encoding="utf-8").splitlines():
        if line and not line.startswith("#"):
            stem, kind, file, start, end, length, keys, words = line.split("\t")
            out.append((stem, kind, file, int(start), None if end == "end" else int(end), int(length), keys, int(words)))
    return out


def table_strings(data):
    """The strings of a vsString table (tools/kaitai/parsers/lib/string_table.py: the first word, the first string's offset, is also the number of words
    offsets, which start at the table's start; strings end in 0xE7), as bytes."""
    count = struct.unpack_from("<h", data, 0)[0]
    texts = []
    for i in range(count):
        offset = struct.unpack_from("<h", data, 2 * i)[0] * 2
        texts.append(data[offset:data.index(0xE7, offset)])
    return texts


def make(row, data_root, include, scratch, sources):
    """Write <stem>.h (and <stem>.vsString for a table) under include/build/assets."""
    sys.path.insert(0, str(ROOT))
    from tools.etc.vsString import write_table
    from tools.etc.vsString_yaml import read_yaml, write_binary_data, write_binary_header, write_data, write_header
    stem, kind, file, start, end, length, keys, words = row
    data = (data_root / file).read_bytes()[start:end]
    if kind == "range":  # no header: only where the game finds the bytes at start-up
        sources.append({"key": stem, "file": file, "offset": start, "bytes": end - start})
        return None
    keys_path = ROOT / "assets" / keys
    table = scratch / (stem.replace("/", "_") + ".yaml")
    if kind == "fixed":
        records = [data[i * length:(i + 1) * length] for i in range(len(data) // length)]
        write_table(records, keys_path, table)
    else:
        write_table(table_strings(data), keys_path, table)
    target = include / "build/assets" / stem
    target.parent.mkdir(parents=True, exist_ok=True)
    header_path = target.with_name(target.name + ".h")
    if kind == "fixed":
        strings, offsets, enums, indices = read_yaml(table, 0)
        padded = [s + b"\x00" * (length - len(s)) if len(s) < length else s for s in strings]
        if any(len(s) > length for s in padded):
            raise SystemExit(f"{stem}: an encoded string is longer than {length}")
        write_binary_header(offsets)
        write_header(header_path, header_path.stem.replace(".", "_"), enums, indices)
        return None
    else:
        strings, offsets, enums, indices = read_yaml(table)
        data_path = target.with_name(target.name + ".vsString")
        write_data(data_path, offsets, strings)
        real = [int(w, 16) for w in re.findall(r"0x([0-9A-F]{4})", data_path.read_text())]
        if b"".join(w.to_bytes(2, "little") for w in real) != data[:2 * len(real)]:
            raise SystemExit(f"{stem}: the table the keys make is not the disc file's bytes at {start:#x}")
        # The array the units include this in is filled from the disc at start-up (import_data.c: PC_DISC_TEXT); here it only has the right size and
        # a first word that is not zero (so it is initialised data, kept by the overlays' restarts, and not .bss).
        data_path.write_text("0x0001, " + "0x0000, " * (len(real) - 1))
        write_header(header_path, header_path.stem.replace(".", "_"), enums, indices)
        sources.append({"key": stem, "file": file, "offset": start, "bytes": 2 * len(real)})
        return len(real)


HEADERS = ROOT / "pc/names/string_headers"


def generate(include):
    """The build's include/build/assets: the committed headers, a placeholder of the right size for each table the units include (the array is filled from the disc
    at start-up), and where each range lies on the disc. No disc file is read. Returns the ranges (key, file, offset, bytes)."""
    target = pathlib.Path(include) / "build/assets"
    sources = []
    for stem, kind, file, start, end, length, keys, words in rows():
        if kind == "range":
            sources.append({"key": stem, "file": file, "offset": start, "bytes": end - start})
            continue
        files = {stem + ".h": (HEADERS / (stem + ".h")).read_text()}
        if kind == "table":
            files[stem + ".vsString"] = "0x0001, " + "0x0000, " * (words - 1)
            sources.append({"key": stem, "file": file, "offset": start, "bytes": 2 * words})
        for name, text in files.items():
            path = target / name
            if not path.exists() or path.read_text() != text:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
    return sources


def export(data_root=ROOT / "data"):
    """From the user's disc: the headers into pc/names/string_headers and the words column of the table."""
    lines = (ROOT / "pc/names/string_assets.tsv").read_text(encoding="utf-8").splitlines()
    out = [lines[0]]
    made = {}
    with tempfile.TemporaryDirectory() as scratch:
        include = pathlib.Path(scratch) / "include"
        for row in rows():
            sources = []
            made[row[0]] = make(row, data_root, include, pathlib.Path(scratch), sources)
            if row[1] != "range":
                target = HEADERS / (row[0] + ".h")
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes((include / "build/assets" / (row[0] + ".h")).read_bytes())
    for line in lines[1:]:
        cells = line.split("\t")
        cells[7] = str(made[cells[0]] or 0)
        out.append("\t".join(cells))
    (ROOT / "pc/names/string_assets.tsv").write_text("\n".join(out) + "\n", encoding="utf-8")


def check(data_root=ROOT / "data"):
    """What the user's disc makes against what is committed: the headers and the tables' sizes."""
    bad = 0
    with tempfile.TemporaryDirectory() as scratch:
        include = pathlib.Path(scratch) / "include"
        for row in rows():
            words = make(row, data_root, include, pathlib.Path(scratch), [])
            if row[1] == "range":
                continue
            if (include / "build/assets" / (row[0] + ".h")).read_bytes() != (HEADERS / (row[0] + ".h")).read_bytes():
                print(f"differs: {row[0]}.h")
                bad += 1
            if row[1] == "table" and words != row[7]:
                print(f"differs in size: {row[0]} ({words} words on the disc, {row[7]} committed)")
                bad += 1
    print("the committed string headers match the disc" if not bad else f"{bad} differ")
    return 1 if bad else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "pc/build/boot64/include")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--export", action="store_true")
    mode.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if args.export:
        export()
        return 0
    if args.check:
        return check()
    generate(args.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
