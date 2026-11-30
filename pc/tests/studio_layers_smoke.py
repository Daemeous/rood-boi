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

        call("delete", layer=1)
        check(saved_layers() == 1, "delete: stack.json has one layer")
        call("delete", layer=0)
        check(saved_layers() == 0, "delete: no layers left")
        check(live("metal") == before["metal"] and live("roughness") == before["roughness"], "every layer deleted: the live maps are the game's again")
        for op, kw in (("undo", {}), ("bake", {})):
            try:
                call(op, **kw)
                check(False, f"{op}: not built yet, must say so")
            except Exception as e:
                check("not built yet" in str(e), f"{op}: says it is not built yet ({str(e)[:60]})")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    check(hashes(unplaced) == unplaced_before, "the unplaced stack's folder is byte-for-byte what it was")
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
