#!/usr/bin/env python3
"""The hint layers of pc/tools/material_agent.py against rood-studio (pc/docs/Material_Agent.md, Hints): the studio's own selections make the masks.

    python3 pc/tests/material_agent_hints_smoke.py

rood-studio headless on temporary trees (never the real pc/user) summons the Hoplite Shield (OBJ/61.WEP) and checks, with the shipped hints:
  - the Hoplite entry's three masks (Shield body, Inlay edges, Gold inlay) are disjoint and together are every texel of the model (1430), with the veins' counts;
  - the gold inlay's texels are the Iron palette's bright vein colours and nothing else, the body holds no vein colour (the mask hits the inlaid veins, not the metal);
  - the masks are the same texels when the layers are read from the Bronze palette (the colours are read in Iron, the result painted in any palette);
  - each selection method of the studio: Colour with a tolerance and Contiguous, Island, Polygon, Region and Rect, `all`, and `subtract` by a layer's name, with
    the studio's own counts (Island is the UV island's texels);
  - the studio ends on the palette asked for with its stack empty.
Skips without the disc image or a rood-studio build ($ROOD_STUDIO_BINARY, else pc/build/boot64/rood-studio)."""
import json
import os
import pathlib
import sys
import tempfile

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
os.environ.setdefault("ROOD_ARCH", "64")
import material_agent as ma  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    disc = os.environ.get("ROOD_DISC")
    if not ((disc and pathlib.Path(disc).exists()) or (ROOT / "disks/SLUS-01040.bin").exists()):
        print("SKIP: no disc image")
        return 0
    import rood_rpc
    binary = pathlib.Path(os.environ.get("ROOD_STUDIO_BINARY") or rood_rpc.BUILD / "rood-studio")
    if not binary.exists():
        print("SKIP: no rood-studio build", binary)
        return 0
    entry = ma.load_hints([ma.HINTS])["OBJ/61.WEP"]
    work = pathlib.Path(tempfile.mkdtemp(prefix="agent_hints_smoke_"))
    with ma.Studio(work, binary=binary) as s:
        item = s.find_weapon(97)
        check(item["file"] == "OBJ/61.WEP" and item["name"] == "Hoplite Shield", "weapon 97 is the Hoplite Shield, file OBJ/61.WEP (the hints' id)")
        results = {}
        for number in (4, 3):
            resolved = ma.resolve_hints(entry, number)
            s.summon(item, number)
            rgba = s.plane(0)
            tris, _ = s.uv(0)
            cover = ma.covered(tris, rgba.shape[1], rgba.shape[0])
            model = cover & (rgba[..., 3] == 255)
            warnings = []
            masks = ma.hint_masks(s, item, number, resolved["layers"], warnings)
            results[number] = (masks, rgba, model)
            check(not warnings and len(masks) == 3, f"material {number}: three hint masks, no warnings ({warnings})")
            body, ember, glow = masks
            check(not (body & ember).any() and not (body & glow).any() and not (ember & glow).any(), f"material {number}: the three masks are disjoint")
            check(int((body | ember | glow).sum()) == int(model.sum()) == 1430, f"material {number}: together they are the model's 1430 texels ({int((body | ember | glow).sum())})")
            check((int(body.sum()), int(ember.sum()), int(glow.sum())) == (875, 242, 313), f"material {number}: body 875, inlay edges 242, inlay 313 texels ({int(body.sum())}, {int(ember.sum())}, {int(glow.sum())})")
            check(not [l for l in s.layers("get")["layers"]["layers"]], f"material {number}: the stack is empty again")
            check(s.call()["item"]["id"] == 97, "the studio still shows the shield")
        # the gold inlay is where the Iron palette's bright vein colours are, and only there
        masks, rgba, model = results[4]
        body, ember, glow = masks
        want = {tuple(c) for c in entry["layers"][2]["select"][0]["colours"]}
        in_glow = {tuple(int(v) for v in c) for c in rgba[glow][:, :3]}
        check(in_glow == want, f"Iron: the inlay mask holds exactly the eight bright vein colours ({sorted(in_glow)})")
        vein_colours = want | {tuple(c) for c in entry["layers"][1]["select"][0]["colours"]}
        check(not ({tuple(int(v) for v in c) for c in rgba[body][:, :3]} & vein_colours), "Iron: the body mask holds no vein colour (it is the metal)")
        warm = (rgba[..., 0].astype(int) > rgba[..., 2].astype(int) + 60) & model
        check(int((glow & warm).sum()) == int(glow.sum()) and int((body & warm).sum()) == 0, "Iron: every inlay texel is orange or red, no body texel is")
        check(all((a == b).all() for a, b in zip(results[3][0], results[4][0])), "Bronze: the same three masks (the colours are read in Iron, the result painted in any palette)")
        check(not (rgba[glow][:, 3] != 255).any(), "no clear texel in the inlay")

        # ---- every selection method, with the studio's own counts
        s.summon(item, 4)
        at = list(ma.seed_texel(rgba, model, [131, 32, 0]))
        colour = [int(v) for v in rgba[at[1], at[0], :3]]
        n_colour = int((model & np.all(rgba[..., :3] == colour, axis=2)).sum())

        def count(sel, subtract=None, extra=None):
            layer = {"name": "t", "select": [sel], "subtract": subtract or []}
            layers = [layer] + (extra or [])
            m = ma.hint_masks(s, item, 4, layers, [])
            return int(m[0].sum()), m

        check(count({"by": "colour", "colour": colour})[0] == n_colour > 0, f"colour {colour}: every texel of that colour ({n_colour})")
        check(count({"by": "colour", "at": at})[0] == n_colour, "colour by a texel (at) is the same")
        wide = count({"by": "colour", "colour": colour, "colour_tolerance": 40})[0]
        check(wide > n_colour, f"a colour tolerance takes more ({wide} > {n_colour})")
        contiguous = count({"by": "colour", "colour": colour, "contiguous": True})[0]
        check(0 < contiguous <= n_colour, f"Contiguous takes the joined texels only ({contiguous} <= {n_colour})")
        groups = ma.islands(tris)
        imasks = ma.island_masks(tris, groups, rgba.shape[1], rgba.shape[0])
        isl = [i for i, m in enumerate(imasks) if m[at[1], at[0]]][0]
        got = count({"by": "island", "at": at})[0]
        want_isl = int((imasks[isl] & model).sum())
        check(abs(got - want_isl) <= 0.05 * want_isl and got > 0.5 * int(model.sum()),
              f"island: the UV island's texels, by the studio's rasteriser (within 5% of the tool's own island: {got} against {want_isl})")
        check(0 < count({"by": "polygon", "at": at})[0] <= got, "polygon: a polygon's texels, within its island")
        check(0 < count({"by": "region", "at": at, "tolerance": 0})[0], "region: a connected run of equal mask values")
        check(count({"by": "rect", "rect": [0, 0, 8, 8]})[0] <= 64, "rect: at most the rectangle's texels")
        check(count({"by": "all"})[0] == int(model.sum()), "all: the whole model")
        a = count({"by": "all"}, subtract=[{"by": "colour", "colour": colour}])[0]
        check(a == int(model.sum()) - n_colour, f"subtract: the whole model without the colour ({a})")
        _, named = count({"by": "all"}, subtract=["other"], extra=[{"name": "other", "select": [{"by": "colour", "colour": colour}]}])
        check(int(named[0].sum()) == int(model.sum()) - n_colour and int(named[1].sum()) == n_colour, "subtract by a layer's name takes that layer's selection off")
        w = []
        ma.hint_masks(s, item, 4, [{"name": "t", "select": [{"by": "colour", "colour": [1, 2, 3]}]}], w)
        check(len(w) == 1 and "no texel of colour" in w[0], "a colour that is not on the model: a warning, an empty mask")
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
