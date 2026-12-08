#!/usr/bin/env python3
"""Check coverage and exercise file-scoped name selection without writing code."""

import collections
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import import_fields
import import_names
import name_table as table


def unique(keys, label):
    duplicates = [key for key, count in collections.Counter(keys).items() if count > 1]
    assert not duplicates, f"duplicate {label}: {duplicates[:10]}"


def rows(path):
    result = import_names.read_tsv(path)
    for number, row in enumerate(result, 2):
        assert len(row) == 7 and all(row) and row[4] in table.CONFIDENCES, (path, number, row)
    return result


def main():
    symbols, fields = rows(table.SYMBOLS), rows(table.FIELDS)
    seen_symbols, seen_fields = table.inventory()
    applied_symbols = import_names.read_tsv(table.NAMES / "symbols.tsv")
    applied_fields = import_names.read_tsv(table.NAMES / "fields.tsv")
    unique([r[2] for r in symbols + applied_symbols], "original symbol")
    unique([(r[0], r[1]) for r in fields + applied_fields], "original field")
    assert not (missing := seen_symbols.keys() - {r[2] for r in symbols}), sorted(missing)
    assert not (missing := seen_fields.keys() - {r[1] for r in fields}), sorted(missing)

    occupied = collections.defaultdict(set)
    types = collections.defaultdict(set)
    for scope, _, member in table.struct_members():
        occupied[scope].add(member.name)
        types[scope, member.name].add(table.field_type(member))
    missing = {key for key in types if import_fields.PLACEHOLDER.fullmatch(key[1])}
    missing -= {(r[0], r[1]) for r in fields}
    assert not missing, sorted(missing)[:20]

    existing_symbols, macros = set(), set()
    for filename in import_names.tracked_text_files():
        if Path(filename).suffix not in (*import_fields.USE_SUFFIXES, ".toml"):
            continue
        try:
            code = (table.ROOT / filename).read_text()
        except (OSError, UnicodeDecodeError):
            continue
        existing_symbols.update(token.lower() for token in re.findall(r"\bvs_\w+\b", code))
        macros.update(table.MACRO.findall(code))

    unique([r[3].lower() for r in symbols if r[3] != "-"] + [r[3].lower() for r in applied_symbols],
           "destination symbol")
    for kind, _, old, new, _, _, _ in symbols:
        assert table.SYMBOL_USE.fullmatch(old), old
        assert kind == ("function" if old.startswith("func_") else "data"), old
        if new != "-":
            assert table.valid_identifier(new) and new.startswith("vs_"), new
            assert new.lower() not in existing_symbols, new

    unique([(r[0], r[2]) for r in fields if r[2] != "-"], "destination field")
    for scope, old, new, checked_type, _, _, _ in fields:
        assert import_fields.PLACEHOLDER.fullmatch(old), old
        if new != "-":
            assert table.valid_identifier(new) and new not in macros, new
            # Allowed when another copy of the struct already named this field the same way (same type).
            assert new not in occupied[scope] or types[scope, new] == {checked_type}, (scope, new)
            assert types[scope, old], f"{scope}.{old} no longer exists (named since): run pc/tools/name_table.py --prune"
            assert types[scope, old] == {checked_type}, (scope, old, checked_type, types[scope, old])

    # Find examples that still exist after ride-along applications.
    samples, expected = [], []
    for _, _, old, new, _, _, note in symbols:
        zig = f"game/battle/{old}.zig"
        if note.startswith("Reviewed:") and (table.ROOT / zig).is_file():
            samples.append(zig)
            expected.append(f"{zig} -> game/battle/{new}.zig")
            break
    field_scopes = collections.defaultdict(set)
    for scope, old in types:
        field_scopes[old].add(scope)
    for scope, old, new, _, _, _, note in fields:
        if note.startswith("Reviewed:") and field_scopes[old] == {scope} and old in seen_fields:
            samples.append(seen_fields[old][0][0])
            expected.append(f"{scope}.{old} -> {new}")
            break
    if not samples and seen_symbols:
        samples.append(next(iter(seen_symbols.values()))[0][0])
    if samples:
        files = {table.SYMBOLS, table.FIELDS, *(table.ROOT / f for f in samples)}
        before = {path: path.read_bytes() for path in files}
        proc = subprocess.run([sys.executable, "pc/tools/apply_names.py", "--dry-run", "--files", *samples],
                              cwd=table.ROOT, capture_output=True, text=True, check=True)
        for line in expected:
            assert line in proc.stdout, (line, proc.stdout)
        assert all(path.read_bytes() == data for path, data in before.items())
    print(f"{len(symbols)} proposed symbols and {len(fields)} proposed fields checked.")
    if samples:
        print(f"Dry-run passed for {', '.join(dict.fromkeys(samples))}.")


if __name__ == "__main__":
    main()
