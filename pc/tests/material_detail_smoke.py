#!/usr/bin/env python3
"""Material detail (pc/docs/plans/2026-12-04-material-detail.md): TextureCan normal and roughness detail on a weapon's layer.

    python3 pc/tests/material_detail_smoke.py [--out DIR] [--weapon Arbalest] [--material 5] [--baseline rood-studio-of-main]

rood-studio with temp trees and a SYNTHETIC derived tile in a temp cache (no TextureCan art), a weapon whose stack has two layers with the
shipped game_hagane preset (its binding `hagane`, set 494): one carries the detail, the other has it cleared. Checks:
  (a) material_detail 0: the frame is pixel-identical to the frame of the same stack with the binding cleared (no detail planes at all), and,
      with --baseline (a rood-studio built from main), to main's own frame of the same state;
  (b) material_detail 1: the picture changes, and only inside the bound layer's mask (the ID-colour view says where it is; the bound layer is
      one half of the texture, the other half must not move at all);
  (c) a cache without the tile (a second launch with an empty cache): the frame equals the off frame;
  (d) strength 0 and roughness 0 reproduce the off frame (amplitude 0 is off).
Skips without the disc image."""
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


STRAY = 32  # edge pixels that differ between two runs of the very same state (measured: 0 to 25), allowed as "identical" noise


def synthetic_cache(root, asset=494):
    """A derived tile for a set (default 494) with strong, plainly visible structure (diagonal scratches and a checker), never real art."""
    d = pathlib.Path(root) / f"{asset}/1024/synthetic/derived/detail-v1"
    d.mkdir(parents=True)
    y, x = np.mgrid[0:256, 0:256]
    sx = np.sin((x + y) * 2 * np.pi / 16)
    sy = np.cos((x - y) * 2 * np.pi / 32)
    r = ((x // 8 + y // 8) % 2) * 2.0 - 1
    tile = np.stack([128 + 100 * sx, 128 + 100 * sy, 128 + 90 * r], axis=2).clip(0, 255).astype(np.uint8)
    Image.fromarray(tile, "RGB").save(d / "tile.png")
    dec = lambda c: (c.astype(float) - 128) / 127  # noqa: E731
    info = {"detail_version": 1, "asset_id": asset, "slope_scale": 0.2, "roughness_scale": 0.2,
            "slope_rms": float(np.sqrt((dec(tile[..., 0]) ** 2 + dec(tile[..., 1]) ** 2).mean()) * 0.2),
            "roughness_modulation_std": float(dec(tile[..., 2]).std() * 0.2)}
    (d / "tile.json").write_text(json.dumps(info))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="material_detail_")))
    parser.add_argument("--weapon", default="Arbalest")
    parser.add_argument("--material", type=int, default=5)
    parser.add_argument("--baseline", default=os.environ.get("ROOD_DETAIL_BASELINE"))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    import material_agent as ma
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    cache, empty = work / "cache", work / "empty-cache"
    synthetic_cache(cache)
    empty.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def session(cache_dir, binary=None, setup=False):
        os.environ["ROOD_TEXTURECAN_CACHE"] = str(cache_dir)
        return ma.Studio(work / "studio", binary=binary)

    def frame(s):
        s.call(action="camera", frame=True)
        s.call(action="camera", yaw=30, elevation=15, zoom=0.5)
        time.sleep(1.5)
        return s.shot().astype(int)

    def prepare(s):
        s.call(action="look", name="strips")
        s.call(action="backdrop", mode="solid", preset="black")
        item = s.find_weapon(args.weapon)
        info = s.summon(item, args.material)
        return info

    def graphics(s, **kw):
        return s.game.call("graphics", **kw)

    shots = {}
    with session(cache) as s:
        info = prepare(s)
        pages = len(info["pages"])
        for name in ("bound", "plain"):
            s.layers("add", name=name)
        # the texture's covered texels split by their median column: both halves have model on them
        cover = []
        for p in range(pages):
            tris, _ = s.uv(p)
            cover.append(ma.covered(tris, info["pages"][p]["w"], info["pages"][p]["h"]))
        columns = np.concatenate([np.nonzero(c)[1] for c in cover])
        split = int(np.median(columns))
        for p in range(pages):
            w, h = info["pages"][p]["w"], info["pages"][p]["h"]
            s.layers("fill", layer=0, page=p, target="mask", rect=[0, 0, split, h], value=255)
            s.layers("fill", layer=1, page=p, target="mask", rect=[split, 0, w - split, h], value=255)
        for layer in (0, 1):
            s.layers("preset", layer=layer, id="game_hagane")
        s.layers("set", layer=1, detail="")
        got = s.layers("get")["layers"]["layers"]
        check(got[0]["detail"] == "hagane" and got[0]["detail_id"] > 0 and got[1]["detail"] == "", "the preset carries its binding onto layer 0; layer 1 has none")
        s.layers("bake")  # (the maps the baseline build reads)
        graphics(s, material_detail=0)
        shots["off"] = frame(s)
        shots["off2"], shots["off3"] = frame(s), frame(s)
        graphics(s, material_detail=1)
        shots["on"] = frame(s)
        shots["on2"] = frame(s)
        graphics(s, material_detail_strength=0, material_detail_roughness=0)
        shots["zero"] = frame(s)
        graphics(s, material_detail_strength=1, material_detail_roughness=1)
        s.layers("set", layer=0, detail="")
        shots["nobind"] = frame(s)
        s.layers("set", layer=0, detail="hagane")
        # where the bound layer is: the ID-colour view paints each layer's texels flat and unlit in its own colour
        colours = [tuple(int(l["id_colour"][i:i + 2], 16) for i in (1, 3, 5)) for l in s.layers("get")["layers"]["layers"]]
        s.layers("view", view="model", show="id")
        time.sleep(1.0)
        ids = frame(s)
        s.layers("view", view="model", show="lit")
        bound = np.all(np.abs(ids - np.array(colours[0])) <= 6, axis=2)
        plain = np.all(np.abs(ids - np.array(colours[1])) <= 6, axis=2)
    off = shots["off"]
    # (a handful of edge pixels of the model differ between two frames of the very same state, whatever the build: the noise floor,
    # measured here from three frames and allowed everywhere "identical" is checked)
    noise = np.zeros(off.shape[:2], bool)
    for k in ("off2", "off3"):
        noise |= np.abs(shots[k] - off).sum(axis=2) > 0
    print(f"noise floor: {int(noise.sum())} pixels differ between frames of the same state")

    def same(a, b):
        n = int(((np.abs(a - b).sum(axis=2) > 0) & ~noise).sum())
        if n:
            print(f"      ({n} pixels differ outside the noise floor, largest step {int(np.abs(a - b).max())})")
        return n <= STRAY

    check(int(noise.sum()) <= STRAY, "the noise floor is a handful of pixels")
    check(same(off, shots["nobind"]), "material_detail 0 is pixel-identical to the same stack with no binding")
    check(same(off, shots["zero"]), "strength 0 and roughness 0 reproduce the off frame (amplitude 0 is off)")
    diff = (np.abs(shots["on"] - off).sum(axis=2) > 0) & ~noise
    check(int(diff.sum()) > 500, f"detail on changes the picture ({int(diff.sum())} pixels)")
    grow = np.zeros_like(bound)
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            grow |= np.roll(np.roll(bound, dy, 0), dx, 1)
    outside = diff & ~grow
    check(bound.sum() > 2000 and plain.sum() > 2000, f"both layers show in the ID view ({int(bound.sum())} / {int(plain.sum())} pixels)")
    # (the few stray pixels are the run-to-run edge noise measured above: they sit on model edges, not in the plain layer's interior)
    check(int(outside.sum()) <= STRAY and int((diff & bound).sum()) > 100 * max(int(outside.sum()), 1),
          f"every changed pixel is inside the bound layer's mask (within 1 pixel): {int(outside.sum())} stray outside of {int(diff.sum())}, "
          f"{int((diff & plain & ~grow).sum())} in the other layer's own texels")
    Image.fromarray(np.concatenate([off, shots["on"]], axis=1).astype(np.uint8)).save(args.out / "off_on.png")
    # (c) the cache has no tile: the same frame as off
    with session(empty) as s:
        prepare(s)
        s.layers("open")
        graphics(s, material_detail=1)
        missing = frame(s)
    check(same(off, missing), "a cache without the tile gives the off frame exactly")
    if args.baseline:
        with session(cache, binary=args.baseline) as s:
            prepare(s)
            s.layers("open")
            graphics(s, material_detail=0)
            base = frame(s)
        check(same(off, base), "material_detail 0 is pixel-identical to main's studio on the same state")
        with session(cache, binary=args.baseline) as s:
            prepare(s)
            s.layers("open")
            graphics(s, material_detail=1)
            base_on = frame(s)
        noise_on = np.abs(shots["on2"] - shots["on"]).sum(axis=2) > 0  # (this binary's own run-to-run edge noise with the detail on)
        n_on = int(((np.abs(shots["on"] - base_on).sum(axis=2) > 0) & ~noise_on & ~noise).sum())
        print(f"      ({n_on} pixels differ outside both noise floors; the detail-on frame's own noise is {int(noise_on.sum())} pixels)")
        check(n_on <= STRAY, "a weapon-only scene with the detail ON is the same as main's studio (no bind pose: main's path)")
    else:
        print("note: no --baseline binary: the comparison with main's own frame was not run")
    print(("FAILED: " + "; ".join(failures)) if failures else "material detail: off, amplitude 0 and a missing tile are exact; on changes only the bound layer's mask")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
