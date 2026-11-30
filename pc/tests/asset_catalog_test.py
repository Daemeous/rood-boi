#!/usr/bin/env python3
"""The asset catalog (pc/src/asset_catalog.c, generated into the build by build_boot.py): sorted by sector, no two files overlap,
and every file the game names by a VS_<NAME>_LBA constant (build/src/include/lbas.h) starts an asset of the catalog, whose id is the
VS_<NAME>_ASSET of build/src/include/asset_ids.h.

    python3 pc/tests/asset_catalog_test.py [build dir]"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
table = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "pc/build/boot64") / "asset_catalog_table.c"
rows = [(m[0], int(m[1]), int(m[2])) for m in re.findall(r'\{ "([^"]+)", (\d+), (\d+), \d+u, \'\w\' \}', table.read_text())]
count = int(re.search(r"pc_asset_count = (\d+)", table.read_text())[1])
assert rows and len(rows) == count, f"{len(rows)} rows, count {count}"
assert [r[1] for r in rows] == sorted(r[1] for r in rows), "not sorted by sector"
for (a, la, na), (b, lb, _) in zip(rows, rows[1:]):
    assert la + na <= lb, f"{a} ({la}+{na}) overlaps {b} ({lb})"
starts = {lba for _, lba, _ in rows}
names = re.findall(r"^#define (VS_\w+)_LBA (\d+)$", (ROOT / "build/src/include/lbas.h").read_text(), re.M)
missing = [n for n, lba in names if int(lba) not in starts]
assert not missing, f"{len(missing)} VS_*_LBA constants start no asset: {missing[:5]}"
# asset_ids.h (generated beside lbas.h): VS_<FILE>_ASSET is the index of the asset that VS_<FILE>_LBA starts, and VS_<FILE>_SIZE is
# its sectors' bytes: the three say the same file.
ids = dict(re.findall(r"^#define (VS_\w+)_ASSET (\d+)$", (ROOT / "build/src/include/asset_ids.h").read_text(), re.M))
sizes = dict(re.findall(r"^#define (VS_\w+)_SIZE (\d+)$", (ROOT / "build/src/include/lbas.h").read_text(), re.M))
assert len(ids) == len(rows) and set(ids) == {n for n, _ in names}, "asset_ids.h and lbas.h name different files"
wrong = [n for n, lba in names if rows[int(ids[n])][1] != int(lba)]
assert not wrong, f"{len(wrong)} VS_*_ASSET ids are not the asset at their VS_*_LBA: {wrong[:5]}"
wrong = [n for n in ids if n in sizes and rows[int(ids[n])][2] * 2048 != int(sizes[n])]
assert not wrong, f"{len(wrong)} VS_*_SIZE are not their asset's sectors in bytes: {wrong[:5]}"
# The game's loaders name files by asset id: no unit of the game names a sector by a VS_*_LBA constant but for the two streams the CD drive
# plays (T19 XA, T21 movies), and the lba of a file record is only what a disc file's own data holds (vs_main_allocateSectorSlot).
streams = {"VS_TITLE_STR_LBA", "VS_ENDING_XA_LBA"}
named = set()
for base in ("pc/src/game", "game"):
    for path in (ROOT / base).rglob("*"):
        if path.suffix in (".c", ".h", ".zig", ".inc") and path.name != "lbaMacros.h":
            named |= {m for m in re.findall(r"\bVS_\w+_LBA\b", path.read_text(errors="replace"))}
assert named <= streams, f"a game unit names a file by sector: {sorted(named - streams)[:5]}"
print(f"PASS: {len(rows)} assets, sorted, disjoint; all {len(names)} VS_*_LBA constants start one, VS_*_ASSET and VS_*_SIZE say the same file")
