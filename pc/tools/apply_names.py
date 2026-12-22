#!/usr/bin/env python3
"""Apply locally reviewed names selected by touched paths or explicit original names."""

import argparse
import collections
import hashlib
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
        field_uses.update(re.findall(r"\bunk[0-9A-Fa-f]+(?:_\d+)?\b", code))
    return ([row for row in symbols if row[2] in requested],
            [row for row in fields if row[1] in field_uses or f"{row[0]}.{row[1]}" in requested], paths)


# Explicit receiver types in C casts and C/Zig layout queries. Match the
# complete prefix so an outer cast cannot be mistaken for an inner receiver.
TYPED_MEMBER = re.compile(
    r"\(\s*\(\s*(?:const\s+)?(?:struct\s+|union\s+)?(?P<cast>\w+)"
    r"\s*\*\s*\)\s*[A-Za-z_]\w*\s*\)\s*->\s*$"
    r"|\b(?:__builtin_)?offsetof\s*\(\s*(?:struct\s+|union\s+)?(?P<layout>\w+)\s*,\s*$"
)
LAYOUT_CHECKS = {
    "VS_ACTOR_CHECK": "D_800F4538_t",
    "VS_MENU_STORAGE_CHECK": "vs_menu_inventoryStorage_t",
}
LAYOUT_CHECK = re.compile(r"\b(" + "|".join(LAYOUT_CHECKS) + r")\(\s*\w+\s*,\s*$")
PROBE_OFFSET = re.compile(r"\bOFF\(\s*(\w+)\s*,\s*$")
ZIG_LAYOUT = re.compile(r"@(?:offsetOf|bitOffsetOf|hasField)\(\s*(?:[\w.]+\.)?(\w+)\s*,\s*$")


def zig_field_argument(prefix):
    """Recognize the field-name argument in Zig reflection and the view helpers."""
    match = re.search(r",\s*$", prefix)
    if match is None:
        return False
    depth = 0
    for index in range(match.start() - 1, -1, -1):
        char = prefix[index]
        if char in ")]}":
            depth += 1
        elif char in "([{":
            if depth:
                depth -= 1
            else:
                return char == "(" and bool(re.search(
                    r"(?:@field|\b(?:getBits|setBits|fieldPtr))\s*$", prefix[:index]
                ))
        elif char in ",;" and not depth:
            return False
    return False


def reviewed_receivers(texts):
    """Read source-specific receiver bindings whose reviewed source is current."""
    bindings = {}
    for filename, expression, scope, digest in import_names.read_tsv(NAMES / "field_receivers.tsv"):
        code = texts.get(filename)
        if code is None or hashlib.sha256(code.encode()).hexdigest() != digest:
            continue
        bindings.setdefault(filename, {})[expression] = scope
    return bindings


def field_plan(rows, texts, paths=None, explicit_keys=()):
    owners = collections.defaultdict(list)
    for scope, struct, member in table.struct_members():
        if import_fields.PLACEHOLDER.fullmatch(member.name):
            owners[member.name].append((scope, struct, member))

    wanted = collections.defaultdict(dict)
    for row in rows:
        scope, old, new, checked_type, _, _, note = row
        key = f"{scope}.{old}"
        if new == "-" or not note.startswith("Reviewed:"):
            continue
        declarations = [entry for entry in owners[old] if entry[0] == scope]
        if not declarations or any(
            table.field_type(member) != checked_type or member.bits is not None
            or any(m.name == new for m in struct.members)
            for _, struct, member in declarations
        ):
            print(f"defer {key}: declaration, destination or type needs review")
            continue
        wanted[old][scope] = row

    if not wanted:
        return {}, [], 0

    # Inspect every occurrence of a selected spelling in source. In particular,
    # macros and Zig field-name strings can refer to a member without a dot.
    words = re.compile(r"\b(?:" + "|".join(map(re.escape, wanted)) + r")\b")
    declarations = {
        (struct.file, member.pos): scope
        for old in wanted for scope, struct, member in owners[old]
    }
    aliases = {old: collections.defaultdict(set) for old in wanted}
    for old in wanted:
        for scope, struct, _ in owners[old]:
            for alias in struct.names:
                aliases[old][alias].add(scope)
    scopes = {old: {scope for scope, _, _ in owners[old]} for old in wanted}
    bindings = reviewed_receivers(texts)
    positions = collections.defaultdict(list)
    unresolved = {}
    for filename, code in texts.items():
        if (Path(filename).suffix not in import_fields.USE_SUFFIXES
                or filename.startswith(import_fields.USE_SKIP) or not words.search(code)):
            continue
        # Preserve offsets while hiding comments and strings from the code scan.
        masked = import_fields.COMMENTS.sub(
            lambda match: re.sub(r"[^\n]", " ", match.group()), code
        )
        for token in import_fields.COMMENTS.finditer(code):
            if token.group().startswith("/"):
                continue
            literal = token.group()
            if not words.search(literal):
                continue
            # Keep ordinary strings and debug keys intact. Zig reflection uses
            # quoted member names, with the layout queries carrying a type.
            if not filename.endswith(".zig") or not words.fullmatch(literal[1:-1]):
                continue
            start = token.start() + 1
            old = literal[1:-1]
            prefix = masked[max(0, token.start() - 512):token.start()]
            if match := ZIG_LAYOUT.search(prefix):
                known = aliases[old].get(match[1], set())
            elif zig_field_argument(prefix):
                known = scopes[old]
            else:
                continue
            if len(known) == 1:
                positions[old].append((filename, start, next(iter(known))))
            else:
                unresolved.setdefault(old, (filename, start))

        explicit = {}
        for expression, scope in bindings.get(filename, {}).items():
            old = expression.rsplit(".", 1)[-1]
            if old in wanted and scope in scopes[old]:
                pattern = r"(?<![.\w])" + re.escape(expression) + r"\b"
                for match in re.finditer(pattern, masked):
                    explicit[match.end() - len(old)] = scope
        for match in words.finditer(masked):
            old, start = match.group(), match.start()
            scope = declarations.get((filename, start))
            if scope is not None:
                positions[old].append((filename, start, scope))
                continue
            prefix = masked[max(0, start - 512):start]
            if start in explicit:
                known = {explicit[start]}
            elif typed := TYPED_MEMBER.search(prefix):
                known = aliases[old].get(typed["cast"] or typed["layout"], set())
            elif filename == "pc/tests/container_ops_probe.c" and (layout := PROBE_OFFSET.search(prefix)):
                known = aliases[old].get(layout[1], set())
            elif layout := LAYOUT_CHECK.search(prefix):
                known = aliases[old].get(LAYOUT_CHECKS[layout[1]], set())
            elif re.search(r"(?:\.|->)\s*$|\bF\s*\([^();]*,[^();]*,\s*$", prefix):
                known = scopes[old]
            else:
                known = set()
            if len(known) == 1:
                positions[old].append((filename, start, next(iter(known))))
            else:
                unresolved.setdefault(old, (filename, start))

    by_file = collections.defaultdict(list)
    selected = []
    headers = set()
    for old, names in wanted.items():
        if old in unresolved:
            filename, pos = unresolved[old]
            line = texts[filename].count("\n", 0, pos) + 1
            for scope in names:
                print(f"defer {scope}.{old}: unresolved receiver at {filename}:{line}")
            continue
        if paths is not None:
            touched = {scope for filename, _, scope in positions[old] if filename in paths}
            names = {scope: row for scope, row in names.items()
                     if scope in touched or f"{scope}.{old}" in explicit_keys}
        for scope, row in names.items():
            print(f"{scope}.{old} -> {row[2]}")
            selected.append(row)
        for filename, start, scope in positions[old]:
            if scope in names:
                by_file[filename].append((start, old, names[scope][2]))
                if (filename, start) in declarations:
                    headers.add(filename)

    edits = {}
    for filename, replacements in by_file.items():
        code = texts[filename]
        for start, old, new in sorted(replacements, reverse=True):
            code = code[:start] + new + code[start + len(old):]
        edits[filename] = code
    return edits, selected, len(headers)


def run(args):
    symbols = import_names.read_tsv(table.SYMBOLS)
    fields = import_names.read_tsv(table.FIELDS)
    symbol_rows, field_rows, paths = select(args, symbols, fields)
    if args.all_reviewed:
        symbol_rows = [row for row in symbols if "Reviewed:" in row[-1]]
        field_rows = [row for row in fields if row[-1].startswith("Reviewed:")]
    merged = import_names.merged_members(args.objects)
    planned = []
    for row in symbol_rows:
        _, _, old, new, _, _, note = row
        if note.startswith("Zig-folded;") or old in merged:
            print(f"defer {old}: Zig-folded body")
        elif new == "-" or not note.startswith("Reviewed:"):
            print(f"defer {old}: local symbol review pending")
        else:
            planned.append(row)
            print(f"{old} -> {new}")

    if any(not table.valid_identifier(row[3]) for row in planned) or any(
            not table.valid_identifier(row[2]) for row in field_rows if row[2] != "-"):
        raise ValueError("invalid identifier in selected rows")
    mapping = {row[2]: row[3] for row in planned}
    if len({name.lower() for name in mapping.values()}) != len(planned):
        raise ValueError("selected symbol names collide")
    if mapping and not args.dry_run and not any(args.objects.glob("*_zig.o")):
        raise ValueError("provide --objects from a current build to check Zig folding")

    texts = {}
    symbol_files = set(import_names.tracked_text_files()) | paths
    field_files = set(import_fields.git("ls-files", *import_fields.USE_TREES).splitlines())
    for filename in sorted(symbol_files | field_files):
        if filename not in symbol_files and filename.startswith(import_fields.USE_SKIP):
            continue
        try:
            texts[filename] = (ROOT / filename).read_text()
        except (FileNotFoundError, UnicodeDecodeError, IsADirectoryError):
            continue
    if mapping:
        used = {token.lower() for code in texts.values() for token in re.findall(r"\bvs_\w+\b", code)}
        if conflicts := used.intersection(name.lower() for name in mapping.values()):
            raise ValueError(f"symbol name already in use: {', '.join(sorted(conflicts))}")

    edits, selected_fields, headers = field_plan(
        field_rows, texts, None if args.all_reviewed else paths, set(args.symbols)
    )
    field_macros = {name for code in texts.values() for name in table.MACRO.findall(code)}
    if conflicts := field_macros.intersection(row[2] for row in selected_fields):
        raise ValueError(f"field name collides with a macro: {', '.join(sorted(conflicts))}")
    symbol_texts = {filename: edits.get(filename, texts[filename])
                    for filename in sorted(symbol_files) if filename in texts}
    changed_symbols, moves = import_names.symbol_edits(mapping, symbol_texts)
    print(f"{len(planned)}/{len(symbol_rows)} symbols and "
          f"{len(selected_fields)}/{len(field_rows)} fields apply cleanly in the rename plan")
    print(f"{len(set(edits) | changed_symbols.keys())} files to edit, {len(moves)} Zig files to move")
    for old, new in moves:
        print(f"{old} -> {new}")
    if args.dry_run:
        return

    for filename, contents in edits.items():
        (ROOT / filename).write_text(contents)
    import_names.write_symbol_edits(changed_symbols, moves)
    import_names.rename_keyed_tables(mapping)
    if planned:
        applied = NAMES / "symbols.tsv"
        table.write_rows(applied, sorted(import_names.read_tsv(applied) + [row[:6] for row in planned]))
        table.write_rows(table.SYMBOLS, [row for row in symbols if row not in planned])
    if selected_fields:
        applied = {tuple(r[:2]): r for r in import_names.read_tsv(NAMES / "fields.tsv")}
        import_fields.finish([row[:3] + row[4:6] for row in selected_fields], applied, headers, len(edits))
        table.write_rows(table.FIELDS, [row for row in fields if row not in selected_fields])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--files", nargs="+", default=[], metavar="PATH")
    parser.add_argument("--symbols", nargs="+", default=[], metavar="NAME",
                        help="original symbol or Struct.unkNN")
    parser.add_argument("--objects", type=Path, default=ROOT / "pc/build/boot64",
                        help="current build directory for the Zig folding check")
    parser.add_argument("--dry-run", action="store_true")
    parser.add_argument("--all-reviewed", action="store_true", help="plan all reviewed rows across the tree")
    args = parser.parse_args()
    if args.all_reviewed and not args.dry_run:
        parser.error("--all-reviewed requires --dry-run")
    if not (args.files or args.symbols or args.all_reviewed):
        parser.error("provide --files, --symbols or --all-reviewed")
    try:
        run(args)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    sys.exit(main())
