#!/usr/bin/env python3
"""A change of the internal resolution (Vulkan): the textures are left alone, and a lower need waits.

    python3 pc/tests/resolution_switch_smoke.py [--card pc/build/test-card1.mcd]

1. The new targets are filled from the picture memory, which must not be fed to the texture store again
   as one whole-image upload (b0bdb0013): that moved the version of every cell, so every page and palette in
   use was read and filled again in the next picture (35 fills against 0-2 a picture), after which a save
   point's column blinked out for seconds at a time as its texture scrolled. The game's log line
   `[gpu] internal resolution NxM (texture versions moved: K)` must say K = 0 for every change.
2. `auto` and supersampling used to rebuild the 8192 x 4096 targets whenever the display's height changed
   within a scene (a battle intro, a letterbox): a lower need now waits `internal_resolution_hold` presents
   (up at once). With the hold at 40: after supersampling is switched off the scale stays for 20 presents and
   is lower after 160; switching it on again is at once.
Skipped (exit 77) on OpenGL and 32 bits."""
import argparse
import os
import pathlib
import re
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402

if os.environ.get("ROOD_RENDERER") != "vulkan" or os.environ.get("ROOD_ARCH") != "64":
    print("SKIP: needs the Vulkan renderer (64-bit)")
    sys.exit(77)

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    work = OUT / "resolution_switch"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    card = work / "card1.mcd"
    shutil.copyfile(args.card, card)
    for d in ("prefabs", "lighting", "lights", "plugin_data"):
        (work / d).mkdir()
    (work / "settings.cfg").write_text("aspect 16:9\ninternal_resolution 4\naa off\n")
    env = {"ROOD_WINDOW": "1920x1080", "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"),
           "ROOD_LIGHTING": str(work / "lighting"), "ROOD_PLUGIN_DATA": str(work / "plugin_data"), "ROOD_OUT": str(work),
           "ROOD_SETTINGS": str(work / "settings.cfg")}
    log = work / "game.log"
    g = launch_at("save_room", card=card, fast=True, log=log, extra_env=env)
    try:
        g.pause(False)
        g.wait_presents(30)
        for scale in (6, 8, 5, 2, 4):
            g.call("settings", apply=f"internal_resolution {scale}")
            g.wait_presents(20)
            check(g.call("graphics")["scale"] == scale, f"internal_resolution {scale} applied")
        g.call("settings", apply="view_aspect 16:9")
        g.call("settings", apply="internal_resolution auto")
        g.wait_presents(20)
        graphics = g.call("graphics")
        check((graphics["scale_x"], graphics["scale"]) == (6, 5),
              f"1920×1080 view over 320×224 uses independent scales ({graphics['scale_x']}×{graphics['scale']})")

        lines = re.findall(r"\[gpu\] internal resolution (\d)x(\d) \(texture versions moved: (\d+)\)", log.read_text(errors="replace"))
        check(len(lines) >= 5, f"every change logged ({len(lines)})")
        check(all(moved == "0" for _, _, moved in lines), f"a change of resolution leaves the texture store's versions alone ({lines})")

        g.call("settings", apply="internal_resolution_hold 40")
        g.call("settings", apply="internal_resolution 2")
        g.wait_presents(60)
        low = g.call("graphics")["scale"]
        g.call("settings", apply="aa msaa2+ssaa4")
        g.wait_presents(4)
        high = g.call("graphics")["scale"]
        check(high > low, f"supersampling raises the scale at once ({low} -> {high})")
        g.call("settings", apply="aa msaa2")
        g.wait_presents(10)
        check(g.call("graphics")["scale"] == high, "a lower need waits (10 presents later the scale is still the high one)")
        g.wait_presents(160)
        check(g.call("graphics")["scale"] == low, f"...and is applied once it has held ({g.call('graphics')['scale']} after 170 presents)")
    finally:
        g.close()
    print(f"resolution_switch_smoke: {'FAIL (%d failure(s))' % len(failures) if failures else 'ok'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
