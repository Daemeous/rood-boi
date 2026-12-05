#!/usr/bin/env python3
"""Inspect hand-downloaded TextureCan ZIPs in an external cache. No network access.

import ZIP... [--cache DIR] retains payloads, inventories and licence evidence.
stats [--cache DIR] measures whole maps as linear data, without gamma conversion.
suggest [--cache DIR] compares measurements with game_* presets; never edits them.
derive [--cache DIR] [--crop X Y SIZE] [ID...] builds the renderer's detail tile (256x256 linear normal XY + roughness modulation, mean 0)
    of each imported set (all, or the ids named) into <receipt dir>/derived/detail-v<DETAIL_VERSION>/ in the cache. Never touches the checkout.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import shutil
import stat
import struct
import sys
import tempfile
import zipfile
import zlib

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "pc/assets/materials/texturecan-manifest.json"
PRESETS = ROOT / "pc/assets/materials/paint-presets.json"
VERSION = 1
DETAIL_VERSION = 1  # the conversion version: part of the derived path, so a changed conversion never reads an old tile
DETAIL_SIZE = 256
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".tif", ".tiff", ".bmp"}


def default_cache():
    if os.environ.get("ROOD_TEXTURECAN_CACHE"):
        return Path(os.environ["ROOD_TEXTURECAN_CACHE"]).expanduser()
    return Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "rood-boi/texturecan"


def cache_root(path):
    root = Path(path).expanduser().resolve()
    if root == ROOT or ROOT in root.parents:
        raise ValueError("the TextureCan cache must be outside the checkout")
    return root


def manifest_assets():
    manifest = json.loads(MANIFEST.read_text())
    # Published links are evidence, not something this tool opens or downloads.
    assets = {PurePosixPath(a["download_url"]).name.split("_1k_")[0]: a for a in manifest["assets"]}
    return manifest, assets


def map_kind(name):
    stem = Path(name).stem.lower()
    # The source slug's "metal" is an asset category, not the map kind.
    stem = re.sub(r"^[a-z]+_\d+(?:_\d+k)?_", "", stem)
    for kind, aliases in (("normal", ("normal",)), ("roughness", ("roughness",)),
                          ("metallic", ("metallic", "metalness", "metal")),
                          ("height", ("height", "displacement", "disp")),
                          ("ao", ("ao", "ambientocclusion", "ambient_occlusion")),
                          ("albedo", ("albedo", "basecolor", "base_color", "diffuse", "color", "colour"))):
        if any(re.search(r"(?:^|_)" + alias + r"(?:_|$)", stem) for alias in aliases):
            return kind
    return "other"


def image_info(path):
    with Image.open(path) as im:
        im.load()  # verify the payload, not just the header
        width, height = im.size
        channels = len(im.getbands())
        depth = 16 if im.mode.startswith("I;16") else 32 if im.mode in ("I", "F") else 8
        if im.format == "PNG":
            header = path.read_bytes()[:29]
            depth, colour_type = header[24:26]
            channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour_type]
        return {"width": width, "height": height, "channels": channels, "bit_depth": depth}


def inventory_file(path, relative):
    kind = map_kind(relative)
    convention = None
    convention_source = None
    if kind == "normal":
        convention = "opengl" if "_normal_opengl" in path.stem.lower() else "directx"
        convention_source = "filename" if any(s in path.stem.lower() for s in ("_normal_opengl", "_normal_directx")) else "site_default"
    return {"path": relative, "width": None, "height": None, "channels": None, "bit_depth": None,
            "map_kind": kind, "normal_convention": convention, "convention_source": convention_source,
            **(image_info(path) if path.suffix.lower() in IMAGE_SUFFIXES else {})}


def safe_members(archive):
    """Validate the entire archive before writing any member; never extract links."""
    seen = set()
    members = []
    total = 0
    for info in archive.infolist():
        name = info.filename.replace("\\", "/")
        path = PurePosixPath(name)
        if (not name or path.is_absolute() or PureWindowsPath(name).drive
                or ".." in path.parts or ":" in name or "\x00" in name):
            raise ValueError("unsafe ZIP path: " + repr(info.filename))
        mode = info.external_attr >> 16
        if stat.S_IFMT(mode) not in (0, stat.S_IFREG, stat.S_IFDIR):
            raise ValueError("ZIP links and special files are refused")
        if info.is_dir():
            continue
        # macOS archivers add __MACOSX/ and ._name resource forks: metadata, not images (not extracted or inventoried)
        if path.parts[0] == "__MACOSX" or path.name.startswith("._") or path.name == ".DS_Store":
            continue
        relative = path.as_posix()
        if relative == "." or relative.casefold() in seen:
            raise ValueError("duplicate or empty ZIP path")
        seen.add(relative.casefold())
        total += info.file_size
        if total > 2 * 1024**3:
            raise ValueError("ZIP exceeds the 2 GiB extraction limit")
        members.append((info, relative))
    if not members:
        raise ValueError("empty ZIP")
    return members


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def import_zip(zip_path, cache):
    zip_path, cache = Path(zip_path), cache_root(cache)
    manifest, assets = manifest_assets()
    match = re.fullmatch(r"([a-z]+_\d+)_(\d+)k(?:_[a-z0-9-]+)?\.zip", zip_path.name, re.IGNORECASE)
    if not match or match[1].lower() not in assets:
        raise ValueError("ZIP slug is not in the TextureCan manifest: " + zip_path.name)
    asset = assets[match[1].lower()]
    resolution = int(match[2]) * 1024
    if resolution not in asset["advertised_resolutions"]:
        raise ValueError("ZIP resolution is not advertised by the manifest")
    cache.mkdir(parents=True, exist_ok=True)
    # Work in a fresh directory so neither archive links nor pre-existing extracted links can redirect writes.
    with tempfile.TemporaryDirectory(prefix=".import-", dir=cache) as temporary:
        stage = Path(temporary)
        payload = stage / "payload.zip"
        shutil.copyfile(zip_path, payload)
        digest = sha256(payload)
        target = cache / str(asset["id"]) / str(resolution) / digest
        if cache not in target.resolve().parents:
            raise ValueError("cache asset path escapes the cache")
        files = stage / "files"
        files.mkdir()
        inventory = []
        with zipfile.ZipFile(payload) as archive:
            members = safe_members(archive)
            for info, relative in members:
                dest = files / relative
                dest.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(info) as source, dest.open("xb") as output:
                    shutil.copyfileobj(source, output)
                inventory.append(inventory_file(dest, relative))
        receipt = {"format": VERSION, "asset_id": asset["id"], "texture_slug": match[1].lower(),
                   "resolution": resolution, "payload_sha256": digest,
                   "inventory": inventory, "licence": {**manifest["licence"], "asset_page": asset["page"],
                       "asset_evidence_url": asset["licence_evidence_url"], "evidence_notes": manifest["evidence_notes"]["licence"]}}
        (stage / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
        if target.exists():
            if json.loads((target / "receipt.json").read_text()) != receipt:
                raise ValueError("existing receipt differs; use a fresh cache")
            return target / "receipt.json"
        # Reject symlinked parent directories in a cache supplied by the caller too.
        target.parent.mkdir(parents=True, exist_ok=True)
        stage.rename(target)
    return target / "receipt.json"


def linear_pixels(path, entry):
    """Decode channel samples without an sRGB transform. Preserve grayscale PNG16 precision."""
    with Image.open(path) as im:
        if im.mode == "P":
            raise ValueError("paletted images are not linear channel maps: " + entry["path"])
        a = np.array(im)
    bits = entry["bit_depth"]
    if bits == 16 and a.dtype.itemsize == 1:
        # Pillow reads a multichannel PNG16 as its high bytes. Enough for a normal map's slope statistics (steps of 1/127
        # in slope), never for scalar maps; the statistics record the decoded depth.
        if entry["map_kind"] != "normal":
            raise ValueError("Pillow cannot retain this multichannel 16-bit map: " + entry["path"])
        bits = 8
        entry["decoded_bit_depth"] = 8
    if bits not in (8, 16) or a.dtype.kind not in "ui":
        raise ValueError("statistics require 8/16-bit integer maps: " + entry["path"])
    return a.astype(np.float64) / (2**bits - 1)


def read_png16(path):
    """A non-interlaced 16-bit PNG (grey, grey+alpha, RGB, RGBA) as a uint16 array: Pillow keeps only the high byte of a multichannel one, which
    leaves a subtle normal map (the polished metals) with two or three levels. Pure numpy; reads the file only, no external decoder."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG: " + str(path))
    pos, idat, header = 8, [], None
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        pos += 12 + length
    if header is None or not idat:
        raise ValueError("truncated PNG: " + str(path))
    width, height, depth, colour, _, _, interlace = header
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(colour)
    if depth != 16 or channels is None or interlace:
        raise ValueError("read_png16 reads non-interlaced 16-bit grey/RGB(A) PNGs only: " + str(path))
    bpp, stride = channels * 2, width * channels * 2
    raw = zlib.decompress(b"".join(idat))
    if len(raw) != height * (stride + 1):
        raise ValueError("PNG data has the wrong size: " + str(path))
    out = np.zeros((height, stride), np.uint8)
    prior = np.zeros(stride, np.uint8)
    for y in range(height):
        kind, line = raw[y * (stride + 1)], np.frombuffer(raw, np.uint8, stride, y * (stride + 1) + 1)
        if kind == 0:
            row = line.copy()
        elif kind == 1:  # Sub: a running sum along x, per byte lane
            row = (np.cumsum(line.reshape(width, bpp).astype(np.uint32), axis=0) & 255).astype(np.uint8).reshape(stride)
        elif kind == 2:
            row = line + prior
        elif kind in (3, 4):  # Average, Paeth: each byte needs its left neighbour's result
            row = np.zeros(stride, np.uint8)
            cur, up, src = [0] * stride, prior.tolist(), line.tolist()
            for i in range(stride):
                a = cur[i - bpp] if i >= bpp else 0
                if kind == 3:
                    cur[i] = (src[i] + ((a + up[i]) >> 1)) & 255
                else:
                    b = up[i]
                    c = up[i - bpp] if i >= bpp else 0
                    p = a + b - c
                    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                    cur[i] = (src[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
            row = np.array(cur, np.uint8)
        else:
            raise ValueError("PNG filter type %d: %s" % (kind, path))
        out[y] = prior = row
    return out.reshape(height, width, channels, 2).astype(np.uint16).__mul__(np.array([256, 1], np.uint16)).sum(axis=3).astype(np.uint16).reshape(height, width, channels)


def distribution(a):
    p10, p50, p90 = np.percentile(a, [10, 50, 90])
    return {"mean": float(a.mean()), "stddev": float(a.std()),
            "p10": float(p10), "p50": float(p50), "p90": float(p90)}


def measure(receipt_path):
    receipt_path = Path(receipt_path)
    receipt = json.loads(receipt_path.read_text())
    maps = []
    for entry in receipt["inventory"]:
        kind = entry["map_kind"]
        if kind not in ("roughness", "metallic", "height", "normal") or entry["width"] is None:
            continue
        a = linear_pixels(receipt_path.parent / "files" / entry["path"], entry)
        if kind == "normal":
            if a.ndim != 3 or a.shape[2] < 3:
                raise ValueError("normal map needs RGB: " + entry["path"])
            n = a[..., :3] * 2 - 1
            if entry["normal_convention"] == "directx":
                n[..., 1] *= -1  # report slopes in GL/Y+ convention
            valid = n[..., 2] > 1e-6
            if not valid.any():
                raise ValueError("normal map has no forward-facing samples: " + entry["path"])
            slopes = n[..., :2][valid] / n[..., 2][valid, None]
            variance = slopes.var(axis=0)
            values = {"normal_slope_variance": float(variance.sum()),
                      "slope_variance_xy": variance.tolist(), "valid_samples": int(valid.sum()),
                      "excluded_samples": int(valid.size - valid.sum()), "normal_convention": "opengl"}
        else:
            if a.ndim == 3:
                if a.shape[2] < 3 or not np.array_equal(a[..., 0], a[..., 1]) or not np.array_equal(a[..., 0], a[..., 2]):
                    raise ValueError("scalar map has unequal RGB channels: " + entry["path"])
                a = a[..., 0]
            values = distribution(a)
            if kind == "height":
                values = {"median": values["p50"], "p10": values["p10"], "p90": values["p90"]}
        record = {"path": entry["path"], "map_kind": kind, "statistics": values}
        if "decoded_bit_depth" in entry:
            record["decoded_bit_depth"] = entry["decoded_bit_depth"]
        maps.append(record)
    result = {"format": VERSION, "asset_id": receipt["asset_id"], "resolution": receipt["resolution"],
              "payload_sha256": receipt["payload_sha256"],
              "sampling": {"region": "whole_map", "crop": None, "mask": None, "encoding": "linear",
                           "normal_slopes": "XY/Z, population variance X + Y; exclude Z <= 1e-6"}, "maps": maps}
    (receipt_path.parent / "statistics.json").write_text(json.dumps(result, indent=2) + "\n")
    return result


def receipts(cache):
    return sorted(cache_root(cache).glob("*/*/*/receipt.json"))


def detail_dir(receipt_path):
    return Path(receipt_path).parent / "derived" / f"detail-v{DETAIL_VERSION}"


def derive_tile(receipt_path, crop=None):
    """The renderer's detail tile of one imported set, written next to its receipt (docs/plans/2026-12-04-material-detail.md).

    tile.png: 256x256 RGB8, linear data, each channel centred on 128 and scaled so that the 8 bits are used (the polished metals' normal
    maps are far below one 8-bit normal step: slopes of 0.002 would all round to flat). R, G: the surface slope n.xy / n.z in GL (Y+)
    convention (a DirectX map has green inverted) as 128 + round(127 s / slope_scale); B: 128 + round(127 d / roughness_scale) with d the
    roughness minus its mean, so the decoded modulation has mean 0 (to a quarter of a step). tile.json holds the two scales and the
    decoded standard deviations, the runtime's way back to real units. Both are area averages of the 1K maps (roughness linearly, slopes
    linearly): the runtime samples the tile nearest and has no mips, so this is the offline minification.
    """
    receipt_path = Path(receipt_path)
    receipt = json.loads(receipt_path.read_text())
    files = receipt_path.parent / "files"
    inventory = receipt["inventory"]
    rough_entry = next((e for e in inventory if e["map_kind"] == "roughness" and e["width"] is not None), None)
    normals = [e for e in inventory if e["map_kind"] == "normal" and e["width"] is not None]
    normal_entry = next((e for e in normals if e["normal_convention"] == "opengl"), None) or next(iter(normals), None)
    if rough_entry is None or normal_entry is None:
        raise ValueError(f"set {receipt['asset_id']} has no roughness and normal map to derive from")
    rough_entry, normal_entry = dict(rough_entry), dict(normal_entry)

    def scalar(entry):
        a = linear_pixels(files / entry["path"], entry)
        if a.ndim == 3:
            if a.shape[2] < 3 or np.abs(a[..., :3] - a[..., :1]).max() > 3 / 255:
                raise ValueError("scalar map has unequal RGB channels: " + entry["path"])
            a = a[..., 0]
        return a

    rough = scalar(rough_entry)
    if normal_entry["bit_depth"] == 16 and normal_entry["channels"] >= 3:
        normal = read_png16(files / normal_entry["path"]).astype(np.float64) / 65535  # the whole depth: these maps are subtle
        normal_entry["decoded_bit_depth"] = 16
    else:
        normal = linear_pixels(files / normal_entry["path"], normal_entry)
    if normal.ndim != 3 or normal.shape[2] < 3:
        raise ValueError("normal map needs RGB: " + normal_entry["path"])
    if rough.shape != normal.shape[:2]:
        raise ValueError("roughness and normal maps differ in size")
    if crop is not None:
        x, y, size = crop
        if x < 0 or y < 0 or x + size > rough.shape[1] or y + size > rough.shape[0]:
            raise ValueError("crop is outside the map")
        rough, normal = rough[y:y + size, x:x + size], normal[y:y + size, x:x + size]
    size = rough.shape[0]
    if rough.shape[0] != rough.shape[1] or size % DETAIL_SIZE:
        raise ValueError(f"the map ({rough.shape[1]}x{rough.shape[0]}) must be square and a multiple of {DETAIL_SIZE}")
    k = size // DETAIL_SIZE

    def blocks(a):
        return a.reshape(DETAIL_SIZE, k, DETAIL_SIZE, k, *a.shape[2:]).mean(axis=(1, 3))

    n = normal[..., :3] * 2 - 1
    if normal_entry["normal_convention"] == "directx":
        n[..., 1] *= -1
    slope = n[..., :2] / np.maximum(n[..., 2:3], 1e-3)  # a flat-facing or reversed texel is clamped, not divided by ~0
    slope = blocks(slope)
    mean = float(rough.mean())
    d = blocks(rough) - float(blocks(rough).mean())  # the tile's own mean is the one that must be 0
    # (the 99.9th percentile, not the maximum: one stray texel must not spend the range; the rest clip there)
    slope_scale = max(float(np.percentile(np.abs(slope), 99.9)), 1e-6)
    rough_scale = max(float(np.percentile(np.abs(d), 99.9)), 1e-6)
    qs = np.clip(np.rint(slope / slope_scale * 127), -127, 127)
    q = np.clip(np.rint(d / rough_scale * 127), -127, 127)
    tile = np.empty((DETAIL_SIZE, DETAIL_SIZE, 3), np.uint8)
    tile[..., :2] = (128 + qs).astype(np.uint8)
    tile[..., 2] = (128 + q).astype(np.uint8)
    decoded_slope = qs / 127 * slope_scale
    decoded_rough = q / 127 * rough_scale
    out = detail_dir(receipt_path)
    info = {"format": VERSION, "detail_version": DETAIL_VERSION, "asset_id": receipt["asset_id"],
            "resolution": receipt["resolution"], "payload_sha256": receipt["payload_sha256"], "tile_size": DETAIL_SIZE,
            "source_size": int(size), "crop": list(crop) if crop else None,
            "roughness_map": rough_entry["path"], "normal_map": normal_entry["path"],
            "normal_convention": normal_entry["normal_convention"], "convention_source": normal_entry["convention_source"],
            "normal_decoded_bit_depth": normal_entry.get("decoded_bit_depth", normal_entry["bit_depth"]),
            "encoding": {"rg": "128 + round(127 s / slope_scale), s = n.xy / n.z, GL Y+", "b": "128 + round(127 d / roughness_scale), d = roughness - mean"},
            "slope_scale": slope_scale, "roughness_scale": rough_scale,
            "slope_rms": float(np.sqrt((decoded_slope ** 2).sum(axis=2).mean())),  # of the quantised tile, X and Y together
            "roughness_mean": mean, "roughness_modulation_std": float(decoded_rough.std()),
            "modulation_mean_after_quantising": float(decoded_rough.mean()),
            "slope_variance_xy": decoded_slope.reshape(-1, 2).var(axis=0).tolist()}
    out.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix=".derive-", dir=out.parent))
    try:
        Image.fromarray(tile, "RGB").save(stage / "tile.png")
        (stage / "tile.json").write_text(json.dumps(info, indent=2) + "\n")
        if out.exists():
            shutil.rmtree(out)
        stage.rename(out)
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    return out / "tile.png"


def suggestions(cache):
    measured = {}
    for path in receipts(cache):
        measured.setdefault(json.loads(path.read_text())["asset_id"], []).append(measure(path))
    out = []
    # Only read known fields. Provenance is metadata; no runtime detail bindings are implied.
    for preset in json.loads(PRESETS.read_text())["presets"]:
        if not preset["id"].startswith("game_"):
            continue
        ids = preset["provenance"]["asset_ids"]
        out.append({"preset": preset["id"], "statistics_status": preset["provenance"]["statistics_status"],
                    "current": {k: preset[k] for k in ("metal", "roughness", "metal_range", "roughness_range", "vary", "noise")},
                    "assets": [{"asset_id": asset_id, "measurements": measured.get(asset_id, []),
                                "status": "measured" if asset_id in measured else "not_imported"} for asset_id in ids],
                    "review": "Whole-map proxies, not masked bare-metal/oxide measurements. Retain the authored metal cap; decide changes by hand."})
    return out


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("import", "stats", "suggest", "derive"):
        sub = commands.add_parser(name)
        sub.add_argument("--cache", type=Path, default=default_cache())
        if name == "import":
            sub.add_argument("zips", type=Path, nargs="+")
        if name == "derive":
            sub.add_argument("ids", type=int, nargs="*", help="asset ids (default: every imported set)")
            sub.add_argument("--crop", type=int, nargs=3, metavar=("X", "Y", "SIZE"))
    args = parser.parse_args(argv)
    try:
        if args.command == "import":
            for path in args.zips:
                receipt = import_zip(path, args.cache)
                print(json.dumps(json.loads(receipt.read_text())))
        elif args.command == "derive":
            made = []
            for path in receipts(args.cache):
                if args.ids and json.loads(path.read_text())["asset_id"] not in args.ids:
                    continue
                made.append(str(derive_tile(path, args.crop).relative_to(cache_root(args.cache))))
            if args.ids and len(made) < len(set(args.ids)):
                raise ValueError("some of the sets named are not imported")
            print(json.dumps(made, indent=2))
        elif args.command == "stats":
            print(json.dumps([measure(path) for path in receipts(args.cache)], indent=2))
        else:
            print(json.dumps(suggestions(args.cache), indent=2))
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print("texturecan_import: " + str(error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
