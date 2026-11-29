#!/usr/bin/env python3
"""The asset catalog (pc/src/asset_catalog.c, generated into the build by build_boot.py): sorted by sector, no two files overlap,
and every file the game names by a VS_<NAME>_LBA constant (build/src/include/lbas.h) starts an asset of the catalog.

    python3 pc/tests/asset_catalog_test.py [build dir]"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
table = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "pc/build/boot64") / "overlay_statics_table.c"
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
print(f"PASS: {len(rows)} assets, sorted, disjoint; all {len(names)} VS_*_LBA constants start one")
