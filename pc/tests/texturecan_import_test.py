#!/usr/bin/env python3
"""Offline TextureCan import/receipt/linear-statistics/suggestion checks; synthetic art only."""
import hashlib
import io
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
from unittest.mock import patch
import zipfile

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import texturecan_import as tc  # noqa: E402


def png(a):
    out = io.BytesIO()
    Image.fromarray(a).save(out, format="PNG")
    return out.getvalue()


def refused(path, cache):
    before = list(tc.receipts(cache))
    try:
        tc.import_zip(path, cache)
    except ValueError:
        assert tc.receipts(cache) == before
    else:
        raise AssertionError("unsafe or unknown ZIP accepted")


def main():
    with tempfile.TemporaryDirectory(prefix="texturecan-test-") as temporary:
        work = Path(temporary)
        cache = work / "cache"
        manifest, assets = tc.manifest_assets()
        asset = next(a for a in assets.values() if a["id"] == 494)
        slug = next(s for s, a in assets.items() if a is asset)
        source = work / f"{slug}_1k_synthetic.zip"
        rough = np.array([[0, 64], [128, 255]], np.uint8)
        metal = np.array([[0, 65535], [65535, 0]], np.uint16)
        height = np.array([[0, 16384], [32768, 65535]], np.uint16)
        normal = np.array([[[128, 128, 255], [191, 128, 255]],
                           [[64, 160, 255], [128, 96, 255]]], np.uint8)
        with zipfile.ZipFile(source, "w") as archive:
            archive.writestr(f"maps/{slug}_roughness.png", png(rough))
            archive.writestr(f"maps/{slug}_metallic.png", png(metal))
            archive.writestr(f"maps/{slug}_displacement.png", png(height))
            archive.writestr(f"maps/{slug}_normal_opengl.png", png(normal))
            dx = normal.copy()
            dx[..., 1] = 255 - dx[..., 1]
            archive.writestr(f"maps/{slug}_normal_directx.png", png(dx))
            archive.writestr("readme.txt", "Synthetic fixture, no downloaded art.")
            archive.writestr(f"__MACOSX/maps/._{slug}_roughness.png", b"\x00\x05\x16\x07 not an image")  # macOS resource forks: skipped
            archive.writestr(".DS_Store", b"\x00")
        path = tc.import_zip(source, cache)
        receipt = json.loads(path.read_text())
        assert receipt["asset_id"] == 494 and receipt["resolution"] == 1024
        assert receipt["payload_sha256"] == hashlib.sha256(source.read_bytes()).hexdigest()
        assert receipt["licence"]["evidence_quote"] == manifest["licence"]["evidence_quote"]
        assert receipt["licence"]["asset_evidence_url"] == asset["licence_evidence_url"]
        assert receipt["licence"]["asset_page"] == asset["page"]
        assert (path.parent / "payload.zip").read_bytes() == source.read_bytes()
        assert len(receipt["inventory"]) == 6
        by_kind = {e["map_kind"]: e for e in receipt["inventory"]}
        assert by_kind["roughness"]["width"] == by_kind["roughness"]["height"] == 2
        assert by_kind["roughness"]["channels"] == 1 and by_kind["roughness"]["bit_depth"] == 8
        assert by_kind["height"]["bit_depth"] == by_kind["metallic"]["bit_depth"] == 16
        normals = [e for e in receipt["inventory"] if e["map_kind"] == "normal"]
        assert {e["normal_convention"] for e in normals} == {"opengl", "directx"}
        assert all(e["channels"] == 3 and e["convention_source"] == "filename" for e in normals)
        assert tc.import_zip(source, cache) == path  # identical payloads are idempotent
        result = tc.measure(path)
        assert json.loads((path.parent / "statistics.json").read_text()) == result
        maps = {e["map_kind"]: e["statistics"] for e in result["maps"]}
        linear = rough.astype(float) / 255
        for field, expected in zip(("mean", "stddev", "p10", "p50", "p90"),
                                   [linear.mean(), linear.std(), *np.percentile(linear, [10, 50, 90])]):
            assert np.isclose(maps["roughness"][field], expected), field
        assert maps["metallic"]["mean"] == maps["metallic"]["stddev"] == 0.5
        assert np.isclose(maps["height"]["median"], np.median(height.astype(float) / 65535))
        assert np.isclose(maps["height"]["p10"], np.percentile(height.astype(float) / 65535, 10))
        assert np.isclose(maps["height"]["p90"], np.percentile(height.astype(float) / 65535, 90))
        n = normal.astype(float) / 255 * 2 - 1
        expected = (n[..., :2] / n[..., 2, None]).reshape(-1, 2).var(axis=0).sum()
        normal_stats = [e["statistics"] for e in result["maps"] if e["map_kind"] == "normal"]
        assert len(normal_stats) == 2 and all(np.isclose(s["normal_slope_variance"], expected) for s in normal_stats)
        assert result["sampling"]["encoding"] == "linear" and result["sampling"]["mask"] is None
        presets_before = tc.PRESETS.read_bytes()
        suggestions = tc.suggestions(cache)
        hagane = next(s for s in suggestions if s["preset"] == "game_hagane")
        measured = next(a for a in hagane["assets"] if a["asset_id"] == 494)
        assert measured["status"] == "measured" and measured["measurements"][0] == result
        shipped = next(p for p in json.loads(presets_before)["presets"] if p["id"] == "game_hagane")
        assert hagane["current"]["roughness"] == shipped["roughness"]  # the presets file's value, read back unchanged
        assert next(a for a in hagane["assets"] if a["asset_id"] == 269)["status"] == "not_imported"
        assert len(suggestions) == 12 and tc.PRESETS.read_bytes() == presets_before
        # Exercise the actual commands too; no other process or service is started.
        for command in (["import", str(source)], ["stats"], ["suggest"]):
            proc = subprocess.run([sys.executable, str(Path(tc.__file__)), *command, "--cache", str(cache)],
                                  capture_output=True, text=True)
            assert proc.returncode == 0, proc.stderr
            assert json.loads(proc.stdout)
        for name in ("../escape.png", "/escape.png", "maps/../../escape.png", "..\\escape.png", "C:\\escape.png"):
            bad = work / f"{slug}_1k_bad.zip"
            with zipfile.ZipFile(bad, "w") as archive:
                archive.writestr(name, png(rough))
            refused(bad, cache)
        assert not (work / "escape.png").exists()
        bad = work / f"{slug}_1k_link.zip"
        with zipfile.ZipFile(bad, "w") as archive:
            link = zipfile.ZipInfo("link")
            link.create_system = 3
            link.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive.writestr(link, "../outside")
        refused(bad, cache)
        unknown = work / "metal_999999_1k_unknown.zip"
        with zipfile.ZipFile(unknown, "w") as archive:
            archive.writestr("roughness.png", png(rough))
        refused(unknown, cache)
        with patch.dict(os.environ, {"ROOD_TEXTURECAN_CACHE": str(cache)}, clear=True):
            assert tc.default_cache() == cache
        with patch.dict(os.environ, {"XDG_CACHE_HOME": str(work)}, clear=True):
            assert tc.default_cache() == work / "rood-boi/texturecan"
        try:
            tc.cache_root(ROOT / "pc/build/texturecan")
        except ValueError:
            pass
        else:
            raise AssertionError("cache inside checkout accepted")
        assert tc.suggestions(work / "missing-cache")[0]["assets"][0]["status"] == "not_imported"
    print("texturecan import: receipt/hash/licence/inventory, linear 8/16-bit stats, GL/DX slopes, suggest and CLI OK; traversal/links/unknown slugs refused")


if __name__ == "__main__":
    main()
