#!/usr/bin/env python3
"""The texture and palettes rood-studio's native decoders upload for a model are the model file's own (native renderer plan K3).

    python3 pc/tests/model_ids_smoke.py [--out DIR]

For each model (characters, enemies, a weapon: ITEMS) rood-studio loads it from the disc with the decoders of pc/src/native_model, writing its VRAM
stream log (ROOD_VRAM_STREAM_LOG: every write with the FNV-1a id of its payload). The reference is this file's own reading of the model file, straight
from the disc image's sectors: an SHP's texture block (its flags, the texture's size in pairs of texels, the palette's colours, the palettes, the
texels; a texture block of four bytes names the character whose texture it shares), a ZUD's SHP part, a WEP's palettes (the first, then the
material's) and texels. Every upload rood-studio makes (the texture and the palettes) has to be one of the reference's, the same size and the same id,
and every one of the reference's has to be made (the slot it lands in is the loader's choice). The decoders are the converter of the model's textures
and, since the game's own loader decodes through them too (parse_shp.zig), the only reading of these blocks the game has: this reference is what a
fault in them is checked against. (rood_studio_smoke.py compares the polygons, pages and CLUTs; this compares the texels and the colours.) No
pictures, no game run. Skips without the disc image."""
import argparse
import glob
import json
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import extract_disc  # noqa: E402
import rood_rpc  # noqa: E402
from rood_rpc import OUT  # noqa: E402

ITEMS = (("character", 3), ("character", 0), ("character", 16), ("character", 179), ("character", 58), ("enemy", 14), ("enemy", 4), ("enemy", 26),
         ("enemy", 40), ("enemy", 70), ("enemy", 95), ("weapon", 1))
# The game's table from a weapon's material to the palette it takes of the file's seven (_weaponMaterialPaletteMap; past the seventh: the first).
MATERIAL_PALETTE = (0, 5, 6, 1, 0, 2, 3, 4, 6, 15, 16, 9, 10, 7, 12, 17)
MIN_BYTES = 32  # (a palette of 16 colours: the smallest upload that is part of a model)


def disc_image():
    path = pathlib.Path(os.environ.get("ROOD_DISC") or ROOT / "disks/SLUS-01040.bin")
    return path if path.exists() else None


class Disc:
    """The disc image's files by path (pc/names/disc_files.tsv), read from its raw sectors."""
    def __init__(self, image):
        self.image = open(image, "rb")
        self.places = {path: (first, sectors, size) for path, first, sectors, size in extract_disc.entries()}

    def read(self, path):
        return extract_disc.file_bytes(self.image, *self.places[path])


def u32(b, at):
    return int.from_bytes(b[at:at + 4], "little")


def fnv1a(data):
    h = 1469598103934665603
    for byte in data:
        h = ((h ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def shp_texture(shp):
    """An SHP's texture block: ("shared", id) or (texel bytes, palette bytes). The block follows the model (its size at 0xF4, from 0xF8) and the
    sequence block (its length at +4, from +8): a size word, then flags, width / 2, height / 2, colours, the palettes (four bytes a colour: the
    variants' pairs), the texels (a byte each)."""
    block = 0xF8 + u32(shp, 0xF4)
    block += 8 + u32(shp, block + 4)
    if u32(shp, block) == 4:
        return "shared", u32(shp, block + 4)
    width, height, colours = shp[block + 5] * 2, shp[block + 6] * 2, shp[block + 7]
    palettes = block + 8
    texels = palettes + colours * 4
    # (the loader's palette rows: the first variant's colours, two bytes each, at both of the actor's rows)
    return shp[texels:texels + width * height], shp[palettes:palettes + colours * 2]


def wep_texture(wep, material_palette=0):
    """A WEP's texels and its palette row: after the bone offsets (their size at 0xC, from 0x10), the texture's width / 2 at +5 and its palette
    size at +7 (96: 64 + 7 x 128 bytes; else 32 + 7 x 64), from +8 the first palette, the seven material palettes, the texels (32 rows)."""
    after = 0x10 + u32(wep, 0xC)
    width, palette_size = wep[after + 5] * 2, wep[after + 7]
    first, each = (64, 128) if palette_size == 96 else (32, 64)
    at = after + 8
    material = at + first + material_palette * each
    texels = at + first + 7 * each
    return wep[texels:texels + width * 32], wep[at:at + first] + wep[material:material + each]


def reference(disc, catalog, kind, ident):
    """The (bytes, id) of each upload the model file asks for."""
    if kind == "weapon":
        payloads = wep_texture(disc.read(f"OBJ/{ident:02X}.WEP"))  # (a weapon alone: material 0, its palette 0)
    else:
        held = []
        if kind == "enemy":
            name = next(e["file"] for e in catalog["enemies"] if e["id"] == ident)
            zud = disc.read(f"MAP/{name}.ZUD")
            part = lambda index: zud[u32(zud, 8 + 8 * index):u32(zud, 8 + 8 * index) + u32(zud, 12 + 8 * index)]
            shp = part(0)
            # (what it holds: the weapon (part 1, its material at byte 3) and the shield (part 2, byte 5), each a WEP in its material's palette)
            for index, material in ((1, zud[3]), (2, zud[5])):
                if u32(zud, 12 + 8 * index):
                    palette = MATERIAL_PALETTE[material] if material < 16 else 0
                    held += wep_texture(part(index), palette if palette <= 6 else 0)
        else:
            shp = disc.read(f"OBJ/{ident:02X}.SHP")
        payloads = shp_texture(shp)
        if payloads[0] == "shared":
            payloads = shp_texture(disc.read(f"OBJ/{payloads[1]:02X}.SHP"))
        payloads = (*payloads, *held)
    return {(len(p), fnv1a(p)) for p in payloads}


def events(path):
    """The uploads (kind 1) of a stream log: (x, y, w, h, bytes, id). (A line's first nine fields; the callers' addresses follow where the build has them.)"""
    out = []
    for line in pathlib.Path(path).read_text().splitlines():
        f = line.split()
        if len(f) >= 9 and f[1] == "1":
            out.append((int(f[2]), int(f[3]), int(f[4]), int(f[5]), int(f[7]), f[8]))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out")
    args = parser.parse_args()
    image = disc_image()
    if not image:
        print("SKIP: no disc image")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "model_ids"
    out.mkdir(parents=True, exist_ok=True)
    work = out / "work"
    work.mkdir(exist_ok=True)
    (work / "lights").mkdir(exist_ok=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    env = {"ROOD_WINDOW": "640x480", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"),
           "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json")}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    disc = Disc(image)
    catalog = json.loads((ROOT / "pc/assets/studio/catalog.json").read_text())
    wanted = {item: reference(disc, catalog, *item) for item in ITEMS}

    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists() or binary.is_symlink():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    for kind, ident in ITEMS:
        for old in glob.glob(str(out / f"studio_{kind}_{ident}.stream.*")):
            os.unlink(old)
        e = {**os.environ, **env, "ROOD_ARCH": "64", "ROOD_VRAM_STREAM_LOG": str(out / f"studio_{kind}_{ident}.stream"), "SDL_VIDEO_DRIVER": "offscreen"}
        e.pop("DISPLAY", None), e.pop("WAYLAND_DISPLAY", None)
        r = subprocess.run([str(binary), "--window", "--skip-movies", "--fast", f"--{kind}", str(ident), "--frames", "20"], cwd=ROOT, env=e,
                           capture_output=True, text=True, timeout=180)
        logs = glob.glob(str(out / f"studio_{kind}_{ident}.stream.*"))
        mine = {u[4:] for u in events(logs[0]) if u[4] >= MIN_BYTES} if logs else set()
        want = wanted[(kind, ident)]
        check(r.returncode == 0 and mine == want,
              f"{kind} {ident}: rood-studio's {len(mine)} uploads ({sum(b for b, _ in mine) // 1024} KB) are the model file's texture and palette"
              + (f"; not the file's: {sorted(mine - want)[:3]}" if mine - want else "") + (f"; not made: {sorted(want - mine)[:3]}" if want - mine else "")
              + (f"; exit {r.returncode}" if r.returncode else ""))
    # the ids tell models apart: one model's texture is not another's
    check(wanted[ITEMS[0]] != wanted[ITEMS[1]], f"{ITEMS[0][0]} {ITEMS[0][1]}'s uploads are not {ITEMS[1][0]} {ITEMS[1][1]}'s (the ids differ between models)")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
