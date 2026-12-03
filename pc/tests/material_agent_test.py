#!/usr/bin/env python3
"""The mask maths of pc/tools/material_agent.py (the AI-assisted material layers trial), offline: no studio, no disc, no Codex.

    python3 pc/tests/material_agent_test.py

A synthetic 16x8 page checks: the texels a triangle covers (the half-covered border texels count), islands from the triangles' shared edges (largest
first, a shared corner alone does not join), the colour numbering (most used first, only opaque covered texels), a layer's mask as the union of its
colours inside only_islands and outside minus_islands, a plan's schema and the ID colours (distinct); the hints (agent-hints.json): the shipped file's
Hoplite Shield entry, the merge of a user file over it (replace, join, per layer by name, disabled), matching by file id or name, a hint layer applying per
game material, the prompt text with the notes and the decided layers, the lock, the hint layers made after Codex's."""
import json
import os
import pathlib
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import material_agent as ma  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


# two squares of two triangles each (a quad), apart; a third triangle that touches the first quad at one corner only; a lone small triangle
QUAD_A = [[0, 0, 4, 0, 0, 4], [4, 0, 4, 4, 0, 4]]            # texels x 0..3, y 0..3
QUAD_B = [[8, 0, 12, 0, 8, 4], [12, 0, 12, 4, 8, 4]]         # texels x 8..11, y 0..3
CORNER = [[4, 4, 7, 4, 4, 7]]                                 # touches QUAD_A at the corner (4, 4) only
LONE = [[0, 6, 2, 6, 0, 8]]
TRIS = QUAD_A + QUAD_B + CORNER + LONE


def page_of(tris):
    return ma.covered(tris, 16, 8)


def main():
    # ---- coverage
    a = page_of(QUAD_A)
    check(a[:4, :4].all() and not a[:, 4:].any() and not a[4:, :].any(), "a quad covers exactly its 4x4 texels (the diagonal's texels included)")
    check(page_of([[0.0, 0.0, 0.4, 0.0, 0.0, 0.4]]).sum() >= 1, "a triangle inside a texel covers that texel")
    check(not page_of([[1, 1, 1, 1, 1, 1]]).any(), "a triangle with no area covers nothing")
    check(page_of([[-5, -5, 3, -5, -5, 3]]).shape == (8, 16), "a triangle partly off the page is clipped to it")

    # ---- islands
    groups = ma.islands(TRIS)
    sizes = sorted((len(g) for g in groups), reverse=True)
    check(sizes == [2, 2, 1, 1] and len(groups) == 4, f"four islands: two quads, the corner triangle and the lone one ({sizes})")
    check(len(groups[0]) >= len(groups[-1]), "the largest island comes first")
    by_tri = {t: n for n, g in enumerate(groups) for t in g}
    check(by_tri[0] == by_tri[1] and by_tri[2] == by_tri[3] and by_tri[0] != by_tri[2], "a quad's two triangles are one island, the two quads are two")
    check(by_tri[4] not in (by_tri[0], by_tri[2]), "a triangle meeting a quad at one corner is its own island")
    masks = ma.island_masks(TRIS, groups, 16, 8)
    check(len(masks) == 4 and all(m.any() for m in masks), "one mask per island")
    in_a = masks[by_tri[0]]
    check(in_a[:4, :4].all() and in_a.sum() == 16, "island A's mask is its 16 texels")

    # ---- colours
    rgba = np.zeros((8, 16, 4), np.uint8)  # (alpha 0: outside every texture)
    rgba[:4, :4] = (200, 0, 0, 255)       # A: red
    rgba[:4, 8:12] = (200, 0, 0, 255)     # B: red too
    rgba[0:2, 8:10] = (0, 0, 200, 255)    # B: a blue corner
    rgba[6:8, 0:2] = (0, 200, 0, 255)     # the lone triangle: green
    rgba[4:, 8:] = (9, 9, 9, 255)         # opaque, but no triangle covers it
    rgba[0, 0, 3] = 1                     # a clear texel inside A
    cover = page_of(TRIS)
    numbers, colours = ma.colour_map(rgba, cover)
    check(colours[0] == (200, 0, 0), f"the most used colour is number 1 ({colours})")
    check(len(colours) == 3 and (9, 9, 9) not in colours, "colours of texels no triangle covers are not listed; the clear texel is none")
    check(numbers[0, 0] == 0 and numbers[1, 1] == 1, "a clear texel is 0, a red one 1")
    blue = colours.index((0, 0, 200)) + 1
    green = colours.index((0, 200, 0)) + 1
    check(int((numbers == 1).sum()) == 15 + 16 - 4, f"red: A's 15 opaque texels and B's 16, less B's blue corner ({int((numbers == 1).sum())})")

    # ---- a layer's mask
    ia, ib = by_tri[0] + 1, by_tri[2] + 1
    red_all = ma.layer_mask({"colours": [1]}, numbers, masks)
    check(int(red_all.sum()) == 27, "a layer of colour 1 alone is every red texel")
    red_a = ma.layer_mask({"colours": [1], "only_islands": [ia]}, numbers, masks)
    check(int(red_a.sum()) == 15 and not red_a[:, 8:].any(), "only_islands keeps the mask inside island A")
    red_not_a = ma.layer_mask({"colours": [1], "minus_islands": [ia]}, numbers, masks)
    check(int(red_not_a.sum()) == 12 and not red_not_a[:, :8].any(), "minus_islands cuts island A out")
    both = ma.layer_mask({"colours": [1, blue], "only_islands": [ib], "minus_islands": [ia]}, numbers, masks)
    check(int(both.sum()) == 16 and both[:, 8:12][:4].all(), "union of two colours, inside B, outside A: all of B")
    union = ma.layer_mask({"colours": [blue, green]}, numbers, masks)
    lone = int((cover & (rgba[..., 3] == 255) & np.all(rgba[..., :3] == (0, 200, 0), axis=2)).sum())
    check(int(union.sum()) == 4 + lone and lone >= 1, f"a union of two colours: the blue corner and the green texels the lone triangle covers ({int(union.sum())})")
    check(not ma.layer_mask({"colours": [99]}, numbers, masks).any() and ma.layer_mask({"colours": [1], "only_islands": [99]}, numbers, masks).sum() == 0,
          "numbers that name nothing are ignored: no colour 99 mask, an unknown island admits nothing")
    check(not ma.layer_mask({"colours": []}, numbers, masks).any() and not ma.layer_mask({}, numbers, masks).any(), "a layer with no colours is empty")
    check(ma.layer_mask({"colours": [1], "only_islands": None, "minus_islands": None}, numbers, masks).sum() == 27, "null islands (the plan schema's) mean no limit")

    # ---- ID colours and the plan schema
    ids = ma.id_colours(60)
    check(len(set(ids)) == 60 and all(not (r == g == b) for r, g, b in ids), "60 ID colours, all different, none grey")
    schema = json.loads((ROOT / "pc/tools/material_agent_schema.json").read_text())
    check(set(schema["required"]) == {"layers", "unclear", "notes"}, "the plan schema asks for layers, unclear and notes")
    item = schema["properties"]["layers"]["items"]
    check(set(item["required"]) == set(item["properties"]) and item["additionalProperties"] is False, "every layer field is required (nullable) as strict structured output needs")
    check(set(ma.parse_material("Hagane")) == {5, "Hagane"} and ma.parse_material("3") == (3, "Bronze"), "game material names and numbers (Bronze 3, Hagane 5)")

    # ---- hints: the shipped file, merging, matching, per material, the prompt, the lock, the order
    shipped = ma.load_hints([ma.HINTS])
    check(set(shipped) == {"OBJ/61.WEP"} and shipped["OBJ/61.WEP"]["name"] == "Hoplite Shield", "the shipped hints have the Hoplite Shield by its file id (names.json's id)")
    key, entry = ma.find_hint(shipped, "hoplite shield")
    check(key == "OBJ/61.WEP" and ma.find_hint(shipped, "obj/61.wep")[0] == key and ma.find_hint(shipped, "OBJ/62.WEP") == (None, None), "an entry is found by file id or name (any case); another weapon has none")
    presets = {p["id"] for p in ma.preset_list()}
    layers = entry["layers"]
    check([l["name"] for l in layers] == ["Shield body", "Inlay edges", "Gold inlay"], "the Hoplite entry: the body, the inlay's dim edges, the gold inlay (bottom first)")
    ok = all(l.get("preset") in presets and all(v.get("preset", "dark_iron") in presets for v in (l.get("by_material") or {}).values()) for l in layers)
    check(ok, "every preset the entry names is in paint-presets.json")
    inlay = [l for l in layers if l["name"] == "Gold inlay"][0]
    check(inlay["preset"] == "gold" and not inlay["values"].get("emissive") and inlay["values"]["metal"] <= 0.4 and inlay["select"][0]["by"] == "colour"
          and inlay["select_material"] == "Iron", "the inlay is gold, no glow, a little metal, masked by colour in the Iron palette")
    check(all(not (l.get("values") or {}).get("emissive") for l in layers), "nothing on the Hoplite glows")
    iron = ma.resolve_hints(entry, 4)
    check(len(iron["layers"]) == 3 and [l["preset"] for l in iron["layers"]] == ["dark_iron", "gold", "gold"] and iron["layers"][0]["values"]["metal"] == 0.3,
          "in Iron: three layers, the body dark iron at metal 0.3, gold on the veins")
    bronze = ma.resolve_hints(entry, 3)
    check([l["preset"] for l in bronze["layers"]] == ["bronze_brass", "gold", "gold"], "in Bronze: a bronze body, the same gold veins")
    check(ma.hint_setting(ma.hints_paths(), "max_metal") == 0.4, "the shipped max_metal is 0.4")
    pr = {"worn_steel": {"metal": 1.0}, "leather": {"metal": 0.0}}
    check(ma.cap_metal({"preset": "worn_steel"}, pr, 0.4) == ({"metal": 0.4}, True), "a fully metallic preset is lowered to the cap")
    check(ma.cap_metal({"preset": "worn_steel", "values": {"metal": 0.2, "roughness": 0.5}}, pr, 0.4) == ({"metal": 0.2, "roughness": 0.5}, False), "a value under the cap is kept")
    check(ma.cap_metal({"preset": "leather"}, pr, 0.4) == ({}, False), "a non-metal preset is left alone")
    check(ma.cap_metal({"preset": "worn_steel"}, pr, None) == ({}, False), "no cap: nothing changes")
    check(ma.resolve_hints(entry, 5)["layers"] == [] and ma.resolve_hints(entry, 1)["layers"] == [] and ma.resolve_hints(None, 4) is None, "no hint layers in Hagane or Wood (Codex's alone); no entry, none")
    check("by_material" not in iron["layers"][0] and "materials" not in iron["layers"][0], "a resolved layer has no per-material tables left")

    tmp = pathlib.Path(tempfile.mkdtemp(prefix="agent_hints_"))
    user = tmp / "user.json"
    user.write_text(json.dumps({"format": 1, "weapons": [
        {"id": "OBJ/61.WEP", "notes": "mine", "lock": ["rune"], "layers": [
            {"name": "Gold inlay", "preset": "gold", "values": {"emissive": 0.5}, "select": [{"by": "all"}]},
            {"name": "Inlay edges", "disabled": True},
            {"name": "Rim", "preset": "silver", "select": [{"by": "rect", "rect": [0, 0, 4, 4]}]}]},
        {"id": "OBJ/10.WEP", "name": "Test blade", "notes": "A", "lock": ["glow"], "layers": []},
    ]}))
    merged = ma.load_hints([ma.HINTS, user])
    h = merged["OBJ/61.WEP"]
    check(h["notes"] == "mine" and h["name"] == "Hoplite Shield" and h["lock"] == ["rune"], "a user entry replaces the notes, keeps the shipped name, joins the lock")
    check([l["name"] for l in h["layers"]] == ["Shield body", "Gold inlay", "Rim"], "layers merge by name: replaced in place, disabled dropped, a new one added after")
    check(h["layers"][1]["preset"] == "gold" and h["layers"][1]["select"] == [{"by": "all"}], "a replaced layer is the user's whole layer")
    check("OBJ/10.WEP" in merged and shipped["OBJ/61.WEP"]["notes"] != "mine", "a user entry for another weapon is added; the shipped data is not changed by a merge")
    user2 = tmp / "user2.json"
    user2.write_text(json.dumps({"format": 1, "weapons": [{"id": "OBJ/10.WEP", "lock": ["rune"], "disabled": True}]}))
    check("OBJ/10.WEP" not in ma.load_hints([user, user2]) and "OBJ/10.WEP" in ma.load_hints([user]), "an entry with disabled true is dropped")
    check(ma.load_hints([tmp / "none.json"]) == {}, "a missing file is no hints")
    only = ma.hints_paths(str(user))
    check(only == [user] and ma.hints_paths()[0] == ma.HINTS and len(ma.hints_paths()) == 2, "--hints names the only file; otherwise the shipped file and the user's")
    os.environ["ROOD_AGENT_HINTS_USER"] = str(user)
    check(ma.hints_paths()[1] == user, "$ROOD_AGENT_HINTS_USER moves the user's file")
    del os.environ["ROOD_AGENT_HINTS_USER"]

    check(ma.selection_list([{"by": "colour", "colours": [[1, 2, 3], [4, 5, 6]], "colour_tolerance": 2}, {"by": "all"}]) ==
          [{"by": "colour", "colour_tolerance": 2, "colour": [1, 2, 3]}, {"by": "colour", "colour_tolerance": 2, "colour": [4, 5, 6]}, {"by": "all"}],
          "`colours` expands to one colour selection each, the other members carried")
    rgba2 = np.zeros((4, 4, 4), np.uint8)
    rgba2[1, 2] = (9, 8, 7, 255)
    rgba2[3, 3] = (9, 8, 7, 255)
    cov2 = np.zeros((4, 4), bool)
    cov2[1, 2] = cov2[3, 3] = True
    check(ma.seed_texel(rgba2, cov2, [9, 8, 7]) == (2, 1) and ma.seed_texel(rgba2, cov2, [1, 1, 1]) is None, "a colour's seed texel: the first model texel of it in reading order, none if absent")

    resolved = ma.resolve_hints(entry, 4)
    prompt = ma.hints_prompt(resolved, {"Gold inlay": {"texels": 313, "colours": [6, 7], "share": "6: 89/89"}})
    check(entry["notes"][:40] in prompt and "Gold inlay: preset gold" in prompt and "[6, 7]" in prompt and "313" in prompt and "do not make layers for the same parts" in prompt,
          "the prompt text has the notes and the decided layers with their colour numbers")
    check(ma.hints_prompt(None) == "" and ma.hints_prompt({"notes": "", "layers": [], "lock": []}) == "", "nothing to say: an empty prompt section")
    check("Do not override or re-describe: rune; glow." in ma.hints_prompt({"notes": "", "layers": [], "lock": ["rune", "glow"]}), "the lock is told to Codex")
    template = (ROOT / "pc/tools/material_agent_prompt.md").read_text()
    full = template.format(weapon="W", group="shield", material="Iron", images="1. x", facts="{}", hints=prompt)
    check("Hints from the people" in full and full.index("Hints from the people") < full.index("Answer with the JSON") < full.index("Facts:"), "the prompt file has the hints before the answer instruction and the facts")
    check("Hints from" not in template.format(weapon="W", group="g", material="M", images="", facts="", hints=""), "no hints, no hint section")

    kept, dropped = ma.drop_locked([{"name": "Lava glow"}, {"name": "Steel rim"}, {"name": "Rune lines"}], ["rune", "glow", " "])
    check([l["name"] for l in kept] == ["Steel rim"] and dropped == ["Lava glow", "Rune lines"], "a Codex layer named for a locked part is dropped (case-insensitive); a blank lock word means nothing")
    check(ma.drop_locked([{"name": "x"}], [])[0] == [{"name": "x"}], "no lock, nothing dropped")
    order = ma.stack_order([{"name": "a"}, {"name": "b"}], [{"name": "h1"}, {"name": "h2"}])
    check([(src, l["name"]) for src, l in order] == [("codex", "a"), ("codex", "b"), ("hint", "h1"), ("hint", "h2")], "the hint layers come after Codex's (on top), in their own order")
    info = ma.mask_info([{"name": "g"}], [numbers == 1], numbers, [int((numbers == n).sum()) for n in range(1, len(colours) + 1)])
    check(info["g"]["colours"] == [1] and info["g"]["texels"] == 27, "a hint mask's colour numbers: the colours mostly inside it")
    # the shipped form (apply --flat): metal and roughness one flat value each, no range, so no map carries the texture's brightness
    class Recorder:
        def __init__(self):
            self.calls = []

        def layers(self, op, **kw):
            self.calls.append((op, kw))

    presets = {p["id"]: p for p in ma.preset_list()}
    rec = Recorder()
    ma.apply_values(rec, 0, "worn_steel", {"metal": 0.4}, presets, [], "blade", flat=True)
    sets = {kw["attr"]: kw for op, kw in rec.calls if op == "set" and "attr" in kw}
    check(sets["roughness"]["flat"] == presets["worn_steel"]["roughness"] and sets["roughness"]["range"] is None and sets["metal"]["flat"] == 0.4 and sets["metal"]["range"] is None,
          "flat: the preset's roughness and the plan's metal, each with its range taken away")
    check(("set", {"layer": 0, "vary": 0, "noise": 0}) in rec.calls, "flat: no variation by the texture")
    rec = Recorder()
    ma.apply_values(rec, 0, "worn_steel", {}, presets, [], "blade", flat=False)
    check(not any(kw.get("range", 0) is None for op, kw in rec.calls), "not flat: a preset alone keeps its ranges")
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
