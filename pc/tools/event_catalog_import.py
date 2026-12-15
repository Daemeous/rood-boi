#!/usr/bin/env python3
"""Write pc/assets/events/opcodes.json, the event script opcode catalog, from VS-NativePort's
Content/EventOpcodeCatalog.hpp (CC0) at a given commit, plus ours: each opcode's handler in BATTLE.PRG's
_opcodeFunctionTable (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c), its timeline track, each argument's name table
(the resolver's kind, pc/src/data_names.h) and whether it is a duration. Opcodes we handle that they do not
describe are listed as raw_0xNN with BATTLE.PRG's length. A one-off converter, kept to re-sync with them.

    python3 pc/tools/event_catalog_import.py --repo <VS-NativePort checkout> --rev 4b7495a7e [--data data]
"""
import argparse
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
HEADER = "Native/Content/include/Content/EventOpcodeCatalog.hpp"
TABLE = ROOT / "pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c"
OUT = ROOT / "pc/assets/events/opcodes.json"
VRAM = 0x80068800        # BATTLE.PRG's load address
OP_LENGTHS = 0x800E9C30  # vs_event_opcodeSizes
EXPECTED = (215, 522)    # their opcodes and arguments at 4b7495a7e

# An argument kind's name table (pc/assets/names/vs/<kind>.json); kinds not listed have none.
NAMES = {"script_flag": "flag", "actor": "actor", "zone": "zone", "destination_zone": "zone", "room": "room",
         "item": "item", "music": "music", "sound_bank": "sound_bank", "splash_image": "splash", "effect": "effect",
         "event_file": "event"}
DURATIONS = {"duration", "frames", "steps", "duration_shift"}
# The timeline track of an op, by a substring of its name: the first rule that matches.
TRACKS = [
    ("camera", ["camera"]),
    ("dialogue", ["dialog", "text"]),
    ("palette", ["palette", "tint", "colou"]),
    ("sound", ["music", "sound", "sfx", "vibration"]),
    ("screen", ["fade", "screen", "transition", "weather", "geometry", "framebuffer", "splash"]),
    ("actor", ["actor", "walk", "animation", "face", "turn", "head", "scale"]),
    ("flow", ["branch", "jump", "wait", "flag", "thread", "event", "return", "end", "finish"]),
]


# ---- a small reader for the header's C++ initialisers ----

TOKEN = re.compile(r'\s+|//[^\n]*|/\*.*?\*/|(?P<str>"(?:[^"\\]|\\.)*")|(?P<num>0[xX][0-9a-fA-F]+|\d+)'
                   r'|(?P<id>[A-Za-z_][A-Za-z_0-9:]*)|(?P<p>[{}()\[\],=.;\-<>&*])', re.S)


def tokens(text):
    out = []
    for m in TOKEN.finditer(text):
        if m["str"] is not None:
            s = json.loads(m["str"])
            if out and out[-1][0] == "str":  # adjacent literals concatenate
                out[-1] = ("str", out[-1][1] + s)
            else:
                out.append(("str", s))
        elif m["num"] is not None:
            out.append(("num", int(m["num"], 0)))
        elif m["id"] is not None:
            out.append(("id", m["id"]))
        elif m["p"] is not None:
            out.append(("p", m["p"]))
    return out


class Reader:
    def __init__(self, toks):
        self.t, self.i = toks, 0

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else (None, None)

    def take(self, p=None):
        tok = self.t[self.i]
        if p is not None and tok != ("p", p):
            raise SyntaxError(f"expected {p!r}, got {tok!r} at token {self.i}")
        self.i += 1
        return tok

    def items(self, close):
        """Comma-separated values up to `close`: a list, or a dict when designated (.field = value)."""
        values, fields = [], {}
        while self.peek() != ("p", close):
            if self.peek() == ("p", ".") and self.peek(2) == ("p", "="):
                self.take(".")
                name = self.take()[1]
                self.take("=")
                fields[name] = self.value()
            else:
                values.append(self.value())
            if self.peek() == ("p", ","):
                self.take(",")
        self.take(close)
        return fields if fields else values

    def value(self):
        kind, v = self.take()
        if (kind, v) == ("p", "-"):
            return -self.value()
        if (kind, v) == ("p", "{"):
            return self.items("}")
        if kind == "id" and self.peek() == ("p", "("):
            self.take("(")
            return ("call", v, self.items(")"))
        if kind == "id" and self.peek() == ("p", "{"):
            self.take("{")
            return ("init", v, self.items("}"))
        if kind == "id":
            return {"true": True, "false": False}.get(v, ("ref", v))
        return v


def arrays(text):
    """Each `inline constexpr std::array kName = {...};` of the header, read."""
    out = {}
    for m in re.finditer(r"inline constexpr std::array (k\w+) = \{", text):
        r = Reader(tokens(text[m.end():text.index("\n};", m.end()) + 3]))
        out[m[1]] = r.items("}")
    return out


def snake(kind):
    return re.sub(r"(?<!^)([A-Z])", r"_\1", kind[1:]).lower()


def segment(bits):
    offset, width, shift, nbits, value_shift = (list(bits) + [0] * 5)[:5]
    return {"offset": offset, "width": width, "shift": shift, "bits": nbits, "value_shift": value_shift}


def enum_values(arrays_, ref):
    if ref is None or ref == []:
        return {}
    values = arrays_[ref[1]]
    return {str(v[2][0]): v[2][1] for v in values}


def argument(arrays_, item):
    if item[0] == "call":  # Arg(name, kind, is_signed, {bits}, unit, role[, values])
        a = item[2]
        name, kind, signed, bits, unit, role = a[:6]
        segments = [segment(bits)]
        values = enum_values(arrays_, a[6] if len(a) > 6 else None)
    else:  # EventArgumentSpec{.name = ..., .segments = {{...}, {...}}, .segment_count = n, ...}
        f = item[2]
        name, kind, signed, unit, role = f["name"], f["kind"], f["is_signed"], f["unit"], f["role"]
        segments = [segment(s) for s in f["segments"][0][:f["segment_count"]]]
        values = enum_values(arrays_, f.get("values") or None)
    kind = snake(kind[1])
    return {"name": name, "kind": kind, "signed": bool(signed), "segments": segments, "unit": unit, "role": role,
            "values": values, "names": NAMES.get(kind), "duration": name in DURATIONS}


def track(name):
    for t, keys in TRACKS:
        if any(k in name for k in keys):
            return t
    return "other"


def handlers():
    text = TABLE.read_text()
    start = text.index("_opcodeFunctionTable[256]")
    body = text[start:text.index("};", start)]
    return {int(m[2], 16): re.sub(r"^pc_event_", "", m[1])
            for m in re.finditer(r"^\s*(\w+), /\* 0x([0-9a-f]{2}) \*/", body, re.M)}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--repo", required=True, help="a VS-NativePort checkout")
    ap.add_argument("--rev", default="4b7495a7e")
    ap.add_argument("--data", default=str(ROOT / "data"), help="the extracted disc (BATTLE/BATTLE.PRG)")
    args = ap.parse_args()
    text = subprocess.run(["git", "-C", args.repo, "show", f"{args.rev}:{HEADER}"], check=True,
                          capture_output=True, text=True).stdout
    arrays_ = arrays(text)
    prg = (pathlib.Path(args.data) / "BATTLE/BATTLE.PRG").read_bytes()
    sizes = prg[OP_LENGTHS - VRAM:OP_LENGTHS - VRAM + 256]
    table = handlers()
    opcodes = {}
    for spec in arrays_["kOpcodes"]:
        f = spec[2]
        code = f["code"]
        args_ = [argument(arrays_, a) for a in arrays_[f["arguments"][1]]] if f["arguments"] else []
        reserved = [segment(r[2]) for r in arrays_[f["reserved"][1]]] if f["reserved"] else []
        for r in reserved:
            del r["value_shift"]
        opcodes[code] = {"code": f"0x{code:02x}", "name": f["name"], "length": f["length"],
                         "handler": table.get(code, ""), "track": track(f["name"]), "summary": f["summary"],
                         "args": args_, "reserved": reserved}
    total = (len(opcodes), sum(len(o["args"]) for o in opcodes.values()))
    if total != EXPECTED:
        sys.exit(f"{HEADER} at {args.rev}: {total[0]} opcodes and {total[1]} arguments, expected {EXPECTED}")
    for code, handler in table.items():
        if handler != "vs_battle_invalidOpcode" and code not in opcodes:
            opcodes[code] = {"code": f"0x{code:02x}", "name": f"raw_0x{code:02x}", "length": sizes[code],
                             "handler": handler, "track": "other", "summary": "", "args": [], "reserved": []}
    doc = {"schema": "rood.event-opcodes", "schema_version": 1,
           "source": f"VS-NativePort Content/EventOpcodeCatalog.hpp at {args.rev} (CC0)",
           "opcodes": [opcodes[c] for c in sorted(opcodes)]}
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(doc, indent=2) + "\n")
    print(f"{OUT.relative_to(ROOT)}: {len(opcodes)} opcodes ({total[0]} described, {total[1]} arguments)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
