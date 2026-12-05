#!/usr/bin/env python3
"""Save (the bake) of a material layer stack (pc/docs/plans/2026-11-29-material-layers-plan.md, Task 4): RPC `studio {action: layers, op: bake}`.

    python3 pc/tests/material_layers_bake_test.py [--out DIR]

rood-studio (temp trees for the stacks, the maps and the user catalog; the real pc/user is never touched) summons Ashley (character 0), opens her
stack, then:
  - bake_of_empty_stack_changes_nothing: a stack with no layer, or only a hidden one, bakes to no file and no catalog;
  - bake_matches_import: two layers are painted through the RPC and baked; separately a painter's package of the same model is exported from the same
    studio, its metallicroughness image is given the stack's evaluated roughness and metal (what a painter hands back), and paint_roundtrip.py's
    import runs into a second temp tree: the two trees hold the same map files (same pixels; the PNG encoders differ, so decoded pixels are compared,
    not bytes) and the same catalog entries (ignoring name and where);
  - bake_survives_rebake: a second bake (the layers include a Multiply) writes the maps the first wrote and no new catalog entry: the game layer is the
    stack's snapshot, not the previous bake.
Height is not compared with the import: a painter hands height back through an .aseprite layer only; the bake treats it as it does roughness.
Skips without the disc image."""
import argparse
import base64
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402
from material_stack_io_test import disc_present  # noqa: E402

PAGE = 256


def result_plane(call, page, attr):
    """The stack's evaluated map of `attr` on `page`, 256 x 256 (a reply holds at most 30000 texels: rows in bands)."""
    out = np.zeros((PAGE, PAGE), np.uint8)
    for y in range(0, PAGE, 100):
        rows = min(100, PAGE - y)
        p = call("get_plane", target="result", attr=attr, page=page, rect=[0, y, PAGE, rows])["plane"]
        out[y:y + rows] = np.frombuffer(base64.b64decode(p["data"]), np.uint8).reshape(rows, PAGE)
    return out


def tree(root):
    """{relative path: decoded pixels} of every map under a materials tree."""
    return {str(p.relative_to(root)): np.asarray(Image.open(p)) for p in sorted(root.rglob("*.png"))}


def entries(path):
    if not path.exists():
        return {}
    out = {}
    for e in json.loads(path.read_text()).get("entries", []):
        out[e["id"]] = {k: v for k, v in e.items() if k not in ("name", "where")}
    return out


def same_trees(a, b):
    return a.keys() == b.keys() and all(a[k].shape == b[k].shape and np.array_equal(a[k], b[k]) for k in a)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="material_layers_bake_")))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks, maps_a, maps_b = work / "stacks", work / "maps_a", work / "maps_b"
    for d in (stacks, maps_a, maps_b, work / "lights"):
        d.mkdir(parents=True)
    cat_a, cat_b = work / "catalog_a.json", work / "catalog_b.json"
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    common = {"ROOD_LIGHTS": str(work / "lights"), "ROOD_PAINT_PRESETS_USER": str(work / "no-user-presets.json"),
              "ROOD_MODEL_ALIASES": str(work / "no-aliases.json")}
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_STUDIO": str(work / "studio.json"),
           "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(stacks), "ROOD_SHIPPED_STACKS": str(stacks.parent / "no-shipped-stacks"), "ROOD_MATERIALS": str(maps_a),
           "ROOD_MATERIAL_CATALOG_USER": str(cat_a), **common}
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
        for _ in range(100):  # (the first picture lands)
            st = g.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                break
            time.sleep(0.2)
        # ---- the painter's package, exported before the model has a stack (a model with one refuses the per-channel export) and before
        # anything is baked (its seed is the game's maps)
        pkg = work / "pkg"
        exp_env = dict(os.environ, ROOD_MATERIALS=str(maps_b), ROOD_MATERIAL_CATALOG_USER=str(cat_b), **common)
        done = subprocess.run([sys.executable, str(ROOT / "pc/tools/paint_roundtrip.py"), "export", "model", "--model", "studio", "--game", g.path,
                               "--out", str(pkg)], env=exp_env, capture_output=True, text=True, timeout=600)
        if not check(done.returncode == 0 and (pkg / "seed.json").exists(), f"export: the studio's model as a paint package ({done.stdout[-300:]}{done.stderr[-300:]})"):
            return 1
        seed = json.loads((pkg / "seed.json").read_text())
        reply, last = None, ""
        for _ in range(100):
            st = g.call("studio")
            if st.get("item") and st["framed"] and st.get("models"):
                try:
                    reply = g.call("studio", action="layers", op="open")
                    break
                except Exception as e:  # (the first picture has not landed yet)
                    last = str(e)
            time.sleep(0.2)
        if not check(reply is not None, f"open: the summoned model's stack opens ({last})"):
            return 1

        def call(op, **kw):
            return g.call("studio", action="layers", op=op, **kw)
        pages = reply["layers"]["pages"]

        # ---- bake_of_empty_stack_changes_nothing
        r = call("bake")
        check(not list(maps_a.rglob("*")) and not cat_a.exists() and r["baked"]["maps"] == [], "bake_of_empty_stack_changes_nothing: no layer, no file, no catalog")
        call("add", name="hidden")
        call("fill", layer=0, target="mask", page=0)
        call("set", layer=0, attr="metal", flat=1.0)
        call("set", layer=0, visible=False)
        call("bake")
        check(not list(maps_a.rglob("*")) and not cat_a.exists(), "bake_of_empty_stack_changes_nothing: only a hidden layer, still no file and no catalog")
        call("delete", layer=0)

        # ---- two layers: steel over the whole model, then a Multiply on roughness over the left half
        call("add", name="steel")
        call("add", name="scuff")
        for pi in range(len(pages)):
            call("fill", layer=0, target="mask", page=pi)
            call("fill", layer=1, target="mask", page=pi, rect=[0, 0, 128, 256])
        call("set", layer=0, attr="metal", flat=1.0)
        call("set", layer=0, attr="roughness", flat=0.3)
        call("set", layer=1, attr="roughness", flat=0.5, blend="multiply")
        call("set", layer=1, blend="multiply")
        r = call("bake")
        first = tree(maps_a)
        first_cat = entries(cat_a)
        check(bool(first) and r["baked"]["maps"] and r["baked"]["entries"], f"bake: wrote {len(first)} maps and {len(first_cat)} catalog entries")
        check(r["layers"]["dirty"] is False, "bake: the stack is clean after the bake")

        # ---- bake_matches_import: the painter's hand-back of the same evaluated maps
        missing = [p["label"] for p in pages if p["label"] not in seed["labels"]]
        if not check(not missing, f"export: every stack page is a label of the package ({missing} / {list(seed['labels'])})"):
            return 1
        for p_index, p in enumerate(pages):
            name = p["label"]
            image = pkg / seed["labels"][name]["files"]["metallicroughness"]
            px = np.asarray(Image.open(image).convert("RGB")).copy()
            px[..., 1] = result_plane(call, p_index, "roughness")
            px[..., 2] = result_plane(call, p_index, "metal")
            Image.fromarray(px, "RGB").save(image)
        sys.path.insert(0, str(ROOT / "pc/tools"))
        for k, v in dict(exp_env).items():
            os.environ[k] = v
        import argparse as ap
        import paint_roundtrip as pr
        pr.run_import(ap.Namespace(dir=str(pkg), layer=str(maps_b), catalog=str(cat_b), normal_format="auto", keep_seed=False), say=lambda *_: None)
        imported = tree(maps_b)
        # (the import also writes height and the like only for what a painter changed: here roughness and metal)
        check(same_trees(first, imported), f"bake_matches_import: the same maps as the import of a painter's package (bake {sorted(first)[:3]}... {len(first)}, import {len(imported)})")
        if not same_trees(first, imported):
            for k in sorted(set(first) ^ set(imported))[:6]:
                print("   only in one:", k)
            for k in sorted(set(first) & set(imported)):
                if not np.array_equal(first[k], imported[k]):
                    print("   differs:", k)
                    break
        check(first_cat == entries(cat_b) and first_cat, f"bake_matches_import: the same catalog entries (ignoring name and where): {first_cat == entries(cat_b)}")
        if first_cat != entries(cat_b):
            for k in sorted(first_cat):
                print("   bake  :", first_cat[k], "\n   import:", entries(cat_b).get(k))
                break

        # ---- bake_survives_rebake
        call("bake")
        check(same_trees(first, tree(maps_a)) and entries(cat_a) == first_cat, "bake_survives_rebake: a second bake writes the same maps and no new entry")
        call("set", layer=1, opacity=0.5)
        call("set", layer=1, opacity=1.0)
        call("bake")
        check(same_trees(first, tree(maps_a)), "bake_survives_rebake: a Multiply edited and put back, baked again, is the first bake (the game layer is the snapshot)")
        call("delete", layer=1)
        call("delete", layer=0)
        call("bake")
        check(all((first.get(k) is not None) for k in tree(maps_a)), "bake after every layer is deleted: no map the first bake did not write")

        # ---- the glow colour (plan Task 8): a red emissive layer bakes emissive_rgb.png (RGB8) where it differs from the game layer
        call("add", name="glow")
        for pi in range(len(pages)):
            call("fill", layer=0, target="mask", page=pi)
        call("set", layer=0, attr="emissive", flat=1.0, emissive_rgb=[1, 0, 0])
        call("bake")
        reds = {k: v for k, v in tree(maps_a).items() if k.endswith("/emissive_rgb.png")}
        check(bool(reds) and all(v.ndim == 3 and v.shape[2] == 3 and (v[..., 0] == 255).any() and not v[..., 1:].any() for v in reds.values()),
              f"bake: a red glow layer writes emissive_rgb.png (RGB, red) beside the emissive map ({len(reds)} files)")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
