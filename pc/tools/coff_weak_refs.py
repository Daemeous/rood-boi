#!/usr/bin/env python3
"""The Windows objects' references to their own weak definitions (build_boot.py, before it links rood.exe).

A name declared weak in a header and defined by a unit that includes it is a weak definition: COFF has none, so gas
writes a weak external whose default is a symbol of its own (.weak.<name>.<other symbol>) at the definition. A
reference that unit makes to the name goes through the weak external, and gas also puts the definition's offset in
its section into the field: added for data from the code (x(%rip)), subtracted for a function in a table of pointers.
ld then adds the definition's whole address, as COFF says, so the unit reads and writes another place than every
other unit, without a word from either. At offset 0 both agree, and that is where -ffunction-sections and
-fdata-sections put a definition; one that shares a section (section(".data.rood_host")) is elsewhere.

    coff_weak_refs.py object.obj...      prints each such reference; exit 1 if there is one

Some references away from offset 0 do come out right (a call within one section, data in a table of pointers), but
which ones is the assembler's affair, so all are refused. The definition is to be strong in its unit
(psx_types.h ROOD_ARENA_OWNER). Debug sections are not read.
"""
import pathlib
import struct
import sys

WEAK_EXTERNAL = 105
MANY_RELOCATIONS = 0x01000000  # IMAGE_SCN_LNK_NRELOC_OVFL: the first relocation holds the count


def misplaced(path):
    """The references in the object `path` to a weak name it defines itself away from the start of its section:
    [(name, the definition's section, its offset, the referring section), ...], each once."""
    data = pathlib.Path(path).read_bytes()
    if data[:4] == b"\0\0\xff\xff":  # a big object (-mbig-obj): 32-bit section numbers
        sections, symbols_at, symbol_count = struct.unpack_from("<III", data, 44)
        headers, entry, layout = 56, 20, "<IiHBB"
    else:
        machine, sections, _, symbols_at, symbol_count, optional, _ = struct.unpack_from("<HHIIIHH", data, 0)
        if machine != 0x8664:
            raise ValueError(f"{path}: not an x86-64 COFF object")
        headers, entry, layout = 20 + optional, 18, "<IhHBB"
    strings = symbols_at + symbol_count * entry

    def string(offset):
        return data[strings + offset:data.index(b"\0", strings + offset)].decode()

    def symbol(i):  # value, section, type, storage class, auxiliary entries
        return struct.unpack_from(layout, data, symbols_at + i * entry + 8)

    def symbol_name(i):
        at = symbols_at + i * entry
        zero, offset = struct.unpack_from("<II", data, at)
        return data[at:at + 8].rstrip(b"\0").decode() if zero else string(offset)

    weak, i = {}, 0  # the weak externals whose default is a definition here, away from offset 0
    while i < symbol_count:
        _, _, _, storage, auxiliary = symbol(i)
        if storage == WEAK_EXTERNAL and auxiliary:
            value, section, *_ = symbol(struct.unpack_from("<I", data, symbols_at + (i + 1) * entry)[0])
            if section > 0 and value:
                weak[i] = (symbol_name(i), section - 1, value)
        i += 1 + auxiliary
    if not weak:
        return []

    names, found = [], {}
    for k in range(sections):
        header = headers + 40 * k
        name = data[header:header + 8].rstrip(b"\0").decode()
        names.append(string(int(name[1:])) if name.startswith("/") else name)
    for k in range(sections):
        if names[k].startswith(".debug"):
            continue
        at, _, count, _, flags = struct.unpack_from("<IIHHI", data, headers + 40 * k + 24)
        first = 0
        if flags & MANY_RELOCATIONS:
            count, first = struct.unpack_from("<I", data, at)[0], 1
        for r in range(first, count):
            target = struct.unpack_from("<I", data, at + 10 * r + 4)[0]
            if target in weak:
                name, section, value = weak[target]
                found[(name, names[section], value, names[k])] = None
    return list(found)


def report(paths):
    """A line for each misplaced reference of the objects `paths`."""
    return [f"{pathlib.Path(path).name}: {name} ({section}+{offset:#x}), used in {user}"
            for path in paths for name, section, offset, user in misplaced(path)]


if __name__ == "__main__":
    lines = report(sys.argv[1:])
    print("\n".join(lines) if lines else f"{len(sys.argv) - 1} objects: no unit uses its own weak definition away from "
                                          "the start of its section")
    sys.exit(1 if lines else 0)
