#!/usr/bin/env python3
"""Check coverage and exercise file-scoped name selection without writing code."""

import collections
from pathlib import Path
import re
import subprocess
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import apply_names
import import_fields
import import_names
import name_table as table
import symbol_names

EFFECT_DISPATCH = "pc/src/game/EFFECT/EFFPURGE.BIN/0.c"


def unique(keys, label):
    duplicates = [key for key, count in collections.Counter(keys).items() if count > 1]
    assert not duplicates, f"duplicate {label}: {duplicates[:10]}"


def rows(path):
    result = import_names.read_tsv(path)
    for number, row in enumerate(result, 2):
        assert len(row) == 7 and all(row) and row[4] in table.CONFIDENCES, (path, number, row)
    return result


def check_shared_receiver_plan():
    c = """typedef struct { int unk11; } First;
typedef struct { int unk11; } Second;
int read(void *a, void *b) {
    return ((First *)a)->unk11 + ((Second *)b)->unk11 + offsetof(Second, unk11);
}
"""
    zig = 'const offset = @offsetOf(v.Second, "unk11"); // b.unk11\n'
    declarations = []
    for scope, pos in zip(("First", "Second"), (m.start() for m in re.finditer("int unk11", c))):
        struct = import_fields.Struct("struct", scope, "game/example.c", 0)
        member = import_fields.Member("unk11", pos + len("int "), "int", "", None, None)
        struct.members.append(member)
        declarations.append((scope, struct, member))
    rows = [
        ["First", "unk11", "count", "int", "high", "rood-boi", "Reviewed: test"],
        ["Second", "unk11", "size", "int", "high", "rood-boi", "Reviewed: test"],
    ]
    texts = {"game/example.c": c, "game/example.zig": zig}
    with patch.object(table, "struct_members", return_value=declarations):
        edits, selected, _ = apply_names.field_plan(rows[:1], texts)
        assert [row[0] for row in selected] == ["First"]
        assert "int count; } First" in edits["game/example.c"]
        assert "((First *)a)->count + ((Second *)b)->unk11" in edits["game/example.c"]
        assert "game/example.zig" not in edits
        edits, selected, _ = apply_names.field_plan(rows, texts)
        assert len(selected) == 2
        assert "offsetof(Second, size)" in edits["game/example.c"]
        assert '@offsetOf(v.Second, "size"); // b.unk11' in edits["game/example.zig"]
        edits, selected, _ = apply_names.field_plan(rows, {
            **texts, "game/unknown.zig": "const field = receiver.unk11;",
        })
        assert not edits and not selected


def main():
    check_shared_receiver_plan()
    symbols, fields = rows(table.SYMBOLS), rows(table.FIELDS)
    bindings = import_names.read_tsv(table.NAMES / "field_receivers.tsv")
    unique([tuple(row[:2]) for row in bindings], "reviewed receiver expression")
    for filename, expression, scope, digest in bindings:
        assert filename.startswith(("game/", "pc/")) and (table.ROOT / filename).is_file(), filename
        assert re.fullmatch(r"[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)+", expression), expression
        assert re.fullmatch(r"[a-f0-9]{64}", digest), digest
    seen_symbols, seen_fields = table.inventory()
    applied_symbols = import_names.read_tsv(table.NAMES / "symbols.tsv")
    scoped_symbols = import_names.read_tsv(table.NAMES / "scoped_symbols.tsv")
    applied_fields = import_names.read_tsv(table.NAMES / "fields.tsv")
    scoped = symbol_names.scoped()
    unique([r[3].lower() for r in applied_symbols] + [n.lower() for n in scoped.values()],
           "applied symbol name")
    assert all(table.valid_identifier(name) for name in scoped.values())
    unique([r[2] for r in symbols + applied_symbols], "original symbol")
    unique([(r[1], r[2]) for r in scoped_symbols], "overlay and original symbol")
    unique([(r[0], r[1]) for r in fields + applied_fields], "original field")
    assert not (missing := seen_symbols.keys() - {r[2] for r in symbols}), sorted(missing)
    assert not (missing := seen_fields.keys() - {r[1] for r in fields}), sorted(missing)

    occupied = collections.defaultdict(set)
    types = collections.defaultdict(set)
    for scope, _, member in table.struct_members():
        occupied[scope].add(member.name)
        types[scope, member.name].add(table.field_type(member))
    for _, expression, scope, _ in bindings:
        old = expression.rsplit(".", 1)[-1]
        assert (scope, old) in types or any(row[:2] == [scope, old] for row in applied_fields)
    missing = {key for key in types if import_fields.PLACEHOLDER.fullmatch(key[1])}
    missing -= {(r[0], r[1]) for r in fields}
    assert not missing, sorted(missing)[:20]

    existing_symbols, macros = set(), set()
    scoped_owners = {native: overlay for (overlay, _), native in scoped.items()}
    scoped_seen = set()
    for filename in import_names.tracked_text_files():
        if Path(filename).suffix not in (*import_fields.USE_SUFFIXES, ".toml"):
            continue
        try:
            code = (table.ROOT / filename).read_text()
        except (OSError, UnicodeDecodeError):
            continue
        tokens = set(re.findall(r"\bvs_\w+\b", code))
        existing_symbols.update(token.lower() for token in tokens)
        if Path(filename).suffix in import_fields.USE_SUFFIXES:
            for token in tokens & scoped_owners.keys():
                # EFFPURGE's dispatch table names each effect's entries as its PLG defines them (build_boot.py reads it)
                assert filename == EFFECT_DISPATCH or \
                    scoped_owners[token] in {Path(part).stem for part in Path(filename).parts}, (token, filename)
                scoped_seen.add(token)
        macros.update(table.MACRO.findall(code))
    assert scoped_seen == scoped_owners.keys(), sorted(scoped_owners.keys() - scoped_seen)

    unique([r[3].lower() for r in symbols if r[3] != "-"] + [r[3].lower() for r in applied_symbols + scoped_symbols],
           "destination symbol")
    for kind, owner, old, new, confidence, evidence in scoped_symbols:
        assert re.fullmatch(r"(?:PLG\d{3}|SCREFF2|INITBTL|MAINMENU)", owner), owner
        assert table.SYMBOL_USE.fullmatch(old), old
        assert kind == ("function" if old.startswith("func_") else "data"), old
        assert table.valid_identifier(new) and new.startswith("vs_"), new
        assert new.lower() in existing_symbols and confidence in table.CONFIDENCES and evidence, new
    for kind, overlay, old, new, _, _, _ in symbols:
        assert table.SYMBOL_USE.fullmatch(old), old
        assert kind == ("function" if old.startswith("func_") else "data"), old
        if new != "-":
            assert table.valid_identifier(new) and new.startswith("vs_"), new
            assert scoped.get((Path(overlay).stem, old)) == new or new.lower() not in existing_symbols, new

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
