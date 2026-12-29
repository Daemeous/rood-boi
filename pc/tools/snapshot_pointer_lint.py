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
  - or listed in pc/names/snapshot_pointer_reasons.tsv with why its words never point into a moved arena when a state
    can be taken (the field wait): image (into the game's code, read-only data or statics), call (set and cleared within
    one call), load (held only in a load, which is no field wait), unwritten (no code stores to it).
A symbol that is none of these fails, and so does a reason for a name that no longer needs one. No count: names."""
import argparse
import pathlib
import re
import struct
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import layout_table  # noqa: E402

REASONS = ROOT / "pc/names/snapshot_pointer_reasons.tsv"
KINDS = {"image", "call", "load", "unwritten"}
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


def registered_words(data, sections, raw):
    """The addresses the rood_pointer_fields lines cover (a position-independent link: the field from its relocation)."""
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
    words = set()
    for i in range(0, size, 32):
        field, count, stride, _ = struct.unpack_from("<QIII", data, offset + i)
        field = field or relocated.get(address + i, 0)
        words.update(field + k * stride for k in range(count))
    return words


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
        bodies = subprocess.run(["git", "grep", "-h", "-A4", "-E", rf"^[A-Za-z_][^;]*\b({'|'.join(sorted(declared))})\([^;]*\)$",
                                 "--", "pc/src", "game"], cwd=ROOT, capture_output=True, text=True).stdout
        names.update(re.findall(r"return\s*&?\s*([A-Za-z_]\w*)\s*[;\[.]", bodies))
    return names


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


def check(binary):
    """The problems as lines: [] when every pointer word is accounted for."""
    data = pathlib.Path(binary).read_bytes()
    sections, raw = layout_table.elf_sections(data)
    table = layout_table.Table.read(str(binary) + ".layout")
    saved = saved_sections(sections)
    registered = registered_words(data, sections, raw)
    codecs = codec_names()
    reasons = load_reasons()
    needing, used = {}, set()
    for name, sym in table.syms.items():
        if sym["kind"] != "d" or not sym["type"] or not any(s <= sym["address"] < e for s, e in saved):
            continue
        loose = [o for o in pointer_words(table, sym["type"]) if sym["address"] + o not in registered]
        if not loose:
            continue
        own = plain(name)
        if own in codecs:
            continue
        if own in reasons:
            used.add(own)
            continue
        needing.setdefault(own, len(loose))
    problems = [f"{name}: {count} pointer word(s) in the saved statics with no registration, codec or reason "
                f"(PC_SNAPSHOT_POINTERS, a link in snapshot.c, or {REASONS.relative_to(ROOT)})"
                for name, count in sorted(needing.items())]
    problems += [f"{REASONS.relative_to(ROOT)}: {name} needs no reason (it holds no unregistered pointer word now)"
                 for name in sorted(set(reasons) - used)]
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", default=str(ROOT / "pc/build/boot64/rood_battle_probe"))
    args = parser.parse_args()
    problems = check(args.binary)
    for line in problems:
        print(line)
    print("ok: every pointer word in the saved statics is registered, a codec's or has a reason" if not problems
          else f"{len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
