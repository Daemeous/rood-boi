#!/usr/bin/env python3
"""Every file of the disc has a size and SHA-256 in the build (pc_asset_digests[], from pc/names/asset_digests.tsv): what the first-run
setup checks each file it unpacks against.

    python3 pc/tests/asset_digests_test.py [build dir]

The table has one digest per asset, in the catalog's order; it agrees with import_files.tsv, whose files the game checks at start-up,
and (with the extracted tree) with the files themselves: the size and SHA-256 of a sample and of both streams."""
import hashlib
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
build = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "pc/build/boot64")
SAMPLES = 40


def table(name):
    lines = (ROOT / "pc/names" / name).read_text(encoding="utf-8").splitlines()
    return [line.split("\t") for line in lines if line and not line.startswith("#")]


source = (build / "asset_catalog_table.c").read_text()
rows = re.findall(r'\{ "([^"]+)", (\d+), (\d+), (\d+)u, \'(\w)\' \}', source)
found = re.search(r"pc_asset_digests\[\] = \{\n(.*?)\n\};", source, re.S)
assert found, "the build's catalog has no pc_asset_digests"
entries = [line.strip().rstrip(",") for line in found[1].splitlines()]
assert len(entries) == len(rows), f"{len(entries)} digests for {len(rows)} assets"
digests = {}
for (path, _, sectors, size, kind), entry in zip(rows, entries):
    if kind not in "FX":
        assert entry == "0", f"{path}: kind {kind} has no form in the tree, yet a digest"
        continue
    assert re.fullmatch(r'"[0-9a-f]{64}"', entry), f"{path}: no digest ({entry})"
    digests[path] = int(size), entry.strip('"')
    if kind == "X":  # the tree's form of a stream: 2336 bytes a sector
        assert int(size) == int(sectors) * 2336, f"{path}: {size} bytes are not {sectors} sectors of 2336"
want = [row for row in table("disc_files.tsv") if row[1] in ("File", "XA")]
assert len(digests) == len(want), f"{len(digests)} digests, {len(want)} files and streams on the disc"
committed = {path: (int(size), sha) for path, size, sha in table("asset_digests.tsv")}
assert committed == digests, "the build's digests are not asset_digests.tsv's"
startup = table("import_files.tsv")
assert startup, "import_files.tsv is empty"
wrong = [path for path, size, sha in startup if digests.get(path) != (int(size), sha)]
assert not wrong, f"{len(wrong)} start-up files' digests differ from import_files.tsv: {wrong[:5]}"
tree = ROOT / "data"
if (tree / "SLUS_010.40").exists():
    paths = sorted(digests)
    chosen = paths[::max(1, len(paths) // SAMPLES)] + [path for path, *_, kind in rows if kind == "X"]
    for path in chosen:
        data = (tree / path).read_bytes()
        assert (len(data), hashlib.sha256(data).hexdigest()) == digests[path], f"data/{path} differs from its digest"
    read = f"{len(chosen)} files of data/ match"
else:
    read = "no extracted tree to compare with"
print(f"PASS: {len(digests)} digests, {len(startup)} of them the start-up files'; {read}")
