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
import struct
import tempfile
from unittest.mock import patch
import zipfile
import zlib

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


def png16(a, filters=(0, 1, 2, 3, 4)):
    """A 16-bit RGB(A) PNG with every row filter type used in turn (the decoder's cases), no external encoder."""
    h, w, c = a.shape
    be = a.astype(">u2").tobytes()
    stride, bpp = w * c * 2, c * 2
    rows, prior = [], bytes(stride)
    for y in range(h):
        line = be[y * stride:(y + 1) * stride]
        kind = filters[y % len(filters)]
        out = bytearray(stride)
        for i in range(stride):
            left = line[i - bpp] if i >= bpp else 0
            up = prior[i]
            upleft = prior[i - bpp] if i >= bpp else 0
            if kind == 0:
                predicted = 0
            elif kind == 1:
                predicted = left
            elif kind == 2:
                predicted = up
            elif kind == 3:
                predicted = (left + up) >> 1
            else:
                p = left + up - upleft
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - upleft)
                predicted = left if pa <= pb and pa <= pc else up if pb <= pc else upleft
            out[i] = (line[i] - predicted) & 255
        rows.append(bytes([kind]) + bytes(out))
        prior = line
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 16, 2 if c == 3 else 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(b"".join(rows))) + chunk(b"IEND", b""))


def derive_check(work, slug, cache):
    """`derive` on a synthetic 512x512 set: a known slope and roughness pattern, both normal conventions, a 16-bit normal."""
    size = 512
    y, x = np.mgrid[0:size, 0:size]
    slope_x = 0.0245 * np.cos(x * 2 * np.pi / 128)  # a faint ripple along x (slope amplitude 0.0245: under 4 steps of an 8-bit normal)
    slope = np.stack([slope_x, np.zeros_like(slope_x)], axis=2)
    n = np.dstack([slope, np.ones(slope.shape[:2])])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    rough = (0.4 + 0.2 * (((x // 8 + y // 8) % 2) - 0.5)).clip(0, 1)  # a checker of 0.3 / 0.5, mean 0.4
    gl16 = np.rint((n * 0.5 + 0.5) * 65535).astype(np.uint16)
    gl8 = np.rint((n * 0.5 + 0.5) * 255).astype(np.uint8)
    dx8 = gl8.copy()
    dx8[..., 1] = 255 - dx8[..., 1]
    for variant in ("gl16", "dx8", "gl8"):
        cache_v = work / ("derive-" + variant)
        source = work / f"{slug}_1k_{variant}.zip"
        with zipfile.ZipFile(source, "w") as archive:
            archive.writestr(f"{slug}_roughness.png", png(np.rint(rough * 255).astype(np.uint8)))
            if variant == "gl16":
                archive.writestr(f"{slug}_normal_opengl.png", png16(np.dstack([gl16, np.full(gl16.shape[:2], 65535, np.uint16)])))
            elif variant == "dx8":
                archive.writestr(f"{slug}_normal_directx.png", png(dx8))
            else:
                archive.writestr(f"{slug}_normal_opengl.png", png(gl8))
        receipt = tc.import_zip(source, cache_v)
        tile_path = tc.derive_tile(receipt)
        assert tile_path == tc.detail_dir(receipt) / "tile.png" and tile_path.parent.name == f"detail-v{tc.DETAIL_VERSION}"
        info = json.loads((tile_path.parent / "tile.json").read_text())
        tile = np.array(Image.open(tile_path))
        assert tile.shape == (256, 256, 3) and tile.dtype == np.uint8
        assert info["tile_size"] == 256 and info["source_size"] == size and info["detail_version"] == tc.DETAIL_VERSION
        # roughness modulation: checker 0.3 / 0.5 averaged 2x2 over 8-texel cells stays exactly 0.3 / 0.5; mean 0
        decoded = (tile[..., 2].astype(float) - 128) / 127 * info["roughness_scale"]
        assert abs(decoded.mean()) < 0.002 and abs(info["modulation_mean_after_quantising"]) < 0.002, variant
        assert np.isclose(info["roughness_mean"], 0.4, atol=0.01) and np.isclose(decoded.std(), 0.1, atol=0.01), (variant, decoded.std())
        # the slope along x comes back in real units whatever the file's convention or depth; Y is flat
        sx = (tile[..., 0].astype(float) - 128) / 127 * info["slope_scale"]
        sy = (tile[..., 1].astype(float) - 128) / 127 * info["slope_scale"]
        want = slope_x.reshape(256, 2, 256, 2).mean(axis=(1, 3))
        tolerance = 0.02 if variant == "gl16" else 0.1  # an 8-bit normal map has steps of about 1/127 (0.008) in a slope of up to 0.025
        assert np.abs(sx - want).max() < tolerance * np.abs(want).max() + (0 if variant == "gl16" else 0.009), variant
        assert np.abs(sy).max() < 0.01 * np.abs(want).max() + (0 if variant == "gl16" else 0.009), variant
        assert info["normal_decoded_bit_depth"] == (16 if variant == "gl16" else 8)
        assert info["normal_convention"] == ("directx" if variant == "dx8" else "opengl")
        # a second derive replaces the tile (no stale leftovers, the same version path)
        assert tc.derive_tile(receipt) == tile_path and sorted(p.name for p in tile_path.parent.iterdir()) == ["tile.json", "tile.png"]
        crop = tc.derive_tile(receipt, (0, 0, 256))
        assert json.loads((crop.parent / "tile.json").read_text())["crop"] == [0, 0, 256]
    # refuses a set without a normal map or a map that is not a multiple of the tile
    odd = work / f"{slug}_1k_odd.zip"
    with zipfile.ZipFile(odd, "w") as archive:
        archive.writestr(f"{slug}_roughness.png", png(np.zeros((300, 300), np.uint8)))
        archive.writestr(f"{slug}_normal_opengl.png", png(np.full((300, 300, 3), 128, np.uint8)))
    receipt = tc.import_zip(odd, work / "derive-odd")
    try:
        tc.derive_tile(receipt)
    except ValueError:
        pass
    else:
        raise AssertionError("a 300x300 map was derived")
    # the CLI: ids, and an id that is not imported is an error
    proc = subprocess.run([sys.executable, str(Path(tc.__file__)), "derive", "494", "--cache", str(work / "derive-gl16")], capture_output=True, text=True)
    assert proc.returncode == 0 and json.loads(proc.stdout)[0].endswith(f"derived/detail-v{tc.DETAIL_VERSION}/tile.png"), proc.stderr
    proc = subprocess.run([sys.executable, str(Path(tc.__file__)), "derive", "454", "--cache", str(work / "derive-gl16")], capture_output=True, text=True)
    assert proc.returncode == 1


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
        derive_check(work, slug, cache)
    print("texturecan import: receipt/hash/licence/inventory, linear 8/16-bit stats, GL/DX slopes, suggest and CLI OK; derive (256 tile, mean-0 roughness, slopes in real units from 16-bit/GL/DX normals); traversal/links/unknown slugs refused")


if __name__ == "__main__":
    main()
