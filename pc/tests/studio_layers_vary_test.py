#!/usr/bin/env python3
"""Presets with variation: a layer's "Vary by texture" (pc/src/material_stack.cpp, pc/src/studio_layers.cpp, pc/assets/materials/paint-presets.json).

    python3 pc/tests/studio_layers_vary_test.py [--out DIR] [--weapon morning]

rood-studio (temp trees for the stacks, the maps, the user catalog and the user presets; the real pc/user is never touched) summons a weapon (the
Morning Star), opens its stack, covers every page with a layer and applies the shipped worn_steel preset:
  - the evaluated metal and roughness maps vary across the texels (they are not one flat value) and follow the texture's brightness: a dark texel is
    rougher and less metallic, a bright one smoother and more metallic (correlation with the texture's luminance, in the preset's directions);
  - the layer reports its range, vary and noise; vary 0 and noise 0 give the flat map exactly (the preset's flat values) and vary back gives the same
    maps as before (nothing random between evaluations);
  - a second bake writes the same map files as the first (the noise is seeded by the texture and the texel, not by time);
  - a user preset with no ranges gives a flat layer exactly as presets always did (no variation, no noise);
  - a stack file as format 1 wrote it (no vary, noise or range) loads and gives the flat maps.
Skips without the disc image."""
import argparse
import base64
import json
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
from material_layers_bake_test import result_plane, PAGE  # noqa: E402


def texture_plane(call, page):
    """The page's texture, PAGE x PAGE x 4 (r, g, b, a: a 255 opaque)."""
    out = np.zeros((PAGE, PAGE, 4), np.uint8)
    for y in range(0, PAGE, 32):
        rows = min(32, PAGE - y)
        p = call("get_plane", target="texture", page=page, rect=[0, y, PAGE, rows])["plane"]
        out[y:y + rows] = np.frombuffer(base64.b64decode(p["data"]), np.uint8).reshape(rows, PAGE, 4)
    return out


def corr(a, b):
    return float(np.corrcoef(a.astype(np.float64), b.astype(np.float64))[0, 1])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="studio_layers_vary_")))
    parser.add_argument("--weapon", default="morning")
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks, maps = work / "stacks", work / "maps"
    for d in (stacks, maps, work / "lights"):
        d.mkdir(parents=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    user_presets = work / "user-presets.json"
    user_presets.write_text(json.dumps({"presets": [{"id": "flat_test", "name": "Flat test", "colour": "#123456", "metal": 0.7, "roughness": 0.4}]}))
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_STUDIO": str(work / "studio.json"),
           "ROOD_STUDIO_NAMES": str(work / "no-names.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAINT_STACKS": str(stacks), "ROOD_SHIPPED_STACKS": str(stacks.parent / "no-shipped-stacks"),
           "ROOD_MATERIALS": str(maps), "ROOD_MATERIAL_CATALOG_USER": str(work / "catalog_user.json"), "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_PAINT_PRESETS_USER": str(user_presets), "ROOD_MODEL_ALIASES": str(work / "no-aliases.json")}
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
        listed = g.call("studio", action="list", kind="weapon", filter=args.weapon)
        items = listed.get("items") or listed.get("list") or listed.get("results") or []
        if not check(bool(items), f"list: a weapon named {args.weapon} ({str(listed)[:200]})"):
            return 1
        first = items[0]
        ident = first["id"] if isinstance(first, dict) else first

        def summon(i):
            g.call("studio", action="summon", kind="weapon", id=i)
            for _ in range(100):
                st = g.call("studio")
                if st.get("item") and st["item"]["id"] == i and st["framed"] and st.get("box"):
                    break
                time.sleep(0.1)

        summon(ident)

        def away_and_back():
            """Another model and then this one again: the open stack stays open for the same model, so only this reads the stack from its file."""
            key = call("get")["layers"]["model_key"]
            for target, want in ((1, False), (ident, True)):
                summon(target)
                for _ in range(100):
                    got = None
                    try:
                        got = opened()["model_key"]
                    except Exception:  # noqa: BLE001
                        pass
                    if got is not None and (got == key) == want:
                        break
                    time.sleep(0.2)

        def call(op, **kw):
            return g.call("studio", action="layers", op=op, **kw)

        def opened():
            last = ""
            for _ in range(150):
                st = g.call("studio")
                if st.get("item") and st["framed"] and st.get("models"):
                    try:
                        return call("open")["layers"]
                    except Exception as e:  # noqa: BLE001
                        last = str(e)
                time.sleep(0.2)
            raise RuntimeError(last)

        def maps_now(pages):
            return {(pi, a): result_plane(call, pi, a) for pi in range(pages) for a in ("metal", "roughness")}

        def same(a, b):
            return all(np.array_equal(a[k], b[k]) for k in a)

        reply = opened()
        pages = len(reply["pages"])
        tex, last = {}, ""
        for _ in range(60):
            try:
                tex = {pi: texture_plane(call, pi) for pi in range(pages)}
                break
            except Exception as e:  # noqa: BLE001
                last = str(e)
                time.sleep(0.2)
        if not check(len(tex) == pages, f"the pages' textures are readable ({pages} pages; {last})"):
            return 1
        call("add", name="worn")
        for pi in range(pages):
            call("fill", layer=0, target="mask", page=pi)
        reply = call("preset", layer=0, id="worn_steel")["layers"]
        layer = reply["layers"][0]
        rng_m, rng_r = layer["attrs"]["metal"].get("range"), layer["attrs"]["roughness"].get("range")
        check(rng_m and rng_r and layer["vary"] > 0 and layer["noise"] > 0 and layer["attrs"]["roughness"]["dir"] < 0 and layer["attrs"]["metal"]["dir"] > 0,
              f"worn_steel puts its ranges, vary and directions on the layer (metal {rng_m}, roughness {rng_r}, vary {layer['vary']}, noise {layer['noise']})")
        flat_m, flat_r = layer["attrs"]["metal"]["flat"], layer["attrs"]["roughness"]["flat"]
        varied = maps_now(pages)
        # ---- the maps vary and follow the texture
        lum, met, rou = [], [], []
        for pi in range(pages):
            opaque = tex[pi][..., 3] == 255
            t = tex[pi][..., :3].astype(np.float64) @ np.array([0.299, 0.587, 0.114])
            lum.append(t[opaque]), met.append(varied[(pi, "metal")][opaque]), rou.append(varied[(pi, "roughness")][opaque])
        lum, met, rou = np.concatenate(lum), np.concatenate(met), np.concatenate(rou)
        check(len(lum) > 200, f"the model's textures have opaque texels to look at ({len(lum)})")
        check(len(np.unique(met)) > 10 and len(np.unique(rou)) > 10 and met.std() > 8 and rou.std() > 8,
              f"worn_steel's metal and roughness vary across the texels (metal {met.min()}..{met.max()} sd {met.std():.1f}, roughness {rou.min()}..{rou.max()} sd {rou.std():.1f})")
        cm, cr = corr(lum, met), corr(lum, rou)
        check(cm > 0.3, f"a brighter texel is more metallic (correlation {cm:.2f})")
        check(cr < -0.3, f"a brighter texel is smoother (correlation {cr:.2f})")
        # ---- vary 0 and noise 0: the flat maps, exactly
        call("set", layer=0, vary=0, noise=0)
        flat = maps_now(pages)
        ok = all(len(np.unique(flat[(pi, a)][tex[pi][..., 3] == 255])) == 1 for pi in range(pages) for a in ("metal", "roughness"))
        check(ok and int(flat[(0, "metal")][tex[0][..., 3] == 255][0]) == round(flat_m * 255) and int(flat[(0, "roughness")][tex[0][..., 3] == 255][0]) == round(flat_r * 255),
              f"vary 0 and noise 0: flat metal {flat_m} and roughness {flat_r} on every texel")
        call("set", layer=0, vary=layer["vary"], noise=layer["noise"])
        check(same(maps_now(pages), varied), "the same vary and noise give the same maps again")
        # ---- no noise: still follows the texture (the vary part alone)
        call("set", layer=0, noise=0)
        smooth = maps_now(pages)
        check(not same(smooth, varied), "the noise changes the maps")
        call("set", layer=0, noise=layer["noise"])
        # ---- a second bake writes the same files
        call("bake")
        first = {str(p.relative_to(maps)): p.read_bytes() for p in sorted(maps.rglob("*.png"))}
        call("bake")
        second = {str(p.relative_to(maps)): p.read_bytes() for p in sorted(maps.rglob("*.png"))}
        check(bool(first) and first == second, f"a second bake writes the same map files ({len(first)} files)")
        # ---- the saved layer carries it, and a reopen gives the same maps
        stack_file = stacks / call("get")["layers"]["scope"]["id"] / "stack.json"
        sj = json.loads(stack_file.read_text())
        sl = sj["layers"][0]
        check(sj["format"] == 2 and sl["vary"] > 0 and sl["attrs"]["metal"]["range"] == rng_m and sl["attrs"]["roughness"]["dir"] == -1, "stack.json (format 2) holds vary, noise, ranges and directions")
        away_and_back()
        check(same(maps_now(pages), varied), "reopened from the file: the same maps")
        # ---- a preset with no ranges is flat as ever
        call("preset", layer=0, id="flat_test")
        layer = call("get")["layers"]["layers"][0]
        flatp = maps_now(pages)
        covered = {pi: tex[pi][..., 3] == 255 for pi in range(pages)}
        check(layer["vary"] == 0 and layer["noise"] == 0 and "range" not in layer["attrs"]["metal"], "a preset without ranges clears vary, noise and ranges")
        check(all(flatp[(pi, "metal")][covered[pi]].min() >= 178 and flatp[(pi, "metal")][covered[pi]].max() <= 179 and flatp[(pi, "roughness")][covered[pi]].min() >= 102 and flatp[(pi, "roughness")][covered[pi]].max() <= 102 for pi in range(pages)),
              "a preset without ranges: every texel has its flat metal 0.7 and roughness 0.4, as before")
        # ---- the set op takes vary, noise, range, dir by hand
        call("set", layer=0, attr="metal", range=[0.2, 0.9], dir=1)
        call("set", layer=0, vary=1)
        hand = maps_now(pages)
        m2 = np.concatenate([hand[(pi, "metal")][covered[pi]] for pi in range(pages)])
        check(m2.min() < round(0.4 * 255) and m2.max() > round(0.7 * 255) and corr(lum, m2) > 0.3, f"set: a hand-made range follows the texture ({m2.min()}..{m2.max()})")
        # ---- a format 1 stack file (no vary, noise or range) loads flat
        call("preset", layer=0, id="worn_steel")
        path = stacks / call("get")["layers"]["scope"]["id"] / "stack.json"
        sj = json.loads(path.read_text())
        sj["format"] = 1
        for l in sj["layers"]:
            l.pop("vary", None), l.pop("noise", None)
            for st in l["attrs"].values():
                st.pop("range", None), st.pop("dir", None)
        path.write_text(json.dumps(sj))
        away_and_back()
        old = opened()
        l0 = old["layers"][0]
        oldm = maps_now(pages)
        check(l0["vary"] == 0 and l0["noise"] == 0 and "range" not in l0["attrs"]["metal"], f"a format 1 stack loads with no variation ({l0})")
        check(all(len(np.unique(oldm[(pi, a)][covered[pi]])) == 1 for pi in range(pages) for a in ("metal", "roughness")), "...and gives the flat maps as before")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    if failures:
        print(f"{len(failures)} failed")
        return 1
    print("studio_layers_vary: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
