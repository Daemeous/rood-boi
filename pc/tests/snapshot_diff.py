#!/usr/bin/env python3
"""Compare two save states (pc/src/snapshot.c files) byte for byte.

    python3 pc/tests/snapshot_diff.py a.snap b.snap [--binary pc/build/boot64/rood_battle_probe]

Prints each memory range that differs with the symbols and members (from the game
binary's layout table) that hold the differing bytes.
Exit status 0 when every compared range is identical; the log is not
compared. Used by snapshot_equivalence.py.
"""
import argparse
import pathlib
import struct
import sys

HEADER2 = struct.Struct("<8sIIQQII")  # code and layout keys
CHUNK = struct.Struct("<IIQ")  # tag, region (its name's id), size: no address (format 51)
CHUNK_END, CHUNK_MEMORY, CHUNK_SPU, CHUNK_LOG = range(4)
# The header's continuation kind (snapshot.c RESUME_*): how a state resumes ("stack" was a state on its saved game stack,
# before format 49; none is written now).
RESUME_KINDS = ("stack", "field", "effects")


def chunks_start(data):
    """The offset of a snapshot's first chunk (after its header)."""
    version = struct.unpack_from("<I", data, 8)[0]
    if version >= 49:
        return HEADER2.size + 8 + 8  # the floating-point control (mxcsr, fpu cw, padding), the heap's capacity
    pointer_size = struct.unpack_from("<I", data, 12)[0]
    context_size = 8 * pointer_size + 8  # snap_context: 8 registers, mxcsr, fpu cw, padding
    offset = HEADER2.size + context_size + 8  # + canary
    return offset + 8 if version >= 36 else offset  # + the heap's capacity


def read(path):
    """Read the chunks used by the comparison."""
    data = pathlib.Path(path).read_bytes()
    magic, version = struct.unpack_from("<8sI", data, 0)
    if magic != b"ROODSNAP":
        raise ValueError(f"{path}: not a snapshot")
    if version < 4:
        raise ValueError(f"{path}: format {version}, older than regions by name (4)")
    _, _, pointer_size, code_hash, _, vsync, kind = HEADER2.unpack_from(data, 0)
    offset = chunks_start(data)
    if version < 51:
        raise ValueError(f"{path}: format {version}, older than chunks without addresses (51)")
    regions, spu, log = {}, b"", b""
    while True:
        tag, region, size = CHUNK.unpack_from(data, offset)
        offset += CHUNK.size
        body = data[offset:offset + size]
        offset += size
        if tag == CHUNK_END:
            break
        if tag == CHUNK_MEMORY:
            regions[region] = body
        elif tag == CHUNK_SPU:
            spu = body
        elif tag == CHUNK_LOG:
            log = body
    return {"version": version, "vsync": vsync, "code_hash": code_hash, "pointer_size": pointer_size, "regions": regions, "spu": spu, "log": log,
            "resume_kind": RESUME_KINDS[kind] if kind < len(RESUME_KINDS) else f"unknown {kind}"}


def resume_kind(path):
    """How the state at `path` resumes: "field" or "effects" (at the phase loop; "stack" in a state before format 49)."""
    data = pathlib.Path(path).read_bytes()[:HEADER2.size]
    kind = HEADER2.unpack_from(data, 0)[6]
    return RESUME_KINDS[kind] if kind < len(RESUME_KINDS) else f"unknown {kind}"


def region_id(name, section=""):
    """A named region's id in a state file (snapshot.c region_id: FNV-1a of the name and its NUL, then the section)."""
    h = 1469598103934665603
    for byte in name.encode() + b"\0" + section.encode():
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return 2 + h % (0xFFFFFFFF - 1)


def overlay_name(key):
    """An overlay module's region name from its section key (build_boot.py: "battle_battle_prg" is "battle/battle")."""
    folder, *file = key.split("_")[:-1]
    return f"{folder}/{'_'.join(file)}"


class Symbols:
    """Names for addresses from the binary's layout table (pc/tools/layout_table.py): "vs_main_inventory.weapons[3].blade"."""

    def __init__(self, binary):
        sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
        import layout_table
        self.index = layout_table.NameIndex(layout_table.Table.for_binary(binary))
        self.binary = binary
        with open(binary, "rb") as f:
            self.position_independent = f.read(18)[16] == 3  # (ET_DYN: the image loads where the system puts it)
        self.bases = region_bases(binary)

    def name(self, address):
        return self.index.name(address)

    def holds_integer(self, address):
        """The word at `address` is in a static whose type says it holds no pointer there (an integer, a byte array): a
        value that only looks like an address, as small numbers do while the image sits low (pinned). False where no
        typed static covers it (the heap, an untyped region)."""
        import bisect
        if not hasattr(self, "_typed"):
            import snapshot_pointer_lint
            t = self.index.t
            rows, words = [], set()
            for name, sym in t.syms.items():
                if sym["kind"] == "d" and sym["type"] and sym["size"]:
                    rows.append((sym["address"], sym["address"] + sym["size"]))
                    words.update(sym["address"] + o for o in snapshot_pointer_lint.pointer_words(t, sym["type"]))
            rows.sort()
            self._typed = (rows, [r[0] for r in rows], words)
        rows, starts, words = self._typed
        if address in words:
            return False
        i = bisect.bisect_right(starts, address) - 1
        return any(rows[j][0] <= address < rows[j][1] for j in range(i, max(i - 64, -1), -1))

    def code_name(self, address):
        """A name for an address in the image's code or read-only data (nm: the layout table has the data only)."""
        import bisect
        import subprocess
        if not hasattr(self, "_code"):
            rows = []
            for line in subprocess.run(["nm", "-S", "-C", "--defined-only", str(self.binary)], capture_output=True,
                                       text=True).stdout.splitlines():
                parts = line.split(maxsplit=3)
                if len(parts) == 4 and all(c in "0123456789abcdef" for c in parts[0] + parts[1]):
                    rows.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
            rows.sort()
            self._code = (rows, [r[0] for r in rows])
        rows, starts = self._code
        i = bisect.bisect_right(starts, address) - 1
        if i >= 0 and address < rows[i][0] + max(rows[i][1], 1):
            return rows[i][2] + (f"+{address - rows[i][0]:#x}" if address != rows[i][0] else "")
        return self.name(address)

    def is_volatile(self, address):
        return False  # (native statics holding wall-clock time: none now)

    def place(self, region, offset):
        """A name for byte `offset` of a region (its id): the symbol there in a static region, else "heap+0x..."."""
        base = self.bases.get(region)
        if base is None:
            return f"{REGION_NAMES.get(region, f'region {region:#x}')}+{offset:#x}"
        return self.name(base[0] + offset)

    def address(self, region, offset=0):
        """Where byte `offset` of a static region (its id) is in the binary, or None (the heap, the port arena)."""
        base = self.bases.get(region)
        return None if base is None else base[0] + offset


REGION_NAMES = {region_id("heap"): "heap", region_id("port"): "port"}


def region_bases(binary):
    """The binary's static regions (snapshot.c ranges): id -> (link address, name). Its saved statics and each overlay's
    .data and .bss, by the bounds the linker gives them; a file holds no address (format 51)."""
    import re
    import subprocess
    nm = subprocess.run(["nm", "--defined-only", str(binary)], capture_output=True, text=True).stdout
    bases = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) != 3:
            continue
        m = re.fullmatch(r"__start_rood_(?:state_(data|bss)|ovl_(\w+)_(data|bss))", parts[2])
        if not m:
            continue
        name, section = (f"state_{m[1]}", "") if m[1] else (overlay_name(m[2]), "." + m[3])
        bases.setdefault(region_id(name, section), (int(parts[0], 16), name + section))
    return bases




def load_bias(game, symbols):
    """Where the running game loaded its image less where it was linked (0 for an image at its link address): a
    symbol's RPC address less the layout table's."""
    known = "vs_main_heapCapacity"
    return game.field(known).address - symbols.index.t.symbol(known)["address"]


def diff(a, b, symbols, limit=40):
    """Differences as text lines; [] when the compared ranges are identical."""
    lines = []
    if a["code_hash"] != b["code_hash"]:
        return ["the snapshots come from different builds"]
    # Regions by name (their ids): a file holds no address.
    for key in sorted(set(a["regions"]) | set(b["regions"])):
        x, y = a["regions"].get(key), b["regions"].get(key)
        where = symbols.place(key, 0)
        if key == region_id("heap", "") and x is not None and y is not None and len(x) != len(y):
            # (a heap chunk holds its used extent, version 39: past it the heap is zero)
            x, y = x.ljust(max(len(x), len(y)), b"\0"), y.ljust(max(len(x), len(y)), b"\0")
        if x is None or y is None or len(x) != len(y):
            lines.append(f"range {where}: only in one snapshot or resized")
            continue
        if x == y:
            continue
        differing, shown = 0, []
        for i in range(len(x)):
            if x[i] != y[i]:
                differing += 1
                name = symbols.place(key, i)
                if not shown or shown[-1][0] != name:
                    shown.append([name, i, 0])
                shown[-1][2] += 1
        lines.append(f"range {where} ({len(x)} bytes): {differing} bytes differ")
        for name, at, count in shown[:limit]:
            lines.append(f"    {name} (+{at:#x}): {count} bytes")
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
    args = parser.parse_args()
    lines = diff(read(args.a), read(args.b), Symbols(args.binary))
    print("\n".join(lines) if lines else "identical")
    return 1 if lines else 0


if __name__ == "__main__":
    sys.exit(main())
