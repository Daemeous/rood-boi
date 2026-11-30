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
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(stacks),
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
            call("view", mode="id")
            check(False, "view mode id is not built yet")
        except Exception as e:
            check("Task 9" in str(e), "view mode id: says it is not built yet")
        g.call("studio", action="layers", op="view", view="model", tool="off")
        call("delete", layer=0)
        check(saved_layers() == 0, "the view test layer is gone: no layers")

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
    check(hashes(unplaced) == unplaced_before, "the unplaced stack's folder is byte-for-byte what it was")
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
