#!/usr/bin/env python3
"""Apply locally reviewed names selected by touched paths or explicit original names."""

import argparse
import collections
from pathlib import Path
import re
import sys

import import_fields
import import_names
import name_table as table
from ps1_address_lint import strip_comments

ROOT, NAMES = table.ROOT, table.NAMES


def select(args, symbols, fields):
    requested = set(args.symbols)
    symbol_keys = {row[2] for row in symbols}
    field_keys = {f"{row[0]}.{row[1]}" for row in fields}
    missing = requested - symbol_keys - field_keys
    if missing:
        raise ValueError(f"no proposed row for {', '.join(sorted(missing))}")
    field_uses, paths = set(), set()
    for filename in args.files:
        path = Path(filename).resolve()
        if not path.is_relative_to(ROOT) or not path.is_file():
            raise ValueError(f"not a file in this worktree: {filename}")
        paths.add(path.relative_to(ROOT).as_posix())
        code = strip_comments(path.read_text())
        requested.update(table.SYMBOL_USE.findall(code))
        field_uses.update(token.lstrip(".->") for token in table.FIELD_USE.findall(code))
    return ([row for row in symbols if row[2] in requested],
            [row for row in fields if row[1] in field_uses or f"{row[0]}.{row[1]}" in requested], paths)


def field_plan(rows):
    """Reuse the importer for spellings with one declaration scope."""
    owners = collections.defaultdict(list)
    for scope, struct, member in table.struct_members():
        if import_fields.PLACEHOLDER.fullmatch(member.name):
            owners[member.name].append((scope, struct, member))
    candidates, selected = [], []
    for row in rows:
        scope, old, new, type_check, confidence, source, note = row
        key = f"{scope}.{old}"
        if new == "-" or not note.startswith("Reviewed:"):
            print(f"defer {key}: local field review pending")
            continue
        declarations = owners[old]
        if not declarations or {entry[0] for entry in declarations} != {scope}:
            print(f"defer {key}: shared spelling needs type-aware use resolution")
            continue
        if any(table.field_type(member) != type_check or member.bits is not None
               or any(m.name == new for m in struct.members)
               for _, struct, member in declarations):
            raise ValueError(f"declaration or type changed for {key}")
        for _, struct, member in declarations:
            candidates.append((scope, old, new, confidence, source, struct, member))
        selected.append(row)
        print(f"{key} -> {new}")
    return candidates, selected


def run(args):
    symbols = import_names.read_tsv(table.SYMBOLS)
    fields = import_names.read_tsv(table.FIELDS)
    symbol_rows, field_rows, paths = select(args, symbols, fields)
    merged = import_names.merged_members(args.objects)
    planned = []
    for row in symbol_rows:
        _, _, old, new, _, source, note = row
        if note.startswith("Zig-folded;") or old in merged:
            print(f"defer {old}: Zig-folded body")
        elif new == "-" or (source.startswith("VS-NativePort:") and not note.startswith("Reviewed:")):
            print(f"defer {old}: local symbol review pending")
        else:
            planned.append(row)
            print(f"{old} -> {new}")

    candidates, selected_fields = field_plan(field_rows)
    if any(not table.valid_identifier(row[3]) for row in planned) or any(
            not table.valid_identifier(row[2]) for row in selected_fields):
        raise ValueError("invalid identifier in selected rows")
    mapping = {row[2]: row[3] for row in planned}
    if len({name.lower() for name in mapping.values()}) != len(planned):
        raise ValueError("selected symbol names collide")
    if not mapping and not candidates:
        print("No reviewed names selected.")
        return
    if mapping and not args.dry_run and not any(args.objects.glob("*_zig.o")):
        raise ValueError("provide --objects from a current build to check Zig folding")

    texts = {}
    for filename in sorted(set(import_names.tracked_text_files()) | paths):
        try:
            texts[filename] = (ROOT / filename).read_text()
        except (FileNotFoundError, UnicodeDecodeError, IsADirectoryError):
            continue
    if mapping:
        used = {token.lower() for code in texts.values() for token in re.findall(r"\bvs_\w+\b", code)}
        if conflicts := used.intersection(name.lower() for name in mapping.values()):
            raise ValueError(f"symbol name already in use: {', '.join(sorted(conflicts))}")

    field_macros = {name for code in texts.values() for name in table.MACRO.findall(code)}
    if conflicts := field_macros.intersection(row[2] for row in selected_fields):
        raise ValueError(f"field name collides with a macro: {', '.join(sorted(conflicts))}")
    edits, headers = import_fields.field_edits(candidates, extra_files=paths)
    changed_symbols, moves = import_names.symbol_edits(mapping, texts | edits)
    print(f"{len(set(edits) | changed_symbols.keys())} files to edit, {len(moves)} Zig files to move")
    for old, new in moves:
        print(f"{old} -> {new}")
    if args.dry_run:
        return

    for filename, contents in edits.items():
        (ROOT / filename).write_text(contents)
    import_names.write_symbol_edits(changed_symbols, moves)
    if planned:
        applied = NAMES / "symbols.tsv"
        table.write_rows(applied, sorted(import_names.read_tsv(applied) + [row[:6] for row in planned]))
        table.write_rows(table.SYMBOLS, [row for row in symbols if row not in planned])
    if selected_fields:
        applied = {tuple(r[:2]): r for r in import_names.read_tsv(NAMES / "fields.tsv")}
        deduplicated = {(r[0], r[1]): r for r in candidates}
        import_fields.finish(list(deduplicated.values()), applied, headers, len(edits))
        table.write_rows(table.FIELDS, [row for row in fields if row not in selected_fields])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--files", nargs="+", default=[], metavar="PATH")
    parser.add_argument("--symbols", nargs="+", default=[], metavar="NAME",
                        help="original symbol or Struct.unkNN")
    parser.add_argument("--objects", type=Path, default=ROOT / "pc/build/boot64",
                        help="current build directory for the Zig folding check")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    if not (args.files or args.symbols):
        parser.error("provide --files or --symbols")
    try:
        run(args)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    sys.exit(main())
