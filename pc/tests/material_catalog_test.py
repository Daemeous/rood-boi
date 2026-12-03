#!/usr/bin/env python3
"""Disc-free validation of the provisional material catalog and the publish guard."""
import importlib.util
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parents[2]
CATALOG = ROOT / "pc/assets/materials/catalog.json"
GUARD = ROOT / "pc/tools/check_material_maps.py"


def room_pair(value):
    return type(value) is list and len(value) == 2 and all(type(n) is int and 0 <= n <= 255 for n in value)


def scope_ok(scope):
    """{"room": [zone, room]} or {"rooms": [[zone, room], ...]} (one or more, no repeats), never both."""
    if type(scope) is not dict or ("room" in scope) == ("rooms" in scope):
        return False
    if "room" in scope:
        return room_pair(scope["room"])
    rooms = scope["rooms"]
    return (type(rooms) is list and rooms and all(room_pair(r) for r in rooms)
            and len({tuple(r) for r in rooms}) == len(rooms))


HEX10 = set("0123456789abcdef")


def check_weapon_materials(entries, guard):
    """The shipped weapon materials (pc/tools/weapon_materials.py ship): per-palette texture entries of a model, with maps in `@m<model>-c<palette>`
    folders that are flat (a layer's mask times one value) so none carries the texture's colour or brightness."""
    import numpy as np
    from PIL import Image
    root = ROOT / "pc/assets/materials"
    wanted = set()
    for e in entries:
        m = e["match"]
        assert set(m) == {"key", "size", "clut"} and len(m["key"]) == 10 and set(m["key"]) <= HEX10 and len(m["clut"]) == 10 and set(m["clut"]) <= HEX10, e["id"]
        assert len(m["size"]) == 2 and all(type(n) is int and 1 <= n <= 256 for n in m["size"]), e["id"]
        models = e["object"]["models"]
        assert set(e["object"]) == {"models"} and len(models) == 1 and len(models[0]) == 10 and set(models[0]) <= HEX10, e["id"]
        assert e["id"] == f"PT-{m['key']}-m{models[0]}-c{m['clut']}", e["id"]
        assert not ({"preset", "scope", "review", "parent", "master", "params"} & set(e)), e["id"]  # a map entry: values only, for every room
        for field in ("roughness", "specular", "metal"):
            assert type(e[field]) in (int, float) and 0 <= e[field] <= 1, e["id"]
        wanted.add(root / m["key"] / f"@m{models[0]}-c{m['clut']}")
    on_disk = {p.parent for p in root.glob("*/@m*/*.png")}
    assert on_disk <= wanted, sorted(on_disk - wanted)[:3]  # no map folder without its entry
    for path in sorted(root.glob("*/@m*/*.png")):
        rel = path.relative_to(ROOT).as_posix()
        assert path.name in ("metal.png", "roughness.png"), rel  # no glow, relief or colour map ships for a weapon
        data = path.read_bytes()
        assert guard.problem(rel, data) is None, rel
        assert data.count(b"IDAT") >= 1 and not any(c in data for c in (b"tEXt", b"iTXt", b"zTXt", b"iCCP")), rel
        a = np.array(Image.open(path))
        assert a.ndim == 2 and len(np.unique(a)) <= 12, (rel, "a map with the texture's brightness in it")  # a few layers' values, not a grey copy of the art


def main():
    assert scope_ok({"room": [29, 3]}) and scope_ok({"rooms": [[29, 3], [40, 13]]})
    assert not scope_ok({"rooms": []}) and not scope_ok({"rooms": [[1, 2], [1, 2]]})
    assert not scope_ok({"room": [1, 2], "rooms": [[1, 2]]}) and not scope_ok({"rooms": [[1, 256]]})
    spec = importlib.util.spec_from_file_location("material_guard", GUARD)
    guard = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(guard)
    data = json.loads(CATALOG.read_text())
    assert data["format"] == 1
    assert {"wet stone", "worn wood", "polished metal", "glass", "gel", "rough stone", "flagstone", "plaster",
            "cloth"} <= data["presets"].keys()
    assert data["entries"]
    # The council table's printed pages (zone 20 room 0): their own entries, flat paper: no estimated relief or bump whatever a
    # palette entry for the pages' palette says (a texture's own entry wins).
    paper = data["presets"]["paper"]
    assert not paper.get("auto_height") and paper.get("bump", 1) == 0 and paper["metal"] == 0
    pages = [e for e in data["entries"] if e.get("preset") == "paper"]
    assert len(pages) == 11 and all(e["match"].get("key") and e["match"]["clut"] == "a37a2d1390" and e["scope"] == {"room": [20, 0]}
                                    and not e.get("auto_height") and "bump" not in e for e in pages)
    ids = set()
    weapons = [e for e in data["entries"] if e.get("where") == "weapon_materials"]
    for entry in data["entries"]:
        assert entry["id"] not in ids
        ids.add(entry["id"])
        if entry in weapons:  # the shipped weapon materials: checked below
            continue
        assert entry["where"] and entry["review"] == "new"
        m = entry["match"]
        if "key" in m:
            assert len(m["key"]) == 10 and set(m["key"]) <= set("0123456789abcdef")
        else:  # a palette entry: every texture with the palette (a texture's own entry wins); scope it to rooms
            assert "clut" in m and "scope" in entry, entry["id"]
        if "scope" in entry:
            assert scope_ok(entry["scope"]), entry["id"]
        if "key" in m or "size" in m:
            assert len(m["size"]) == 2 and all(type(n) is int and 1 <= n <= 256 for n in m["size"])
        if "clut" in m:
            assert len(m["clut"]) == 10 and set(m["clut"]) <= set("0123456789abcdef")
        if "preset" in entry:
            assert entry["preset"] in data["presets"]
        for value in [data["presets"].get(entry.get("preset"), {}), entry]:
            for field in ("roughness", "specular", "metal"):
                if field in value:
                    assert type(value[field]) in (int, float) and 0 <= value[field] <= 1
    check_weapon_materials(weapons, guard)
    for preset in data["presets"].values():
        assert all(0 <= preset[k] <= 1 for k in ("roughness", "specular", "metal"))
    # Relief fields (entries and presets): auto_height a boolean, bump a multiplier in [0, 4].
    for value in list(data["presets"].values()) + data["entries"]:
        if "auto_height" in value:
            assert type(value["auto_height"]) is bool
        if "bump" in value:
            assert type(value["bump"]) in (int, float) and 0 <= value["bump"] <= 4
    # Publish permits single-channel maps only, rejects extracted colour art.
    path = "pc/assets/materials/0123456789/roughness.png"
    png = b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIBB", 13, b"IHDR", 31, 31, 8, 0)
    assert guard.problem(path, png) is None
    assert guard.problem(path, png[:-1] + b"\x06") is not None
    assert guard.problem("pc/assets/materials/0123456789/reference.png", png) is not None
    for channel in ("height", "metal"):
        assert guard.problem(f"pc/assets/materials/0123456789/{channel}.png", png) is None
    # Every shipped map passes the guard, a weapon's (an object folder) too.
    assert guard.problem("pc/assets/materials/0123456789/@m4b8870d7a1-c0123456789/metal.png", png) is None
    assert guard.problem("pc/assets/materials/0123456789/@x/metal.png", png) is not None
    for path in sorted((ROOT / "pc/assets/materials").glob("*/*.png")) + sorted((ROOT / "pc/assets/materials").glob("*/@*/*.png")):
        rel = path.relative_to(ROOT).as_posix()
        assert guard.problem(rel, path.read_bytes()) is None, rel
    print(f"material catalog: {len(ids)} entries ({len(weapons)} of the weapon materials), {len(data['presets'])} presets; grayscale publish guard OK")


if __name__ == "__main__":
    main()
