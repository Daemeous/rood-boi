#!/usr/bin/env python3
"""An internal-resolution round trip comes back to where it started, auto included (Vulkan).

    python3 pc/tests/resolution_round_trip_smoke.py [--card pc/build/test-saves]

internal_resolution auto picks each axis from the window (1920 x 1080 over 320 x 224: 6 x 5), a fixed N is N x N. Auto used to write
its vertical figure into the fixed setting, and RPC graphics reported that as `scale_setting`: a caller that read the choice and set it
back after a change got a fixed 5 (5 x 5, not the 6 x 5 it started at), and the overlay's Match window, switched off, went to that 5
rather than the user's earlier fixed choice. Now auto leaves the fixed choice alone (graphics `scale_fixed`), `scale_setting` is what
`scale` takes to come back (0: auto), and settings.cfg says auto while auto is on.

At 1920 x 1080 with the view at 16:9 and at 4:3: from auto, a change and back (restored with the `scale_setting` read first); auto, 5, 2,
then auto again; 5, 2, 5; 3, 8, 3; a fixed 3, then auto, then the overlay's Match window off (`scale` = `scale_fixed`): 3 x 3 again.
Each ends at the scales (scale_x, scale) it started at. Then auto, a settings save: the file says `internal_resolution auto`.
Skipped (exit 77) on OpenGL and 32 bits."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

if os.environ.get("ROOD_RENDERER") != "vulkan" or os.environ.get("ROOD_ARCH") != "64":
    print("SKIP: needs the Vulkan renderer (64-bit)")
    sys.exit(77)

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def scales(g):
    g.wait_presents(20)
    graphics = g.call("graphics")
    return (graphics["scale_x"], graphics["scale"]), graphics


def set_scale(g, scale):
    g.call("graphics", scale=scale)
    return scales(g)


def trip(g, view, name, start, steps):
    """From `start` (a scale: 0 auto) through `steps`, then back with the scale_setting read at the start."""
    begin, graphics = set_scale(g, start)
    back = graphics.get("scale_setting")
    for step in steps:
        set_scale(g, step)
    end, _ = set_scale(g, back)
    check(back == start and end == begin,
          f"{view} {name}: back at {end[0]}x{end[1]} (started {begin[0]}x{begin[1]}, restored with scale_setting {back})")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    work = OUT / "resolution_round_trip"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    card = work / "saves"
    save_copy(args.card, card)
    for d in ("prefabs", "lighting", "lights", "plugin_data"):
        (work / d).mkdir()
    settings = work / "settings.cfg"
    settings.write_text("aspect 16:9\nview_aspect 16:9\ninternal_resolution auto\naa off\n")
    env = {"ROOD_WINDOW": "1920x1080", "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"),
           "ROOD_LIGHTING": str(work / "lighting"), "ROOD_PLUGIN_DATA": str(work / "plugin_data"), "ROOD_OUT": str(work),
           "ROOD_SETTINGS": str(settings)}
    g = launch_at("save_room", card=card, fast=True, log=work / "game.log", extra_env=env)
    try:
        g.pause(False)
        g.wait_presents(30)
        boot, graphics = scales(g)
        check(boot == (6, 5) and graphics.get("scale_setting") == 0,
              f"booted at auto: {boot[0]}x{boot[1]}, scale_setting {graphics.get('scale_setting')} (want 6x5 and 0)")
        for view in ("16:9", "4:3"):
            g.call("settings", apply=f"view_aspect {view}")
            trip(g, view, "auto, 2, back", 0, [2])
            trip(g, view, "auto, 5, 2, back", 0, [5, 2])
            trip(g, view, "5, 2, back", 5, [2])
            trip(g, view, "3, 8, back", 3, [8])
            fixed, _ = set_scale(g, 3)
            _, graphics = set_scale(g, 0)
            kept = graphics.get("scale_fixed")
            off, _ = set_scale(g, kept) if kept else ((0, 0), None)  # the overlay's Match window off: pc_hw_set_scale(pc_hw_scale_setting)
            check(kept == 3 and off == fixed,
                  f"{view} 3, auto, Match window off: {off[0]}x{off[1]} (the fixed choice kept while auto: {kept}; want {fixed[0]}x{fixed[1]})")
        set_scale(g, 0)
        g.call("settings", action="save")
        lines = [line for line in settings.read_text().splitlines() if line.startswith("internal_resolution ")]
        check(lines == ["internal_resolution auto"], f"auto, saved: settings.cfg says {lines} (want internal_resolution auto)")
    finally:
        g.close()
    print(f"resolution_round_trip_smoke: {'FAIL (%d failure(s))' % len(failures) if failures else 'ok'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
