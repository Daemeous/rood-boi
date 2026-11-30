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


def plane(reply):
    p = reply["plane"]
    return p["w"], p["h"], base64.b64decode(p["data"])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="studio_layers_")))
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
