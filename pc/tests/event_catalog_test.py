#!/usr/bin/env python3
"""The event opcode catalog (pc/assets/events/opcodes.json, written by pc/tools/event_catalog_import.py): its counts,
lengths against BATTLE.PRG's vs_event_opcodeSizes, handlers against _opcodeFunctionTable, the disc's scripts covered,
and every argument's bits inside its opcode and apart from the others'.

    python3 pc/tests/event_catalog_test.py"""
import json
import pathlib
import re
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
CATALOG = ROOT / "pc/assets/events/opcodes.json"
TABLE = ROOT / "pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c"


def catalog():
    return json.loads(CATALOG.read_text())["opcodes"]


def handlers():
    text = TABLE.read_text()
    start = text.index("_opcodeFunctionTable[256]")
    body = text[start:text.index("};", start)]
    return {int(m[2], 16): m[1] for m in re.finditer(r"^\s*(\w+), /\* 0x([0-9a-f]{2}) \*/", body, re.M)}


def lengths():
    import story_scan
    prg = (ROOT / "data/BATTLE/BATTLE.PRG").read_bytes()
    at = story_scan.OP_LENGTHS - story_scan.VRAM
    return prg[at:at + 256]


def test_counts():
    named = [op for op in catalog() if not op["name"].startswith("raw_")]
    assert len(named) == 215, f"{len(named)} named opcodes"
    assert sum(len(op["args"]) for op in named) == 522, sum(len(op["args"]) for op in named)


def test_lengths_match_battle_prg():
    sizes = lengths()
    wrong = [(op["code"], op["length"], sizes[int(op["code"], 16)]) for op in catalog()
             if op["length"] != sizes[int(op["code"], 16)]]
    assert not wrong, f"lengths differ from vs_event_opcodeSizes: {wrong[:8]}"


def test_handlers_exist():
    table = handlers()
    for op in catalog():
        code = int(op["code"], 16)
        assert re.sub(r"^pc_event_", "", table[code]) == op["handler"], (op["code"], op["handler"], table[code])
    listed = {int(op["code"], 16) for op in catalog()}
    missing = [f"{c:#04x}" for c, h in table.items() if h != "vs_battle_invalidOpcode" and c not in listed]
    assert not missing, f"handled opcodes missing from the catalog: {missing}"


def test_actor_operands():
    """game/battle/script_actors.zig knows where every opcode's actors are, or leaves the opcode alone on purpose."""
    text = (ROOT / "game/battle/script_actors.zig").read_text()
    body = text[text.index("fn operands("):text.index("else => null")]
    known = {}
    for codes, fields in re.findall(r"((?:0x[0-9a-f]{2},?\s*)+)=> \.\{([^}]*)\}", body):
        at = [int(n) for n in re.findall(r"\.(?:first|second) = (\d+)", fields)]
        known.update({int(code, 16): at for code in re.findall(r"0x[0-9a-f]{2}", codes)})
    named = {int(op["code"], 16): [a["segments"][0]["offset"] for a in op["args"] if a["kind"] == "actor"] for op in catalog()}
    named = {code: at for code, at in named.items() if at}
    alone = {0x10, 0x13, 0x1f, 0x20, 0x2f, 0x5b, 0xa0, 0xb2, 0xb6}
    assert not alone & set(known), "listed as left alone, and looked up"
    wrong = {f"{code:#04x}": (known.get(code), at) for code, at in named.items() if code not in alone and known.get(code) != at}
    assert not wrong and set(known) <= set(named), (wrong, set(known) - set(named))


def scripts():
    """Every EVT and room entry script story_scan reads: (name, bytes)."""
    import story_scan
    _, evts, rooms = story_scan.load(ROOT / "data", None)
    for n, b in evts.items():
        yield f"EVT {n}", b
    for (z, r), room in rooms.items():
        if room["script"]:
            yield f"room {z}/{r}", room["script"]


def test_corpus_covered():
    by_code = {int(op["code"], 16): op for op in catalog()}
    used, bad = set(), []
    for name, b in scripts():
        end = struct.unpack_from("<H", b, 2)[0]
        p = 16
        while p < end and any(b[p:end]):  # zeros after the last instruction pad the region (layout.gaps)
            op = by_code.get(b[p])
            if op is None or op["name"].startswith("raw_") or op["length"] == 0:
                bad.append(f"{name} @{p:#x}: {b[p]:#04x}")
                break
            used.add(b[p])
            p += op["length"]
    assert not bad, f"opcodes with no spec: {bad[:8]}"
    # 191 with 0x00, which a scan by vs_event_opcodeSizes (length 1) reads in the padding: 190 real ones
    assert len(used) == 190, f"{len(used)} distinct opcodes"


def test_segments_fit():
    for op in catalog():
        taken = {}
        fields = [(a["name"], s) for a in op["args"] for s in a["segments"]]
        fields += [("reserved", s) for s in op["reserved"]]
        for name, s in fields:
            assert 1 <= s["offset"] and s["offset"] + s["width"] <= op["length"], (op["code"], name, s)
            assert s["shift"] + s["bits"] <= 8 * s["width"], (op["code"], name, s)
            for bit in range(s["shift"], s["shift"] + s["bits"]):
                key = (s["offset"] + bit // 8, bit % 8)
                assert key not in taken, f"{op['code']}: {name} and {taken[key]} share byte {key[0]} bit {key[1]}"
                taken[key] = name


if __name__ == "__main__":
    failed = 0
    for name, fn in [(n, f) for n, f in sorted(globals().items()) if n.startswith("test_")]:
        try:
            fn()
            print(f"PASS {name}")
        except Exception as e:  # noqa: BLE001 (report every test)
            failed += 1
            print(f"FAIL {name}: {type(e).__name__}: {e}")
    sys.exit(1 if failed else 0)
