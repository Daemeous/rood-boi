#!/usr/bin/env python3
"""The renderer thread reads meshes while the game thread creates, updates and destroys them (render.c's slots, vk_render.inc's vertex ranges).

    python3 pc/tests/mesh_race_stress_test.py [--rounds N] [--out DIR]

rood-studio (path tracing on: the GI movers walk each drawn mesh's polygons on the renderer thread) is made to summon models one after another with no
pause between, each summon destroying the last model's meshes and creating the next one's (the slot table used to grow with realloc under the
renderer thread's pointers, and freed a mesh's polygons while the thread still walked them). The app must still be there after every round, with its
renderer thread on. Skips without the disc image."""
import argparse
import os
import pathlib
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game  # noqa: E402

MODELS = (("character", 3), ("character", 0), ("character", 16), ("character", 179), ("character", 58), ("enemy", 14), ("enemy", 4), ("enemy", 26),
          ("enemy", 40), ("enemy", 70), ("enemy", 95), ("weapon", 1))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--rounds", type=int, default=600)
    parser.add_argument("--out")
    args = parser.parse_args()
    if not (os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists()) and not (ROOT / "disks/SLUS-01040.bin").exists():
        print("SKIP: no disc image")
        return 77
    if os.environ.get("ROOD_RENDERER") == "null":
        print("SKIP: pictures need a renderer")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "mesh_race_stress"
    work = out / "work"
    (work / "lights").mkdir(parents=True, exist_ok=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\nrender_thread 2\n")
    env = {"ROOD_WINDOW": "640x480", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "1", "ROOD_SCALE": "2", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAUSED_REDRAW_HZ": "60",
           "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json"), "ROOD_RENDER_THREAD": "2"}
    old = rood_rpc.BINARY
    rood_rpc.BINARY = pathlib.Path(os.environ.get("ROOD_STUDIO_BINARY") or rood_rpc.BUILD / "rood-studio")
    g = Game.launch(fast=True, log=out / "app.log", extra_env=env)
    failed = None
    try:
        g.wait_presents(10)
        for r in range(args.rounds):
            kind, ident = MODELS[r % len(MODELS)]
            try:
                g.call("studio", action="summon", kind=kind, id=ident)
                time.sleep(0.05)
                g.call("studio", action="animation", play=True)
            except Exception as e:  # noqa: BLE001
                failed = f"round {r} ({kind} {ident}): {e}"
                break
        if not failed:
            g.wait_presents(10)
    finally:
        try:
            g.close()
        except Exception:  # noqa: BLE001
            pass
        rood_rpc.BINARY = old
    if failed:
        print("FAIL: the app did not survive the summons: " + failed)
        return 1
    print(f"ok:   {args.rounds} summons with path tracing and the renderer thread on: the app is still drawing")
    return 0


if __name__ == "__main__":
    sys.exit(main())
