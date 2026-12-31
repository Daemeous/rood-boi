#!/usr/bin/env python3
"""A change of the internal resolution (Vulkan): the textures are left alone, and a lower need waits.

    python3 pc/tests/resolution_switch_smoke.py [--card pc/build/test-saves]

1. The new targets are filled from the picture memory, which must not be fed to the texture store again
   as one whole-image upload (b0bdb0013): that moved the version of every cell, so every page and palette in
   use was read and filled again in the next picture (35 fills against 0-2 a picture), after which a save
   point's column blinked out for seconds at a time as its texture scrolled. The game's log line
   `[gpu] internal resolution NxM (texture versions moved: K)` must say K = 0 for every change.
2. `auto` and supersampling used to rebuild the 8192 x 4096 targets whenever the display's height changed
   within a scene (a battle intro, a letterbox): a lower need now waits `internal_resolution_hold` presents
   (up at once). With the hold at 40: after supersampling is switched off the scale stays for 20 presents and
   is lower after 160; switching it on again is at once.
3. A change on DATA > LOAD's list of saves (the menu's backdrop, header, window and hand are records drawn over the game's frames
   at each present) keeps the frames shown and their pictures, scaled to the new resolution: with the game paused, every present
   after the change is the picture the screen settles to at the new scale (the game run on by 32 frames, a whole number of the
   hand's moves: the list at rest shows the same picture 32 frames on), for each of 4 -> 2 -> 3 -> 4 -> 6 -> 4 (text drawn from
   the fonts: the 2D atlas's factor 4 up to 4, 8 at 6, made again with its images). The change let the frames go and drew the
   text held over them into the target, a draw of no frame of the game's that the presents took for the newest frame: 3 or 4
   presents showed the game's own rows and the hand without the menu's records, and before the frames were kept, an older
   DATA screen from the texture memory. A change of the atlas's factor (to 6 and back) let them go after that too, the
   frames' 2D draws and the held text sampling an atlas started afresh.
   When an image cannot be drawn again at the new factor (RPC ui_upscale remake_fails) the frames are let go and the picture
   settles as before, no image left blank.
4. The memory the renderer's images hold (RPC graphics image_bytes: the game's own, not the card's total) is given back: at 4x after
   8x it is what it was at 4x before, and with MSAA off what it was before MSAA was on, at 4x and by way of 8x. The multisampled
   twins of an 8x target stayed until the game ended, 2 GB of them. On the way to 8x the old targets and the new are not held
   together: the most held is what 8x holds and the picture being scaled.
Skipped (exit 77) on OpenGL and 32 bits."""
import argparse
import os
import pathlib
import re
import shutil
import sys

import numpy as np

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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    work = OUT / "resolution_switch"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    card = work / "saves"
    save_copy(args.card, card)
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
    run_list_of_saves(work / "list", pathlib.Path(args.card))
    run_memory(work / "memory", card)
    print(f"resolution_switch_smoke: {'FAIL (%d failure(s))' % len(failures) if failures else 'ok'}")
    return 1 if failures else 0


def run_memory(work, card):
    """4."""
    work.mkdir(parents=True)
    (work / "settings.cfg").write_text("aspect 4:3\ninternal_resolution 4\naa off\n")
    g = launch_at("save_room", card=card, fast=True, log=work / "game.log",
                  extra_env={"ROOD_WINDOW": "1920x1440", "ROOD_OUT": str(work), "ROOD_SETTINGS": str(work / "settings.cfg")})

    def held(**change):
        """MiB held at rest after a change, and the most held on the way."""
        g.call("graphics", image_bytes_reset=True)
        g.call("graphics", **change)
        g.run(60)
        g.wait_presents(10)
        r = g.call("graphics")
        now, most = r["image_bytes"] / 2 ** 20, r["image_bytes_most"] / 2 ** 20
        print(f"  {change}: {now:.0f} MiB, at most {most:.0f} on the way", flush=True)
        return now, most

    try:
        held(aa="msaa4")  # (what a first use makes for good is made)
        off4, _ = held(aa="off")
        msaa4, _ = held(aa="msaa4")
        check(msaa4 > off4, f"MSAA's twins are counted ({off4:.0f} MiB without, {msaa4:.0f} with)")
        msaa8, most = held(scale=8)
        check(msaa8 > msaa4, f"8x holds more than 4x ({msaa4:.0f} MiB, {msaa8:.0f})")
        check(most < msaa8 + msaa4 / 2, f"the change to 8x does not hold both sets of targets (at most {most:.0f} MiB; 4x {msaa4:.0f}, 8x {msaa8:.0f})")
        # (msaa4 has the light image of AA off, which a scale change lets go and MSAA does not want: less by it, never more)
        first, _ = held(scale=4)
        check(msaa4 * 0.95 < first <= msaa4, f"4x after 8x holds no more than 4x held ({first:.0f} MiB, {msaa4:.0f} before)")
        held(scale=8)
        back, _ = held(scale=4)
        check(back == first, f"4x after 8x again holds the same ({back:.0f} MiB, {first:.0f} before)")
        _, most = held(aa="msaa8")
        eight, _ = held()
        check(most == eight, f"MSAA 4x to 8x frees the old twins before the new (at most {most:.0f} MiB, {eight:.0f} held)")
        held(aa="msaa4")
        held(scale=8)
        held(aa="off")
        back, _ = held(scale=4)
        check(back == off4, f"4x with MSAA switched off at 8x holds what 4x held without it ({back:.0f} MiB, {off4:.0f} before)")
        held(aa="msaa4")
        back, _ = held(aa="off")
        check(back == off4, f"MSAA switched off gives its twins back ({back:.0f} MiB, {off4:.0f} before)")
    finally:
        g.close()


SETTLE = 32  # frames: a whole number of the list's hand moves (checked at rest)


def run_list_of_saves(work, card):
    """3. (ui_text_smoke's game and menu helpers: the list of saves reached from the save room.)"""
    import ui_text_smoke as ui
    work.mkdir(parents=True)
    copy = work / "card1.mcd"
    save_copy(card, copy)
    game = ui.launch(work, copy, "list", {"ROOD_WINDOW": "1280x960", "ROOD_SCALE": "4"}, checkpoint="save_room")
    try:
        game.call("graphics", interpolate=True, present_rate=1, aa="off", ui_text="font", ui_text_overlay="auto")
        game.run(14)
        ui.list_of_saves(game, work, "list", frames=2)
        rest = ui.present(game, work, "list-rest")
        game.run(SETTLE)
        moved = int(np.any(ui.present(game, work, "list-rest-on") != rest, axis=2).sum())
        check(moved == 0, f"list of saves: at rest, the picture {SETTLE} frames on is the same (pixels differing: {moved})")
        settled_at = {}
        for scale in (2, 3, 4, 6, 4):
            game.call("graphics", scale=scale)
            shown = [ui.present(game, work, f"list-{scale}-{i}") for i in range(4)]  # (paused: the presents of one game frame)
            game.run(SETTLE)
            settled = ui.present(game, work, f"list-{scale}-settled")
            factor = game.call("ui_upscale")["factor"]
            check(game.call("graphics")["scale"] == scale and factor == (8 if scale > 4 else 4),
                  f"list of saves: internal resolution {scale}, the atlas's factor {factor}")
            differ = [int(np.any(image != settled, axis=2).sum()) for image in shown]
            check(max(differ) == 0, f"list of saves: each of the {len(shown)} presents after the change to {scale} is the settled "
                  f"picture (pixels differing: {differ})")
            settled_at[scale] = settled
        # An image that cannot be drawn again at the new factor: the frames are let go with the old atlas whole (every image drawn
        # first, the atlas made after), and nothing is left blank: the picture settles as it did at 6.
        let_go = "[ui] the atlas's images not made again at 8x: let go"
        before = pathlib.Path(game.log).read_text(errors="replace").count(let_go)
        game.call("ui_upscale", remake_fails=True)
        game.call("graphics", scale=6)
        for i in range(4):
            ui.present(game, work, f"list-6-failed-{i}")
        game.run(SETTLE)
        settled = ui.present(game, work, "list-6-failed-settled")
        after = pathlib.Path(game.log).read_text(errors="replace").count(let_go)
        stats = game.call("ui_upscale")
        check(after == before + 1 and stats["factor"] == 8,
              f"list of saves: a remake that fails lets the frames go (logged {after - before} time(s), factor {stats['factor']})")
        differ = int(np.any(settled != settled_at[6], axis=2).sum())
        check(differ == 0 and stats["entries"] > 0,
              f"list of saves: after it the images are drawn afresh, none left blank (pixels differing from the settled picture at 6: "
              f"{differ}; {stats['entries']} entries)")
    finally:
        game.close()
    ui.log_clean(game, "list")
    failures.extend(ui.failures)


if __name__ == "__main__":
    sys.exit(main())
