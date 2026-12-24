#!/usr/bin/env python3
"""Compare two save states (pc/src/snapshot.c files) byte for byte.

    python3 pc/tests/snapshot_diff.py a.snap b.snap [--binary pc/build/boot64/rood_battle_probe]

Prints each memory range that differs with the symbols and members (from the game
binary's layout table) that hold the differing bytes.
Exit status 0 when every compared range is identical. The game stack is
compared separately (its host frames hold wall-clock values); the log is not
compared. Used by snapshot_equivalence.py.
"""
import argparse
import pathlib
import struct
import sys

HEADER = struct.Struct("<8sIIQII")  # version 1
HEADER2 = struct.Struct("<8sIIQQII")  # version 2: code and layout keys
CHUNK = struct.Struct("<IIQQ")
CHUNK_END, CHUNK_MEMORY, CHUNK_SPU, CHUNK_LOG = range(4)
STACK_REGION = 1  # format 4
# The header's continuation kind (snapshot.c RESUME_*): how a state resumes.
RESUME_KINDS = ("stack", "field", "effects")
# Native statics that hold wall-clock time, not game state: none now.
VOLATILE = set()


def chunks_start(data):
    """The offset of a snapshot's first chunk (after its header)."""
    version = struct.unpack_from("<I", data, 8)[0]
    pointer_size = struct.unpack_from("<I", data, 12)[0]
    context_size = 8 * pointer_size + 8  # snap_context: 8 registers, mxcsr, fpu cw, padding
    offset = (HEADER2 if version >= 2 else HEADER).size + context_size + 8  # + canary
    return offset + 8 if version >= 36 else offset  # + the heap's capacity


def read(path):
    """Read the chunks used by the comparison and identify the stack when named."""
    data = pathlib.Path(path).read_bytes()
    magic, version = struct.unpack_from("<8sI", data, 0)
    if magic != b"ROODSNAP":
        raise ValueError(f"{path}: not a snapshot")
    if version >= 2:
        _, _, pointer_size, code_hash, _, vsync, kind = HEADER2.unpack_from(data, 0)
    else:
        _, _, pointer_size, code_hash, vsync, kind = HEADER.unpack_from(data, 0)
    offset = chunks_start(data)
    memory, regions, spu, log = {}, {}, b"", b""
    stack_address = None
    while True:
        tag, region, address, size = CHUNK.unpack_from(data, offset)
        offset += CHUNK.size
        body = data[offset:offset + size]
        offset += size
        if tag == CHUNK_END:
            break
        if tag == CHUNK_MEMORY:
            memory[address] = body
            regions[region] = (address, body)
            if version >= 4 and region == STACK_REGION:
                stack_address = address
        elif tag == CHUNK_SPU:
            spu = body
        elif tag == CHUNK_LOG:
            log = body
    return {"version": version, "vsync": vsync, "code_hash": code_hash, "pointer_size": pointer_size, "memory": memory,
            "regions": regions, "spu": spu, "log": log, "stack_address": stack_address,
            "resume_kind": RESUME_KINDS[kind] if kind < len(RESUME_KINDS) else f"unknown {kind}"}


def resume_kind(path):
    """How the state at `path` resumes: "stack" (its saved game stack), "field" or "effects" (at the phase loop)."""
    data = pathlib.Path(path).read_bytes()[:HEADER2.size]
    kind = HEADER2.unpack_from(data, 0)[6]
    return RESUME_KINDS[kind] if kind < len(RESUME_KINDS) else f"unknown {kind}"


def region_id(name, section=""):
    """A named region's id in a state file (snapshot.c region_id: FNV-1a of the name and its NUL, then the section)."""
    h = 1469598103934665603
    for byte in name.encode() + b"\0" + section.encode():
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return 2 + h % (0xFFFFFFFF - 1)


MOVABLE = {region_id("heap"): "heap", region_id("port"): "port"}  # the arenas a resume can place elsewhere


def moved_ranges(snapshot):
    """The arenas a resume can place elsewhere (ROOD_TEST_SNAPSHOT_RELOCATE): name -> (address, size)."""
    return {MOVABLE[region]: (address, len(body)) for region, (address, body) in snapshot["regions"].items()
            if region in MOVABLE}


def raw_pointer(p, q, x_ranges, y_ranges):
    """Whether words p and q (the same place in two states) are one raw pointer into an arena that moved: both
    inside the matching arena of their own state, at the same offset."""
    for name, (xa, xs) in x_ranges.items():
        ya, ys = y_ranges.get(name, (xa, 0))
        if xa != ya and xa <= p < xa + xs and ya <= q < ya + ys and p - xa == q - ya:
            return True
    return False


class Symbols:
    """Names for addresses from the binary's layout table (pc/tools/layout_table.py): "vs_main_inventory.weapons[3].blade"."""

    def __init__(self, binary):
        sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
        import layout_table
        self.index = layout_table.NameIndex(layout_table.Table.for_binary(binary))

    def name(self, address):
        return self.index.name(address)

    def is_volatile(self, address):
        return False  # (native statics holding wall-clock time: none now)


def stack_range(snapshot):
    """Use the stack ID when present, or the legacy stack placement otherwise."""
    address = snapshot.get("stack_address")
    if address is not None:
        return address, snapshot["memory"][address]
    if snapshot["version"] >= 4:
        return None, b""  # a named-region snapshot can omit the native stack
    # (the arenas and the stack are the chunks in 4..8 GB, ROOD_ARENA_BASE..: the stack is the one that ends highest)
    return max(snapshot["memory"].items(), key=lambda kv: kv[0] + len(kv[1]) if 0x100000000 <= kv[0] < 0x200000000 else -1)


def aslr_words(x, y):
    """The aligned 8-byte words of a game stack that hold a host address in both snapshots at the same offset into a page: the two processes
    mapped a shared library (or the heap) at different bases (ASLR), and a frame's saved return address or spilled pointer shows it. Not a
    difference of the game's state."""
    words = set()
    lo, hi = 0x500000000000, 0x800000000000  # (user space of x86-64 Linux: mmap and heap bases)
    for w in range(len(x) // 8):
        p = int.from_bytes(x[w * 8:w * 8 + 8], "little")
        q = int.from_bytes(y[w * 8:w * 8 + 8], "little")
        if p != q and lo <= p < hi and lo <= q < hi and (p & 0xfff) == (q & 0xfff):
            words.add(w)
    return words


def diff(a, b, symbols, limit=40, stack=False):
    """Differences as text lines; [] when the compared ranges are identical."""
    lines = []
    if a["code_hash"] != b["code_hash"]:
        return ["the snapshots come from different builds"]
    # Regions by name (their ids): a state resumed elsewhere (ROOD_TEST_SNAPSHOT_RELOCATE) has its arenas at other addresses.
    by_region = a["version"] >= 4 and b["version"] >= 4
    keys = sorted(set(a["regions"]) | set(b["regions"])) if by_region else sorted(set(a["memory"]) | set(b["memory"]))
    x_moved, y_moved = (moved_ranges(a), moved_ranges(b)) if by_region else ({}, {})
    for key in keys:
        if by_region:
            if key == STACK_REGION and not stack:
                continue
            address, x = a["regions"].get(key, (None, None))
            y_address, y = b["regions"].get(key, (None, None))
            address = address if address is not None else y_address
            is_stack = key == STACK_REGION
        else:
            address, x, y = key, a["memory"].get(key), b["memory"].get(key)
            is_stack = address in (stack_range(a)[0], stack_range(b)[0])
            if is_stack and not stack:
                continue
        if by_region and key == region_id("heap", "") and x is not None and y is not None and len(x) != len(y):
            # (a heap chunk holds its used extent, version 39: past it the heap is zero)
            x, y = x.ljust(max(len(x), len(y)), b"\0"), y.ljust(max(len(x), len(y)), b"\0")
        if x is None or y is None or len(x) != len(y):
            lines.append(f"range {address:#x}: only in one snapshot or resized")
            continue
        if x == y:
            continue
        differing, shown = 0, []
        aslr = aslr_words(x, y) if is_stack else set()
        moved = set()
        if x_moved:
            for w in range(len(x) // 8):
                p, q = int.from_bytes(x[w * 8:w * 8 + 8], "little"), int.from_bytes(y[w * 8:w * 8 + 8], "little")
                if p != q and raw_pointer(p, q, x_moved, y_moved):
                    moved.add(w)
        i = 0
        while i < len(x):
            if x[i] != y[i] and not symbols.is_volatile(address + i) and i // 8 not in aslr:
                differing += 1
                name = symbols.name(address + i)
                if not shown or shown[-1][0] != name:
                    shown.append([name, address + i, 0])
                shown[-1][2] += 1
            i += 1
        if differing:
            lines.append(f"range {address:#x} ({len(x)} bytes): {differing} bytes differ"
                         + (f", {len(moved)} words of them raw pointers into a moved arena" if moved else ""))
            for name, at, count in shown[:limit]:
                lines.append(f"    {name} ({at:#x}): {count} bytes")
            if len(shown) > limit:
                lines.append(f"    ... {len(shown) - limit} more symbols")
    if a["spu"] != b["spu"]:
        count = sum(1 for p, q in zip(a["spu"], b["spu"]) if p != q) + abs(len(a["spu"]) - len(b["spu"]))
        lines.append(f"SPU state: {count} bytes differ")
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("a")
    parser.add_argument("b")
    parser.add_argument("--binary", default=str(pathlib.Path(__file__).resolve().parents[2]
                                                 / "pc/build/boot64/rood_battle_probe"))
    parser.add_argument("--stack", action="store_true", help="compare the game stack too")
    args = parser.parse_args()
    lines = diff(read(args.a), read(args.b), Symbols(args.binary), stack=args.stack)
    print("\n".join(lines) if lines else "identical")
    return 1 if lines else 0


if __name__ == "__main__":
    sys.exit(main())
