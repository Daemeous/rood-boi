"""Inventory and validation inputs for the ride-along name table."""

import collections
import re

import import_fields
import import_names
import ps1_address_lint as lint

ROOT = import_fields.ROOT
NAMES = import_fields.NAMES
SYMBOLS = NAMES / "proposed_symbols.tsv"
FIELDS = NAMES / "proposed_fields.tsv"
CONFIDENCES = {"high", "medium", "low", "unknown"}
IDENTIFIER = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")
FIELD_USE = lint.RULES["unnamed_field"]
SYMBOL_USE = lint.RULES["unnamed_symbol"]
MACRO = re.compile(r"(?m)^\s*#\s*define\s+([A-Za-z_]\w*)")


def valid_identifier(name):
    return bool(IDENTIFIER.fullmatch(name)) and name not in import_fields.KEYWORDS


def inventory():
    """Index lint tokens and retain line references for review."""
    symbols, fields = collections.defaultdict(list), collections.defaultdict(list)
    for filename, path in lint.sources():
        code = lint.strip_comments(path.read_text(errors="replace"))
        for pattern, result in ((SYMBOL_USE, symbols), (FIELD_USE, fields)):
            for match in pattern.finditer(code):
                token = match.group().lstrip(".->")
                start = code.rfind("\n", 0, match.start()) + 1
                end = code.find("\n", match.end())
                result[token].append((filename, code.count("\n", 0, start) + 1,
                                      code[start:end if end != -1 else None].strip()))
    return symbols, fields


def struct_members():
    """Yield scope, declaration, member. Use a file-qualified scope for anonymous roots."""
    applied = {tuple(row[:2]) for row in import_names.read_tsv(NAMES / "fields.tsv")}
    anonymous = collections.Counter()
    for struct in import_fields.our_structs():
        if struct.names:
            scope = min(struct.names)
        else:
            anonymous[struct.file] += 1
            scope = f"{struct.file}#{anonymous[struct.file]}"
        for nested, suffix in import_fields.flatten([struct]):
            for member in nested.members:
                if member.name:
                    key = scope + suffix
                    if (key, member.name) in applied:
                        # An applied layout can have an unrenamed copy in another overlay.
                        key = f"{nested.file}:{key}"
                    yield key, nested, member


def field_type(member):
    base = member.type + import_fields.our_dims(member.dims)
    return base if member.bits is None else f"{base}:{member.bits}"


def write_rows(path, rows):
    header = path.read_text().splitlines()[0]
    path.write_text(header + "\n" + "".join("\t".join(row) + "\n" for row in rows))


def prune_stale():
    """Drop proposed rows whose placeholder no longer exists (another change named the field, or named or removed the
    symbol's uses). Returns the dropped rows."""
    present = {(scope, member.name) for scope, _, member in struct_members()}
    rows = import_names.read_tsv(FIELDS)
    kept = [row for row in rows if (row[0], row[1]) in present]
    dropped = [row for row in rows if (row[0], row[1]) not in present]
    if dropped:
        write_rows(FIELDS, kept)
    used = inventory()[0]
    rows = import_names.read_tsv(SYMBOLS)
    gone = [row for row in rows if row[2] not in used]
    if gone:
        write_rows(SYMBOLS, [row for row in rows if row[2] in used])
    return dropped + gone


if __name__ == "__main__":
    import sys
    if sys.argv[1:] != ["--prune"]:
        sys.exit("usage: name_table.py --prune   (drop rows for placeholders that were named since)")
    for row in prune_stale():
        print("dropped", row[0], row[1], row[2])
