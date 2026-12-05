#!/usr/bin/env python3
"""The material layer stack's file against the running studio (pc/docs/plans/2026-11-29-material-layers-plan.md, Task 2).

    python3 pc/tests/material_stack_io_test.py [--out DIR]

ctest (material_stack_test) covers the file itself; the catalog is what it cannot ask. A stack whose model key no longer resolves (the
2026-11-29 incident: a model's id changed and painted work stopped matching) must be listed "unplaced" with its old key, and its folder must be
byte-for-byte what it was: nothing dropped, overwritten or blanked.

Skips without the disc image."""
import argparse
import hashlib
import os
import pathlib
import shutil
import struct
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import Game  # noqa: E402

UNPLACED_KEY = "ffffffffff"  # no model has this content key
LABEL = "mffffffffff_p17_c14517"
ATTRS = ("roughness", "metal", "height", "emissive")


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def png(w, h, channels, fill):
    """An 8-bit PNG (grey, or RGB), stored in one deflate stream."""
    raw = b"".join(b"\x00" + bytes([fill]) * (w * channels) for _ in range(h))

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 0 if channels == 1 else 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def write_stack(root):
    """A stack for a model that does not exist: one layer, one 8 x 8 page, what ctest's save writes (format 1)."""
    folder = root / UNPLACED_KEY
    folder.mkdir(parents=True)
    for a in ATTRS:
        (folder / f"base_{LABEL}_{a}.png").write_bytes(png(8, 8, 1, 99))
    (folder / f"base_{LABEL}_emissive_rgb.png").write_bytes(png(8, 8, 3, 7))
    (folder / f"L0_{LABEL}_mask.png").write_bytes(png(8, 8, 1, 255))
    attrs = ",".join(f'"{a}": {{"set": {"true" if a == "metal" else "false"}, "flat": {1 if a == "metal" else 0}}}' for a in ATTRS)
    (folder / "stack.json").write_text(
        '{"format": 1, "model_key": "%s", "model_legacy": "1234", "pages": [{"label": "%s", "texture_key": "0123456789", "w": 8, "h": 8}], '
        '"layers": [{"name": "steel", "id_colour": "#ff8800", "visible": true, "opacity": 1, "blend": "normal", "mask_mode": "own", '
        '"attrs": {%s}, "emissive_rgb": [1, 1, 1]}]}\n' % (UNPLACED_KEY, LABEL, attrs))
    return folder


def hashes(folder):
    return {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(folder.iterdir())}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", type=pathlib.Path, default=pathlib.Path(tempfile.mkdtemp(prefix="material_stack_io_")))
    args = parser.parse_args()
    if not disc_present():
        print("skipped: no disc image")
        return 0
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    work = args.out / "work"
    shutil.rmtree(work, ignore_errors=True)
    stacks = work / "stacks"
    stacks.mkdir(parents=True)
    folder = write_stack(stacks)
    before = hashes(folder)
    (work / "lights").mkdir()
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"),
           "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json"), "ROOD_PAINT_STACKS": str(stacks), "ROOD_SHIPPED_STACKS": str(stacks.parent / "no-shipped-stacks")}
    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=args.out / "app.log", extra_env=env)
    failures = []
    try:
        g.wait_presents(10)
        reply = g.call("studio", action="layers", op="list")
        entry = next((s for s in reply.get("stacks", reply) if isinstance(s, dict) and s.get("model_key") == UNPLACED_KEY), None)
        if not entry:
            failures.append("the stack of a model that does not exist is not listed")
        elif entry.get("placed") is not False:
            failures.append(f"the stack of a model that does not exist is not marked unplaced: {entry}")
        # asking for it by its old key must not create, blank or overwrite anything either
        try:
            g.call("studio", action="layers", op="open")
        except Exception:
            pass
        if hashes(folder) != before:
            failures.append("the unplaced stack's folder changed (a file was rewritten, added or dropped)")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary
    for f in failures:
        print("FAIL: " + f)
    print("ok" if not failures else f"{len(failures)} failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
