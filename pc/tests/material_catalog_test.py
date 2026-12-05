#!/usr/bin/env python3
"""Disc-free validation of the provisional material catalog and the publish guard."""
import importlib.util
import json
from pathlib import Path
import struct
import sys
import tempfile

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


def check_game_presets():
    """Disc-free paint-preset and hint contracts, including prompt delivery without a weapon entry."""
    sys.path.insert(0, str(ROOT / "pc/tools"))
    import material_agent as ma
    import material_presets as mp
    shipped = ROOT / "pc/assets/materials/paint-presets.json"
    presets = json.loads(shipped.read_text())["presets"]
    by_id = {p["id"]: p for p in presets}
    assert len(by_id) == len(presets)
    swatches = [mp.parse_colour(p["colour"]) for p in presets]
    assert len(set(swatches)) == len(swatches) and all(len(set(c)) > 1 for c in swatches)
    # Tolerance-based swatch selection must also stay unambiguous at each swatch's centre.
    import numpy as np
    loaded = mp.load([shipped])
    pixels = np.array([[(*c, 255) for c in swatches]], np.uint8)
    assert mp.match(pixels, loaded).tolist() == [list(range(len(presets)))]
    required = {"game_" + s for s in ("wood", "leather", "suede", "bronze", "bronze_oxide", "iron",
                                     "iron_oxide", "hagane", "silver", "damascus", "rope", "gem")}
    assert required <= by_id.keys()
    manifest_ids = {a["id"] for a in json.loads((ROOT / "pc/assets/materials/texturecan-manifest.json").read_text())["assets"]}
    for ident in required:
        p = by_id[ident]
        assert p["name"] and p["notes"] and p["colour"], ident
        for attr in ("metal", "roughness"):
            lo, hi = p[attr + "_range"]
            assert 0 <= lo <= p[attr] <= hi <= 1, (ident, attr)
        assert 0 <= p["vary"] <= 1 and 0 <= p["noise"] <= 1, ident
        assert p["metal_range"][1] <= .4, ident
        # Stack noise is additive and is not clamped to the authored range.
        maximum = p["metal"] + (p["metal_range"][1] - p["metal"]) * p["vary"]
        maximum += p["noise"] * (p["metal_range"][1] - p["metal_range"][0]) / 2
        assert maximum <= .4, ident
        assert not ({"emissive", "emissive_rgb", "albedo", "detail"} & p.keys()), ident
        provenance = p["provenance"]
        assert provenance["source"] == "texturecan" and provenance["statistics_status"] in ("not_measured", "measured")
        assert provenance["asset_ids"] and set(provenance["asset_ids"]) <= manifest_ids
        # a measured preset names the sets its numbers came from (texturecan_import.py suggest), all of them its own
        measured = provenance.get("measured_asset_ids")
        assert (provenance["statistics_status"] == "measured") == bool(measured), ident
        assert not measured or set(measured) <= set(provenance["asset_ids"]), ident
        # Python consumers preserve metadata but do not interpret it as material channels.
        assert next(x for x in loaded if x["id"] == ident)["provenance"] == provenance
        assert next(x for x in ma.preset_list() if x["id"] == ident)["provenance"] == provenance
        assert ma.cap_metal({"preset": ident}, by_id, .4) == ({}, False)
    for ident in ("game_wood", "game_leather", "game_suede", "game_rope", "game_gem", "game_bronze_oxide", "game_iron_oxide"):
        assert by_id[ident]["metal"] == 0 and by_id[ident]["metal_range"] == [0, 0]
    assert by_id["game_silver"]["roughness"] < by_id["game_hagane"]["roughness"] < by_id["game_damascus"]["roughness"] < by_id["game_iron"]["roughness"]
    hints = json.loads(ma.HINTS.read_text())
    assert hints["max_metal"] == .4

    def check_references(value):
        if isinstance(value, dict):
            for key, child in value.items():
                if key == "preset" and child is not None:
                    assert child in by_id, child
                elif key in ("main_presets", "part_presets"):
                    assert child and all(p in by_id for p in child), child
                check_references(child)
        elif isinstance(value, list):
            for child in value:
                check_references(child)

    check_references(hints)
    assert set(hints["by_material"]) == {"Wood", "Leather", "Bronze", "Iron", "Hagane", "Silver", "Damascus"}
    entry = ma.load_hints([ma.HINTS])["OBJ/61.WEP"]
    for material, steer in hints["by_material"].items():
        assert steer["main_presets"] == ["game_" + material.lower()] and steer["notes"], material
        number = ma.material_key(material)
        resolved = ma.steered_hints(None, number, [ma.HINTS])
        assert resolved["layers"] == [] and resolved["steer"]["main_presets"] == steer["main_presets"]
        prompt = ma.hints_prompt(resolved)
        assert steer["main_presets"][0] in prompt and steer["notes"] in prompt and hints["notes"] in prompt
        assert all(p in prompt for p in hints["part_presets"])
        with_entry = ma.steered_hints(entry, number, [ma.HINTS])
        assert with_entry["layers"] == ma.resolve_hints(entry, number)["layers"]  # reviewed masks and values survive
    with tempfile.TemporaryDirectory(prefix="material-steer-") as temporary:
        override = Path(temporary) / "hints.json"
        override.write_text(json.dumps({"by_material": {"5": {"main_presets": ["game_damascus"], "notes": "test override"}}}))
        assert ma.steered_hints(None, 5, [ma.HINTS, override])["steer"]["main_presets"] == ["game_damascus"]
        assert ma.steered_hints(None, 4, [ma.HINTS, override])["steer"]["main_presets"] == ["game_iron"]
        assert ma.steered_hints(None, 5, [override])["steer"]["main_presets"] == ["game_damascus"]
    print("game materials: 12 presets in range, unique swatches, provenance, all hint references and seven delivered steers OK")


def check_weapon_materials(entries, guard, actors=()):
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
    for e in actors:  # the actor materials' folders: `@m<model>`, with the detail planes besides the flat metal and roughness
        wanted.add(root / e["match"]["key"] / f"@m{e['object']['models'][0]}")
    on_disk = {p.parent for p in root.glob("*/@m*/*.png")}
    assert on_disk <= wanted, sorted(on_disk - wanted)[:3]  # no map folder without its entry
    for path in sorted(root.glob("*/@m*/*.png")):
        rel = path.relative_to(ROOT).as_posix()
        assert path.name in ("metal.png", "roughness.png") or (path.parent.name.count("-") == 0 and path.name in ("detail.png", "detail_cover.png")), rel  # no glow, relief or colour map ships for a weapon or an actor
        data = path.read_bytes()
        assert guard.problem(rel, data) is None, rel
        assert data.count(b"IDAT") >= 1 and not any(c in data for c in (b"tEXt", b"iTXt", b"zTXt", b"iCCP")), rel
        a = np.array(Image.open(path))
        assert a.ndim == 2 and (path.name == "detail_cover.png" or len(np.unique(a)) <= 12), (rel, "a map with the texture's brightness in it")  # a few layers' values, not a grey copy of the art


def check_shipped_stacks(entries, guard):
    """The layer stacks that ship with the weapon materials (pc/assets/materials/stacks/<model key>-c<palette key>/, weapon_materials.py ship): one for each
    weapon entry's model and palette, in the studio's own file format, every plane a derived mask or value (single-channel, passes the maps' guard)."""
    root = ROOT / "pc/assets/materials/stacks"
    wanted = {f"{e['object']['models'][0]}-c{e['match']['clut']}" for e in entries}
    have = {p.name for p in root.iterdir()}
    assert have == wanted, (sorted(have - wanted)[:3], sorted(wanted - have)[:3])
    for folder in sorted(root.iterdir()):
        names = {p.name for p in folder.iterdir()}
        assert "stack.json" in names and all(n == "stack.json" or n.endswith(".png") for n in names), folder.name
        j = json.loads((folder / "stack.json").read_text())
        assert j["format"] == 2 and f"{j['model_key']}-c{j['palette_key']}" == folder.name, folder.name
        for pg in j["pages"]:
            for attr in ("roughness", "metal", "height", "emissive", "emissive_rgb"):
                assert f"base_{pg['label']}_{attr}.png" in names, (folder.name, attr)
            assert 1 <= pg["w"] <= 256 and 1 <= pg["h"] <= 256
        assert j["layers"], folder.name
        for n in names - {"stack.json"}:
            rel = (folder / n).relative_to(ROOT).as_posix()
            data = (folder / n).read_bytes()
            assert guard.problem(rel, data) is None, (rel, guard.problem(rel, data))
            assert not any(c in data for c in (b"tEXt", b"iTXt", b"zTXt", b"iCCP")), rel
    assert guard.problem("pc/assets/materials/stacks/0123456789-c0123456789/L0_m0123456789_p1_c3b7a_mask.png", b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIBB", 13, b"IHDR", 31, 31, 8, 0)) is None
    assert guard.problem("pc/assets/materials/stacks/0123456789-c0123456789/L0_m0123456789_p1_c3b7a_mask.png", b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIBB", 13, b"IHDR", 31, 31, 8, 2)) is not None
    assert guard.problem("pc/assets/materials/stacks/0123456789-c0123456789/art.png", b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIBB", 13, b"IHDR", 31, 31, 8, 0)) is not None
    print(f"shipped stacks: {len(have)} layer stacks, one for each weapon entry's model and palette")


def main():
    check_game_presets()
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
    actors = [e for e in data["entries"] if e.get("where") == "actor_materials"]
    for entry in data["entries"]:
        assert entry["id"] not in ids
        ids.add(entry["id"])
        if entry in actors:  # the shipped actor materials: one model's texture, by key and size (the palette is the model's own)
            m = entry["match"]
            assert len(m["key"]) == 10 and set(m["key"]) <= HEX10 and len(m["size"]) == 2 and entry["object"]["models"] and set(entry["object"]) == {"models"}, entry["id"]
            assert entry.get("metal", 0) <= 0.4, entry["id"]
            continue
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
    picks = [k for k, v in json.loads((ROOT / "pc/assets/materials/actor-materials.json").read_text())["picks"].items() if not v.get("regression")]
    by_model = {}
    for e in actors:
        by_model.setdefault(e["object"]["models"][0], set()).add((e["match"]["key"], tuple(e["match"]["size"])))
    assert len(by_model) == len(picks), (len(by_model), picks)  # each pick resolves to its own model key: the golems' shared mesh in three palettes has three
    assert len({(e["match"]["key"], e["object"]["models"][0]) for e in actors}) == len(actors)  # and no two entries answer one texture of one model
    check_weapon_materials(weapons, guard, actors)
    check_shipped_stacks(weapons, guard)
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
    print(f"material catalog: {len(ids)} entries ({len(weapons)} of the weapon materials, {len(actors)} of the actor materials), {len(data['presets'])} presets; grayscale publish guard OK")


if __name__ == "__main__":
    main()
