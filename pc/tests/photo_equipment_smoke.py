#!/usr/bin/env python3
"""Recover Ashley's rejected weapon and shield from a retained field scene.

Draw the same game frame from a normal view and from behind the equipment.
The normal game view provides the reference and the reversed draw omits the
equipment. Photo mode then moves back to the reference view while the
reversed game frame is held.
"""
import argparse
import math
import pathlib
import sys

import numpy as np
from PIL import Image, ImageFilter

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
from analog_common import Checks, prepare
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at
from effect_census import warp
from photo_mode_smoke import DIGEST
from rood_rpc import OUT, RpcError, wait_for_file


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(OUT / "photo_equipment"))
    args = parser.parse_args()
    setup = prepare(args.card, args.out, "photo_equipment")
    if setup is None:
        return 77
    out, card = setup
    settings = out / "settings.cfg"
    # An enemy acts here. The action camera's own framing (action_camera 0) poses the actors on the game's view, whatever view is drawn,
    # so the reversed view would reject nothing: on Original (1) they are posed on the view drawn.
    settings.write_text("aspect 4:3\nui_menus 0\nphoto_full_room 0\naction_camera 1\n")
    env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0", "ROOD_HW_METER": "1", "ROOD_WINDOW": "960x720"}
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    check = Checks()
    try:
        warp(g, 48, 10, enemies=True)
        for _ in range(6):
            if g.call("weapon_slots")["weapon_drawn"]:
                break
            g.press("circle", vsyncs=3, settle=40)
        g.run(30)
        slots = g.call("weapon_slots")
        if not (slots["weapon_drawn"] and slots["actor_weapon"] and slots["actor_shield"]):
            raise RpcError("room 48,10 needs Ashley's weapon drawn and shield equipped")
        print("Ashley has a drawn weapon and equipped shield in room 48,10", flush=True)

        camera = g.call("scene")["camera"]
        rotation = np.array(camera["rotation"])
        eye = np.linalg.solve(rotation, -np.array(camera["translation"]))
        forward = rotation[2] / np.linalg.norm(rotation[2])
        yaw = math.degrees(math.atan2(forward[0], forward[2]))
        pitch = -math.degrees(math.asin(forward[1]))
        reverse = eye + 1000 * forward
        g.mark()

        def hide_ashley(gear):
            g.call("photo", actors_held=gear)
            r = g.repl("eval", session="equipment", plugin="rood.photo",
                       code="return rood.ui.hide {actors = 'ashley'}")
            if not r.get("ok"):
                raise RpcError(r.get("error"))

        def live_view(position, heading):
            g.call("editor_camera", x=float(position[0]), y=float(position[1]), z=float(position[2]),
                   yaw=heading, pitch=pitch)
            g.call("editor_ui", visible=False)
            g.run(6)
            g.wait_presents(3)

        def drawn_models():
            return {x["id"] for x in g.call("editor_inspect", action="outliner")["rows"]
                    if x["id"].startswith("model:")}

        def digest():
            h = g.call("snapshot", action="hash")
            return {key: h[key] for key in DIGEST}

        def shot(name):
            g.wait_presents(4)
            path = out / f"{name}.ppm"
            path.unlink(missing_ok=True)
            g.call("present_dump", path=str(path))
            if not wait_for_file(path, 30):
                raise RpcError(f"no picture: {name}")
            return np.array(Image.open(path).convert("RGB"), dtype=np.int16)

        # Hide the body in both arms and make an equipment-only pixel mask.
        hide_ashley(0)
        live_view(eye, yaw)
        visible = drawn_models()
        live_lens = g.call("scene")["camera"]["h"]
        shown = shot("live-equipment")
        g.rewind()
        hide_ashley(1)
        live_view(eye, yaw)
        hidden = shot("live-hidden")
        accepted = visible - drawn_models()

        g.rewind()
        hide_ashley(0)
        live_view(reverse, yaw + 135)
        missing = accepted - drawn_models()
        check(len(accepted) >= 2 and missing == accepted,
              f"the reversed game view rejects both equipment draws ({len(missing)}/{len(accepted)})")

        before = g.call("hw_meter")["frames"]
        held = digest()
        g.call("cutscene", action="camera", on=True, position=eye.tolist(), yaw=yaw, pitch=pitch)
        moved = shot("retained-equipment")
        moved_lens = g.call("scene")["camera"]["h"]
        check(live_lens == moved_lens, f"the retained view keeps the displayed focal length ({live_lens}, {moved_lens})")
        g.call("photo", actors_held=1)
        moved_hidden = shot("retained-hidden")
        after = digest()
        check(g.call("hw_meter")["frames"] == before and after == held,
              f"the moved view keeps the reversed frame's state (changed: {sorted(k for k in held if held[k] != after[k])})")

        live_mask = np.abs(shown - hidden).max(axis=2) > 12
        moved_mask = np.abs(moved - moved_hidden).max(axis=2) > 12

        def grow(mask):
            return np.array(Image.fromarray(mask.astype(np.uint8)).filter(ImageFilter.MaxFilter(5))) != 0

        matched_live = (live_mask & grow(moved_mask)).sum() / max(1, live_mask.sum())
        matched_moved = (moved_mask & grow(live_mask)).sum() / max(1, moved_mask.sum())
        check(live_mask.sum() > 100 and matched_live >= 0.90 and matched_moved >= 0.90,
              f"moved equipment matches the live footprint ({live_mask.sum()} reference pixels, "
              f"{matched_live:.1%} reference overlap, {matched_moved:.1%} retained overlap)")
        g.call("cutscene", action="camera", on=False)
    finally:
        g.close()
    return check.finish("photo_equipment_smoke")


if __name__ == "__main__":
    sys.exit(main())
