#!/usr/bin/env python3
"""Check the symbolic import tables against the native build and owned disc files."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))

from import_tables import ImportTables
from ps1_tables import FUNCTION_TABLE_IMAGES, table_rows


def guest_start(region):
    return int(region.removeprefix("rood_lp64_").removeprefix("plain_").split("_")[0], 16)


def owner(region):
    return region.rsplit("_", 1)[-1] if re.search(r"_(ending|title|plg\d{3})$", region) else "-"


def native_size(region, kind, size):
    return 2 * size if kind == "ptr" else guest_start(region) % 8 + size


def check_build(tables, build):
    identities = (build / "include/import_file_identities.inc").read_text()
    emitted = {path: (int(size), sha) for path, size, sha in re.findall(
        r'^    \{ "([^"]+)", (\d+), "([0-9a-f]{64})" \},$', identities, re.M)}
    assert emitted == tables.files, "generated startup identities differ from import_files.tsv"
    source = (build / "native_imports.c").read_text()
    # (a pointer region is an array of void*, 9922f662d: its words are places a save state names; plain is bytes)
    defined = {name: int(count) * (8 if ctype == "void*" else 1)
               for ctype, name, count in re.findall(r'^__attribute__\(\(used, aligned\(8\)[^;]*\)\) (void\*|unsigned char) (\w+)\[(\d+)\];$',
                                                    source, re.M)}
    assert set(defined) == tables.regions.keys(), "generated native regions differ from import_regions.tsv"
    manifest = dict((region, (int(n), int(is_ptr), path, int(offset), int(size), int(pad)))
                    for region, n, is_ptr, path, offset, size, pad in re.findall(
                        r'^    \{ (\w+), (\d+), ([01]), "([^"]+)", (\d+), (\d+), (\d+), '
                        r'(?:0|import_relocs_\d+), \d+ \},$', source, re.M))
    expected = {}
    for region, (kind, path, offset, size, initializer) in tables.regions.items():
        n = native_size(region, kind, size)
        assert int(defined[region]) == n, region
        if initializer == "disc":
            expected[region] = n, int(kind == "ptr"), path, offset, size, n - size if kind == "plain" else 0
    assert manifest == expected, "generated initializers differ from import_regions.tsv"
    lists = dict(re.findall(r'static const struct pc_import_reloc (import_relocs_\d+)\[\] = \{\n(.*?)\n\};',
                            source, re.S))
    actual = {}
    for region, name, count in re.findall(r'^    \{ (\w+), [^\n]+, (import_relocs_\d+), (\d+) \},$', source, re.M):
        actual[region] = [(int(slot), target, int(addend)) for slot, target, addend in re.findall(
            r'^    \{ (\d+), \(unsigned long long\)\(\(char\*\)&(\w+)\[0\] \+ (\d+)\) \},$',
            lists.pop(name), re.M)]
        assert len(actual[region]) == int(count), region
    assert not lists and actual == tables.relocations, "generated relocations differ from import_relocations.tsv"
    imports = json.loads((build / "lp64_imports.json").read_text())
    for name, (group, start, size) in tables.candidates.items():
        item = imports[name]
        assert item["moved"] and (item["group"] or "-") == group and item["address"] == start and size > 0, name


def check_disc(tables, data):
    blobs = {path: (data / path).read_bytes() for path in tables.file_sizes}
    for path, blob in blobs.items():
        assert (len(blob), sha256(blob).hexdigest()) == tables.files[path], f"{path}: disc identity differs"
    pointer_targets = [(region, guest_start(region), kind, size, owner(region))
                       for region, (kind, _, _, size, _) in tables.regions.items()]
    expected = {}
    for region, (kind, path, offset, size, initializer) in tables.regions.items():
        if path == "-":
            assert initializer == "zero" and offset == 0, region
            continue
        assert 0 <= offset < offset + size <= len(blobs[path]), region
        contents = blobs[path][offset:offset + size]
        assert any(contents) == (initializer == "disc"), region
        if kind != "ptr" or initializer == "zero":
            continue
        assert size % 4 == 0, region
        group = owner(region)
        for index in range(0, size, 4):
            word = int.from_bytes(contents[index:index + 4], "little")
            for target, start, target_kind, extent, target_group in pointer_targets:
                if start <= word < start + extent and (group == target_group or
                        (group in ("title", "ending") and target_group == "-" and start + extent <= FUNCTION_TABLE_IMAGES[1][1])):
                    addend = 2 * (word - start) if target_kind == "ptr" else start % 8 + word - start
                    expected.setdefault(region, []).append((index * 2, target, addend))
                    break
    assert expected == tables.relocations, "relocations differ from the original pointer targets"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "pc/build/boot64")
    parser.add_argument("--data", type=Path, default=ROOT / "data")
    args = parser.parse_args()
    tables = ImportTables(ROOT / "pc/names")
    sizes = {row[0]: int(row[4]) for row in table_rows(ROOT / "pc/names/disc_files.tsv")}
    assert all(sizes[path] == size for path, size in tables.file_sizes.items()), "file extents differ from the disc catalog"
    check_build(tables, args.build)
    if args.data.is_dir():
        check_disc(tables, args.data)
    else:
        print("SKIP disc comparison (no extracted disc files)")
    print(f"PASS: {len(tables.file_sizes)} file extents, {len(tables.candidates)} candidates, "
          f"{len(tables.regions)} regions and {sum(map(len, tables.relocations.values()))} symbolic relocations")


if __name__ == "__main__":
    main()
