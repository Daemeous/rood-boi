#!/usr/bin/env python3
"""Material layers per palette: a weapon's game materials (Wood, Hagane, ...) are palettes of one texture, and each has its own layers and bake
(pc/src/studio_layers.cpp scope; materials::find_object_match / entry_maps_object; pc/docs/Model_Studio.md, Material layers, Scope).

    python3 pc/tests/studio_layers_palette_test.py [--out DIR]

rood-studio (temp trees for the stacks, the maps and the user catalog; the real pc/user is never touched) summons the Broad Sword in two game
materials (model.weapon_material 1 Wood and 5 Hagane: palettes of one texture) and checks:
  - a new stack is for the material's palette (summary scope kind "palette" with the palette key; the stack folder is <model key>-c<palette key>);
  - a polished layer baked in Wood changes the Wood picture, writes maps under @m<model>-c<palette> and a catalog entry with that palette (clut);
  - the Hagane picture is still what it was before any work, and its stack is empty and its own;
  - Hagane baked with another look changes Hagane, and Wood still shows its own bake;
  - a stack made before palettes (copied from Wood's, with no palette: the stack folder <model key>, maps under @m<model>, an entry with no clut) opens
    as "All materials" and shows on both materials; copying it to Hagane (scope_copy) leaves the old stack and maps byte for byte as they were,
    makes Hagane's own stack, and then a change baked in Hagane leaves Wood on the all-materials look.
Skips without the disc image."""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from material_stack_io_test import disc_present  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

DAGGER, BROAD_SWORD = 1, 28
WOOD, HAGANE = 1, 5


def tree_hash(root):
    """A hash of every file under root (path and bytes), to show a tree was not touched."""
    h = hashlib.sha256()
    for p in sorted(pathlib.Path(root).rglob("*")):
        if p.is_file():
            h.update(str(p.relative_to(root)).encode())
            h.update(p.read_bytes())
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="studio_layers_palette_")))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary

    def launch(work):
        for d in (work / "stacks", work / "maps", work / "lights"):
            d.mkdir(parents=True, exist_ok=True)
        (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
        env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_STUDIO": str(work / "studio.json"),
               "ROOD_STUDIO_NAMES": str(work / "no-names.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(work / "stacks"), "ROOD_SHIPPED_STACKS": str(work / "no-shipped-stacks"),
               "ROOD_MATERIALS": str(work / "maps"), "ROOD_MATERIAL_CATALOG_USER": str(work / "catalog_user.json"), "ROOD_LIGHTS": str(work / "lights"),
               "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json"), "ROOD_MODEL_ALIASES": str(work / "no-aliases.json")}
        return Game.launch(fast=True, log=args.out / (work.name + ".log"), extra_env=env)

    class Session:
        def __init__(self, g, tag):
            self.g, self.tag = g, tag

        def studio(self, **kw):
            return self.g.call("studio", **kw)

        def layers(self, op, **kw):
            return self.g.call("studio", action="layers", op=op, **kw)

        def settle(self, ident):
            for _ in range(100):
                st = self.studio()
                if st.get("item") and st["item"]["id"] == ident and st["framed"] and st.get("box"):
                    break
                time.sleep(0.1)
            self.g.wait_presents(8)
            return self.studio()

        def material(self, material):
            """The Broad Sword shown alone in a game material (another model first: the summon of the same file again keeps its picture)."""
            self.studio(action="look", set="model.weapon_material", value=material)
            self.studio(action="summon", kind="weapon", id=DAGGER)
            self.settle(DAGGER)
            self.studio(action="summon", kind="weapon", id=BROAD_SWORD)
            self.settle(BROAD_SWORD)

        def opened(self):
            """Open the summoned model's stack (it can need the picture's uses a moment) and return the summary."""
            last = ""
            for _ in range(100):
                try:
                    return self.layers("open")["layers"]
                except Exception as e:  # noqa: BLE001
                    last = str(e)
                time.sleep(0.2)
            raise RuntimeError(last)

        def shot(self, name):
            time.sleep(1.5)
            p = args.out / f"{self.tag}_{name}.ppm"
            p.unlink(missing_ok=True)
            self.g.call("present_dump", path=str(p))
            rood_rpc.wait_for_file(p, 30)
            w, h, data = ppm(p)
            pic = np.frombuffer(data, np.uint8).reshape(h, w, 3).astype(np.int16)
            cols = self.studio()["app"]  # (the picture between the side columns: the panels' own text changes with the stack)
            return pic[:, int(cols["left"]["px"]) + 4:int(w - cols["right"]["px"]) - 4]

    def moved(a, b):
        d = np.abs(a - b).max(axis=2)
        return float((d > 8).sum())

    def polish(s, name, metal, rough):
        """One layer over every texel of every page with the given metal and roughness."""
        pages = s.layers("get")["layers"]["pages"]
        s.layers("add", name=name)
        for pi in range(len(pages)):
            s.layers("fill", layer=0, target="mask", page=pi)
        s.layers("set", layer=0, attr="metal", flat=metal)
        s.layers("set", layer=0, attr="roughness", flat=rough)

    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks, maps, cat = work / "stacks", work / "maps", work / "catalog_user.json"
    key = wood_key = hagane_key = None
    snap = {}
    g = launch(work)
    try:
        g.wait_presents(10)
        s = Session(g, "a")
        s.studio(action="animation", play=False)
        s.studio(action="look", set="render.dither", value=0)
        s.studio(action="look", name="flat")
        s.studio(action="backdrop", mode="solid", preset="black")
        # ---- before any work: each material's own picture
        s.material(WOOD)
        base_wood = s.shot("base_wood")
        s.material(HAGANE)
        base_hagane = s.shot("base_hagane")
        noise = moved(base_hagane, s.shot("base_hagane_again"))
        check(moved(base_wood, base_hagane) > noise + 500, f"the two materials are different palettes of the weapon ({int(moved(base_wood, base_hagane))} pixels differ, noise {int(noise)})")
        # ---- Wood: polished steel, saved
        s.material(WOOD)
        sw = s.opened()
        key = sw["model_key"]
        wood_key = sw["scope"]["palette_key"]
        check(sw["scope"]["kind"] == "palette" and len(wood_key) > 0 and sw["scope"]["id"] == f"{key}-c{wood_key}", f"a new stack is for the material's palette ({sw['scope']})")
        check("Wood" in sw["scope"]["label"], f"...and says which material ({sw['scope']['label']})")
        polish(s, "polished", 1.0, 0.1)
        wood_live = s.shot("wood_live")
        check(moved(base_wood, wood_live) > noise + 300, f"Wood: the polished layer changes the Wood picture ({int(moved(base_wood, wood_live))} pixels)")
        baked = s.layers("bake")["baked"]
        wood_baked = s.shot("wood_baked")
        folders = sorted(p.parent.name for p in maps.rglob("*.png"))
        check(bool(baked["maps"]) and folders and all(f == f"@m{key}-c{wood_key}" for f in folders), f"Wood: the maps are under @m<model>-c<palette> ({sorted(set(folders))})")
        catalog = json.loads(cat.read_text())
        text = json.dumps(catalog)
        check(wood_key in text and f"-c{wood_key}" in text, "Wood: the catalog entry carries the palette")
        check(moved(wood_live, wood_baked) < noise + 400, f"Wood: the baked look is the preview's ({int(moved(wood_live, wood_baked))} pixels differ)")
        # ---- Hagane: untouched, then its own
        s.material(HAGANE)
        sh = s.opened()
        hagane_key = sh["scope"]["palette_key"]
        check(hagane_key and hagane_key != wood_key and sh["scope"]["kind"] == "palette" and not sh["layers"], f"Hagane: its own empty stack ({sh['scope']['id']}, {len(sh['layers'])} layers)")
        check("Hagane" in sh["scope"]["label"], f"...labelled ({sh['scope']['label']})")
        hagane_after_wood = s.shot("hagane_after_wood")
        check(moved(base_hagane, hagane_after_wood) <= noise + 200, f"Hagane: still the picture it had before Wood was baked ({int(moved(base_hagane, hagane_after_wood))} pixels differ)")
        polish(s, "satin", 0.8, 0.55)
        s.layers("bake")
        hagane_baked = s.shot("hagane_baked")
        check(moved(base_hagane, hagane_baked) > noise + 300, f"Hagane: its own bake changes it ({int(moved(base_hagane, hagane_baked))} pixels)")
        folders = sorted(set(p.parent.name for p in maps.rglob("*.png")))
        check(folders == sorted([f"@m{key}-c{wood_key}", f"@m{key}-c{hagane_key}"]), f"two map folders, one per palette ({folders})")
        s.material(WOOD)
        s.opened()
        check(moved(wood_baked, s.shot("wood_after_hagane")) <= noise + 400, "Wood: still its own bake after Hagane's")
        check(sorted(p.name for p in stacks.iterdir() if p.is_dir()) == sorted([f"{key}-c{wood_key}", f"{key}-c{hagane_key}"]), "two stack folders, one per palette")
        # the legacy files, as they were made before palettes: Wood's, with no palette in them
        snap = {"key": key, "wood": wood_key, "hagane": hagane_key, "wood_baked": wood_baked, "hagane_base": base_hagane, "noise": noise}
        wood_pic = wood_baked
    finally:
        g.close()
    if failures:
        rood_rpc.BINARY = old_binary
        print(f"{len(failures)} failed")
        return 1

    # ---- the legacy files: Wood's stack, maps and entry without the palette
    work2 = args.out / "work2"
    shutil.rmtree(work2, ignore_errors=True)
    (work2 / "stacks").mkdir(parents=True)
    (work2 / "maps").mkdir(parents=True)
    shutil.copytree(stacks / f"{key}-c{wood_key}", work2 / "stacks" / key)
    sj = json.loads((work2 / "stacks" / key / "stack.json").read_text())
    sj.pop("palette_key", None)
    (work2 / "stacks" / key / "stack.json").write_text(json.dumps(sj))
    for folder in maps.rglob(f"@m{key}-c{wood_key}"):
        rel = folder.relative_to(maps).parent
        shutil.copytree(folder, work2 / "maps" / rel / f"@m{key}")
    cj = json.loads(cat.read_text())
    cj["entries"] = [e for e in cj["entries"] if e["id"].endswith(f"-c{wood_key}")]  # (Wood's only: Hagane had none before)

    def drop_clut(node):
        if isinstance(node, dict):
            if node.get("clut") == wood_key:
                node = dict(node)
                del node["clut"]
            return {k: drop_clut(v) for k, v in node.items()}
        if isinstance(node, list):
            return [drop_clut(v) for v in node]
        return node
    legacy_cat = drop_clut(json.loads(json.dumps(cj).replace(f"-c{wood_key}", "")))
    (work2 / "catalog_user.json").write_text(json.dumps(legacy_cat))
    check(wood_key not in json.dumps(legacy_cat), "(the legacy catalog has no palette in it)")
    g = launch(work2)
    try:
        g.wait_presents(10)
        s = Session(g, "b")
        s.studio(action="animation", play=False)
        s.studio(action="look", set="render.dither", value=0)
        s.studio(action="look", name="flat")
        s.studio(action="backdrop", mode="solid", preset="black")
        s.material(WOOD)
        sw = s.opened()
        check(sw["scope"]["kind"] == "all" and sw["scope"]["id"] == key and sw["scope"]["can_copy"], f"legacy: the stack made before palettes opens as All materials, copyable ({sw['scope']})")
        wood_legacy = s.shot("wood_legacy")
        check(moved(wood_pic, wood_legacy) <= noise + 500, f"legacy: it shows on Wood as the baked look did ({int(moved(wood_pic, wood_legacy))} pixels differ)")
        s.material(HAGANE)
        sh = s.opened()
        check(sh["scope"]["kind"] == "all" and sh["scope"]["id"] == key and sh["scope"]["can_copy"], "legacy: the same stack on Hagane")
        hagane_legacy = s.shot("hagane_legacy")
        check(moved(snap["hagane_base"], hagane_legacy) > noise + 300, f"legacy: it shows on Hagane too ({int(moved(snap['hagane_base'], hagane_legacy))} pixels differ from Hagane's own)")
        legacy_stack_hash = tree_hash(work2 / "stacks" / key)
        before = (None, tree_hash(work2 / "maps"), (work2 / "catalog_user.json").read_bytes())
        r = s.layers("scope_copy")["layers"]
        check(r["scope"]["kind"] == "palette" and r["scope"]["palette_key"] == hagane_key and not r["scope"]["can_copy"], f"copy: now Hagane's own stack ({r['scope']})")
        check((work2 / "stacks" / f"{key}-c{hagane_key}" / "stack.json").exists() and (work2 / "stacks" / key / "stack.json").exists(), "copy: both stack folders are there")
        check((tree_hash(work2 / "maps"), (work2 / "catalog_user.json").read_bytes()) == before[1:], "copy: the old maps and catalog are as they were")
        # change the copy and save it: Hagane's own look; Wood keeps the all-materials look
        s.layers("set", layer=0, attr="roughness", flat=0.9)
        s.layers("set", layer=0, attr="metal", flat=0.0)
        s.layers("bake")
        hagane_own = s.shot("hagane_own")
        check(moved(hagane_legacy, hagane_own) > noise + 300, f"copy: a change baked in Hagane shows on Hagane ({int(moved(hagane_legacy, hagane_own))} pixels)")
        s.material(WOOD)
        sw2 = s.opened()
        check(sw2["scope"]["kind"] == "all", f"copy: Wood opens the all-materials stack again ({sw2['scope']['label']})")
        check(moved(wood_legacy, s.shot("wood_after_copy")) <= noise + 400, "copy: Wood shows the all-materials look still")
        s.material(HAGANE)
        s.opened()
        check(moved(hagane_own, s.shot("hagane_again")) <= noise + 400, "copy: Hagane shows its own again")
        check(tree_hash(work2 / "stacks" / key) == legacy_stack_hash, "the all-materials stack's files are as they were at the end")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
