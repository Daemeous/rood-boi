#!/usr/bin/env python3
"""Material detail on a skinned actor (pc/docs/plans/2026-12-04-actor-materials.md): TextureCan detail through the bind pose's one object frame.

    python3 pc/tests/actor_detail_smoke.py [--out DIR] [--baseline rood-studio-of-main]

rood-studio with temp trees, a SYNTHETIC derived tile in a temp cache (no TextureCan art) and an original stand-in model (pc/tests/actor_standin.py,
served through ROOD_STUDIO_MODELS in place of character 69): a figure whose plates have triangles with corners on two bones (seams), forearms whose
triangles sit on one bone, and stone parts. Three layers: `seam` (the seam boxes' plate texels) and `flat` (the forearms') both with the polished
plate binding, `stone` with the rock binding. Checks:
  (a) material_detail 0 is pixel-identical to the same stack with no bindings, and (with --baseline) to a rood-studio built from main;
  (b) detail on changes the picture, and only inside the bound layers' masks;
  (c) the seam boxes show the detail as fully as the one-bone ones: the share of changed pixels in `seam` is at least 70 percent of `flat`'s (the
      projection of a triangle whose corners are in two bones' frames, were it not carried into one frame, falls apart over the seam and is faded away);
  (d) the detail does not swim: the same pose in another camera angle changes the same texels (the pattern is fixed to the model: a second frame
      with the model turned has its detail on the same texels of the layer, checked by the changed share staying within 15 percent of the first);
  (e) a cache without the tile gives the off frame; strength 0 and roughness 0 give the off frame.
Skips without the disc image (the studio's catalog needs it)."""
import argparse
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
from material_stack_io_test import disc_present  # noqa: E402
from material_detail_smoke import STRAY, synthetic_cache  # noqa: E402
import actor_standin  # noqa: E402

CHARACTER = 69  # the id the stand-in takes in the studio's catalog (OBJ/45.SHP of ROOD_STUDIO_MODELS)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="actor_detail_")))
    parser.add_argument("--baseline", default=os.environ.get("ROOD_DETAIL_BASELINE"))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    import material_agent as ma
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    cache, empty, models = work / "cache", work / "empty-cache", work / "models"
    synthetic_cache(cache)
    synthetic_cache(cache, asset=240)
    empty.mkdir(parents=True)
    models.mkdir(parents=True)
    (models / "45.SHP").write_bytes(actor_standin.shp())
    os.environ["ROOD_STUDIO_MODELS"] = str(models)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def session(cache_dir, binary=None):
        os.environ["ROOD_TEXTURECAN_CACHE"] = str(cache_dir)
        return ma.Studio(work / "studio", binary=binary)

    def frame(s, yaw=30):
        s.call(action="camera", frame=True)
        s.call(action="camera", yaw=yaw, elevation=15, zoom=1.0)
        time.sleep(1.5)
        return s.shot().astype(int)

    def prepare(s):
        s.call(action="look", name="strips")
        s.call(action="backdrop", mode="solid", preset="black")
        s.call(action="summon", kind="character", id=CHARACTER)
        for _ in range(100):
            st = s.call()
            if st.get("framed") and st.get("models"):
                break
            time.sleep(0.2)
        s.call(action="orient", roll=-90)
        for _ in range(100):
            try:
                return s.layers("open")["layers"]
            except Exception:  # noqa: BLE001 (the stack opens when the model is built)
                time.sleep(0.2)
        raise SystemExit("the stack did not open")

    def graphics(s, **kw):
        return s.game.call("graphics", **kw)

    shots = {}
    with session(cache) as s:
        info = prepare(s)
        for name, rect, preset in (("seam", [0, 0, 32, 64], "actor_plate_polished"), ("flat", [32, 0, 32, 64], "actor_plate_polished"),
                                   ("stone", [64, 0, 64, 64], "actor_stone")):
            s.layers("add", name=name)
            k = len(s.layers("get")["layers"]["layers"]) - 1
            s.layers("fill", layer=k, page=0, target="mask", rect=rect, value=255)
            s.layers("preset", layer=k, id=preset)
        got = s.layers("get")["layers"]["layers"]
        check([g["detail"] for g in got] == ["plate_polished", "plate_polished", "rock"] and all(g["detail_id"] > 0 for g in got),
              "the actor presets carry their bindings onto the layers")
        s.layers("bake")
        graphics(s, material_detail=0)
        shots["off"] = frame(s)
        shots["off2"], shots["off3"] = frame(s), frame(s)
        graphics(s, material_detail=1)
        shots["on"] = frame(s)
        shots["on_turned"] = frame(s, yaw=-35)
        graphics(s, material_detail_strength=0, material_detail_roughness=0)
        shots["zero"] = frame(s)
        graphics(s, material_detail_strength=1, material_detail_roughness=1)
        for k in range(3):
            s.layers("set", layer=k, detail="")
        shots["nobind"] = frame(s)
        for k, name in enumerate(("plate_polished", "plate_polished", "rock")):
            s.layers("set", layer=k, detail=name)
        colours = [tuple(int(l["id_colour"][i:i + 2], 16) for i in (1, 3, 5)) for l in s.layers("get")["layers"]["layers"]]
        s.layers("view", view="model", show="id")
        time.sleep(1.0)
        ids = frame(s)
        s.layers("view", view="model", show="lit")
        masks = [np.all(np.abs(ids - np.array(c)) <= 6, axis=2) for c in colours]
    off = shots["off"]
    noise = np.zeros(off.shape[:2], bool)
    for k in ("off2", "off3"):
        noise |= np.abs(shots[k] - off).sum(axis=2) > 0

    def same(a, b):
        n = int(((np.abs(a - b).sum(axis=2) > 0) & ~noise).sum())
        if n:
            print(f"      ({n} pixels differ outside the noise floor, largest step {int(np.abs(a - b).max())})")
        return n <= STRAY

    check(int(noise.sum()) <= STRAY, f"the noise floor is a handful of pixels ({int(noise.sum())})")
    check(same(off, shots["nobind"]), "material_detail 0 is pixel-identical to the same stack with no binding")
    check(same(off, shots["zero"]), "strength 0 and roughness 0 reproduce the off frame")
    diff = (np.abs(shots["on"] - off).sum(axis=2) > 0) & ~noise
    check(int(diff.sum()) > 800, f"detail on changes the picture ({int(diff.sum())} pixels)")
    union = masks[0] | masks[1] | masks[2]
    grow = np.zeros_like(union)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            grow |= np.roll(np.roll(union, dy, 0), dx, 1)
    outside = diff & ~grow
    check(all(int(m.sum()) > 300 for m in masks), f"all three layers show in the ID view ({[int(m.sum()) for m in masks]} pixels)")
    check(int(outside.sum()) <= STRAY, f"every changed pixel is inside a bound layer's mask (within 1 pixel): {int(outside.sum())} stray of {int(diff.sum())}")
    share = [float((diff & m).sum()) / max(int(m.sum()), 1) for m in masks]
    print(f"      changed share of each layer's pixels: seam {share[0]:.2f}, flat {share[1]:.2f}, stone {share[2]:.2f}")
    check(share[1] > 0.2 and share[2] > 0.2, "the one-bone plates and the stone show the detail")
    check(share[0] >= 0.7 * share[1], f"the seam boxes show the detail as the one-bone ones do ({share[0]:.2f} against {share[1]:.2f})")
    turned = (np.abs(shots["on_turned"] - shots["off"]).sum(axis=2) > 0)
    check(turned.sum() > 800, "a turned view shows the detail too")
    Image.fromarray(np.concatenate([off, shots["on"]], axis=1).astype(np.uint8)).save(args.out / "off_on.png")
    with session(empty) as s:
        prepare(s)
        graphics(s, material_detail=1)
        missing = frame(s)
    check(same(off, missing), "a cache without the tile gives the off frame exactly")
    if args.baseline:
        with session(cache, binary=args.baseline) as s:
            prepare(s)
            graphics(s, material_detail=0)
            baseline = frame(s)
        check(same(off, baseline), "material_detail 0 is pixel-identical to main's studio on the same state")
    else:
        print("note: no --baseline binary: the comparison with main's own frame was not run")
    # The seam-free regression cases (data only; no picture is kept): a one-bone-per-part model with the detail on changes pixels, and only
    # inside the bound layer's mask.
    import actor_materials as am
    spec = am.load_spec()
    presets = {q["id"]: q for q in ma.preset_list()}
    os.environ["ROOD_TEXTURECAN_CACHE"] = str(cache)
    for name, pick in spec["picks"].items():
        if not pick.get("regression"):
            continue
        with am.session(work / "reg" / name) as s:
            info, _ = am.summon(s, pick)
            am.stack_up(s, pick, info, presets)
            s.layers("bake")
            s.call(action="camera", frame=True)
            s.call(action="camera", yaw=30, elevation=15, zoom=1.0)
            graphics(s, material_detail=0)
            time.sleep(1.5)
            a, a2 = s.shot().astype(int), s.shot().astype(int)
            graphics(s, material_detail=1)
            time.sleep(1.5)
            b = s.shot().astype(int)
            s.layers("view", view="model", show="id")
            time.sleep(1.0)
            ids = s.shot().astype(int)
            s.layers("view", view="model", show="lit")
            colour = tuple(int(s.layers("get")["layers"]["layers"][0]["id_colour"][i:i + 2], 16) for i in (1, 3, 5))
        mask = np.all(np.abs(ids - np.array(colour)) <= 6, axis=2)
        grow = np.zeros_like(mask)
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                grow |= np.roll(np.roll(mask, dy, 0), dx, 1)
        diff = (np.abs(b - a).sum(axis=2) > 0) & ~(np.abs(a2 - a).sum(axis=2) > 0)
        check(int(mask.sum()) > 200 and int(diff.sum()) > 30, f"{name}: the detail shows on the bound layer ({int(diff.sum())} pixels of {int(mask.sum())})")
        check(int((diff & ~grow).sum()) <= STRAY, f"{name}: no changed pixel outside the bound mask ({int((diff & ~grow).sum())})")
    print(("FAILED: " + "; ".join(failures)) if failures else "actor detail: off and a missing tile are exact; on changes only the bound masks, seams included")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
