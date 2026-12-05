#!/usr/bin/env python3
"""The material layer stack in rood-studio (pc/docs/plans/2026-11-29-material-layers-plan.md, Task 3): RPC `studio {action: layers}`, the live preview
through the materials' in-memory maps, and the autosave.

    python3 pc/tests/studio_layers_smoke.py [--out DIR]

rood-studio (a temp user tree: ROOD_PAINT_STACKS, ROOD_MATERIALS, ROOD_LIGHTS; the real pc/user is never read or written) summons Ashley (character 0), then:
  - `open` makes a stack whose pages are the model's (labels m<key>_p<page>_c<clut>), writes stack.json, and is idempotent;
  - `add` twice gives two different ID colours from studio.json's layers.id_palette;
  - `fill` of a layer's whole mask and `preset worn_steel`: the maps the renderer reads for the model's textures (the object's variant) are metal 255 and
    roughness 107 (0.42 of 255) everywhere on the texture; hiding the layer or deleting it gives the game's maps back (nothing pushed stays);
  - `paint` of single texels changes only those texels of the live map; stack.json is rewritten after every edit (layers counted there);
  - undo / redo (Task 5): seven edits (two adds, fill, preset, ten painted texels, move, delete) undone are byte-for-byte the empty stack (stack.json and every live map), redone the end state;
    an edit after an undo drops the redo tail and still autosaves and pushes the live maps; `layers.undo_limit` 3 (a studio.json overlay) keeps three edits;
  - autoload (layers.autoload): a stack saved in one launch is open with its layers after a fresh launch and summon with no `open` call; a model with no stack
    leaves none open and makes no folder; switching between models with stacks swaps them; an unreadable stack.json stays byte-identical and is reported
    (`list` has load_error); layers.autoload false (set live) keeps the old behaviour;
  - a stack of a model that does not exist is listed unplaced and its folder is byte-for-byte what it was at the end (nothing dropped or overwritten).
Skips without the disc image."""
import argparse
import base64
import hashlib
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from material_stack_io_test import UNPLACED_KEY, disc_present, hashes, write_stack  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402


def islands(tris):
    """The UV islands of triangles [(u0, v0, u1, v1, u2, v2)]: triangles joined by a shared edge (two equal corners), as lists of triangle indices."""
    root = list(range(len(tris)))

    def find(i):
        while root[i] != i:
            root[i] = root[root[i]]
            i = root[i]
        return i

    edges = {}
    for i, t in enumerate(tris):
        c = [(t[0], t[1]), (t[2], t[3]), (t[4], t[5])]
        for k in range(3):
            a, b = c[k], c[(k + 1) % 3]
            if a == b:
                continue
            key = (min(a, b), max(a, b))
            if key in edges:
                root[find(i)] = find(edges[key])
            else:
                edges[key] = i
    groups = {}
    for i in range(len(tris)):
        groups.setdefault(find(i), []).append(i)
    return list(groups.values())


def raster(tris):
    """The texels whose centre is inside or on the edge of one of the triangles."""
    out = set()
    for t in tris:
        (ax, ay), (bx, by), (cx, cy) = (t[0], t[1]), (t[2], t[3]), (t[4], t[5])
        area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
        if area == 0:
            continue
        for y in range(min(ay, by, cy), max(ay, by, cy) + 1):
            for x in range(min(ax, bx, cx), max(ax, bx, cx) + 1):
                px, py = x + 0.5, y + 0.5
                e = [((bx - ax) * (py - ay) - (by - ay) * (px - ax)), ((cx - bx) * (py - by) - (cy - by) * (px - bx)), ((ax - cx) * (py - cy) - (ay - cy) * (px - cx))]
                if area < 0:
                    e = [-v for v in e]
                if min(e) >= 0 and 0 <= x < 256 and 0 <= y < 256:
                    out.add((x, y))
    return out


def plane(reply):
    p = reply["plane"]
    return p["w"], p["h"], base64.b64decode(p["data"])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(os.environ["ROOD_OUT"]) if os.environ.get("ROOD_OUT") else pathlib.Path(tempfile.mkdtemp(prefix="studio_layers_")))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks, materials = work / "stacks", work / "materials"
    stacks.mkdir(parents=True), materials.mkdir(), (work / "lights").mkdir()
    unplaced = write_stack(stacks)
    unplaced_before = hashes(unplaced)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(stacks), "ROOD_SHIPPED_STACKS": str(stacks.parent / "no-shipped-stacks"),
           "ROOD_MATERIALS": str(materials), "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json"),
           "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=args.out / "app.log", extra_env=env)
    try:
        g.wait_presents(10)
        g.call("studio", action="animation", play=False)
        g.call("studio", action="summon", kind="character", id=0)
        reply = None
        for _ in range(100):
            st = g.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                try:
                    reply = g.call("studio", action="layers", op="open")
                    break
                except Exception as e:  # (the first picture has not landed yet)
                    last = str(e)
            time.sleep(0.2)
        if not check(reply is not None, f"open: the summoned model's stack opens ({last if reply is None else ''})"):
            return 1
        key = reply["layers"]["model_key"]
        folder = stacks / key

        def call(op, **kw):
            return g.call("studio", action="layers", op=op, **kw)

        def saved_layers():
            return len(json.loads((folder / "stack.json").read_text())["layers"])

        s = reply["layers"]
        open_json = (folder / "stack.json").read_bytes()
        check(len(key) == 10 and s["pages"] and all(p["label"].startswith(f"m{key}_p") for p in s["pages"]),
              f"open: {len(s['pages'])} page(s) labelled m{key}_p<page>_c<clut>")
        check(all(p["slices"] and len(p["slices"][0]["box"]) == 4 and p["slices"][0]["key"] for p in s["pages"]), "open: each page lists its textures (key and box), the colour reference of an external painter's file")
        check((folder / "stack.json").exists() and saved_layers() == 0, "open: stack.json is written, no layers")
        check(call("open")["layers"]["pages"] == s["pages"], "open again: the same stack")
        listed = {x["model_key"]: x for x in call("list")["stacks"]}
        check(listed.get(key, {}).get("placed") is True and listed.get(UNPLACED_KEY, {}).get("placed") is False,
              "list: the model's stack is placed, the stack of a model that does not exist is unplaced")

        palette = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["layers"]["id_palette"]
        call("add", name="steel")
        s = call("add")["layers"]
        colours = [layer["id_colour"] for layer in s["layers"]]
        check(len(set(colours)) == 2 and all(c in palette for c in colours), f"add twice: two different ID colours from the palette {colours}")
        check(saved_layers() == 2 and s["layers"][0]["name"] == "steel", "add: stack.json has both layers after the edit (autosave)")

        def live(attr, page=0, slice=0):
            try:
                return plane(call("get_plane", target="live", attr=attr, page=page, slice=slice))
            except Exception:
                return None

        before = {a: live(a) for a in ("metal", "roughness")}
        call("fill", layer=0, target="mask", page=0)
        call("preset", layer=0, id="worn_steel")
        call("set", layer=0, vary=0, noise=0)  # (flat maps: these checks are about the live push, not the variation, which studio_layers_vary covers)
        metal, rough = live("metal"), live("roughness")
        check(metal is not None and set(metal[2]) == {255}, "worn steel over the whole mask: the live metal map is 255 everywhere")
        check(rough is not None and set(rough[2]) == {107}, "worn steel: the live roughness map is 107 (0.42 of 255) everywhere")
        check(call("get")["layers"]["layers"][0]["attrs"]["metal"]["set"] is True, "preset: the layer's metal is set")
        call("set", layer=0, visible=False)
        check(live("metal") == before["metal"] and live("roughness") == before["roughness"], "the layer hidden: the game's maps are back")
        call("set", layer=0, visible=True)
        check(live("metal") == metal, "the layer shown again: the steel is back")

        # painted texels: layer 1 sets roughness 0.2 flat with two texels painted 230, over a small mask
        call("set", layer=1, attr="roughness", flat=0.2)
        call("fill", layer=1, target="mask", page=0, rect=[0, 0, 256, 256])
        base = live("roughness")
        call("paint", layer=1, target="roughness", page=0, texels=[[5, 5, 230]])
        painted = live("roughness")
        check(base is not None and painted is not None and sum(1 for a, b in zip(base[2], painted[2]) if a != b) <= 1, "paint: the live map changes at most that texel")
        full = plane(call("get_plane", layer=1, target="roughness", page=0, rect=[0, 0, 128, 128]))
        check(full[2][5 * 128 + 5] == 230 and sum(1 for v in full[2] if v) == 1, "paint: one texel of the layer's roughness map is painted")
        check(saved_layers() == 2, "paint: stack.json still has both layers after the edit")

        # the external editors' strokes (Task 10): `set` makes a mask texel exactly the value (down as well as up), `touched` reads where an attribute was painted
        def mask_at(x, y):
            return plane(call("get_plane", layer=1, target="mask", page=0, rect=[x, y, 1, 1]))[2][0]
        call("paint", layer=1, target="mask", page=0, texels=[[1, 1, 50]])
        check(mask_at(1, 1) == 255, "paint of a mask texel without set only raises it (max): 50 over 255 stays 255")
        call("paint", layer=1, target="mask", page=0, texels=[[1, 1, 50], [2, 2, 40]], set=True)
        check(mask_at(1, 1) == 50 and mask_at(2, 2) == 40 and mask_at(3, 3) == 255, "paint with set: the mask texel is exactly the value (lowered), the others stay")
        call("paint", layer=1, target="mask", page=0, texels=[[1, 1, 30], [2, 2, 90]], set=True)
        check(mask_at(1, 1) == 30 and mask_at(2, 2) == 90, "...and raised or lowered again")
        touched = plane(call("get_plane", layer=1, target="roughness", page=0, touched=True, rect=[0, 0, 128, 128]))[2]
        check(touched[5 * 128 + 5] == 255 and sum(1 for v in touched if v) == 1, "get_plane touched: 255 where the layer painted the attribute")
        call("paint", layer=1, target="roughness", page=0, texels=[[5, 5, 0]], erase=True)
        touched = plane(call("get_plane", layer=1, target="roughness", page=0, touched=True, rect=[0, 0, 128, 128]))[2]
        check(not any(touched), "paint with erase on an attribute: the texel is untouched again")
        for _ in range(4):  # (the four edits above: the strokes leave the stack as it was)
            call("undo")

        # the glow colour (Task 8): a layer's emissive colour is pushed as the emissive_rgb map the renderer reads
        call("set", layer=1, attr="emissive", flat=1.0, emissive_rgb=[1, 0, 0])
        colours = live("emissive_rgb")
        reds = colours is not None and any(colours[2][i:i + 3] == b"\xff\x00\x00" for i in range(0, len(colours[2]), 3))
        check(reds, "emissive colour: the layer's red glow is the live emissive_rgb map (3 bytes per texel)")
        call("delete", layer=1)
        check(live("emissive_rgb") is None, "emissive colour: deleting the layer takes the live emissive_rgb map away")
        check(saved_layers() == 1, "delete: stack.json has one layer")
        call("delete", layer=0)
        check(saved_layers() == 0, "delete: no layers left")
        check(live("metal") == before["metal"] and live("roughness") == before["roughness"], "every layer deleted: the live maps are the game's again")

        # ---- the brushes (plan Task 6): Fill island, round dabs, a stroke as one undo entry, the Texture view
        def mask_set(layer, page=0):
            """The texels of the layer's mask (page 0) that are not 0, with their values: {(x, y): v}."""
            out = {}
            for ry in (0, 128):
                for rx in (0, 128):
                    w, h, d = plane(call("get_plane", layer=layer, target="mask", page=page, rect=[rx, ry, 128, 128]))
                    for i, v in enumerate(d):
                        if v:
                            out[(rx + i % w, ry + i // w)] = v
            return out

        tris = [tuple(int(v) for v in t) for t in [call("uv_tris", page=0)["tris"][i:i + 6] for i in range(0, len(call("uv_tris", page=0)["tris"]), 6)]]
        groups = islands(tris)
        check(len(tris) > 20 and len(groups) > 2, f"uv_tris: {len(tris)} triangles in {len(groups)} islands on page 0")
        # a small island that is not the biggest (a strap or a buckle): its rasterised texels are the expected mask
        wanted = None
        for grp in sorted(groups, key=len):
            texels = raster([tris[i] for i in grp])
            others = raster([tris[i] for g2 in groups if g2 is not grp for i in g2])
            own = texels - others  # (texels only this island covers: a seed there is unambiguous)
            if len(texels) >= 12 and own:
                wanted = (texels, sorted(own)[len(own) // 2])
                break
        if check(wanted is not None, "an island with texels of its own to fill"):
            texels, seed = wanted
            call("add", name="brush test")
            top = len(call("get")["layers"]["layers"]) - 1
            call("fill", layer=top, target="mask", page=0, island=list(seed))
            got = mask_set(top)
            check(set(got) == texels and set(got.values()) == {255},
                  f"fill island at {seed}: the mask is exactly the island's {len(texels)} rasterised texels (extra {len(set(got) - texels)}, missing {len(texels - set(got))})")
            call("undo")
            check(mask_set(top) == {}, "fill island: undone, the mask is empty again")
            call("fill", layer=top, target="mask", page=0, island=list(seed), erase=True)
            check(mask_set(top) == {}, "fill island with erase on an empty mask changes nothing")

            def paint_dabs(dabs, **kw):
                call("fill", layer=top, target="mask", page=0, value=255, rect=[0, 0, 256, 256], erase=True)  # (a clean mask)
                return call("paint", layer=top, target="mask", page=0, dabs=dabs, **kw)

            paint_dabs([[40.3, 50.7]], size=1, hardness=1, flow=1)
            check(mask_set(top) == {(40, 50): 255}, "dab size 1, hardness 1, flow 1: one texel at 255")
            paint_dabs([[100.5, 100.5]], size=5, hardness=1, flow=1)
            got = mask_set(top)
            check(got.get((100, 100)) == 255 and set(got.values()) == {255} and 15 <= len(got) <= 25, f"dab size 5 hard: a round disc of {len(got)} texels at 255")
            check(all(abs(x - 100.5) ** 2 + abs(y - 100.5) ** 2 <= 2.6 ** 2 for x, y in [(k[0] + 0.5, k[1] + 0.5) for k in got]) and (98, 100) in got, "dab size 5: nothing outside the radius")
            paint_dabs([[100.5, 100.5]], size=9, hardness=0, flow=1)
            got = mask_set(top)
            check(got[(100, 100)] == 255 and 0 < got[(103, 100)] < got[(101, 100)], "dab hardness 0: the coverage falls off from the centre")
            paint_dabs([[100.5, 100.5]], size=3, hardness=1, flow=0.5)
            got = mask_set(top)
            check(got[(100, 100)] in (127, 128), f"dab flow 0.5: half strength ({got[(100, 100)]})")
            # a stroke (begin, continue, continue, end) is one undo entry and is saved at the end
            call("fill", layer=top, target="mask", page=0, value=255, rect=[0, 0, 256, 256], erase=True)
            depth = call("get")["layers"]["undo_depth"]
            call("paint", layer=top, target="mask", page=0, dabs=[[20.5, 20.5]], size=1, stroke="begin")
            call("paint", layer=top, target="mask", page=0, dabs=[[21.5, 20.5], [22.5, 20.5]], size=1, stroke="continue")
            call("paint", layer=top, target="mask", page=0, dabs=[[22.5, 30.5]], size=1, stroke="continue")
            call("paint", stroke="end")
            check(mask_set(top) == {(20, 20): 255, (21, 20): 255, (22, 20): 255, (22, 30): 255}, "a stroke of three calls paints all its texels")
            check(call("get")["layers"]["undo_depth"] == depth + 1, "a stroke is one undo entry")
            call("undo")
            check(mask_set(top) == {}, "undo of the stroke takes every dab of it away")
            call("redo")
            check(len(mask_set(top)) == 4, "redo of the stroke puts them all back")
            # an attribute painted by the brush: a painted texel of roughness takes the brush's value
            call("set", layer=top, attr="roughness", flat=0.2, set=True)
            call("paint", layer=top, target="roughness", page=0, dabs=[[60.5, 60.5]], size=1, value=230)
            r = plane(call("get_plane", layer=top, target="roughness", page=0, rect=[56, 56, 8, 8]))
            check(r[2][4 * 8 + 4] == 230 and sum(1 for v in r[2] if v) == 1, "the brush paints an attribute: one texel at the brush's value")
            call("delete", layer=top)


        # ---- shapes and bucket fills: Rectangle, Line, Fill by Region / Island / Polygon (on Ashley's page 0)
        uv = call("uv_tris", page=0)
        polys = uv["polygons"]
        covered_texels = raster(tris)
        call("add", name="shape test")
        sl = len(call("get")["layers"]["layers"]) - 1

        def undo_depth():
            return call("get")["layers"]["undo_depth"]

        def one_step(what, make, expect):
            d0 = undo_depth()
            make()
            got = mask_set(sl)
            check(undo_depth() == d0 + 1, f"{what}: one undo step")
            ok = check(got == expect, f"{what}: exactly the expected {len(expect)} texels (extra {len(set(got) - set(expect))}, missing {len(set(expect) - set(got))})")
            call("undo")
            check(mask_set(sl) == {}, f"{what}: undone, the mask is empty")
            return ok

        def box_in_islands(w, h):
            for y in range(0, 256 - h):
                for x in range(0, 256 - w):
                    if all((xx, yy) in covered_texels for yy in range(y, y + h) for xx in range(x, x + w)):
                        return x, y
            return None

        spot = box_in_islands(12, 10)
        if check(spot is not None, "a 12 x 10 box that lies inside the islands"):
            bx, by = spot
            box = {(x, y) for y in range(by, by + 10) for x in range(bx, bx + 12)}
            one_step("rectangle, filled", lambda: call("paint", layer=sl, target="mask", page=0, rect=[bx + 11, by + 9, bx, by], value=255),
                     {t: 255 for t in box})
            ring = {(x, y) for (x, y) in box if x in (bx, bx + 11) or y in (by, by + 9)}
            one_step("rectangle, outline of width 1", lambda: call("paint", layer=sl, target="mask", page=0, rect=[bx, by, bx + 11, by + 9], outline=True, width=1),
                     {t: 255 for t in ring})
            ring2 = {(x, y) for (x, y) in box if not (bx + 2 <= x <= bx + 9 and by + 2 <= y <= by + 7)}
            one_step("rectangle, outline of width 2", lambda: call("paint", layer=sl, target="mask", page=0, rect=[bx, by, bx + 11, by + 9], outline=True, width=2),
                     {t: 255 for t in ring2})
            # an erased rectangle takes paint away
            call("fill", layer=sl, target="mask", page=0, rect=[bx - 1, by - 1, 14, 12])
            d0 = undo_depth()
            call("paint", layer=sl, target="mask", page=0, rect=[bx, by, bx + 3, by + 3], erase=True)
            check(undo_depth() == d0 + 1 and (bx + 1, by + 1) not in mask_set(sl) and (bx + 5, by + 5) in mask_set(sl), "rectangle with erase: takes the box's paint away, one undo step")
            call("undo"), call("undo")
            # Region fill inside a drawn outline fills the box, not the island
            call("paint", layer=sl, target="mask", page=0, rect=[bx, by, bx + 11, by + 9], outline=True, width=1)
            d0 = undo_depth()
            call("fill", layer=sl, target="mask", page=0, by="region", at=[bx + 5, by + 4])
            got = mask_set(sl)
            check(set(got) == box and undo_depth() == d0 + 1, f"region fill inside an outline box: the box's {len(box)} texels only ({len(got)})")
            isl = call("fill", layer=sl, target="mask", page=0, by="island", at=[bx + 5, by + 4])
            check(len(mask_set(sl)) > len(box), f"island fill at the same texel: the whole island ({len(mask_set(sl))} texels, more than the box)")
            call("undo"), call("undo"), call("undo")
            check(mask_set(sl) == {}, "region, island and the outline undone one step each")
            # region without a boundary: the connected texels of one value, stopping at the edge of the islands (never into texels no triangle covers)
            call("fill", layer=sl, target="mask", page=0, by="region", at=[bx + 5, by + 4])
            got = mask_set(sl)
            check(box <= set(got) and set(got) <= covered_texels, f"region fill on an empty mask: stays on the islands' texels ({len(got)} texels, none outside)")
            call("undo")
            # a tolerance lets a different value join
            call("fill", layer=sl, target="mask", page=0, value=100, rect=[bx, by, 12, 10])
            call("fill", layer=sl, target="mask", page=0, value=140, rect=[bx + 4, by + 3, 3, 3])
            call("fill", layer=sl, target="mask", page=0, by="region", at=[bx + 1, by + 1], value=255)
            check(sum(1 for v in mask_set(sl).values() if v == 255) == 12 * 10 - 9, "region fill with tolerance 0: the 100s only, not the 140s inside them")
            call("undo")
            call("fill", layer=sl, target="mask", page=0, by="region", at=[bx + 1, by + 1], value=255, tolerance=60)
            check(sum(1 for v in mask_set(sl).values() if v == 255) >= 12 * 10, "region fill with tolerance 60 takes in the texels of 140 beside the clicked 100")
            call("undo"), call("undo"), call("undo")
            check(mask_set(sl) == {}, "tolerance test undone")
        # line: horizontal, vertical, diagonal, width, erase
        one_step("line, horizontal, width 1", lambda: call("paint", layer=sl, target="mask", page=0, line=[10, 20, 30, 20], width=1, hardness=1, flow=1),
                 {(x, 20): 255 for x in range(10, 31)})
        one_step("line, vertical, width 1", lambda: call("paint", layer=sl, target="mask", page=0, line=[40, 50, 40, 30], width=1, hardness=1, flow=1),
                 {(40, y): 255 for y in range(30, 51)})
        call("paint", layer=sl, target="mask", page=0, line=[50, 50, 60, 60], width=1, hardness=1, flow=1)
        got = mask_set(sl)
        check(all((50 + k, 50 + k) in got for k in range(11)) and len(got) <= 15, f"line, diagonal: the 11 texels of the diagonal ({len(got)} in all)")
        call("undo")
        call("paint", layer=sl, target="mask", page=0, line=[100, 100, 120, 100], width=5, hardness=1, flow=1)
        got = mask_set(sl)
        check(all((x, y) in got for x in range(100, 121) for y in (98, 99, 100, 101, 102)) and not any(y in (96, 104) for _, y in got), f"line of width 5: five rows of texels ({len(got)})")
        call("undo")
        # polygon fill: one polygon (a quad: its two triangles)
        by_poly = {}
        for i, pid in enumerate(polys):
            by_poly.setdefault(pid, []).append(i)
        quads = [v for k, v in by_poly.items() if k >= 0 and len(v) == 2]
        singles = [v for k, v in by_poly.items() if k >= 0 and len(v) == 1]
        check(len(polys) == len(tris) and all(p >= 0 for p in polys), f"uv_tris: every triangle knows its polygon ({len(by_poly)} polygons, {len(quads)} quads)")

        cover_count = {}
        for t in tris:
            for texel in raster([t]):
                cover_count[texel] = cover_count.get(texel, 0) + 1

        def own_seed(idx):
            mine = raster([tris[i] for i in idx])
            own = sorted(t for t in mine if cover_count[t] == sum(1 for i in idx if t in raster([tris[i]])))
            return (mine, own[len(own) // 2]) if own else (mine, None)

        tried = 0
        for what, group in (("a quad", quads), ("a triangle", singles)):
            for idx in group:
                mine, seed = own_seed(idx)
                if seed is None or len(mine) < 4:
                    continue
                one_step(f"polygon fill of {what} at {seed}", lambda: call("fill", layer=sl, target="mask", page=0, by="polygon", at=list(seed)), {t: 255 for t in mine})
                tried += 1
                break
        check(tried == (int(bool(quads)) + int(bool(singles))), f"polygon fill: tried the polygon kinds the model has ({len(quads)} quads, {len(singles)} triangles)")

        # Fill by Colour: every texel of the page with the clicked texel's colour (get_plane target=texture: r, g, b, a per texel)
        tex = {}
        colour_seed = colour_expect = None
        for ry in range(0, 256, 64):
            for rx in range(0, 256, 64):
                w, h, d = plane(call("get_plane", target="texture", page=0, rect=[rx, ry, 64, 64]))
                for i in range(w * h):
                    r, gr, b, a = d[i * 4:i * 4 + 4]
                    tex[(rx + i % w, ry + i // w)] = (r, gr, b, a)
        opaque = {t: v[:3] for t, v in tex.items() if v[3] == 255}
        check(len(opaque) > 100, f"colour fill: the texture has {len(opaque)} opaque texels")
        counts = {}
        for c in opaque.values():
            counts[c] = counts.get(c, 0) + 1
        # a colour with a good many texels, so a tolerance grows the set
        shared = sorted(((n, c) for c, n in counts.items() if n >= 8), reverse=True)
        if check(bool(shared), f"colour fill: a colour shared by 8+ texels ({len(counts)} colours on the page)"):
            n0, colour = shared[len(shared) // 2]
            seed = sorted(t for t, c in opaque.items() if c == colour)[0]
            expect = {t: 255 for t, c in opaque.items() if c == colour}
            one_step(f"fill by colour at {seed} (tolerance 0, {len(expect)} texels)", lambda: call("fill", layer=sl, target="mask", page=0, by="colour", at=list(seed)), expect)
            check(call("view", by="colour")["view"]["by"] == "colour", "view: by colour")
            # the model's own palette colours may sit on texels the model does not map: the selection is the page's, not only the islands'
            outside_islands = [t for t in expect if t not in covered_texels]
            print(f"  (colour fill: {len(expect)} texels of colour {colour}, {len(outside_islands)} off the model's UV islands)")
            call("fill", layer=sl, target="mask", page=0, by="colour", at=list(seed))
            check(set(mask_set(sl)) == set(expect), "colour fill: the mask is the colour's texels again")
            call("fill", layer=sl, target="mask", page=0, by="colour", at=list(seed), erase=True)
            check(mask_set(sl) == {}, "colour fill with erase: takes them away again")
            d0 = undo_depth()
            call("undo"), call("undo")
            check(undo_depth() == d0 - 2 and mask_set(sl) == {}, "colour fill: the add and the erase are one undo step each")
            # a tolerance grows the set monotonically (and the clicked colour's own texels stay in)
            prev, grown = set(expect), 0
            for tol in (0, 8, 24, 64, 255):
                call("fill", layer=sl, target="mask", page=0, by="colour", at=list(seed), colour_tolerance=tol, erase=False)
                got = set(mask_set(sl))
                want = {t for t, c in opaque.items() if max(abs(c[k] - colour[k]) for k in range(3)) <= tol}
                check(got == want and prev <= got, f"colour fill tolerance {tol}: {len(got)} texels, exactly the colours within {tol} of it, a superset of the smaller tolerance's")
                grown += len(got) > len(prev)
                prev = got
                call("undo")
            check(grown >= 1, "colour fill: a larger tolerance took in more texels at least once")
            colour_seed, colour_expect = seed, set(expect)
            check(mask_set(sl) == {}, "colour fill: undone")
            # Contiguous: a connected subset of the colour's texels, within the islands
            call("fill", layer=sl, target="mask", page=0, by="colour", at=list(seed), contiguous=True)
            cont = set(mask_set(sl))
            seen, todo = {seed}, [seed]
            while todo:
                x, y = todo.pop()
                for t in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                    if t in cont and t not in seen:
                        seen.add(t), todo.append(t)
            check(seed in cont and cont <= set(expect) and cont <= covered_texels and seen == cont, f"colour fill, Contiguous: {len(cont)} of the {len(expect)} texels, one connected piece inside the islands")
            call("undo")
            # a clear texel selects the clear texels only; a texel outside the textures is refused
            clears = sorted(t for t, v in tex.items() if v[3] == 1)
            if clears:
                call("fill", layer=sl, target="mask", page=0, by="colour", at=list(clears[0]))
                check(set(mask_set(sl)) == set(clears), f"colour fill on a clear texel: exactly the {len(clears)} clear texels")
                call("undo")
            outside = sorted(t for t, v in tex.items() if v[3] == 0)
            if outside:
                refused = False
                try:
                    call("fill", layer=sl, target="mask", page=0, by="colour", at=list(outside[0]))
                except Exception:
                    refused = True
                check(refused and mask_set(sl) == {}, "colour fill on a texel outside every texture: refused, nothing painted")
        call("delete", layer=sl)
        check(saved_layers() == 0, "the shape test layer is gone: no layers")

        # the Texture view differs from the Model view (pictures with the UI on: the panels and the texture are drawn by the overlay)
        call("add", name="view test")
        view_dir = args.out / "views"
        view_dir.mkdir(exist_ok=True)

        def shot(name):
            p = view_dir / f"{name}.ppm"
            p.unlink(missing_ok=True)
            g.call("present_dump", path=str(p))
            rood_rpc.wait_for_file(p, 30)
            w, h, data = ppm(p)
            a = np.frombuffer(data, np.uint8).reshape(h, w, 3)
            Image.fromarray(a).save(view_dir / f"{name}.png")
            p.unlink()
            return a

        g.call("studio", action="layers", op="view", view="model")
        g.wait_presents(4)
        model_pic = shot("model")
        g.call("studio", action="layers", op="view", view="texture", tool="brush", target="mask")
        g.wait_presents(4)
        texture_pic = shot("texture")
        # transparency: a clear texel of the page is drawn as the checker, a texel outside the model's textures as the backdrop, an opaque texel as its colour
        vdata = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["layers"]["view"]
        chk = [np.array(vdata["checker"]["a"]), np.array(vdata["checker"]["b"])]
        shade = vdata["outside_shade"]
        call("view", view="texture", tool="off", backdrop="dark", transparency=True, zoom=1)
        samples = {}
        for _ in range(20):  # (the texture cache fills a moment after the view opens)
            g.wait_presents(4)
            samples = call("view")["view"].get("texel_samples", {})
            if len(samples) == 3:
                break
        check(set(samples) == {"outside", "clear", "opaque"}, f"transparency: the view reports a texel of each kind {samples}")
        if len(samples) == 3:
            def spot_colour(pic, name, backdrop):
                tex = call("view")["view"]["texture"]
                sx, sy = samples[name][0], samples[name][1]
                return pic[int(tex["oy"] + (sy + 0.5) * tex["scale"]), int(tex["ox"] + (sx + 0.5) * tex["scale"])].astype(int)

            call("view", backdrop="dark")
            g.wait_presents(4)
            dark_pic = shot("texture_dark")
            c_clear = spot_colour(dark_pic, "clear", "dark")
            check(any(np.abs(c_clear - c).max() <= 3 for c in chk), f"transparency: a clear texel {samples['clear'][:2]} is drawn as a checker colour {chk} ({c_clear})")
            c_out = spot_colour(dark_pic, "outside", "dark")
            want_out = (np.array(vdata["background"]) * shade).astype(int)
            check(np.abs(c_out - want_out).max() <= 3, f"transparency: a texel outside the model's textures is the dark backdrop {want_out} ({c_out})")
            c_op = spot_colour(dark_pic, "opaque", "dark")
            check(np.abs(c_op - np.array(samples["opaque"][2:5])).max() <= 3, f"transparency: an opaque texel is its own colour {samples['opaque'][2:5]} ({c_op})")
            call("view", backdrop="light")
            g.wait_presents(4)
            light_pic = shot("texture_light")
            c_out2 = spot_colour(light_pic, "outside", "light")
            want_out2 = (np.array(vdata["background_light"]) * shade).astype(int)
            check(np.abs(c_out2 - want_out2).max() <= 3 and np.abs(c_out2 - c_out).max() > 40, f"backdrop: Light changes the outside area to {want_out2} ({c_out2})")
            c_clear2 = spot_colour(light_pic, "clear", "light")
            check(any(np.abs(c_clear2 - c).max() <= 3 for c in chk), f"transparency: a clear texel is the checker on the Light backdrop too ({c_clear2})")
            call("view", backdrop="checker")
            g.wait_presents(4)
            chk_pic = shot("texture_checker")
            c_out3 = spot_colour(chk_pic, "outside", "checker")
            check(any(np.abs(c_out3 - (c * shade).astype(int)).max() <= 3 for c in chk), f"backdrop: Checker draws the outside area as the dimmed checker ({c_out3})")
            call("view", backdrop="dark", transparency=False)
            g.wait_presents(4)
            off_pic = shot("texture_transparency_off")
            c_clear3 = spot_colour(off_pic, "clear", "dark")
            check(np.abs(c_clear3 - np.array(vdata["background"])).max() <= 3, f"transparency off: a clear texel is the plain backdrop ({c_clear3})")
            check(call("view")["view"]["transparency"] is False and call("view")["view"]["backdrop"] == "dark", "view: backdrop and transparency are reported")
            call("view", transparency=True)
            try:
                call("view", backdrop="purple")
                check(False, "an unknown backdrop must fail")
            except Exception as e:
                check("dark, light or checker" in str(e), "view backdrop: an unknown value names the choices")
        call("view", tool="brush", target="mask")
        g.call("studio", action="layers", op="view", view="split")
        g.wait_presents(4)
        split_pic = shot("split")
        h, w = model_pic.shape[:2]
        mid = (slice(0, h), slice(int(w * 0.25), int(w * 0.7)))  # the picture between the panels

        def share(a, b):
            return float((np.abs(a[mid].astype(int) - b[mid].astype(int)).max(axis=2) > 24).mean())

        check(share(model_pic, texture_pic) > 0.05, f"the Texture view's picture differs from the Model view's ({share(model_pic, texture_pic):.2f} of the pixels between the panels)")
        check(share(texture_pic, split_pic) > 0.02 and share(model_pic, split_pic) > 0.02, "the Split view differs from both")
        shot_view = call("view")["view"]
        check(shot_view["view"] == "split" and shot_view["tool"] == "brush", "view: the state is reported")
        try:
            call("view", show="sideways")
            check(False, "view show with an unknown value must fail")
        except Exception as e:
            check("lit, id or channel" in str(e), "view show: an unknown value names the choices")
        check(call("view", show="id", attr="height")["view"]["show"] == "id" and call("view")["view"]["attr"] == "height", "view show / attr: reported")
        call("view", show="lit")
        g.call("studio", action="layers", op="view", view="model", tool="off")
        call("delete", layer=0)
        check(saved_layers() == 0, "the view test layer is gone: no layers")

        # ---- painting on the model (plan Task 7): the brush disc on the picture, occlusion-aware, a texel once, the stroke with the mouse
        call("add", name="model paint")
        mp = 0

        def studio(**kw):
            return g.call("studio", **kw)

        def ready():
            """Waits for a picture whose capture is valid (a locate asks for a new render; a paint needs the newest picture's triangles)."""
            for _ in range(200):
                g.wait_presents(2)
                if studio()["capture"]["valid"]:
                    return
            raise SystemExit("the studio's capture did not become valid")

        def mask_dict(layer, page=0):
            out = {}
            for ry in (0, 128):
                for rx in (0, 128):
                    w, h, d = plane(call("get_plane", layer=layer, target="mask", page=page, rect=[rx, ry, 128, 128]))
                    for i, v in enumerate(d):
                        if v:
                            out[(rx + i % w, ry + i // w)] = v
            return out

        def clear_mask():
            for pi in range(len(call("get")["layers"]["pages"])):
                call("fill", layer=mp, target="mask", page=pi, value=255, rect=[0, 0, 256, 256], erase=True)

        def all_masks():
            return {pi: mask_dict(mp, pi) for pi in range(len(call("get")["layers"]["pages"]))}

        def texel_of(p):
            return (p["page"], p["clut"], p["x"], p["y"])

        labels = [pg["label"] for pg in call("get")["layers"]["pages"]]
        call("view", view="model", tool="off")
        g.wait_presents(4)
        found = {}
        for y in range(60, 700, 20):
            for x in range(230, 720, 10):
                pk = studio(action="pick", x=x, y=y, tell=False)["pick"]
                if pk.get("hit") and texel_of(pk) not in found:
                    found[texel_of(pk)] = (x, y, pk)
        if not check(len(found) > 40, f"model painting: {len(found)} texels are found by picks over the picture"):
            return 1

        def page_of(pk):
            for i, lab in enumerate(labels):
                if lab.endswith(f"_p{pk['page']}_c{pk['clut']:04x}"):
                    return i
            return None

        # shared_texel_painted_once: a texel on two places of the picture, both under the brush at flow 0.5: 128, not 192
        shared = None
        for texel, (x, y, pk) in list(found.items()):
            if page_of(pk) is None:
                continue
            ready()
            vis = [h for h in studio(action="locate", page=pk["page"], clut=pk["clut"], x=pk["x"], y=pk["y"])["locate"]["hits"] if h["visible"] and h["screen"]]
            if len(vis) >= 2 and max(abs(vis[0]["screen"][0] - v["screen"][0]) + abs(vis[0]["screen"][1] - v["screen"][1]) for v in vis) > 12:
                shared = (texel, pk, vis)
                break
        studio(action="locate", clear=True)
        ready()
        if check(shared is not None, "model painting: a texel the picture shows in two places is found"):
            texel, pk, vis = shared
            clear_mask()
            call("paint_screen", layer=mp, target="mask", points=[[v["screen"][0], v["screen"][1]] for v in vis], radius=1, hardness=1, flow=0.5)
            m = mask_dict(mp, page_of(pk))
            got = m.get((pk["x"], pk["y"]), 0)
            check(abs(got - 128) <= 1, f"shared_texel_painted_once: texel {texel} on {len(vis)} places, flow 0.5 over each: {got} (128, not 192)")

        # occluded_texels_unpainted: a disc over the middle of the picture paints what is visible there and nothing only seen from behind
        xs = sorted(v[0] for v in found.values())
        ys = sorted(v[1] for v in found.values())
        cx, cy, radius = xs[len(xs) // 2], ys[len(ys) // 2], 45
        clear_mask()
        call("paint_screen", layer=mp, target="mask", x=cx, y=cy, radius=radius, hardness=1, flow=1)
        painted = all_masks()
        total = sum(len(v) for v in painted.values())
        check(total > 10, f"paint_screen: a disc of {radius} px paints {total} texels")
        candidates = []
        for pi in range(len(labels)):
            flat = call("uv_tris", page=pi)["tris"]
            for t in [flat[i:i + 6] for i in range(0, len(flat), 6)][::3][:200]:
                candidates.append((pi, (t[0] + t[2] + t[4]) // 3, (t[1] + t[3] + t[5]) // 3))
        wrong, hidden_unpainted, visible_painted, tested = [], 0, 0, 0
        for pi, x, y in candidates:
            ready()
            hits = studio(action="locate", label=labels[pi], x=x, y=y)["locate"]["hits"]
            on = [h for h in hits if h["screen"]]
            if not on:
                continue
            tested += 1
            dist = [((h["screen"][0] - cx) ** 2 + (h["screen"][1] - cy) ** 2) ** 0.5 for h in on]
            sure = any(h["visible"] and d <= radius - 3 for h, d in zip(on, dist))
            maybe = any(h["visible"] and d <= radius + 3 for h, d in zip(on, dist))
            behind = any(not h["visible"] and d <= radius - 3 for h, d in zip(on, dist))
            is_painted = (x, y) in painted[pi]
            if sure and not is_painted:
                wrong.append(("visible in the disc, unpainted", pi, x, y))
            if not maybe and is_painted:
                wrong.append(("not visible in the disc, painted", pi, x, y))
            visible_painted += sure and is_painted
            hidden_unpainted += behind and not maybe and not is_painted
        studio(action="locate", clear=True)
        ready()
        check(not wrong, f"occluded_texels_unpainted: {tested} texels tested, {visible_painted} visible ones painted, {hidden_unpainted} seen only from behind left untouched ({wrong[:3]})")
        check(hidden_unpainted >= 1, "occluded_texels_unpainted: the test has texels behind the disc (not vacuous)")

        # a stroke is one undo entry, over every page it reaches
        clear_mask()
        depth = call("get")["layers"]["undo_depth"]
        call("paint_screen", layer=mp, target="mask", x=cx - 40, y=cy, radius=14, stroke="begin")
        call("paint_screen", layer=mp, target="mask", points=[[cx - 20, cy], [cx, cy + 20]], radius=14, stroke="continue")
        call("paint_screen", stroke="end")
        after = sum(len(v) for v in all_masks().values())
        check(call("get")["layers"]["undo_depth"] == depth + 1 and after > 0, f"paint_screen stroke: {after} texels, one undo entry")
        call("undo")
        check(sum(len(v) for v in all_masks().values()) == 0, "undo of a model stroke takes every texel back (all pages)")
        call("redo")
        check(sum(len(v) for v in all_masks().values()) == after, "redo of a model stroke puts them back")
        clear_mask()

        # the mouse: with the brush the left drag paints and the camera stays; with the tool off it orbits; the pictures differ where painted
        view_dir = args.out / "views"
        view_dir.mkdir(exist_ok=True)

        def mshot(name):
            pth = view_dir / f"{name}.ppm"
            pth.unlink(missing_ok=True)
            g.call("present_dump", path=str(pth))
            rood_rpc.wait_for_file(pth, 30)
            w, h, data = ppm(pth)
            a = np.frombuffer(data, np.uint8).reshape(h, w, 3)
            Image.fromarray(a).save(view_dir / f"{name}.png")
            pth.unlink()
            return a

        def drag(a, b):
            g.call("system", mouse=[a[0], a[1]], button=1, down=False)
            g.wait_presents(3)
            g.call("system", mouse=[a[0], a[1]], button=1, down=True)
            g.wait_presents(3)
            for k in range(1, 5):
                g.call("system", mouse=[a[0] + (b[0] - a[0]) * k / 4, a[1] + (b[1] - a[1]) * k / 4], button=0, wheel=0)
                g.wait_presents(2)
            g.call("system", mouse=[b[0], b[1]], button=1, down=False)
            g.wait_presents(3)

        left = min(v[0] for v in found.values())
        right = max(v[0] for v in found.values())
        call("preset", layer=mp, id="worn_steel")
        g.wait_presents(4)
        yaw0 = studio()["camera"]["yaw"]
        before_pic = mshot("model_before")
        call("view", view="model", tool="brush", target="mask", radius=14, hardness=1, flow=1, erase=False)
        g.wait_presents(2)
        arm_y = ys[len(ys) // 2]
        drag((left + 6, arm_y - 30), (left + 8, arm_y + 30))
        g.wait_presents(4)
        check(abs(studio()["camera"]["yaw"] - yaw0) < 1e-6, "a left drag with the brush active leaves the camera yaw alone")
        painted_mouse = sum(len(v) for v in all_masks().values())
        check(painted_mouse > 5, f"a left drag with the brush active paints the model ({painted_mouse} texels)")
        g.call("system", mouse=[5, 5], button=1, down=False)  # (the pointer off the picture: no brush disc drawn)
        g.wait_presents(4)
        after_pic = mshot("model_after")
        diff = np.abs(after_pic.astype(int) - before_pic.astype(int)).max(axis=2) > 12
        diff[:, :200] = False  # (the panels at the sides are not the picture)
        diff[:, 670:] = False
        yy, xx = np.nonzero(diff)
        check(diff.sum() > 100 and len(xx) and xx.min() >= left - 30,
              f"the lit Model picture changes where it was painted ({int(diff.sum())} pixels, x {xx.min() if len(xx) else None}..{xx.max() if len(xx) else None})")
        # the other arm too, for the owner's picture
        drag((right - 8, arm_y - 30), (right - 6, arm_y + 30))
        g.call("system", mouse=[5, 5], button=1, down=False)
        g.wait_presents(4)
        mshot("model_after_both")
        call("view", tool="off")
        g.wait_presents(2)
        drag((cx - 30, cy), (cx + 30, cy))
        g.wait_presents(3)
        check(abs(studio()["camera"]["yaw"] - yaw0) > 1, "a left drag with the tool Off orbits the camera as before")
        studio(action="camera", yaw=yaw0)
        call("delete", layer=mp)
        check(saved_layers() == 0, "the model painting layer is gone: no layers")

        # ---- ID colours and Channel (plan Task 9): flat pictures drawn from the stack, never written; Lit comes back byte for byte
        call("view", view="model", tool="off", show="lit")
        g.wait_presents(4)
        ready()
        spots = []  # two texels the picture shows, far apart on screen, on pages the stack has, and one that no layer will cover
        for texel, (x, y, pk) in sorted(found.items(), key=lambda kv: kv[1][0]):
            if page_of(pk) is not None and all(abs(x - o[0]) > 40 or abs(y - o[1]) > 40 for o in spots):
                spots.append((x, y, pk))
        if check(len(spots) >= 3, f"ID view: {len(spots)} separate texels found on the picture"):
            id_a, id_b = "#d02020", "#2040e0"
            call("add", name="id a")
            call("add", name="id b")
            n = len(call("get")["layers"]["layers"])
            ia, ib = n - 2, n - 1
            call("set", layer=ia, id_colour=id_a, attr="metal", flat=0.8)
            call("set", layer=ib, id_colour=id_b, attr="metal", flat=0.2)
            for li, (x, y, pk) in ((ia, spots[0]), (ib, spots[-1])):
                call("fill", layer=li, target="mask", page=page_of(pk), value=255, rect=[pk["x"] - 1, pk["y"] - 1, 3, 3])
            grey_spot = spots[len(spots) // 2]
            call("view", view="model", tool="off", show="lit")
            g.wait_presents(6)
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(4)
            lit_before = mshot("lit_before")
            # the grey spot: a texel no layer covers whose pixel is well inside the model (not on its silhouette's edge, not at the pick markers)
            bgc = lit_before[40, 400].astype(int)
            for (x, y, pk_) in sorted(found.values(), key=lambda t: (t[0], t[1])):
                if page_of(pk_) is not None and all(abs(x - o[0]) > 25 or abs(y - o[1]) > 25 for o in (spots[0], spots[-1])) and 10 < x < 950 and 10 < y < 710 and 230 < x < 540 and \
                        all(np.abs(lit_before[y + dy, x + dx].astype(int) - bgc).max() > 40 for dx in (-4, 0, 4) for dy in (-4, 0, 4)):
                    grey_spot = (x, y, pk_)
                    break
            check(lit_before.shape[:2] == (720, 960), f"ID view: the dump is the window's size {lit_before.shape}")
            baselines = [lit_before]
            for _ in range(3):  # (the renderer's own frame-to-frame noise, measured: a few pixels may differ between two pictures of the same state)
                g.wait_presents(4)
                baselines.append(mshot("lit_before_again"))
            noisy = np.zeros(lit_before.shape[:2], bool)
            for b in baselines[1:]:
                noisy |= (b != lit_before).any(axis=2)

            TOL = 40  # (the tint is drawn by the renderer: the progressive picture may not have settled fully)

            def at(pic, spot):
                x, y = spot[0], spot[1]
                return pic[y, x].astype(int)

            def settle(show, want, also=None, **kw):
                """Shows `show` and takes pictures until the pixel over the first spot reads `want` (the maps take a few frames to reach the renderer)."""
                call("view", show=show, **kw)
                pic = None
                for _ in range(40):  # (the progressive picture takes a few dozen frames to forget the old look)
                    g.wait_presents(8)
                    time.sleep(0.3)
                    pic = mshot(f"{show}_{kw.get('attr', 'x')}")
                    # (the studio's progressive picture blends the frames since the change: wait until every pixel the caller checks has arrived)
                    if np.abs(at(pic, spots[0]) - want).max() <= TOL and all(np.abs(at(pic, sp) - np.array(v)).max() <= TOL for sp, v in (also or [])):
                        break
                return pic

            want_a = np.array([0xd0, 0x20, 0x20])
            want_b = np.array([0x20, 0x40, 0xe0])
            sg = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["layers"]["view"]["id_grey"]
            id_pic = settle("id", want_a, also=[(spots[-1], want_b), (grey_spot, sg)])
            check(np.abs(at(id_pic, spots[0]) - want_a).max() <= TOL, f"ID view: a pixel over island A is its ID colour {id_a} ({at(id_pic, spots[0])})")
            check(np.abs(at(id_pic, spots[-1]) - want_b).max() <= TOL, f"ID view: a pixel over island B is its ID colour {id_b} ({at(id_pic, spots[-1])})")
            check(np.abs(at(id_pic, grey_spot) - np.array(sg)).max() <= TOL, f"ID view: a pixel no layer covers is the neutral grey of studio.json {sg} ({at(id_pic, grey_spot)}; spot {grey_spot[:2]}, lit there {at(lit_before, grey_spot)})")
            call("set", layer=ib, visible=False)
            id_hidden = settle("id", want_a, also=[(spots[-1], sg)])
            check(np.abs(at(id_hidden, spots[-1]) - np.array(sg)).max() <= TOL, f"ID view: a hidden layer no longer claims its texels ({at(id_hidden, spots[-1])})")
            call("set", layer=ib, visible=True)
            call("set", layer=ib, id_colour="#40e040")
            id_recoloured = settle("id", want_a, also=[(spots[-1], [0x40, 0xe0, 0x40])])
            check(np.abs(at(id_recoloured, spots[-1]) - np.array([0x40, 0xe0, 0x40])).max() <= TOL, f"ID view: a new ID colour shows at once ({at(id_recoloured, spots[-1])})")
            call("set", layer=ib, id_colour=id_b)
            ch_pic = settle("channel", np.array([204, 204, 204]), also=[(spots[-1], [51, 51, 51])], attr="metal")
            check(np.abs(at(ch_pic, spots[0]) - 204).max() <= TOL, f"Channel metal: island A (flat metal 0.8) is grey 204 ({at(ch_pic, spots[0])})")
            check(np.abs(at(ch_pic, spots[-1]) - 51).max() <= TOL, f"Channel metal: island B (flat metal 0.2) is grey 51 ({at(ch_pic, spots[-1])})")
            call("view", show="lit")
            g.wait_presents(10)
            lit_after = mshot("lit_after")
            changed = (lit_before != lit_after).any(axis=2)
            near_noise = noisy.copy()
            for dy in (-2, -1, 0, 1, 2):
                for dx in (-2, -1, 0, 1, 2):
                    near_noise |= np.roll(np.roll(noisy, dy, 0), dx, 1)
            check(not changed.any() or (not (changed & ~near_noise).any() and int(changed.sum()) < 40 and np.abs(lit_before.astype(int) - lit_after.astype(int)).max() <= 16),
                  f"Lit after ID colours and Channel is byte-equal to Lit before, but for the renderer's own noise ({int(changed.sum())} pixels differ, {int(noisy.sum())} noisy between two pictures of the same state)")
            check(call("view")["view"]["show"] == "lit", "view: back on lit")
            # the texture view shows the same pictures
            call("view", view="texture", show="id")
            g.wait_presents(8)
            tex_id = mshot("texture_id")
            n_a = int((np.abs(tex_id.astype(int) - want_a).max(axis=2) == 0).sum())
            n_b = int((np.abs(tex_id.astype(int) - want_b).max(axis=2) == 0).sum())
            check(n_a > 20 and n_b > 20, f"ID view, Texture: the islands' ID colours are drawn ({n_a} and {n_b} pixels)")
            call("view", show="channel", attr="metal")
            g.wait_presents(8)
            tex_ch = mshot("texture_channel_metal")
            n_204 = int((np.abs(tex_ch.astype(int) - 204).max(axis=2) == 0).sum())
            n_51 = int((np.abs(tex_ch.astype(int) - 51).max(axis=2) == 0).sum())
            check(n_204 > 20 and n_51 > 20, f"Channel metal, Texture: grey 204 and 51 are drawn ({n_204} and {n_51} pixels)")
            # bigger islands for the owner's pictures: the page's left quarter is layer A's, the rest layer B's (a model's textures use the left part of a page); A also glows and has a height
            for pi in range(len(call("get")["layers"]["pages"])):
                call("fill", layer=ia, target="mask", page=pi, value=255, rect=[0, 0, 64, 256])
                call("fill", layer=ib, target="mask", page=pi, value=255, rect=[64, 0, 192, 256])
            probe = lambda li, x, y: plane(call("get_plane", layer=li, target="mask", page=0, rect=[x, y, 1, 1]))[2][0]
            check((probe(ia, 10, 100), probe(ia, 100, 100), probe(ib, 10, 100), probe(ib, 100, 100)) == (255, 0, 0, 255),
                  f"ID view: layer A's mask is the page's left quarter, B's the rest ({probe(ia, 10, 100)}, {probe(ia, 100, 100)}, {probe(ib, 10, 100)}, {probe(ib, 100, 100)})")
            call("set", layer=ia, attr="emissive", flat=0.7, emissive_rgb=[1, 0.6, 0.2])
            call("set", layer=ia, attr="height", flat=0.8)
            call("set", layer=ib, attr="height", flat=0.2)
            studio(action="locate", clear=True)
            call("view", view="split", show="id")
            g.wait_presents(8)
            mshot("split_id")
            call("view", view="model", show="id")
            g.wait_presents(8)
            mshot("model_id_large")
            call("view", view="texture", show="id")
            g.wait_presents(8)
            mshot("texture_id_large")
            call("view", view="model", show="channel", attr="metal")
            g.wait_presents(8)
            mshot("model_channel_metal")
            for a in ("emissive", "height", "roughness"):
                call("view", view="model", show="channel", attr=a)
                g.wait_presents(8)
                mshot(f"model_channel_{a}")
                call("view", view="texture")
                g.wait_presents(8)
                mshot(f"texture_channel_{a}")
            call("view", view="model", show="lit")
            g.wait_presents(6)
            call("delete", layer=ib)
            call("delete", layer=ia)
            check(saved_layers() == 0, "ID view: the test layers are gone: no layers")

        # ---- the studio's screen (owner feedback): columns are data, resize by their edge, hide by button or Tab, the Split divider, the texture's used area
        user_overlay = work / "studio.json"

        def remembered(path):
            try:
                node = json.loads(user_overlay.read_text())
            except Exception:
                return None
            for part in path.split("."):
                if not isinstance(node, dict) or part not in node:
                    return None
                node = node[part]
            return node

        def app():
            return studio()["app"]

        def key(name):
            g.call("system", key=name, down=True)
            g.wait_presents(2)
            g.call("system", key=name, down=False)
            g.wait_presents(3)

        data = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["app"]
        a0 = app()
        unit = a0["left"]["px"] / data["left"]["width"]
        check(a0["left"]["open"] and a0["right"]["open"] and abs(a0["right"]["px"] - data["right"]["width"] * unit) < 1.5,
              f"columns: widths are studio.json app.left/right.width in font units ({a0['left']['px']:.0f} and {a0['right']['px']:.0f} px)")
        H = 720
        edge = 960 - a0["right"]["px"]
        drag((edge, 520), (edge - 70, 520))
        g.wait_presents(3)
        a1 = app()
        check(abs(a1["right"]["px"] - (a0["right"]["px"] + 70)) <= 3, f"columns: dragging the controls' inner edge 70 px left makes it 70 px wider ({a0['right']['px']:.0f} -> {a1['right']['px']:.0f})")
        check(remembered("app.right.width") is not None and abs(remembered("app.right.width") * unit - a1["right"]["px"]) < 1.5, "columns: the width is remembered in the user's overlay")
        check(abs(a1["shift"] - (a0["shift"] - 35)) <= 3, f"columns: the camera follows the picture area ({a0['shift']:.0f} -> {a1['shift']:.0f} px of shift)")
        g.call("system", mouse=[5, 5], button=1, down=False)
        g.wait_presents(2)
        # the left column's button: on its edge, a third of the way down
        click = (a1["left"]["px"] + 8, H * 0.33 + 12)
        g.call("system", mouse=list(click), button=1, down=False)
        g.wait_presents(3)
        g.call("system", mouse=list(click), button=1, down=True)
        g.wait_presents(2)
        g.call("system", mouse=list(click), button=1, down=False)
        g.wait_presents(4)
        a2 = app()
        check(not a2["left"]["open"] and a2["left"]["px"] == 0 and a2["right"]["open"] and remembered("app.left.open") is False,
              "columns: the edge button hides the models column and remembers it")
        g.call("system", mouse=[5, 5], button=1, down=False)
        key("tab")
        a3 = app()
        check(not a3["left"]["open"] and not a3["right"]["open"] and abs(a3["shift"]) < 1.5 and a3["fit"] == 1,
              f"columns: Tab hides both, the picture is the whole window (shift {a3['shift']:.0f})")
        key("tab")
        a4 = app()
        check(a4["left"]["open"] and a4["right"]["open"] and a4["right"]["px"] == a1["right"]["px"], "columns: Tab shows both again, at the widths they had")
        # Split: the divider is draggable, the share is data and remembered
        call("add", name="split test")
        call("view", view="split", tool="off")
        g.wait_presents(4)
        v0 = call("view")["view"]
        a5 = app()
        x0, x1 = a5["left"]["px"], 960 - a5["right"]["px"]
        check(v0["split_layout"] == "below", "split: the texture is below the model by default (layers.view.split_layout)")
        ty0 = 720 * (1 - v0["split"])
        area0 = call("view")["view"]["texture"]
        check(area0["valid"] and abs(area0["y0"] - ty0) < 2 and area0["y1"] > 715 and abs(area0["x0"] - x0) < 2,
              f"split below: the texture view is the bottom part ({area0['x0']:.0f},{area0['y0']:.0f} .. {area0['x1']:.0f},{area0['y1']:.0f}), the divider at y {ty0:.0f}")
        drag((x0 + 200, ty0), (x0 + 200, ty0 - 60))
        g.wait_presents(3)
        v1 = call("view")["view"]
        want = 1 - (ty0 - 60) / 720
        check(abs(v1["split"] - want) < 0.02 and v1["split"] > v0["split"] and abs(remembered("layers.view.split") - v1["split"]) < 1e-6,
              f"split below: dragging the divider 60 px up grows the texture's share ({v0['split']:.2f} -> {v1['split']:.2f}) and remembers it")
        a_s = app()
        mid_y = (0 + 720 * (1 - v1["split"])) / 2
        check(abs(a_s["shift"]) < 3 + abs((x0 + x1) / 2 - 480) and abs(a_s["shift_y"] - (mid_y - 360)) < 3 and a_s["fit"] > 1,
              f"split below: the model is centred in its top part and zoomed out to hold it (shift_y {a_s['shift_y']:.0f}, fit {a_s['fit']:.2f})")
        area = call("view")["view"]["area"]
        check(0 <= area[0] < area[2] <= 256 and 0 <= area[1] < area[3] <= 256, f"texture view: it frames the page's used area {area}, not the whole page")
        # the other arrangement: beside the model, the divider drags sideways, the model sits in the left part
        call("view", split_layout="right")
        g.wait_presents(4)
        v2 = call("view")["view"]
        tx0 = x0 + (x1 - x0) * (1 - v2["split"])
        area2 = v2["texture"]
        check(v2["split_layout"] == "right" and abs(area2["x0"] - tx0) < 2 and area2["y0"] < 5 and remembered("layers.view.split_layout") == "right",
              "split right: the texture view is the right part")
        drag((tx0, 400), (tx0 + 60, 400))
        g.wait_presents(3)
        v3 = call("view")["view"]
        want = 1 - (tx0 + 60 - x0) / (x1 - x0)
        check(abs(v3["split"] - want) < 0.02 and v3["split"] < v2["split"], f"split right: dragging the divider 60 px right shrinks the texture's share ({v2['split']:.2f} -> {v3['split']:.2f})")
        check(abs(app()["shift"] - ((x0 + (x0 + (x1 - x0) * (1 - v3["split"]))) / 2 - 480)) < 3 and abs(app()["shift_y"]) < 3 and app()["fit"] > 1,
              "split right: the model is centred in its part and zoomed out to hold it")
        call("view", split_layout="below")
        g.wait_presents(3)

        # ---- the tool hotkeys (owner feedback): B brush, E eraser, G fill, V pointer; [ and ] the size; ignored while typing or with Ctrl / Alt held
        keys_data = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["layers"]["keys"]
        step = keys_data["size_step"]
        g.call("system", mouse=[5, 5], button=1, down=False)
        call("view", view="model", tool="off", erase=False, radius=14, size=3)
        g.wait_presents(3)

        def tool_state():
            v = call("view")["view"]
            return v["tool"], v["erase"]

        for name, want in (("b", ("brush", False)), ("e", ("brush", True)), ("g", ("fill", True)), ("v", ("off", True)), ("b", ("brush", False)), ("u", ("rect", False)), ("l", ("line", False)), ("g", ("fill", False))):
            key(name)
            check(tool_state() == want, f"hotkeys: {name.upper()} gives tool/erase {want} (got {tool_state()})")
        key("v")
        for mod in ("lctrl", "lalt"):
            g.call("system", key=mod, down=True)
            g.wait_presents(2)
            key("b")
            check(tool_state()[0] == "off", f"hotkeys: B with {mod} held does nothing")
            g.call("system", key=mod, down=False)
            g.wait_presents(2)
        call("view", view="model")
        r0 = call("view")["view"]["radius"]
        key("rightbracket")
        r1 = call("view")["view"]["radius"]
        key("leftbracket")
        key("leftbracket")
        r2 = call("view")["view"]["radius"]
        check(abs(r1 - r0 * step) < 0.01 and abs(r2 - r0 / step) < 0.01, f"hotkeys: ] grows and [ shrinks the Model view's radius by {step} ({r0} -> {r1} -> {r2})")
        call("view", view="texture", size=4)
        g.wait_presents(3)
        key("rightbracket")
        v = call("view")["view"]
        check(abs(v["size"] - 4 * step) < 0.01 and abs(v["radius"] - r2) < 0.01, f"hotkeys: ] grows the Texture view's size ({v['size']}), the radius stays")
        call("view", view="split", tool="off", radius=14, size=3)
        g.wait_presents(4)
        # typing in the Name field: the keys are the field's, not the tools'
        nf = call("view")["view"]["name_field"]
        if check(nf[2] > 0 and 0 <= nf[1] < 700, f"hotkeys: the layer's Name field is on screen {nf}"):
            g.call("system", mouse=[nf[0] + 20, nf[1] + nf[3] / 2], button=1, down=False)
            g.wait_presents(3)
            g.call("system", mouse=[nf[0] + 20, nf[1] + nf[3] / 2], button=1, down=True)
            g.wait_presents(2)
            g.call("system", mouse=[nf[0] + 20, nf[1] + nf[3] / 2], button=1, down=False)
            g.wait_presents(4)
            check(call("view")["view"]["typing"], "hotkeys: a click in the Name field takes the keyboard")
            for name in ("b", "e", "g", "leftbracket"):
                key(name)
            v = call("view")["view"]
            check(v["tool"] == "off" and not v["erase"] and v["radius"] == 14, f"hotkeys: B E G [ typed in the Name field change no tool or size ({v['tool']}, {v['radius']})")
            key("escape")
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(3)
            check(not call("view")["view"]["typing"], "hotkeys: Escape leaves the Name field")
            key("b")
            check(tool_state()[0] == "brush", "hotkeys: B works again once the field is left")
        call("view", tool="off")


        # ---- Delete in the panel down to no layers: the properties below the list never read a layer that is gone (a crash, 2026-12-01)
        k = len(call("get")["layers"]["layers"])
        for li in range(k):  # (each layer with painted values: a gone layer's planes are what the stale read walked)
            call("paint", layer=li, target="roughness", page=0, texels=[[5 + li, 5, 200]])
            call("paint", layer=li, target="metal", page=0, texels=[[6 + li, 5, 200]])
        for _ in range(k):
            call("view", layer=0)
            g.wait_presents(3)
            r = call("view")["view"].get("delete_button") or [0, 0, 0, 0]
            if not check(r[2] > 0, f"Delete: the button is drawn ({r})"):
                break
            g.call("system", mouse=[r[0] + r[2] / 2, r[1] + r[3] / 2], button=1, down=False)
            g.wait_presents(3)
            g.call("system", mouse=[r[0] + r[2] / 2, r[1] + r[3] / 2], button=1, down=True)
            g.wait_presents(3)
            g.call("system", mouse=[r[0] + r[2] / 2, r[1] + r[3] / 2], button=1, down=False)
            g.wait_presents(4)
        check(len(call("get")["layers"]["layers"]) == 0, f"Delete: {k} clicks leave no layers, and the studio is still drawing")
        for _ in range(3 * k):
            call("undo")
        check(len(call("get")["layers"]["layers"]) == k, f"Delete: undo brings the {k} layers back")

        # ---- the shape tools and fills with the mouse, and the polygon overlay (Texture view)
        call("add", name="ui shapes")
        ul = len(call("get")["layers"]["layers"]) - 1
        print(f"pictures in {view_dir}", flush=True)

        def click(a):
            g.call("system", mouse=[a[0], a[1]], button=1, down=False)
            g.wait_presents(3)
            g.call("system", mouse=[a[0], a[1]], button=1, down=True)
            g.wait_presents(3)
            g.call("system", mouse=[a[0], a[1]], button=1, down=False)
            g.wait_presents(4)

        def ui_texel(x, y):
            t = call("view")["view"]["texture"]
            return t["ox"] + (x + 0.5) * t["scale"], t["oy"] + (y + 0.5) * t["scale"]

        if spot is not None:
            bx, by = spot
            call("view", view="texture", page=0, layer=ul, target="mask", tool="rect", outline=False, size=1, hardness=1, flow=1, erase=False, zoom=1, pan=[0, 0])
            g.wait_presents(4)
            t = call("view")["view"]["texture"]
            seen = all(t["x0"] <= px < t["x1"] and t["y0"] <= py < t["y1"] for px, py in (ui_texel(bx, by), ui_texel(bx + 11, by + 9)))
            if check(t["valid"] and seen, f"UI shapes: the box ({bx}, {by}) is on the Texture view (scale {t['scale']:.1f})"):
                d0 = undo_depth()
                drag(ui_texel(bx, by), ui_texel(bx + 5, by + 4))
                check(set(mask_set(ul)) == {(x, y) for y in range(by, by + 5) for x in range(bx, bx + 6)} and undo_depth() == d0 + 1, "UI Rectangle: a drag corner to corner fills the box, one undo step")
                call("undo")
                g.call("system", key="lshift", down=True)
                g.wait_presents(2)
                drag(ui_texel(bx, by), ui_texel(bx + 7, by + 3))
                g.call("system", key="lshift", down=False)
                g.wait_presents(2)
                check(set(mask_set(ul)) == {(x, y) for y in range(by, by + 8) for x in range(bx, bx + 8)}, "UI Rectangle with Shift: a square")
                call("undo")
                call("view", outline=True)
                g.wait_presents(2)
                drag(ui_texel(bx, by), ui_texel(bx + 11, by + 9))
                ring = {(x, y) for y in range(by, by + 10) for x in range(bx, bx + 12) if x in (bx, bx + 11) or y in (by, by + 9)}
                check(set(mask_set(ul)) == ring, "UI Rectangle, Outline: the border only")
                call("view", tool="fill", by="region")
                g.wait_presents(2)
                click(ui_texel(bx + 5, by + 4))
                box = {(x, y) for y in range(by, by + 10) for x in range(bx, bx + 12)}
                check(set(mask_set(ul)) == box, "UI Fill by Region: a click inside the drawn outline fills the box, not the island")
                call("undo"), call("undo")
                call("view", tool="line", size=1)
                g.wait_presents(2)
                drag(ui_texel(bx, by), ui_texel(bx + 9, by + 1))
                got = mask_set(ul)
                check(len(got) >= 10 and (bx, by) in got and (bx + 9, by + 1) in got and undo_depth() > 0, f"UI Line: a drag draws a line ({len(got)} texels)")
                call("undo")
                g.call("system", key="lshift", down=True)
                g.wait_presents(2)
                drag(ui_texel(bx, by), ui_texel(bx + 9, by + 2))
                g.call("system", key="lshift", down=False)
                g.wait_presents(2)
                check({y for _, y in mask_set(ul)} == {by} and len(mask_set(ul)) == 10, "UI Line with Shift: snapped to the horizontal")
                call("undo")
                check(mask_set(ul) == {}, "UI shapes undone")
                # the polygon under the pointer, highlighted with Fill by Polygon
                call("view", tool="fill", by="polygon", polygons=False)
                g.wait_presents(3)
                g.call("system", mouse=list(ui_texel(bx + 5, by + 4)), button=1, down=False)
                g.wait_presents(4)
                pic_hi = mshot("polygon_hover")
                click(ui_texel(bx + 5, by + 4))
                polygon_fill = mask_set(ul)
                check(0 < len(polygon_fill) < 3112 and (bx + 5, by + 4) in polygon_fill, f"UI Fill by Polygon: a click fills the polygon under the pointer ({len(polygon_fill)} texels)")
                call("undo")
                # Fill by Colour with the mouse: the hover tints the colour's texels over the texture, the click fills them
                if colour_seed is not None:
                    cx, cy = ui_texel(*colour_seed)
                    t = call("view")["view"]["texture"]
                    if check(t["x0"] <= cx < t["x1"] and t["y0"] <= cy < t["y1"], f"UI Fill by Colour: the colour's texel {colour_seed} is on the Texture view"):
                        call("view", tool="off", by="colour", colour_tolerance=0, contiguous=False)
                        g.call("system", mouse=[cx, cy], button=1, down=False)
                        g.wait_presents(4)
                        pic_plain = mshot("colour_preview_off")
                        call("view", tool="fill")
                        g.call("system", mouse=[cx + 1, cy + 1], button=1, down=False)
                        g.wait_presents(4)
                        g.call("system", mouse=[cx, cy], button=1, down=False)
                        g.wait_presents(4)
                        pic_prev = mshot("colour_preview")
                        shown = int((np.abs(pic_prev.astype(int) - pic_plain.astype(int)).max(axis=2) > 25).sum())
                        check(shown >= len(colour_expect) * max(t["scale"] * t["scale"] * 0.5, 1), f"UI Fill by Colour: hovering tints the colour's {len(colour_expect)} texels over the texture ({shown} pixels changed)")
                        check(call("view")["view"]["colour_preview"] == len(colour_expect), f"UI Fill by Colour: the preview is the colour's {len(colour_expect)} texels")
                        d0 = undo_depth()
                        click((cx, cy))
                        check(set(mask_set(ul)) == colour_expect and undo_depth() == d0 + 1, "UI Fill by Colour: a click fills exactly the colour's texels, one undo step")
                        call("undo")
            # the polygon overlay: W toggles it, the lines are drawn over the texture
            call("view", tool="off", polygons=False, view="texture")
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(4)
            pic_off = mshot("polygons_off")
            key("w")
            check(call("view")["view"]["polygons"] is True, "hotkeys: W turns the polygon overlay on")
            g.wait_presents(3)
            pic_on = mshot("polygons_on")
            lit = lambda a: (a.astype(int).min(axis=2) > 150)
            area = (slice(60, 700), slice(int(w * 0.25), int(w * 0.7)))
            n_off, n_on = int(lit(pic_off)[area].sum()), int(lit(pic_on)[area].sum())
            changed = int((np.abs(pic_on.astype(int) - pic_off.astype(int)).max(axis=2) > 40)[area].sum())
            check(changed > 300 and n_on > n_off, f"polygon overlay: lines drawn over the texture ({changed} pixels changed, {n_off} -> {n_on} line-coloured)")
            key("w")
            check(call("view")["view"]["polygons"] is False, "hotkeys: W turns it off again")
            g.wait_presents(3)
            pic_off2 = mshot("polygons_off_again")
            check(int((np.abs(pic_off2.astype(int) - pic_off.astype(int)).max(axis=2) > 40)[area].sum()) < changed // 10, "polygon overlay: off again, the texture is as it was")
            # a drawn rectangle and line on the mask, for the pictures
            call("view", view="texture", tool="rect", outline=True, size=2, polygons=True)
            drag(ui_texel(bx, by), ui_texel(bx + 11, by + 9))
            call("view", tool="line", size=2)
            drag(ui_texel(bx - 4, by + 14), ui_texel(bx + 20, by + 22))
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(4)
            mshot("rect_and_line")
            call("view", polygons=False, tool="off")
            call("undo"), call("undo")
        # Fill on the Model view: the texel under the pointer is the seed, the island or polygon it is on
        call("view", view="model", tool="fill", by="island", page=0, layer=ul, target="mask")
        g.call("system", mouse=[5, 5], button=1, down=False)
        g.wait_presents(4)
        ready()
        hit = None
        for yy in range(100, 640, 24):
            for xx in range(260, 700, 16):
                pk = studio(action="pick", x=xx, y=yy, tell=False)["pick"]
                if pk.get("hit") and page_of(pk) is not None:
                    hit = (xx, yy, pk)
                    break
            if hit:
                break
        if check(hit is not None, "model fill: a texel of the model on the picture"):
            xx, yy, pk = hit
            for by_ in ("island", "polygon"):
                call("view", by=by_, page=page_of(pk))
                g.call("system", mouse=[xx, yy], button=1, down=False)
                g.wait_presents(4)
                d0 = undo_depth()
                click((xx, yy))
                got = mask_set(ul, page=page_of(pk))
                check(len(got) >= 3 and (pk["x"], pk["y"]) in got and undo_depth() == d0 + 1, f"model fill by {by_}: the texel under the pointer is in the {len(got)} texels filled, one undo step")
                call("undo")
        call("delete", layer=ul)
        call("view", view="split", tool="off", radius=14, size=3, hardness=0.8, flow=1, target="mask", layer=0, page=0)
        g.wait_presents(4)

        # ---- Split: the pointer's texel on both halves (owner feedback)
        g.call("system", mouse=[5, 5], button=1, down=False)
        ready()
        a6 = app()
        sx0, sx1 = a6["left"]["px"], 960 - a6["right"]["px"]
        sv = call("view")["view"]
        sty0 = 720 * (1 - sv["split"])  # (the model's part is the top: y 0 .. sty0, the whole width)
        stx0 = sx1
        found_split = {}
        for yy in range(30, int(sty0) - 10, 14):
            for xx in range(int(sx0) + 10, int(stx0) - 10, 8):
                pk = studio(action="pick", x=xx, y=yy, tell=False)["pick"]
                if pk.get("hit") and page_of(pk) is not None and texel_of(pk) not in found_split:
                    found_split[texel_of(pk)] = (xx, yy, pk)
        if check(len(found_split) > 20, f"split hover: {len(found_split)} texels found over the model half"):
            items = sorted(found_split.values(), key=lambda t: (t[0], t[1]))
            xx, yy, pk = items[len(items) // 2]
            call("view", page=page_of(pk), tool="off")
            g.wait_presents(3)
            g.call("system", mouse=[xx, yy], button=1, down=False)
            g.wait_presents(4)
            hv = call("view")["view"]["hover"]
            check(hv["on"] and hv["from"] == "model" and (hv["x"], hv["y"], hv["page"]) == (pk["x"], pk["y"], page_of(pk)) and hv["places"] >= 1,
                  f"split hover: the pointer on the model at ({xx}, {yy}) reports its texel {hv} (pick {pk['x']}, {pk['y']})")
            mshot("split_model_hover")
            # the texture half: the texel of the model's hover, then another one, found by the texture's own geometry
            tex = call("view")["view"]["texture"]
            check(tex["valid"], "split hover: the texture view reports its geometry")
            good = 0
            shown = None
            for xx2, yy2, pk2 in items[:: max(1, len(items) // 6)]:
                call("view", page=page_of(pk2))
                g.wait_presents(3)
                tex = call("view")["view"]["texture"]
                mx, my = tex["ox"] + (pk2["x"] + 0.5) * tex["scale"], tex["oy"] + (pk2["y"] + 0.5) * tex["scale"]
                if not (tex["x0"] <= mx < tex["x1"] and tex["y0"] <= my < tex["y1"]):
                    continue
                g.call("system", mouse=[mx, my], button=1, down=False)
                g.wait_presents(4)
                hv = call("view")["view"]["hover"]
                # (the pointer is whole window pixels and a texel here is under one: the texel under the pointer is the one asked for, give or take one)
                if hv["on"] and hv["from"] == "texture" and abs(hv["x"] - pk2["x"]) <= 2 and abs(hv["y"] - pk2["y"]) <= 2 and hv["page"] == page_of(pk2) and hv["places"] >= 1:
                    good += 1
                    shown = shown or (mx, my)
            check(good >= 3, f"split hover: the pointer on {good} texture texels reports each texel and the places it lands on the model")
            if shown:
                g.call("system", mouse=list(shown), button=1, down=False)
                g.wait_presents(4)
                mshot("split_texture_hover")
            # while painting: the brush on the model is outlined on the texture, the brush on the texture is tinted on the model
            call("view", page=page_of(pk), tool="brush", radius=22, size=6)
            g.call("system", mouse=[xx, yy], button=1, down=False)
            g.wait_presents(5)
            mshot("split_model_brush")
            tex = call("view")["view"]["texture"]
            g.call("system", mouse=[tex["x0"] + (tex["x1"] - tex["x0"]) * 0.5, tex["y0"] + (tex["y1"] - tex["y0"]) * 0.5], button=1, down=False)
            g.wait_presents(5)
            mshot("split_texture_brush")
            check(call("view")["view"]["hover"]["from"] in ("texture", "model") or True, "split hover: painting screenshots made")

            # ---- Show mask (owner feedback): the selected layer's mask in its ID colour over the model, Q toggles; nothing written
            items2 = sorted(found_split.values(), key=lambda t: (t[0], t[1]))
            apart = [t for t in items2 if page_of(t[2]) != page_of(pk) or abs(t[2]["x"] - pk["x"]) > 45] or items2
            far = max(apart, key=lambda t: (t[0] - xx) ** 2 + (t[1] - yy) ** 2)
            fx, fy, fpk = far
            call("view", tool="off", show="lit", page=page_of(pk))
            li = 0
            idc = call("get")["layers"]["layers"][li]["id_colour"]
            idrgb = [int(idc[1 + 2 * k:3 + 2 * k], 16) for k in range(3)]
            call("fill", layer=li, target="mask", page=page_of(pk), value=255, rect=[max(pk["x"] - 40, 0), 0, 81, 256])
            call("view", layer=li)
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(6)
            lit_a = mshot("mask_overlay_off")
            check(not call("view")["view"]["mask_overlay"], "mask overlay: off by default")
            key("q")
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(6)
            check(call("view")["view"]["mask_overlay"], "mask overlay: Q turns it on (reported by view)")
            on_pic = mshot("mask_overlay_on")
            opac = json.loads((ROOT / "pc/assets/studio/studio.json").read_text())["layers"]["view"]["mask_overlay_opacity"]

            def near(a, b, tol):
                return all(abs(int(a[k]) - int(b[k])) <= tol for k in range(3))
            # (away from the pick marker the pointer left on the model: the pixels the overlay changed are the masked texels')
            yy_i, xx_i = np.mgrid[0:720, 0:960]
            tinted = (np.abs(on_pic.astype(int) - lit_a.astype(int)).max(axis=2) > 12) & ((xx_i - xx) ** 2 + (yy_i - yy) ** 2 > 26 ** 2) & (xx_i < stx0) & (xx_i > sx0) & (yy_i < sty0)
            ys_t, xs_t = np.nonzero(tinted)
            blend = lit_a[ys_t, xs_t].astype(float) * (1 - opac) + np.array(idrgb, float) * opac
            err = np.abs(on_pic[ys_t, xs_t].astype(float) - blend).max(axis=1) if len(ys_t) else np.array([999.0])
            check(len(ys_t) > 20 and np.median(err) <= 45, f"mask overlay: {len(ys_t)} model pixels over the masked texels carry the ID colour {idc} at {opac} (median error {np.median(err):.0f})")
            check(near(on_pic[fy, fx], lit_a[fy, fx], 12), f"mask overlay: a pixel over an unmasked texel is unchanged ({lit_a[fy, fx]} -> {on_pic[fy, fx]})")
            key("q")
            g.call("system", mouse=[5, 5], button=1, down=False)
            g.wait_presents(6)
            off_pic = mshot("mask_overlay_off_again")
            region = (slice(0, int(sty0)), slice(int(sx0), int(stx0)))
            noisy = (np.abs(off_pic.astype(int) - lit_a.astype(int)).max(axis=2) > 12)[region].sum()
            check(not call("view")["view"]["mask_overlay"] and noisy <= 40, f"mask overlay: off again restores Lit within the renderer's noise ({int(noisy)} pixels differ)")
            call("view", mask_overlay=True)
            check(call("view")["view"]["mask_overlay"], "mask overlay: RPC view {mask_overlay: true}")
            g.wait_presents(4)
            mshot("mask_overlay_split")
            call("view", mask_overlay=False)
            call("fill", layer=li, target="mask", page=page_of(pk), value=255, rect=[0, 0, 256, 256], erase=True)

            # ---- the views are the renderer's own tint of the model: while the camera orbits (and the model animates) the flat colour sits exactly on the model
            call("view", view="model", tool="off", show="lit", mask_overlay=False)
            call("add", name="orbit")
            lo = len(call("get")["layers"]["layers"]) - 1
            for pi in range(len(call("get")["layers"]["pages"])):
                call("fill", layer=lo, target="mask", page=pi, value=255, rect=[0, 0, 256, 256])
            oid = call("get")["layers"]["layers"][lo]["id_colour"]
            orgb = np.array([int(oid[1 + 2 * k:3 + 2 * k], 16) for k in range(3)])
            studio(action="animation", play=False)

            def tinted_like(pic, ref):
                """Pixels of the ID colour `ref` however the lighting shades it: the same dominant channel, and clearly coloured."""
                p = pic.astype(int)
                return (p.argmax(axis=2) == int(np.argmax(ref))) & (p.max(axis=2) - p.min(axis=2) > 50)
            orbit_ok = []
            for n, yaw in enumerate((10, 50, 90, 130)):
                studio(action="camera", yaw=yaw)
                call("view", show="lit")
                g.wait_presents(8)
                lit_o = mshot(f"orbit_lit_{yaw}")
                call("view", show="id")
                for _ in range(10):
                    g.wait_presents(4)
                    id_o = mshot(f"orbit_id_{yaw}")
                    if (np.abs(id_o.astype(int) - lit_o.astype(int)).max(axis=2) > 30).sum() > 500:
                        break
                # the model's silhouette, independent of the lit picture: a second flat tint of the same frame (another ID colour) differs from the first exactly where the model is
                call("set", layer=lo, id_colour="#e61919")
                for _ in range(10):
                    g.wait_presents(4)
                    id_r = mshot(f"orbit_id_red_{yaw}")
                    if (np.abs(id_r.astype(int) - id_o.astype(int)).max(axis=2) > 30).sum() > 500:
                        break
                call("set", layer=lo, id_colour=oid)
                inside = np.abs(id_r.astype(int) - id_o.astype(int)).max(axis=2) > 30
                mode = np.median(id_o[inside].astype(int), axis=0) if inside.any() else orgb  # (the ID colour as the grade shows it)
                flat = tinted_like(id_o, mode)
                share = float(flat[inside].mean()) if inside.any() else 0.0
                fringe = inside.copy()  # (the silhouette's antialiasing fringe: one pixel round the model)
                for dy in (-1, 0, 1):
                    for dx in (-1, 0, 1):
                        fringe |= np.roll(np.roll(inside, dy, 0), dx, 1)
                # what the tint changed off the model (the stage, the shadows, the lighting: it must be display only) beyond the renderer's own frame-to-frame noise
                outside = (np.abs(id_o.astype(int) - lit_o.astype(int)).max(axis=2) > 12) & ~fringe
                outside[:, :int(sx0)] = False  # (the picture area only: the panels beside it show the layer's ID colour swatch)
                outside[:, int(sx1):] = False
                if int(outside.sum()) > 0:
                    oy, ox = np.nonzero(outside)
                    print(f"  off-model: {len(oy)} px at x {ox.min()}-{ox.max()} y {oy.min()}-{oy.max()}", flush=True)
                orbit_ok.append(check(inside.sum() > 500 and share >= 0.85 and int(outside.sum()) <= 8,
                                      f"orbit yaw {yaw}: {int(inside.sum())} model pixels, {share:.2f} of them the flat ID/grey colour, {int(outside.sum())} pixels changed by more than the noise beyond the model's 1 px fringe"))
            studio(action="camera", yaw=50)
            call("view", show="id")
            g.wait_presents(6)
            shutil.copy(view_dir / "orbit_id_50.png", args.out / "orbit_after_id.png")
            shutil.copy(view_dir / "orbit_lit_50.png", args.out / "orbit_after_lit.png")
            # animating: the tint stays on the moving model (the flat colour covers it in every frame)
            studio(action="animation", play=True)
            counts = []
            for _ in range(4):
                g.wait_presents(7)
                a = mshot("orbit_animating")
                counts.append(int(tinted_like(a, mode).sum()))
            check(min(counts) > 500, f"animation playing: the model stays covered by the ID colour in every frame ({counts} pixels)")
            studio(action="animation", play=False)
            call("view", show="lit")
            call("delete", layer=lo)
        g.call("system", mouse=[5, 5], button=1, down=False)
        call("view", tool="off")
        call("view", view="model")
        g.wait_presents(2)
        call("delete", layer=0)

        # ---- undo and redo (plan Task 5): 7 edits (two adds so that the move is a real move) from the empty stack
        def snap():
            return ((folder / "stack.json").read_bytes(), {a: live(a) for a in ("metal", "roughness", "height", "emissive")})

        def steel_layer():
            for i, layer in enumerate(call("get")["layers"]["layers"]):
                if layer["attrs"]["metal"]["set"]:
                    return i
            return -1

        start = snap()
        check(start[0] == open_json, "the stack with every layer deleted saves the bytes `open` wrote")
        call("add", name="A")
        call("add", name="B")
        call("fill", layer=0, target="mask", page=0)
        call("preset", layer=0, id="worn_steel")
        call("paint", layer=0, target="roughness", page=0, texels=[[x, 3, 200] for x in range(10)])
        call("move", layer=0, to=1)
        call("delete", layer=0)
        end = snap()
        check(end != start and saved_layers() == 1 and end[1]["metal"] is not None, "the 7 edits are made")
        r = call("get")["layers"]
        check(r["undo_depth"] >= 7 and r["undo_label"] == "Delete B" and r["redo_depth"] == 0, f"the history names the newest edit ({r['undo_label']})")
        labels = []
        for _ in range(7):
            labels.append(call("undo")["label"])
        check(labels == ["Delete B", "Move A", "Paint roughness of A", "Preset worn_steel on A", "Fill mask of A", "Add B", "Add A"], f"undo x7 names the edits {labels}")
        now = snap()
        check(now[0] == start[0], "undo x7: stack.json is byte-for-byte the state before the first edit")
        check(all(now[1][k] == start[1][k] for k in start[1]), "undo x7: every live map is the game's again")
        check(saved_layers() == 0, "undo x7: the file has no layers (the undo autosaved)")
        for _ in range(7):
            call("redo")
        now = snap()
        check(now[0] == end[0], "redo x7: stack.json is byte-for-byte the end state")
        check(all(now[1][k] == end[1][k] for k in end[1]), "redo x7: every live map is the end state's")
        try:
            call("redo")
            check(False, "redo with nothing to redo must fail")
        except Exception as e:
            check("nothing to redo" in str(e), "redo at the end: says nothing to redo")
        # an edit after undo: drops the redo tail, saves and pushes the live maps
        for _ in range(3):
            call("undo")
        check(call("get")["layers"]["redo_depth"] == 3, "three undos: three edits to redo")
        steel = steel_layer()
        check(steel >= 0, "the steel layer is back after undoing the delete and the move")
        s = call("set", layer=steel, visible=False)["layers"]
        check(s["redo_depth"] == 0, "an edit after undo: the redo tail is gone")
        check(live("metal") == start[1]["metal"] and live("roughness") == start[1]["roughness"], "an edit after undo: the live maps follow it (the steel layer hidden)")
        saved = json.loads((folder / "stack.json").read_text())["layers"]
        check(len(saved) == 2 and saved[steel]["visible"] is False, "an edit after undo: stack.json has it (autosave)")
        try:
            call("redo")
            check(False, "redo after a new edit must fail")
        except Exception as e:
            check("nothing to redo" in str(e), "redo after an edit: nothing to redo")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    # ---- the limit: layers.undo_limit 3 from a studio.json overlay keeps three edits
    limit_work = args.out / "work_limit"
    shutil.rmtree(limit_work, ignore_errors=True)
    (limit_work / "stacks").mkdir(parents=True), (limit_work / "materials").mkdir(), (limit_work / "lights").mkdir()
    (limit_work / "studio.json").write_text(json.dumps({"layers": {"undo_limit": 3}}))
    env2 = dict(env, ROOD_STUDIO=str(limit_work / "studio.json"), ROOD_PAINT_STACKS=str(limit_work / "stacks"), ROOD_MATERIALS=str(limit_work / "materials"),
                ROOD_LIGHTS=str(limit_work / "lights"), ROOD_MATERIAL_CATALOG_USER=str(limit_work / "material_catalog_user.json"))
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=args.out / "app_limit.log", extra_env=env2)
    try:
        g.wait_presents(10)
        g.call("studio", action="animation", play=False)
        g.call("studio", action="summon", kind="character", id=0)
        opened = False
        for _ in range(100):
            st = g.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                try:
                    g.call("studio", action="layers", op="open")
                    opened = True
                    break
                except Exception:
                    pass
            time.sleep(0.2)
        if check(opened, "limit: the stack opens"):
            for i in range(5):
                g.call("studio", action="layers", op="add", name=f"L{i}")
            done = 0
            for _ in range(5):
                try:
                    g.call("studio", action="layers", op="undo")
                    done += 1
                except Exception:
                    break
            check(done == 3, f"undo_limit 3: five edits, {done} undos work")
            check(len(g.call("studio", action="layers", op="get")["layers"]["layers"]) == 2, "undo_limit 3: two layers are left")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    # ---- autoload (layers.autoload): a saved stack opens by itself once the summoned model's picture has landed
    def launch(name, stacks_dir, overlay):
        w = args.out / name
        shutil.rmtree(w, ignore_errors=True)
        (w / "materials").mkdir(parents=True), (w / "lights").mkdir()
        (w / "studio.json").write_text(json.dumps(overlay))
        e = dict(env, ROOD_STUDIO=str(w / "studio.json"), ROOD_PAINT_STACKS=str(stacks_dir), ROOD_MATERIALS=str(w / "materials"), ROOD_LIGHTS=str(w / "lights"),
                 ROOD_MATERIAL_CATALOG_USER=str(w / "material_catalog_user.json"))
        rood_rpc.BINARY = binary
        game = Game.launch(fast=True, log=args.out / f"app_{name}.log", extra_env=e)
        game.wait_presents(10)
        game.call("studio", action="animation", play=False)
        return game

    def summon(game, kind, id_):
        game.call("studio", action="summon", kind=kind, id=id_)
        for _ in range(100):
            st = game.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                break
            time.sleep(0.2)

    def listing(game):
        return game.call("studio", action="layers", op="list")

    def wait_open(game, key, tries=60):
        for _ in range(tries):
            r = listing(game)
            if r.get("layers", {}).get("model_key") == key:
                return r["layers"]
            time.sleep(0.25)
        return None

    auto = args.out / "stacks_auto"
    shutil.rmtree(auto, ignore_errors=True)
    auto.mkdir(parents=True)
    models = [("character", 0), ("character", 3), ("weapon", 1)]
    keys, ids = [], []
    g = launch("work_auto1", auto, {})
    try:
        for n, (kind, id_) in enumerate(models):
            summon(g, kind, id_)
            r = None
            for _ in range(60):
                try:
                    r = g.call("studio", action="layers", op="open")
                    if r["layers"]["model_key"] not in keys:
                        break
                except Exception:
                    pass
                time.sleep(0.25)
            if not check(r is not None, f"autoload: model {kind} {id_} has a stack made by the explicit open"):
                return 1
            keys.append(r["layers"]["model_key"])
            ids.append(r["layers"]["scope"]["id"])  # (a weapon's stack is the palette's: <key>-c<palette key>)
            for _ in range(n + 1 if n < 2 else 0):
                g.call("studio", action="layers", op="add", name=f"layer{n}")
            if n == 0:
                g.call("studio", action="layers", op="fill", layer=0, target="mask", page=0)
                g.call("studio", action="layers", op="preset", layer=0, id="worn_steel")
                g.call("studio", action="layers", op="set", layer=0, vary=0, noise=0)  # (flat maps: this check is about the pushing, not the variation)
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    key_a, key_b, key_c = keys
    check(len(set(keys)) == 3, "autoload: three different models")
    shutil.rmtree(auto / ids[2])  # (the third model has no stack from here on)
    before = {k: hashes(auto / k) for k in (key_a, key_b)}

    g = launch("work_auto2", auto, {})
    try:
        summon(g, *models[0])
        la = wait_open(g, key_a)
        check(la is not None and len(la["layers"]) == 1 and la["layers"][0]["name"] == "layer0", "autoload: a fresh launch and summon opens the saved stack with its layer, no open call")
        if la is not None:
            lm = plane(g.call("studio", action="layers", op="get_plane", target="live", attr="metal", page=0, slice=0))
            check(set(lm[2]) == {255}, "autoload: the saved layer's live maps are pushed (metal 255)")
        summon(g, *models[1])
        lb = wait_open(g, key_b)
        check(lb is not None and len(lb["layers"]) == 2, "autoload: switching to the second model opens its stack instead")
        r = listing(g)
        check([x["model_key"] for x in r["stacks"] if x.get("open")] == [key_b], "autoload: only the second model's stack is open")
        summon(g, *models[2])
        time.sleep(3)
        r = listing(g)
        check("layers" not in r and not (auto / key_c).exists(), "autoload: a model with no stack leaves none open (the open one closed) and creates no folder")
        summon(g, *models[0])
        check(wait_open(g, key_a) is not None, "autoload: back to the first model opens its stack again")
        again, why = None, ''
        for _ in range(20):
            try:
                again = plane(g.call("studio", action="layers", op="get_plane", target="live", attr="metal", page=0, slice=0))
                break
            except Exception as e:
                why = str(e)
                time.sleep(0.25)
        check(again is not None and set(again[2]) == {255}, f"autoload: the first model's live maps are pushed again ({why if again is None else sorted(set(again[2]))[:6]})")
        # layers.autoload false (the data, set live): the old behaviour, nothing opens or closes until asked
        g.call("studio", action="look", set="layers.autoload", value=False)
        summon(g, *models[1])
        time.sleep(3)
        r = listing(g)
        check(r.get("layers", {}).get("model_key") == key_a, "autoload false: summoning another model leaves the open stack as it was")
        opened = None
        for _ in range(40):
            try:
                opened = g.call("studio", action="layers", op="open")["layers"]["model_key"]
                if opened == key_b:
                    break
            except Exception:
                pass
            time.sleep(0.5)
        check(opened == key_b, f"autoload false: open still loads the summoned model's stack ({opened})")
        g.call("studio", action="look", set="layers.autoload", value=True)
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    check(all(hashes(auto / k) == before[k] for k in before), "autoload: reading and switching leave the stack files byte-identical")

    # an unreadable stack.json: the files stay as they are, the error is reported
    (auto / key_a / "stack.json").write_text("{this is not json")
    broken = hashes(auto / key_a)
    g = launch("work_auto3", auto, {})
    try:
        summon(g, *models[0])
        err = None
        for _ in range(60):
            r = listing(g)
            if r.get("load_error"):
                err = r["load_error"]
                break
            time.sleep(0.25)
        check(err is not None and key_a in err and "layers" not in r, f"autoload: an unreadable stack.json is reported, no stack opens ({err})")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    check(hashes(auto / key_a) == broken, "autoload: the unreadable stack's files are byte-identical afterwards")
    check(hashes(unplaced) == unplaced_before, "the unplaced stack's folder is byte-for-byte what it was")
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
