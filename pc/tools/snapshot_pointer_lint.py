#!/usr/bin/env python3
"""Every pointer word in the saved statics is accounted for (pc/src/snapshot.c).

    python3 pc/tools/snapshot_pointer_lint.py [--binary pc/build/boot64/rood_battle_probe]

A save state holds the game's statics as they are, and a resume places the heap, the port arena and the stack
elsewhere: a pointer into one of them that no link encodes resumes pointing at the old place. The census (RPC snapshot
census) finds such words in the states it is shown, but a word that is null at its checkpoints is never seen (the
effects' texture load buffer, the loot screen's block: held for a few vsyncs a player can save in).

So each symbol of the saved sections whose type holds a pointer (the layout table: members, arrays, overlay copies) is:
  - registered: every pointer word of it in a PC_SNAPSHOT_POINTERS / _FIELD_POINTERS / _ID_OR_POINTER line;
  - a codec's: named in a link of snapshot.c (`[LINK_...] = { ... }`) or returned by a game unit's pc_snapshot_*
    accessor (`return &name`), whose owner walks it;
  - or listed in pc/names/snapshot_pointer_reasons.tsv with why its words hold no pointer when a state can be taken
    (the field wait): call (set and cleared within one call), load (held only in a load, which is no field wait).
A pointer into the game's image, its code, read-only data or statics, needs its link as any other: a process that
loads the image elsewhere would resume it pointing at the old place, and a static nothing writes keeps the address
its link gave it in the process that saved it (a const table is no state: it leaves the saved statics).
A symbol that is none of these fails, and so does a reason for a name that no longer needs one. No count: names.

Two more checks find what the census sees only in a scene that holds it:
  - kind_links: a link snapshot.c encodes under one resume kind (effects active) and not the other (idle) leaves its
    words raw in the other, unless snapshot.c's idle_dead lists it with why it is dead there;
  - address_stores: an address stored as a number (`(uintptr_t)p`, `@intFromPtr(p)`) into a saved static, which the
    layout types as an integer and the pointer pass never sees, must be a codec's or registered word, or cleared after its
    call; through a parameter, the field's words are checked in every saved static of that type.
And one of the heap (heap_kind_sites): every allocation says what its block holds (pc/src/game_heap_kinds.h), so nothing
calls the original's kindless vs_main_allocHeap / vs_main_allocHeapR (gone: no source, plug-in or table links them),
every kind has a site of its own way (a type's by VS_HEAP_NEW, a kind of bytes by VS_HEAP_BYTES), and a type's holds
(plain or pointers) is its layout's, every member walked. A kind of bytes' plain is tested in play (the heap census's
scan, pc/tests/snapshot_route_census_smoke.py), not here. The words such a type declares as numbers, which a save's walk
of the heap does not take for an address, are pc/src/heap_kind_numbers.h: written from the layout by
--write-heap-numbers, and held to it here (heap_numbers)."""
import argparse
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import layout_table  # noqa: E402

REASONS = ROOT / "pc/names/snapshot_pointer_reasons.tsv"
KINDS = {"call", "load"}
MAX_ELEMENTS = 4096  # (an array's elements looked at: the saved statics' largest pointer arrays are far smaller)


def saved_sections(sections):
    """[(start, end)] of the saved state sections (build_boot.state_sections' outputs and the overlays' statics)."""
    return [(s[2], s[2] + s[4]) for name, s in sections.items()
            if s[2] and (name.startswith("rood_state") or (name.startswith("rood_ovl") and name.endswith(("_data", "_bss"))))]


def pointer_words(table, tid, offset=0, out=None, depth=0):
    """The byte offsets of the pointer words in a value of type `tid`."""
    out = [] if out is None else out
    t = table.types.get(tid)
    if t is None or depth > 16:
        return out
    if t["kind"] in "pP":
        out.append(offset)
    elif t["kind"] == "a":
        element, count = map(int, t["extra"].split())
        size = table.types[element]["size"] if element in table.types else 0
        inner = pointer_words(table, element, 0, None, depth + 1)
        if inner and size:
            for i in range(min(count, MAX_ELEMENTS)):
                out.extend(offset + i * size + o for o in inner)
    elif t["kind"] in "su":
        for name, field_offset, field_type, bit_size, _ in t["fields"]:
            if not bit_size:
                pointer_words(table, field_type, offset + field_offset, out, depth + 1)
    return out


def registered_words(data, sections, raw, with_twice=False):
    """The addresses the rood_pointer_fields lines cover (a position-independent link: the field from its relocation); with
    with_twice, also those two lines cover (a state would encode them twice: a place is no pointer the second time)."""
    section = sections.get("rood_pointer_fields")
    if not section:
        return set()
    address, offset, size = section[2], section[3], section[4]
    relocated = {}
    if data[16] == 3:  # (ET_DYN: the fields' addresses are R_X86_64_RELATIVE addends)
        for name, s in sections.items():
            if s[0] == 4 and s[6] == 24:  # SHT_RELA
                for i in range(s[3], s[3] + s[4], 24):
                    at, info, addend = struct.unpack_from("<QQq", data, i)
                    if info & 0xFFFFFFFF == 8:
                        relocated[at] = addend
    words, twice = set(), set()
    for i in range(0, size, 32):
        field, count, stride, _ = struct.unpack_from("<QIII", data, offset + i)
        field = field or relocated.get(address + i, 0)
        line = {field + k * stride for k in range(count)}
        twice |= words & line
        words |= line
    return (words, twice) if with_twice else words


def codec_names():
    """The statics a codec walks: named in snapshot.c's links, or returned by an accessor of a game unit that snapshot.c
    declares (`extern ... pc_...(...)`: a pointer to a file's static, `return &name` or `return name`)."""
    text = (ROOT / "pc/src/snapshot.c").read_text()
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    names = set()
    for entry in re.finditer(r"\[LINK_\w+\]\s*=\s*\{(.*?)\}\s*,", text, flags=re.S):
        names.update(re.findall(r"[A-Za-z_]\w*", entry.group(1)))
    declared = set(re.findall(r"extern[^;(]*\b(pc_\w+)\s*\([^;]*\)\s*(?:__attribute__\(\(weak\)\))?\s*;", text))
    if declared:
        head = re.compile(rf"^[A-Za-z_][^;]*\b({'|'.join(sorted(declared))})\([^;]*\)$")
        for text in source_texts():
            lines = text.splitlines()
            for i, line in enumerate(lines):
                if head.match(line):  # (an accessor's definition: its next four lines hold its return)
                    names.update(re.findall(r"return\s*&?\s*([A-Za-z_]\w*)\s*[;\[.]", "\n".join(lines[i + 1:i + 5])))
    return names


def source_files():
    """(path, text) of the game's and the port's sources (pc/src, game), read from the tree: every file, tracked or not,
    and no git needed (a source archive builds too)."""
    for top in ("pc/src", "game"):
        for path in sorted((ROOT / top).rglob("*")):
            if path.suffix in (".c", ".h", ".inc", ".cpp", ".hpp", ".zig") and path.is_file():
                yield path, path.read_text(errors="replace")


def source_texts():
    for _, text in source_files():
        yield text


# An address stored as a number: a C cast to a pointer-sized integer, or Zig's @intFromPtr anywhere in the value (truncated,
# offset, cast or not), as the value of an assignment.
C_ADDRESS_STORE = re.compile(r"^\s*(?P<lhs>[*(]*\s*[A-Za-z_][\w.\[\]>-]*?)\s*\)?\s*=\s*\((?:__UINTPTR_TYPE__|uintptr_t|intptr_t|u_long|unsigned long)\)")
ZIG_ADDRESS_STORE = re.compile(r"^\s*(?P<lhs>[^=]+?)\s*[+|^-]?=\s*[^;]*@intFromPtr\(")
ZIG_STATIC = re.compile(r"\bv\.g\.(\w+)\(\)")


def address_stores(saved_names, codecs, registered):
    """The stores of an address as a number into a saved static (C: `static.field = (uintptr_t)p`, Zig:
    `v.g.static().* = @intFromPtr(p)`): the layout types such a word as an integer, so pointer_words never sees it, and
    a resume elsewhere leaves it holding the old place. One is fine when the static is a codec's (its owner encodes its
    words), when the place stored into is registered (a PC_SNAPSHOT_* line names it as written), or when the same
    function stores 0 into the same place after it (an argument for one call, cleared: no state at the field wait).
    A store through a local that points at a static (`p = &static;`, `const slot = psx.at(v.g.table(), i);`) is the
    static's; a local of the static's own name is no static; a difference of two addresses is an offset, no address.
    Returns [(file, line, static, store)] and, for the stores through a pointer of a declared type that names no static
    (a parameter), {(type, field): (file, line, store)}: that field's words in every saved static are checked by type
    (field_words)."""
    found, fields = [], {}
    for path, text in source_files():
        if path.suffix not in (".c", ".h", ".inc", ".zig"):
            continue
        zig = path.suffix == ".zig"
        lines = text.splitlines()
        for i, line in enumerate(lines):
            if line.lstrip().startswith(("//", "*", "/*")):
                continue
            m = (ZIG_ADDRESS_STORE if zig else C_ADDRESS_STORE).match(line)
            if not m:
                continue
            value = line[m.end("lhs"):]
            if len(re.findall(r"@intFromPtr\(|\((?:__UINTPTR_TYPE__|uintptr_t|intptr_t|u_long|unsigned long)\)", value)) > 1 and "-" in value:
                continue  # (an offset between two addresses)
            lhs = re.sub(r"\s+", "", m.group("lhs"))
            start = next((k for k in range(i - 1, -1, -1) if lines[k][:1] not in ("", " ", "\t", "}", "#", "/", "*")), 0)
            field = re.search(r"(?:\.|->)([A-Za-z_]\w*)$", lhs)
            field = field.group(1) if field else None
            if zig:
                roots = ZIG_STATIC.findall(lhs)
                root = roots[0] if roots else None
                base = re.match(r"([A-Za-z_]\w*)", lhs)
                base = base.group(1) if base else None
            else:
                base = re.match(r"[*(]*([A-Za-z_]\w*)", lhs).group(1)
                root = base if base in saved_names else None
            if root and root in saved_names:
                local = re.compile(rf"^\s+(?:const\s+|var\s+)?[\w\s*]*\b{re.escape(root)}\s*(?:[;=\[,:])")
                if not zig and any(local.match(lines[k]) for k in range(start, i)):
                    root = None
            elif base:  # (a local or a parameter: the static it points at, or its declared type)
                alias = (re.compile(rf"^\s*(?:const|var)\s+{base}\b[^=]*=[^;]*\bv\.g\.(\w+)\(\)") if zig else
                         re.compile(rf"\b{base}\s*=\s*&\s*([A-Za-z_]\w*)\s*;"))
                root = next((d.group(1) for k in range(i - 1, start - 1, -1) if (d := alias.search(lines[k]))), None)
                if root and field:
                    lhs = f"{root}.{field}"
                elif not root and field:
                    declared = (re.compile(rf"\b{base}\s*:\s*\??\*(?:align\(\d+\)\s*)?(?:const\s+)?(?:\w+\.)*(\w+)") if zig else
                                re.compile(rf"\b(\w+)\s*\*\s*{base}\b"))
                    t = next((d.group(1) for k in range(i, start - 1, -1) if (d := declared.search(lines[k]))), None)
                    if t:
                        fields.setdefault((t, field), (path.relative_to(ROOT), i + 1, line.strip()))
                    continue
            if not root or root not in saved_names or root in codecs or lhs in registered:
                continue
            cleared = re.compile(rf"^\s*{re.escape(m.group('lhs').strip())}\s*=\s*(?:0|null)\s*;")
            end = next((k for k in range(i + 1, len(lines)) if lines[k].startswith("}")), len(lines))
            if any(cleared.match(lines[k]) for k in range(i + 1, end)):
                continue
            found.append((path.relative_to(ROOT), i + 1, root, line.strip()))
    return found, fields


def field_words(table, tid, names, offset=0, out=None, depth=0):
    """[(offset, (type, field))] of the integer members `names` gives as (struct type's name, member) in a value of type
    `tid` (a pointer member is pointer_words')."""
    out = [] if out is None else out
    t = table.types.get(tid)
    if t is None or depth > 16:
        return out
    if t["kind"] == "a":
        element, count = map(int, t["extra"].split())
        size = table.types[element]["size"] if element in table.types else 0
        inner = field_words(table, element, names, 0, None, depth + 1)
        if inner and size:
            for i in range(min(count, MAX_ELEMENTS)):
                out.extend((offset + i * size + o, n) for o, n in inner)
    elif t["kind"] in "su":
        for name, field_offset, field_type, bit_size, _ in t["fields"]:
            if bit_size:
                continue
            kind = table.types.get(field_type, {}).get("kind")
            if (t["name"], name) in names and kind not in ("p", "P", "s", "u", "a", None):
                out.append((offset + field_offset, (t["name"], name)))
            else:
                field_words(table, field_type, names, offset + field_offset, out, depth + 1)
    return out


SAVED_KINDS = ("FIELD", "EFFECTS")  # (snapshot.c's resume kinds a state is saved in: RESUME_STACK is none)


def kind_links():
    """The links snapshot.c's code encodes only under some resume kinds, against its idle_dead table: a link encoded in
    one saved kind and not the other is a word the other kind leaves raw (the effect renderer slots kept the last
    spell's entry points while idle), unless the table lists it dead there. The code under each `if` that tests
    resume_kind is read with the functions of snapshot.c it calls (and the LINK_A .. LINK_B loops), and so are the
    table's entries. Problems as lines."""
    text = (ROOT / "pc/src/snapshot.c").read_text()
    code = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), text, flags=re.S)
    code = re.sub(r"//[^\n]*", "", code)
    order = re.findall(r"\bLINK_\w+", re.search(r"enum\s*\{\s*(LINK_HEAP\b.*?LINK_COUNT)", code, flags=re.S).group(1))

    def block(at):
        """The balanced {...} or (...) at `at`, or the statement to its `;`."""
        while code[at].isspace():
            at += 1
        pair = {"{": "}", "(": ")"}.get(code[at])
        if not pair:
            return code[at:code.index(";", at) + 1]
        depth = 0
        for k in range(at, len(code)):
            depth += (code[k] == code[at]) - (code[k] == pair)
            if depth == 0:
                return code[at:k + 1]
        raise SystemExit("snapshot.c: unbalanced")

    functions = {m.group(1): block(m.end() - 1)
                 for m in re.finditer(r"^static [^;{=]*?\b(\w+)\([^;{]*\)\s*\{", code, flags=re.M)}

    def links(snippet, seen):
        out = set(re.findall(r"\bLINK_\w+", snippet))
        for low, high in re.findall(r"=\s*(LINK_\w+)\s*;\s*\w+\s*<=\s*(LINK_\w+)", snippet):
            out.update(order[order.index(low):order.index(high) + 1])
        for name in re.findall(r"\b(\w+)\(", snippet):
            if name in functions and name not in seen:
                seen.add(name)
                out |= links(functions[name], seen)
        return out - {"LINK_COUNT"}

    encoded = {kind: set() for kind in SAVED_KINDS}
    for m in re.finditer(r"\bif\s*\(", code):
        condition = block(m.end() - 1)
        tests = re.findall(r"resume_kind\s*(==|!=)\s*RESUME_(\w+)", condition)
        if not tests:
            continue
        kinds = set(SAVED_KINDS)
        for op, kind in tests:
            kinds &= {kind} if op == "==" else set(SAVED_KINDS) - {kind}
        found = links(condition + block(m.end() - 1 + len(condition)), set())
        for kind in kinds:
            encoded[kind] |= found
    table = re.search(r"\bidle_dead\[\]\s*=\s*\{(.*?)\};", code, flags=re.S)
    dead = set(re.findall(r"\{\s*(LINK_\w+)", table.group(1))) if table else set()
    problems = []
    for link in sorted(encoded["EFFECTS"] - encoded["FIELD"] - dead):
        problems.append(f"snapshot.c: {link} is encoded while effects are active and not while they are idle: encode it "
                        "in both (the idle branch of memory_links) or list it in idle_dead with why it is dead")
    for link in sorted(encoded["FIELD"] - encoded["EFFECTS"]):
        problems.append(f"snapshot.c: {link} is encoded while effects are idle and not while they are active (effect_pool)")
    for link in sorted(dead & encoded["FIELD"]):
        problems.append(f"snapshot.c: idle_dead lists {link}, which the idle branch encodes: not dead")
    for link in sorted(dead - encoded["EFFECTS"]):
        problems.append(f"snapshot.c: idle_dead lists {link}, which no kind's code encodes")
    return problems


def source_registered_names():
    """The statics a PC_SNAPSHOT_* line in the sources names (build_boot.py: an LP64 import's own line, written where its
    words are explained, is the one; the generated ones cover the rest)."""
    line = re.compile(r"PC_SNAPSHOT_(?:FIELD_)?(?:POINTERS|ID_OR_POINTER|IDS_OR_POINTERS)\(\s*([A-Za-z_]\w*)")
    return {name for text in source_texts() for name in line.findall(text)}


def source_registered_places():
    """The places the PC_SNAPSHOT_* lines in the sources name, as written (`static`, `static.field`, `static[3].field`)."""
    line = re.compile(r"PC_SNAPSHOT_(?:FIELD_)?(?:POINTERS|ID_OR_POINTER|IDS_OR_POINTERS)\(\s*([A-Za-z_][\w.\[\]]*)")
    return {name for text in source_texts() for name in line.findall(text)}


def plain(name):
    """A symbol's own name: an overlay copy's prefix (rood_ovl_...:) and a local's suffix (@address) off."""
    return name.split(":")[-1].split("@")[0]


def load_reasons():
    reasons = {}
    for number, line in enumerate(REASONS.read_text().splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        name, kind, why = line.split("\t", 2)
        if kind not in KINDS:
            raise SystemExit(f"{REASONS.relative_to(ROOT)}:{number}: {kind!r} is not a reason ({', '.join(sorted(KINDS))})")
        reasons[name] = (kind, why)
    return reasons


KIND_TABLE = ROOT / "pc/src/game_heap_kinds.h"
HEAP_NUMBERS = ROOT / "pc/src/heap_kind_numbers.h"
HEAP_NUMBERS_BAG = ROOT / "pc/src/heap_kind_numbers_bag.h"  # (--big-inventory builds)
BAG_BYTES = 0x1D00  # (vs_main_inventory with the bigger bag: mod/inventory.h)
UNTYPED_ALLOC = re.compile(r"\bvs_main_allocHeapR?\s*\(")
TYPE_USE = re.compile(r"\bVS_HEAP_(?:NEW|ARRAY|SIZED)(?:_R)?\(\s*(\w+)|\bheap\.(?:new|array|sized)R?\(c, (?:\w+\.)*(\w+)")
BYTES_USE = re.compile(r"\bVS_HEAP_BYTES(?:_R)?\(\s*(\w+)|\bheap\.bytesR?\(c, \"(\w+)\"")
ARRAY_USE = re.compile(r"\bVS_HEAP_ARRAY(?:_R)?\(\s*(\w+)|\bheap\.arrayR?\(c, (?:\w+\.)*(\w+)")
COMMENT = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)


def holds_pointers(table, tid, depth=0):
    """Whether a value of type `tid` has a pointer in it: every member walked, nested, and an array's element whatever its
    count (a heap block's trailing tracks[0] or [] is the most of what it holds)."""
    t = table.types.get(tid)
    if t is None or depth > 32:
        return False
    if t["kind"] in "pP":
        return True
    if t["kind"] == "a":
        return holds_pointers(table, int(t["extra"].split()[0]), depth + 1)
    return t["kind"] in "su" and any(not bits and holds_pointers(table, ft, depth + 1)
                                     for _, _, ft, bits, _ in t["fields"])


def heap_kinds_table():
    """{name: (id, holds, "type" or "bytes")} (pc/src/game_heap_kinds.h)."""
    text, out = KIND_TABLE.read_text(), {}
    for group, what in (("VS_HEAP_TYPE_KINDS", "type"), ("VS_HEAP_BYTE_KINDS", "bytes")):
        block = re.search(rf"#define {group}\(X\)(.*?)\n\n", text, re.S).group(1)
        for name, kid, holds in re.findall(r"X\((\w+), (\d+), (\w+),", block):
            out[name] = (int(kid), holds, what)
    return out


def value_leaves(table, tid, offset=0, out=None):
    """[(offset, size)] of the values in a type `tid`, every member of a union among them; an address has size 8 or
    more, and so has an array of bytes (storage: what it holds is not declared)."""
    out = [] if out is None else out
    t = table.types[tid]
    if t["kind"] in "su":
        for _, field_offset, field_type, bits, bit_offset in t["fields"]:
            if bits:
                out.append((offset + bit_offset // 8, (bit_offset % 8 + bits + 7) // 8))
            else:
                value_leaves(table, field_type, offset + field_offset, out)
    elif t["kind"] == "a":
        element, count = map(int, t["extra"].split())
        size = table.types[element]["size"]
        if size == 1:
            out.append((offset, count))
        else:
            for i in range(count):
                value_leaves(table, element, offset + i * size, out)
    else:
        out.append((offset, max(t["size"], 8) if t["kind"] in "pP" else t["size"]))
    return out


def number_words(table, tid):
    """The offsets of the 8-aligned words of a type `tid` that only numbers shorter than an address lie in."""
    words, wide = set(), set()
    for offset, size in value_leaves(table, tid):
        (wide if size >= 8 else words).update(range(offset // 8 * 8, offset + size, 8))
    return {at for at in words - wide if at + 8 <= table.types[tid]["size"]}


def heap_number_shapes(table):
    """{name: (first, stride, {offset})} of the pointers kinds of a type: its number words (in every view of it: C's and
    Zig's) before `first`, and in the `stride` bytes from there, which repeat to the block's end: a block of an array of
    the type (its allocation says so), or a type that ends in an array of no length (C's view of it: Zig's has no such
    member). A type the table lacks is left out."""
    arrays = {next(g for g in m.groups() if g) for _, text in source_files()
              for m in ARRAY_USE.finditer(COMMENT.sub(" ", text))}
    out = {}
    for name, (_, holds, what) in heap_kinds_table().items():
        ids = table.heap_kinds.get(name) if holds == "pointers" and what == "type" else None
        if not ids:
            continue
        sizes, tails = {table.types[tid]["size"] for tid in ids}, set()
        words = set.intersection(*(number_words(table, tid) for tid in ids))
        for tid in ids:
            offset, member = max((f[1], f[2]) for f in table.types[tid]["fields"])
            if table.types[member]["kind"] == "a" and table.types[member]["extra"].split()[1] == "0":
                tails.add((offset, int(table.types[member]["extra"].split()[0])))
        if len(sizes) > 1 or len({(at, table.types[element]["size"]) for at, element in tails}) > 1:
            raise SystemExit(f"{name}: its C and Zig types differ in size")
        first, stride = (0, *sizes) if name in arrays else (*sizes, 0)
        for at, element in tails:
            if not stride and table.types[element]["size"] > 1:  # (bytes: storage, looked at as what lies past a type is)
                first, stride = at, table.types[element]["size"]
                words = {w for w in words if w < at}
                words |= {at + w for w in set.intersection(*(number_words(table, e) for _, e in tails))}
        if first % 8 or stride % 8:
            raise SystemExit(f"{name}: a heap block's type of {first} + n * {stride} bytes, not whole words")
        out[name] = first, stride, words
    return out


def heap_numbers_text(shapes):
    """pc/src/heap_kind_numbers.h of `shapes`."""
    runs = []
    for name, (_, _, words) in shapes.items():
        for at in sorted(words):
            if runs and runs[-1][0] == name and runs[-1][1] + runs[-1][2] == at:
                runs[-1][2] += 8
            else:
                runs.append([name, at, 8])
    lines = ["#ifndef ROOD_HEAP_KIND_NUMBERS_H", "#define ROOD_HEAP_KIND_NUMBERS_H", "",
             "/* Written by pc/tools/snapshot_pointer_lint.py --write-heap-numbers from the build's DWARF; the lint, a step of the",
             " * build, fails when it is not the types' layout. Where the type of a pointers kind (game_heap_kinds.h) declares numbers",
             " * shorter than an address, whole 8-byte words of them: heap_kinds_walk.c does not take those for one.",
             " *",
             " * X(name, first, stride): the type's bytes, then what repeats to the block's end (0: nothing does).",
             " * X(name, at, bytes): a run of such words, within first + stride. */",
             "#define VS_HEAP_NUMBER_SHAPES(X) \\"]
    lines.append(" \\\n".join(f"    X({name}, {first}, {stride})" for name, (first, stride, _) in shapes.items()))
    lines += ["", "#define VS_HEAP_NUMBER_RUNS(X) \\"]
    lines.append(" \\\n".join(f"    X({name}, {at}, {size})" for name, at, size in runs))
    return "\n".join([*lines, "", "#endif", ""])


def heap_numbers_file(table):
    """The committed numbers of the build whose layout `table` is."""
    bag = table.syms.get("vs_main_inventory")
    return HEAP_NUMBERS_BAG if bag and bag["size"] == BAG_BYTES else HEAP_NUMBERS


def heap_numbers(table, whole=True):
    """The committed heap_kind_numbers.h against the layout table. Not `whole` (a Windows build, whose DWARF lacks some
    of the types and views of others): the types it has have the committed sizes, and the committed words are numbers
    in them."""
    shapes, held, committed = heap_number_shapes(table), {}, heap_numbers_file(table)
    sizes, runs = committed.read_text().split("#define VS_HEAP_NUMBER_RUNS")
    for name, first, stride in re.findall(r"X\((\w+), (\d+), (\d+)\)", sizes):
        held[name] = int(first), int(stride), set()
    for name, at, size in re.findall(r"X\((\w+), (\d+), (\d+)\)", runs):
        held[name][2].update(range(int(at), int(at) + int(size), 8))

    def differs(name):
        ours, theirs = held.get(name), shapes.get(name)
        if whole or not ours or not theirs:
            return ours != theirs and (whole or not ours)
        return ours[:2] != theirs[:2] or not ours[2] <= theirs[2]

    return [f"{committed.relative_to(ROOT)}: {name} is not its type's layout (python3 pc/tools/snapshot_pointer_lint.py "
            f"--write-heap-numbers, then build)" for name in sorted({*held, *shapes}) if differs(name)]


def heap_kind_sites(table):
    """A call of the allocation that has no kind; a kind no site allocates, or one allocated the other way (a type's
    kind by VS_HEAP_BYTES, a kind of bytes by VS_HEAP_NEW); a holds that is not plain or pointers; and a type's holds
    that is not its layout's (the layout table's hkind types, every member walked: one pointer word is pointers)."""
    kinds = heap_kinds_table()
    problems, used = [], {"type": set(), "bytes": set()}
    for path, text in source_files():
        code = COMMENT.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)
        for m in UNTYPED_ALLOC.finditer(code):
            problems.append(f"{path.relative_to(ROOT)}:{code.count(chr(10), 0, m.start()) + 1}: a heap block of no kind "
                            f"(VS_HEAP_NEW / VS_HEAP_BYTES, game/common/heap.zig; pc/src/game_heap_kinds.h)")
        if path != KIND_TABLE and path.name not in ("heap.zig", "game_heap.h"):
            used["type"].update(next(g for g in m.groups() if g) for m in TYPE_USE.finditer(code))
            used["bytes"].update(next(g for g in m.groups() if g) for m in BYTES_USE.finditer(code))
    where = KIND_TABLE.relative_to(ROOT)
    for name, (_, holds, what) in sorted(kinds.items()):
        other = "bytes" if what == "type" else "type"
        if name not in used[what]:
            problems.append(f"{where}: {name} has no allocation as a {what} (remove it: its id is not used again)")
        if name in used[other]:
            problems.append(f"{where}: {name} is a {what} kind allocated as a {other} kind")
        if holds not in ("plain", "pointers"):
            problems.append(f"{where}: {name} holds {holds}: plain or pointers")
        if what == "type":
            ids = table.heap_kinds.get(name)
            if not ids:
                problems.append(f"{where}: {name}: no type of that name in the layout table (the build's DWARF)")
                continue
            layout = "pointers" if any(holds_pointers(table, tid) for tid in ids) else "plain"
            if holds != layout:
                problems.append(f"{where}: {name} holds {holds}, and its layout holds {layout}")
    return problems


def check(binary):
    """The problems as lines: [] when every pointer word is accounted for."""
    data = pathlib.Path(binary).read_bytes()
    sections, raw = layout_table.elf_sections(data)
    table = layout_table.Table.read(str(binary) + ".layout")
    saved = saved_sections(sections)
    registered, twice = registered_words(data, sections, raw, with_twice=True)
    codecs = codec_names()
    reasons = load_reasons()
    needing, used = {}, set()
    # (a codec's words by address: an LP64 import's region and the import inside it are two names for the same words)
    codec_words = {sym["address"] + o for name, sym in table.syms.items() if sym["kind"] == "d" and plain(name) in codecs
                   for o in range(0, sym["size"], 8)}
    for name, sym in table.syms.items():
        if sym["kind"] != "d" or not sym["type"] or not any(s <= sym["address"] < e for s, e in saved):
            continue
        loose = [o for o in pointer_words(table, sym["type"]) if sym["address"] + o not in registered
                 and sym["address"] + o not in codec_words]
        if not loose:
            continue
        own = plain(name)
        if own in codecs:
            continue
        if own in reasons:
            used.add(own)
            continue
        needing.setdefault(own, len(loose))
    index = layout_table.NameIndex(table)
    # (a codec's extent is its whole symbol here, which may be more than it walks: a registration beside one is the
    # census's to check, where a word encoded twice refuses the state)
    doubled = sorted({index.name(a) for a in twice})
    problems = [f"{name}: registered twice (a state would encode it twice)" for name in doubled]
    problems += [f"{name}: {count} pointer word(s) in the saved statics with no registration, codec or reason "
                f"(PC_SNAPSHOT_POINTERS, a link in snapshot.c, or {REASONS.relative_to(ROOT)})"
                for name, count in sorted(needing.items())]
    problems += [f"{REASONS.relative_to(ROOT)}: {name} needs no reason (it holds no unregistered pointer word now)"
                 for name in sorted(set(reasons) - used)]
    saved_names = {plain(name) for name, sym in table.syms.items()
                   if sym["kind"] == "d" and any(s <= sym["address"] < e for s, e in saved)}
    problems += kind_links()
    problems += heap_kind_sites(table)
    problems += heap_numbers(table)
    stores, fields = address_stores(saved_names, codecs, source_registered_places())
    problems += [f"{path}:{line}: {static} holds an address as a number ({store}): a codec's or registered word, or "
                 f"cleared after its call in the same function"
                 for path, line, static, store in stores]
    # (a field an address is stored into through a pointer: each saved static's words of it are encoded, or it fails)
    for name, sym in table.syms.items():
        if sym["kind"] != "d" or not sym["type"] or plain(name) in codecs or not any(s <= sym["address"] < e for s, e in saved):
            continue
        loose = sorted({f for o, f in field_words(table, sym["type"], fields)
                        if sym["address"] + o not in registered and sym["address"] + o not in codec_words})
        problems += [f"{plain(name)} ({f[0]}.{f[1]}): holds an address as a number ({fields[f][0]}:{fields[f][1]}: "
                     f"{fields[f][2]}), and no codec or registration encodes its words" for f in loose]
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", default=str(ROOT / "pc/build/boot64/rood_battle_probe"))
    parser.add_argument("--write-heap-numbers", action="store_true",
                        help="write pc/src/heap_kind_numbers.h from the binary's layout table")
    args = parser.parse_args()
    if args.write_heap_numbers:
        table = layout_table.Table.read(args.binary + ".layout")
        heap_numbers_file(table).write_text(heap_numbers_text(heap_number_shapes(table)))
        return 0
    problems = check(args.binary)
    for line in problems:
        print(line)
    print("ok: every pointer word in the saved statics is registered, a codec's or has a reason" if not problems
          else f"{len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
