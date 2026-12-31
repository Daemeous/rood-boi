#!/usr/bin/env python3
"""The Windows build's weak names: two ways the linker gets one wrong without a word (build_boot.py).

Before the link: a unit's references to its own weak definitions. A name declared weak in a header and defined by a unit that includes it is a weak definition: COFF has none, so gas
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

After it: the references to weak names nothing defines (`if (pc_engine_start) pc_engine_start();` in a build without the
engine library), whose address is 0 only in an image loaded low and never moved (absent, reaches_zero).
"""
import pathlib
import struct
import sys

WEAK_EXTERNAL = 105
MANY_RELOCATIONS = 0x01000000  # IMAGE_SCN_LNK_NRELOC_OVFL: the first relocation holds the count
DYNAMIC_BASE = 0x40  # IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE


class Object:
    """A COFF object's symbols and relocations, as far as the two checks need them."""

    def __init__(self, path):
        self.data = data = pathlib.Path(path).read_bytes()
        if data[:4] == b"\0\0\xff\xff":  # a big object (-mbig-obj): 32-bit section numbers
            sections, self.symbols_at, self.symbol_count = struct.unpack_from("<III", data, 44)
            self.headers, self.entry, self.layout = 56, 20, "<IiHBB"
        else:
            machine, sections, _, self.symbols_at, self.symbol_count, optional, _ = struct.unpack_from("<HHIIIHH", data, 0)
            if machine != 0x8664:
                raise ValueError(f"{path}: not an x86-64 COFF object")
            self.headers, self.entry, self.layout = 20 + optional, 18, "<IhHBB"
        self.strings = self.symbols_at + self.symbol_count * self.entry
        self.sections = []
        for k in range(sections):
            at = self.headers + 40 * k
            name = data[at:at + 8].rstrip(b"\0").decode()
            self.sections.append(self.string(int(name[1:])) if name.startswith("/") else name)

    def string(self, offset):
        return self.data[self.strings + offset:self.data.index(b"\0", self.strings + offset)].decode()

    def symbol(self, i):  # value, section, type, storage class, auxiliary entries
        return struct.unpack_from(self.layout, self.data, self.symbols_at + i * self.entry + 8)

    def symbol_name(self, i):
        at = self.symbols_at + i * self.entry
        zero, offset = struct.unpack_from("<II", self.data, at)
        return self.data[at:at + 8].rstrip(b"\0").decode() if zero else self.string(offset)

    def weak_externals(self):
        """(symbol, the section number and the value of its default) of each weak external."""
        i = 0
        while i < self.symbol_count:
            _, _, _, storage, auxiliary = self.symbol(i)
            if storage == WEAK_EXTERNAL and auxiliary:
                value, section, *_ = self.symbol(struct.unpack_from("<I", self.data, self.symbols_at + (i + 1) * self.entry)[0])
                yield i, section, value
            i += 1 + auxiliary

    def relocations(self):
        """(the referring section, the symbol) of each relocation outside the debug sections."""
        for k, name in enumerate(self.sections):
            if name.startswith(".debug"):
                continue
            at, _, count, _, flags = struct.unpack_from("<IIHHI", self.data, self.headers + 40 * k + 24)
            first = 0
            if flags & MANY_RELOCATIONS:
                count, first = struct.unpack_from("<I", self.data, at)[0], 1
            for r in range(first, count):
                yield name, struct.unpack_from("<I", self.data, at + 10 * r + 4)[0]


def misplaced(path):
    """The references in the object `path` to a weak name it defines itself away from the start of its section:
    [(name, the definition's section, its offset, the referring section), ...], each once."""
    obj = Object(path)
    weak = {i: (obj.symbol_name(i), section - 1, value) for i, section, value in obj.weak_externals() if section > 0 and value}
    if not weak:
        return []
    found = {}
    for user, target in obj.relocations():
        if target in weak:
            name, section, value = weak[target]
            found[(name, obj.sections[section], value, user)] = None
    return list(found)


def absent(paths, defined):
    """The weak names the objects `paths` refer to and that nothing defines, neither an object nor `defined` (the names
    the linked file defines): {name: its references}. Such a name's address is to be 0."""
    found = {}
    for path in paths:
        obj = Object(path)
        weak = {i: obj.symbol_name(i) for i, section, _ in obj.weak_externals() if section <= 0}
        for _, target in obj.relocations() if weak else ():
            if target in weak and weak[target] not in defined:
                found[weak[target]] = found.get(weak[target], 0) + 1
    return found


def reaches_zero(exe):
    """Why a reference to an absent weak name in the linked file `exe` is not 0 when it runs, "" if it is.

    The code reaches every name by a 32-bit offset from the instruction (-mcmodel=small). Address 0 is within it only
    from an image that lies whole below 2 GB; further up the linker keeps the low 32 bits without a word, and
    `if (name)` finds an address 4 GB or so away. An image the system may move takes its references along, off 0."""
    head = pathlib.Path(exe).open("rb").read(65536)
    pe = struct.unpack_from("<I", head, 0x3C)[0]
    optional = pe + 24
    base, size = struct.unpack_from("<Q", head, optional + 24)[0], struct.unpack_from("<I", head, optional + 56)[0]
    moves = struct.unpack_from("<H", head, optional + 70)[0] & DYNAMIC_BASE
    if base + size > 1 << 31:
        return f"the image lies at {base:#x}, out of a 32-bit offset's reach of 0"
    return "the system may load the image elsewhere (--dynamicbase)" if moves else ""


def report(paths):
    """A line for each misplaced reference of the objects `paths`."""
    return [f"{pathlib.Path(path).name}: {name} ({section}+{offset:#x}), used in {user}"
            for path in paths for name, section, offset, user in misplaced(path)]


if __name__ == "__main__":
    lines = report(sys.argv[1:])
    print("\n".join(lines) if lines else f"{len(sys.argv) - 1} objects: no unit uses its own weak definition away from "
                                          "the start of its section")
    sys.exit(1 if lines else 0)
