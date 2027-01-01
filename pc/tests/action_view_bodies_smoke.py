#!/usr/bin/env python3
"""During an action the picture shows the bodies of the view drawn, wherever the game's own camera looks.

The action camera (setting action_camera, by default the player's view kept) and the stick draw a view of their own while the actors are
posed on the game's. An enemy acts in zone 48 room 10; from one mark the same frames are drawn with the game's camera left alone, past
everybody and looking on, and looking at them from the other side. The view drawn is the same in all three, and so must the
picture be: the models drawn, Ashley's weapon and shield, the see-through bodies' facing polygons, the shadows. With the bodies hidden the
picture must differ from it, so that the comparison has something to compare."""
import argparse
import math
import pathlib
import struct
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
from analog_common import Checks, prepare  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from effect_census import warp  # noqa: E402
from rood_rpc import OUT, RpcError, wait_for_file  # noqa: E402

FRAMES = 6
FADING = 7  # an appearance transition's state: a body fading out, see-through (actor_native.c model_blend)
POSITION, LOOK_AT = "vs_view.camera.position", "vs_view.camera.lookAt"
YAW = "vs_battle_cameraCurrentSpherical.values.yaw"  # (the game places its camera about the look-at from this each frame)


# The view drawn is the same and so is the pose; only the bones' turns are whole 4096ths of the game's own view, rounded otherwise when that
# looks from elsewhere. Of each bone's farthest vertex, measured here against the same chain in floating point, none was drawn more than 0.63
# pixels apart for it: an outline stands at most a pixel from its place, and of eight pixels side by side at most one changes, by at most all
# it has.
BESIDE = 1
BLOCK = 8
CLEAR = 24  # levels from the picture without the bodies: seen beyond doubt


def outside(a, b, without):
    """The pixels where `a` clearly shows a body and `b` none within a pixel."""
    seen, other = (np.abs(p - without).max(axis=2) for p in (a, b))
    other = np.pad(other, BESIDE)
    h, w = seen.shape
    steps = range(2 * BESIDE + 1)
    return int(((seen > CLEAR) & (np.max([other[y:y + h, x:x + w] for y in steps for x in steps], axis=0) == 0)).sum())


def blocks_apart(a, b):
    """The most the mean colour of a block of pixels differs, in levels."""
    h, w = (n // BLOCK * BLOCK for n in a.shape[:2])
    mean = [p[:h, :w].reshape(h // BLOCK, BLOCK, w // BLOCK, BLOCK, 3).mean(axis=(1, 3)) for p in (a, b)]
    return float(np.abs(mean[0] - mean[1]).max())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(OUT / "action_view_bodies"))
    args = parser.parse_args()
    setup = prepare(args.card, args.out, "action_view_bodies")
    if setup is None:
        return 77
    out, card = setup
    settings = out / "settings.cfg"
    settings.write_text("aspect 4:3\ninterpolate 0\nui_menus 0\n")
    env = {"ROOD_SETTINGS": str(settings), "ROOD_GI": "0", "ROOD_WINDOW": "960x720"}
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)
    check = Checks()

    def view():
        s = g.call("camera_stick")
        return s["action"]["drawn"], s["action"]["frame"]["on"], g.data("vs_view.viewMatrix", 32)

    def models():
        return {x["id"] for x in g.call("editor_inspect", action="outliner")["rows"] if x["id"].startswith("model:")}

    def drawn(name, camera=None, hidden="", blend=False):
        """The picture FRAMES vsyncs after the mark; `camera`: the game's own look-at and yaw, held there."""
        g.rewind()
        r = g.repl("eval", session="bodies", plugin="rood.photo", code=f"return rood.ui.hide {{actors = '{hidden or 'none'}'}}")
        if not r.get("ok"):
            raise RpcError(r.get("error"))
        for _ in range(FRAMES):
            for slot in actors if blend else ():
                g.store(f"vs_actors_actorRecords[{slot}]->instance.actionAnimationState", FADING)
            if camera:
                g.store_data(LOOK_AT, struct.pack("<3i", *camera[0]))
                g.store(YAW, camera[1])
            g.run(1)
        g.wait_presents(4)
        path = out / f"{name}.ppm"
        path.unlink(missing_ok=True)
        g.call("present_dump", path=str(path))
        if not wait_for_file(path, 30):
            raise RpcError(f"no picture: {name}")
        return np.array(Image.open(path).convert("RGB"), dtype=np.int16), models(), view()

    try:
        warp(g, 48, 10, enemies=True)
        for _ in range(6):
            if g.call("weapon_slots")["weapon_drawn"]:
                break
            g.press("circle", vsyncs=3, settle=40)
        for _ in range(400):
            if view()[1]:
                break
            g.run(1)
        g.run(30)
        if not view()[0]:
            raise RpcError("no action draws its own view in room 48,10")
        eye = struct.unpack("<3i", g.data(POSITION, 12))
        look = struct.unpack("<3i", g.data(LOOK_AT, 12))
        ahead = [b - a for a, b in zip(eye, look)]
        yaw = g.value(YAW)
        cameras = {"past them": ([b + 3 * d for b, d in zip(look, ahead)], yaw), "from the other side": (look, yaw ^ 0x800)}
        actors = [i for i in range(17) if g.value(f"vs_actors_actorRecords[{i}]")]
        g.pause()
        g.mark()
        for blend in (False, True):
            tag = "see-through, " if blend else ""
            whole, seen, place = drawn(f"{tag}own", blend=blend)
            bare, _, _ = drawn(f"{tag}hidden", hidden="all", blend=blend)
            bodies = np.abs(whole - bare).max(axis=2) > 12
            check(bodies.sum() > 2000, f"{tag}bodies are in the picture ({bodies.sum()} pixels)")
            if blend:
                through = (np.abs(whole - solid).max(axis=2) > 12).sum()
                check(through > 10000, f"those bodies are see-through ({through} pixels are not the solid ones')")
            solid = whole
            for name, camera in cameras.items():
                picture, now, held = drawn(tag + name, camera, blend=blend)
                now_eye, now_look = struct.unpack("<3i", g.data(POSITION, 12)), struct.unpack("<3i", g.data(LOOK_AT, 12))
                turned = sum((a - b) * (c - d) for a, b, c, d in ((now_eye[k], now_look[k], eye[k], look[k]) for k in (0, 2)))
                there = turned < 0 if camera[0] == look else math.dist(now_eye, eye) > 2 * math.dist(eye, look)
                check(there, f"{tag}{name}: the game's own camera is there ({[x >> 12 for x in now_eye]}, {[x >> 12 for x in eye]} left alone)")
                check(held == place, f"{tag}{name}: the same view is drawn ({held[:2]})")
                check(now == seen, f"{tag}{name}: the same models are drawn ({len(now & seen)} of {len(seen)}, {len(now - seen)} more){sorted(now ^ seen)[:6]}")
                stray, apart = outside(picture, whole, bare) + outside(whole, picture, bare), blocks_apart(picture, whole)
                check(stray == 0, f"{tag}{name}: every body, weapon and shield stands where it does ({stray} pixels more than one beside)")
                check(apart <= 255 * BESIDE / BLOCK, f"{tag}{name}: and looks the same (blocks of {BLOCK} pixels at most {apart:.1f} levels apart)")
                if camera[0] != look:
                    check((picture == whole).all(), f"{tag}{name}: the game looks the same way, the pictures are equal")
    finally:
        g.close()
    return check.finish("action_view_bodies_smoke")


if __name__ == "__main__":
    sys.exit(main())
