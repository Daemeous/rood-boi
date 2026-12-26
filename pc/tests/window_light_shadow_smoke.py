#!/usr/bin/env python3
"""The generated window lights light the room and cast shadows (Vulkan, traced).

City Walls East (zone 28 room 14): sixteen generated window rect lights in the slit
windows, aperture model (pattern_mode 1), crates on the floor. The user layer overrides the
lights by id ("light:gen.window_*"; the prefix is part of the id) and the picture is
compared in two crops, floor and crates:

  - shipped lighting against intensity 0: the floor pool is visibly brighter;
  - intensity 0 against intensity 20: the floor changes (the lights reach it);
  - shadows=1 against shadows=0 at intensity 20: the crates' crop changes beyond the
    frame-to-frame noise measured by two captures with identical settings.

Each capture steps the game (run), it does not redraw: a paused game redrawn again and
again is one frame (the path tracer's repeat skip, gi_repeat_smoke), so lights toggled
under a paused redraw show hardly any change and say nothing.

Run with ROOD_ARCH=64 ROOD_RENDERER=vulkan. Skipped (exit 77) otherwise."""
import os
import pathlib
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from emissive_smoke import goto  # noqa: E402

if os.environ.get("ROOD_RENDERER") != "vulkan" or os.environ.get("ROOD_ARCH") != "64":
    print("SKIP: needs the Vulkan renderer (64-bit)")
    sys.exit(77)

ZONE, ROOM = 28, 14
STEP = 150
FLOOR = (250, 560, 850, 900)  # x0 y0 x1 y1 of the 1280x960 picture (no HUD in either crop)
FLOOR_POOL = (650, 690, 750, 740)  # the window stripe on the floor in front of the crates
CRATES = (650, 100, 1250, 560)
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def changed(a, b, box, threshold=6):
    x0, y0, x1, y1 = box
    delta = np.abs(a[y0:y1, x0:x1] - b[y0:y1, x0:x1]).mean(axis=2)
    return int((delta > threshold).sum())


def main():
    out = ROOT / "pc/build/window-light-shadow"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    card = out / "card1.mcd"
    save_copy(default_save(), card)
    user = out / "lighting-user"
    user.mkdir()
    settings = out / "settings.cfg"
    settings.write_text("aa fxaa\nlighting_packs default\n")
    env = {"ROOD_LIGHTS": str(user), "ROOD_LIGHTING": str(ROOT / "lighting"), "ROOD_SETTINGS": str(settings),
           "ROOD_EMISSIVE_USER": str(out / "emissive.json"), "ROOD_MATERIAL_EXPORTS": str(out / "exports"),
           "ROOD_WINDOW": "1280x960", "ROOD_SCALE": "2", "ROOD_GI": "1"}
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env,
                     socket_path=os.environ.get("ROOD_RPC") or f"tcp:{48000 + os.getpid() % 10000}")
    images = {}
    try:
        game.call("graphics", lighting_preset="ultra", gi=True, interpolate=False)
        check(goto(game, ZONE, ROOM), f"warped to zone {ZONE} room {ROOM}")
        ids = [light["id"] for light in game.call("lights")["lights"] if "gen.window_" in light["id"]]
        check(len(ids) >= 4, f"the room's generated window lights are listed ({len(ids)})")
        layer = user / f"zone{ZONE:02d}_room{ROOM:02d}.txt"
        for label, extra in (("shipped", None), ("off", "intensity=0"), ("lit", "intensity=20"),
                             ("shadowed", "intensity=20 shadows=1"),
                             ("unshadowed", "intensity=20 shadows=0"), ("lit_again", "intensity=20")):
            if extra is not None:
                layer.write_text("rood-lighting 2\n" + "".join(f"override {ident} {extra}\n" for ident in ids))
                game.call("lights", action="reload")
            game.run(STEP)
            path = out / f"{label}.png"
            game.present_screenshot(path)
            images[label] = np.asarray(Image.open(path).convert("RGB"), dtype=float)
    finally:
        game.close()
    x0, y0, x1, y1 = FLOOR_POOL
    lift = (images["shipped"][y0:y1, x0:x1] - images["off"][y0:y1, x0:x1]) @ (0.2126, 0.7152, 0.0722)
    # Vulkan captures measured about 0.5 levels at 0.06 intensity and 39 at 4.0.
    check(lift.mean() >= 20.0, f"shipped windows lift the floor pool by {lift.mean():.2f} luma levels (need 20)")
    floor = changed(images["off"], images["lit"], FLOOR)
    floor_px = (FLOOR[2] - FLOOR[0]) * (FLOOR[3] - FLOOR[1])
    check(floor > floor_px // 10, f"window lights at intensity 20 against 0 change the floor: {floor} of {floor_px} pixels")
    noise = changed(images["lit"], images["lit_again"], CRATES)
    shadow = changed(images["shadowed"], images["unshadowed"], CRATES)
    check(shadow > max(1000, 3 * noise),
          f"shadows=1 against shadows=0 change the crates' crop: {shadow} pixels (identical settings differ in {noise})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
