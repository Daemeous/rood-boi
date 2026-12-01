#!/usr/bin/env python3
"""The mask maths of pc/tools/material_agent.py (the AI-assisted material layers trial), offline: no studio, no disc, no Codex.

    python3 pc/tests/material_agent_test.py

A synthetic 16x8 page checks: the texels a triangle covers (the half-covered border texels count), islands from the triangles' shared edges (largest
first, a shared corner alone does not join), the colour numbering (most used first, only opaque covered texels), a layer's mask as the union of its
colours inside only_islands and outside minus_islands, a plan's schema and the ID colours (distinct)."""
import json
import pathlib
import sys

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
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
