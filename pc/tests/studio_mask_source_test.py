#!/usr/bin/env python3
"""Exercise live generated masks using an original skinned stand-in."""
import argparse
import base64
import json
import os
import pathlib
import sys
import tempfile
import time

import numpy as np
from PIL import Image

from actor_standin import shp
from material_layers_bake_test import result_plane
from material_stack_io_test import disc_present

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from material_agent import Studio  # noqa: E402
from rood_rpc import RpcError  # noqa: E402


def prepare(studio):
    studio.call(action="summon", kind="character", id=69)
    deadline = time.monotonic() + 30
    error = ""
    while time.monotonic() < deadline:
        state = studio.call()
        if (state.get("item") or {}).get("id") == 69 and state.get("framed") and state.get("models"):
            try:
                return studio.layers("open")["layers"]
            except RpcError as exc:
                error = str(exc)
        time.sleep(0.1)
    raise AssertionError(f"the skinned stand-in did not load: {error}")


def source(studio, mode="get", **params):
    return studio.layers("mask_source", layer=0, mode=mode, **params)["mask_source"]


def ready(studio):
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        status = source(studio)
        assert status["state"] != "error", status
        if status["state"] == "ready":
            return status
        time.sleep(0.05)
    raise AssertionError(f"mask did not finish: {status}")


def png_bytes(folder):
    return {p.relative_to(folder): p.read_bytes() for p in folder.rglob("*.png")}


def check_generated_kinds(studio, stack_dir, coverage):
    patches = {
        "curvature": {"radius": 0.2},
        "thickness": {"rays": 1, "distribution": "grid"},
        "facing": {"direction": "custom", "x": 0.5, "y": 1},
        "gradient": {"axis": "x", "start": 0.2, "end": 0.8},
        "noise": {"variant": "cells", "seed": 22, "scale": 4, "octaves": 2},
        "cavity": {"radius": 0.15},
    }
    keys = set()
    for kind, patch in patches.items():
        source(studio, "set", kind=kind)
        status = ready(studio)
        stats = status["stats"]
        assert status["source"]["kind"] == kind and not status["cached"], status
        assert not status["source"]["adjust"]["invert"], status
        assert stats["texels_covered"] == coverage and stats["ms"] >= 0, status
        assert 0 <= stats["min"] <= stats["mean"] <= stats["max"] <= 1, status
        if kind == "facing":
            # The stand-in's axis-aligned sides share UVs, so facing can
            # average to the same value throughout the covered texels.
            assert 0 < stats["mean"] < 1, status
        else:
            assert stats["min"] < stats["mean"] < stats["max"], status
        key = status["cache_key"]
        assert key not in keys, status
        keys.add(key)
        cache = stack_dir / f"mask-{kind}-{key}.bin"
        stamp = cache.stat().st_mtime_ns
        rebuilt = source(studio, "rebuild")
        assert rebuilt["no_op"] and rebuilt["stats"] == stats, rebuilt

        source(studio, "set", adjust={"invert": True})
        inverted = ready(studio)
        assert inverted["cached"] and inverted["cache_key"] == key, inverted
        assert abs(inverted["stats"]["mean"] + stats["mean"] - 1) < 1e-6, inverted
        assert cache.stat().st_mtime_ns == stamp

        source(studio, "set", params=patch)
        changed = ready(studio)
        assert not changed["cached"] and changed["cache_key"] != key, changed
        print(f"ok: stand-in {kind} range [{stats['min']:.4f}, {stats['max']:.4f}], "
              f"cache reused for adjustments and invalidated for source params", flush=True)


def generated_rect(studio, rect):
    plane = studio.layers("get_plane", target="generated_mask", layer=0, page=0, rect=rect)["plane"]
    return np.frombuffer(base64.b64decode(plane["data"]), np.uint8).astype(float)


def check_combined_sources(studio, stack_dir, rect):
    noise = {"kind": "noise", "params": {"seed": 11, "scale": 16}, "adjust": {"levels": 5, "width": 0.25}}
    gradient = {"kind": "gradient", "params": {"axis": "x"}}
    source(studio, "set", source=noise)
    noise_status = ready(studio)
    grain = generated_rect(studio, rect)
    assert set(grain) <= {0, 64, 128, 191, 255} and len(set(grain)) > 1
    source(studio, "set", source=gradient)
    gradient_status = ready(studio)
    ramp = generated_rect(studio, rect)
    assert np.any(ramp > 0)

    studio.layers("set", layer=0, attr="height", flat=0.5)
    noise["params"]["height_from"] = "height"
    gradient.update(blend="screen", weight=0.4)
    source(studio, "set", sources=[noise, gradient])
    status = ready(studio)
    assert [entry["cache_key"] for entry in status["entries"]] == [
        noise_status["cache_key"], gradient_status["cache_key"]]
    assert source(studio, "rebuild")["no_op"]
    assert [entry["kind"] for entry in status["source"]] == ["noise", "gradient"]
    layer = json.loads((stack_dir / "stack.json").read_text())["layers"][0]
    assert "mask_source" not in layer and layer["mask_sources"] == status["source"]

    def expected(height):
        base = (grain / 255).astype(np.float32) * np.float32(height)
        other = (ramp / 255).astype(np.float32)
        screened = 1 - (1 - base) * (1 - other)
        combined = base + np.float32(0.4) * (screened - base)
        return np.floor((combined * 255).astype(float) + 0.5)

    np.testing.assert_array_equal(generated_rect(studio, rect), expected(0.5))
    studio.layers("fill", layer=0, page=0, target="height", rect=rect, value=255)
    changed = generated_rect(studio, rect)
    np.testing.assert_array_equal(changed, expected(1))
    assert np.any(changed != expected(0.5))
    assert ready(studio)["entries"] == status["entries"]
    print("ok: two-source screen blend, quantised noise, live painted height and raw cache reuse", flush=True)
    return status["source"], changed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=pathlib.Path)
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image for the studio runtime")
        return 0
    if args.out:
        args.out.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="studio_mask_source_", dir=args.out)).resolve()
    models = work / "models"
    models.mkdir()
    (models / "45.SHP").write_bytes(shp())
    os.environ["ROOD_STUDIO_MODELS"] = str(models)

    with Studio(work / "first", stacks=work / "stacks") as studio:
        stack = prepare(studio)
        stack_dir = studio.stacks / stack["scope"]["id"]
        assert len(stack["pages"]) == 1, stack
        x, y = stack["pages"][0]["slices"][0]["box"][:2]
        x, y = x + 4, y + 4
        area = np.s_[y:y + 52, x:x + 24]
        partial_area = np.s_[y:y + 4, x + 25:x + 27]
        base = result_plane(studio.layers, 0, "roughness")
        studio.layers("add", name="Synthetic cavity layer")
        studio.layers("set", layer=0, attr="roughness", flat=0)
        studio.layers("fill", layer=0, page=0, target="mask", rect=[x, y, 24, 52], value=255)
        studio.layers("fill", layer=0, page=0, target="mask", rect=[x + 25, y, 2, 4], value=128)
        old = result_plane(studio.layers, 0, "roughness")
        expected = base.copy()
        expected[area] = 0
        expected[partial_area] = np.floor(base[partial_area] * (1 - 128 / 255) + 0.5).astype(np.uint8)
        np.testing.assert_array_equal(old, expected)
        studio.layers("bake")
        legacy_bake = png_bytes(studio.maps)
        assert legacy_bake
        old_file = stack_dir / "stack.json"
        old_json = json.loads(old_file.read_text())
        assert "mask_source" not in old_json["layers"][0]
        # Use the legacy format as well as the legacy shape of the layer.
        old_json["format"] = 1

    with Studio(work / "legacy", stacks=work / "stacks") as studio:
        old_file.write_text(json.dumps(old_json))
        prepare(studio)
        assert source(studio)["state"] == "none"
        np.testing.assert_array_equal(result_plane(studio.layers, 0, "roughness"), old)
        studio.layers("bake")
        assert png_bytes(studio.maps) == legacy_bake
        print("ok: format-1 painted-only stack bakes identical PNG bytes after reload", flush=True)

        source(studio, "set", kind="ao")
        status = ready(studio)
        stats = status["stats"]
        assert not status["cached"] and stats["texels_covered"] > 0 and 0 <= stats["min"] < stats["max"] <= 1, status
        print(f"ok: stand-in AO bake {stats['ms']:.2f} ms, {stats['texels_covered']} covered texels, "
              f"mean {stats['mean']:.4f}, range [{stats['min']:.4f}, {stats['max']:.4f}]", flush=True)
        cache = stack_dir / f"mask-ao-{status['cache_key']}.bin"
        stamp = cache.stat().st_mtime_ns
        again = source(studio, "rebuild")
        assert again["no_op"] and again["stats"] == stats and cache.stat().st_mtime_ns == stamp, again

        # Compare actual baked roughness images as well as the full evaluated page.
        ao = result_plane(studio.layers, 0, "roughness")
        assert np.any(ao != old)
        np.testing.assert_array_equal(ao[old == base], old[old == base])
        p = studio.layers("get_plane", target="generated_mask", layer=0, page=0,
                          rect=[x + 25, y, 2, 4])["plane"]
        generated = np.frombuffer(base64.b64decode(p["data"]), np.uint8).reshape(4, 2).astype(float) / 255
        expected = np.floor(base[partial_area] * (1 - generated * (128 / 255)) + 0.5).astype(np.uint8)
        np.testing.assert_array_equal(ao[partial_area], expected)
        studio.layers("bake")
        ao_bake = png_bytes(studio.maps)
        assert ao_bake.keys() == legacy_bake.keys()
        for path, baked in ao_bake.items():
            assert baked != legacy_bake[path]
            with Image.open(studio.maps / path) as image:
                assert np.any(np.asarray(image))
        print("ok: Rebuild is a no-op and the generated mask changes only painted coverage", flush=True)

        source(studio, "set", adjust={"invert": True, "blur": 1})
        adjusted = ready(studio)
        assert adjusted["cached"] and adjusted["cache_key"] == status["cache_key"]
        assert cache.stat().st_mtime_ns == stamp
        final = result_plane(studio.layers, 0, "roughness")
        assert np.any(final != ao)
        recipe = json.loads(old_file.read_text())["layers"][0]["mask_source"]
        assert recipe == adjusted["source"]
        studio.layers("bake")
        final_bake = png_bytes(studio.maps)

    with Studio(work / "reload", stacks=work / "stacks") as studio:
        prepare(studio)
        reloaded = ready(studio)
        assert reloaded["source"] == recipe and reloaded["cached"] and reloaded["stats"] == adjusted["stats"], reloaded
        assert cache.stat().st_mtime_ns == stamp
        np.testing.assert_array_equal(result_plane(studio.layers, 0, "roughness"), final)
        studio.layers("bake")
        assert png_bytes(studio.maps) == final_bake
        print("ok: recipe, adjustments and bake round-trip with a disk cache hit", flush=True)
        check_generated_kinds(studio, stack_dir, stats["texels_covered"])
        rect = [x, y, 24, 52]
        combined_recipe, combined = check_combined_sources(studio, stack_dir, rect)

    with Studio(work / "combined_reload", stacks=work / "stacks") as studio:
        prepare(studio)
        status = ready(studio)
        assert status["source"] == combined_recipe and all(entry["cached"] for entry in status["entries"])
        np.testing.assert_array_equal(generated_rect(studio, rect), combined)
        source(studio, "set", sources=combined_recipe[:1])
        status = ready(studio)
        layer = json.loads(old_file.read_text())["layers"][0]
        assert "mask_sources" not in layer and layer["mask_source"] == status["source"]
        print("ok: multiple sources reload with disk cache hits and one source saves in the legacy form", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
