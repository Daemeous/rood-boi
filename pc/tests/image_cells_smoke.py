#!/usr/bin/env python3
"""The images' key cells, the actors' twins' (S3) and the rooms' pages' (A7) (pc/src/image_cells.h; pc/docs/plans/2026-12-29-actors-by-image-handle.md
"S3 as built").

    python3 pc/tests/image_cells_smoke.py [--card CARD] [--out DIR]

A user layer on Ashley's body texture with key planes of every kind (an emissive entry with its amount and glow colour maps, roughness,
metal, height and detail maps, the studio's tint), and one on a texture of the save room's floor (roughness, metal and an emissive map):
  (a) the layer makes areas for his twin and for the room's page image (ids 129..133), and the two rules agree: every cell the CPU's rule gives is the space's (the bridge until
      S6), and the image the shaders read is the CPU's copy (render_stats image_cells differ and gpu_differ 0);
  (b) the layer shows (the frame differs from the one without it), and taking its emissive map away lets those planes' areas go;
  (c) a card that refuses every area (forced: ROOD_TEST_IMAGE_CELLS_REFUSE=1): the refusals are counted and said once in the log, no area
      is made, and the frame is the same pixel for pixel as (a)'s: the planes are read from the space, where the keys still are, and
      nothing is dropped.
Skips without the memory card."""
import argparse
import base64
import os
import pathlib
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def b64(a):
    return base64.b64encode(np.ascontiguousarray(a, np.uint8).tobytes()).decode()


def frame(game, path):
    for _ in range(3):
        game.call("redraw")
        game.wait_presents(3)
    game.present_screenshot(str(path))
    return np.asarray(Image.open(path).convert("RGB")).astype(np.int32)


def differ(a, b):
    return int((np.abs(a - b).max(2) > 0).sum())


def cells(game):
    return game.call("render_stats")["image_cells"]


def run(out, card, tag, extra):
    d = out / tag
    d.mkdir(parents=True, exist_ok=True)
    save_copy(card, d / "card1.mcd")
    env = {"ROOD_WINDOW": "1280x960", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_LIGHTS": str(d / "lights"),
           "ROOD_EMISSIVE_USER": str(d / "emissive-user.json"), "ROOD_MATERIAL_CATALOG_USER": str(d / "materials.json"),
           "ROOD_MATERIALS": str(d / "maps"), "ROOD_MATERIAL_EXPORTS": str(d / "exports"), "ROOD_PLUGINS": str(d / "plugins"),
           "ROOD_PLUGIN_DATA": str(d / "plugin_data"), "ROOD_MATERIALS_BAKED": str(d / "baked"), **extra}
    (d / "materials.json").write_text('{"format": 2, "presets": {}, "entries": []}\n')
    (d / "emissive-user.json").unlink(missing_ok=True)
    game = launch_at("save_room", card=d / "card1.mcd", fast=True, log=d / "game.log", extra_env=env)
    result = {}
    try:
        game.call("graphics", interpolate=False, emissive=1, material_detail=1)
        game.run(60)
        result["bare"] = frame(game, d / "bare.png")
        result["bare_cells"] = cells(game)
        counts, found = {}, {}
        for y in range(330, 640, 14):  # (Ashley stands at about (607, 480) in the save room)
            for x in range(500, 720, 14):
                p = game.call("material", action="pick", x=x, y=y)
                if p.get("valid") and p.get("kind") == "model":
                    counts[p["key"]] = counts.get(p["key"], 0) + 1
                    found.setdefault(p["key"], p)
        if not check(bool(counts), f"{tag}: a model texture picked on Ashley"):
            return result
        key = max(counts, key=counts.get)
        p = found[key]
        w, h = p["size"]
        result["texture"] = (key, w, h, p["tpage"])
        rooms = {}
        for y in range(700, 940, 20):  # (the floor in front of him)
            for x in range(200, 1080, 40):
                q = game.call("material", action="pick", x=x, y=y)
                if q.get("valid") and q.get("kind") == "room":
                    rooms[q["key"]] = q
        if not check(bool(rooms), f"{tag}: a room texture picked on the floor"):
            return result
        room = max(rooms.values(), key=lambda q: q["size"][0] * q["size"][1])
        rkey, (rw, rh) = room["key"], room["size"]
        result["room_texture"] = (rkey, rw, rh, room["tpage"])
        yy, xx = np.mgrid[0:h, 0:w]
        checker = ((xx // 4 + yy // 4) % 2).astype(np.uint8)
        ry, rx = np.mgrid[0:rh, 0:rw]
        rchecker = ((rx // 4 + ry // 4) % 2).astype(np.uint8)
        (d / "materials.json").write_text(
            '{"format": 2, "presets": {}, "entries": [{"id": "IC1", "name": "cells", "match": {"key": "%s", "size": [%d, %d]},'
            ' "roughness": 0.3, "specular": 0.8, "metal": 0.4}, {"id": "IC2", "name": "room cells", "match": {"key": "%s", "size": [%d, %d]},'
            ' "roughness": 0.4, "specular": 0.7, "metal": 0.5}]}\n' % (key, w, h, rkey, rw, rh))
        game.call("material", action="reload")

        def map_set(channel, a):
            game.call("material", action="map_set", key=key, channel=channel, w=w, h=h, data=b64(a))
        map_set("roughness", 60 + 150 * checker)
        map_set("metal", 200 * (1 - checker))
        map_set("height", 100 + 60 * checker)
        map_set("detail", np.full((h, w), 1))
        map_set("detail_cover", np.full((h, w), 200))
        game.call("emissive", action="set", entry={"id": "U932", "name": "cells glow", "match": [{"key": key, "size": [w, h]}],
                                                  "mask": {"map": "emissive"}, "color": [0.2, 1.0, 0.2], "strength": 2, "light": 0})
        map_set("emissive", 255 * checker * (yy < h // 2))
        game.call("material", action="map_set", key=key, channel="emissive_rgb", w=w, h=h,
                  data=b64(np.stack([200 * checker, 50 + 0 * checker, 255 - 200 * checker], axis=2)))
        game.call("material", action="map_set", key=rkey, channel="roughness", w=rw, h=rh, data=b64(60 + 150 * rchecker))
        game.call("material", action="map_set", key=rkey, channel="metal", w=rw, h=rh, data=b64(200 * (1 - rchecker)))
        game.call("emissive", action="set", entry={"id": "U933", "name": "room cells glow", "match": [{"key": rkey, "size": [rw, rh]}],
                                                  "mask": {"map": "emissive"}, "color": [1.0, 0.3, 0.1], "strength": 2, "light": 0})
        game.call("material", action="map_set", key=rkey, channel="emissive", w=rw, h=rh, data=b64(255 * rchecker * (ry < rh // 2)))
        ash = next(e for e in game.call("images", allocations=True)["live"] if e["name"] == "model.0.texture")  # (Ashley's)
        tw, th = ash["w"] << (2 - ash["depth"]), ash["h"]
        game.call("material", action="tint", image="model.0.texture", x=0, y=0, w=tw, h=th,
                  data=b64(np.tile(np.array([255, 40, 40, 110], np.uint8), (th, tw, 1))))
        result["layer"] = frame(game, d / "layer.png")
        result["layer_cells"] = cells(game)
        game.call("material", action="map_clear", key=key, channel="emissive")
        frame(game, d / "no-emissive-map.png")
        result["cleared_cells"] = cells(game)
    finally:
        game.close()
    result["log"] = (d / "game.log").read_text(errors="replace")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the frames and logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "image_cells"
    out.mkdir(parents=True, exist_ok=True)
    a = run(out, args.card, "areas", {})
    if "layer" in a:
        c0, c = a["bare_cells"], a["layer_cells"]
        check(c0["areas"] == c0["room_areas"] and c0["differ"] == 0 and c0["gpu_differ"] == 0,
              f"areas: none for the twins before the layer, the rules agree over the room's ({c0})")
        check(c["areas"] - c["room_areas"] >= 8 and c["refused"] == 0, f"areas: the layer makes areas for Ashley's twin, none refused ({c})")
        check(c["room_areas"] >= c0["room_areas"] + 3, f"areas: and for the room's page image ({c0['room_areas']} -> {c['room_areas']})")
        check(c["differ"] == 0, f"areas: every cell the CPU's rule gives is the space's ({c['differ']} differ)")
        check(c["gpu_differ"] == 0, f"areas: the image the shaders read is the CPU's copy ({c['gpu_differ']} cells differ)")
        check(differ(a["bare"], a["layer"]) > 2000, f"areas: the layer shows ({differ(a['bare'], a['layer'])} pixels)")
        cc = a["cleared_cells"]
        check(cc["areas"] < c["areas"] and cc["differ"] == 0 and cc["gpu_differ"] == 0,
              f"areas: the emissive map taken away, its planes' areas go ({c['areas']} -> {cc['areas']}), the rules still agree")
    b = run(out, args.card, "refused", {"ROOD_TEST_IMAGE_CELLS_REFUSE": "1"})
    if "layer" in b and "layer" in a:
        c = b["layer_cells"]
        check(c["refused"] > 0 and c["areas"] == 0, f"refused: the card's refusals counted, no area made ({c})")
        said = [line for line in b["log"].splitlines() if "[image_cells] no room" in line]
        check(len(said) == 1, f"refused: said once in the log ({said})")
        check(c["differ"] == 0, f"refused: the CPU's rule reads the space ({c['differ']} differ)")
        n = differ(a["layer"], b["layer"])
        check(n == 0, f"refused: the frame is the areas' frame, pixel for pixel: nothing dropped ({n} pixels differ)")
    print("image_cells_smoke: " + ("all ok" if not failures else f"{len(failures)} failed"), flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
