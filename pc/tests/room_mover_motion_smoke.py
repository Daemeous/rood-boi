#!/usr/bin/env python3
"""The room's moving groups in the path tracer: drawn where they are, with their motion.

The groups the room's data moves (a platform of section 12, a door of the texture effects' kind 6 swings, an object of a
section D script) were part of the ray tracer's static room structure, built once at the place they had when the room was
captured: the traced light, shadows and reflections kept them there while the raster draw moved them, and their pixels were
marked still, so the denoiser reprojected them as if they did not move (a smear). Now each is a rigid mover of the tracer
(pc/src/vk_rt.inc vrt_movers): skinned from its draw's transform, its previous place giving its motion, kept (neither skinned
nor refit) while it stands still.

The traced surface's motion (RPC gi_dump {motion, count}: per GI pixel its world position and the previous one) is read
while each moves and after it stops. Continues from a copy of the card: zone 9 room 5's platform (Room Browser warp, no
scripts), held by the free camera; zone 1 room 0's door, a swing with semi-transparent panes (started as the game does: RPC
room_effect); zone 2 room 0's beam, a section D script's object. Checks, for each:

- the frames it moves, its pixels are marked moving and the tracer has it where the raster draw has it (the motion is known:
  the eye ray finds the mover's triangle at the pixel); at the place the room was captured with, standing still, it is lit as
  the room was (not marked moving, not a moving blocker: room_native.c group_moving_now, rt_paths.glsl moving_blocker);
- a frame it moves has motion on its pixels; a frame it does not, none (the field runs a game frame every 2 vsyncs);
- stopped, its motion is none the frame after and on (also while it is kept, not skinned again).

--out keeps the pictures (red: the motion's length, green: marked moving)."""
import argparse
import os
import pathlib
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402
import golden_frames as gf  # noqa: E402

BURST = 10
# (name, zone, room, warp cell, group, the free camera (x, y, z, yaw, pitch), how it starts, how it stops, vsyncs to wait)
CASES = [
    ("platform", 9, 5, None, 2, (1760, -1400, 640, 0, -45), None,
     'game.store_data("vs_field_areMovingPlatformsPaused", b"\\x01")', 6),
    ("door", 1, 0, [6, 0, 4], 12, (288, -1332, 572, 0, -40), 1, None, 300),
    ("script", 2, 0, [6, 0, 7], 16, (1216, -788, 763, 0, -78), 65, None, 400),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the pictures here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "room_mover_motion"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    lights = out / "lights"
    lights.mkdir(exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    os.environ.pop("ROOD_SETTINGS", None)
    env = {"ROOD_WINDOW": "640x480", "ROOD_SCALE": "1", "ROOD_GI": "1", "ROOD_LIGHTS": str(lights)}
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env)

    def burst(name, step):
        """The motion of the next GI updates while `step` runs: per update, (pixels marked moving, of them with the motion
        known, the largest motion, pixels with motion)."""
        for old in out.glob(f"{name}-*.bin"):
            old.unlink()
        game.call("gi_dump", motion=True, count=BURST, path=str(out / name))
        step()
        game.run(4)
        rows = []
        for i in range(BURST):
            path = out / f"{name}-{i:03d}.bin"
            if not path.exists():
                break
            for _ in range(50):  # (written by the renderer thread: whole once its size is the header's)
                raw = path.read_bytes()
                line = raw.find(b"\n")
                if line > 0 and len(raw) == line + 1 + int(raw[:line].split()[1]) * int(raw[:line].split()[2]) * 32:
                    break
                time.sleep(0.1)
            _, w, h, _ = raw[:line].split()
            a = np.frombuffer(raw[line + 1:], np.float32).reshape(int(h), int(w), 8)
            moving, known = a[..., 3] > 1.5, a[..., 7] > 0.5
            length = np.linalg.norm(np.where(known[..., None], a[..., 4:7] - a[..., :3], 0), axis=2)
            rows.append((int(moving.sum()), int((moving & known).sum()), float(length.max()), int((length > 0.5).sum())))
            if args.out and length.max() > 0.5 and not (out / f"{name}.png").exists():
                image = np.stack([np.clip(length * 30, 0, 255), np.where(moving, 70, 0), np.where(a[..., 3] > 0.5, 50, 0)], 2)
                Image.fromarray(image.astype(np.uint8)).save(out / f"{name}.png")
        return rows

    try:
        game.call("graphics", **{**gf.DEFAULTS, "scale": 1, "filter": 0, "aa": False, "interpolate": False, "gi": True})
        for name, zone, room, cell, group, camera, start, stop, wait in CASES:
            game.call("room_goto", zone=zone, room=room, enemies=False, scripts=False, **({"cell": cell} if cell else {}))
            for _ in range(60):
                game.run(20)
                if game.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            state = game.state()
            if (state["zone"], state["room"]) != (zone, room):
                check(False, f"{name}: warped to zone {zone} room {room} ({state['zone']}/{state['room']})")
                continue
            game.call("editor_camera", **dict(zip(("x", "y", "z", "yaw", "pitch"), camera)))
            game.run(40)
            if start is not None:
                rest = burst(f"{name}-rest", lambda: game.run(2))
                check(rest and max(r[0] for r in rest) < 500,
                      f"{name}: at rest where the room was captured with, it is lit as the room: not marked moving "
                      f"({max((r[0] for r in rest), default=0)} pixels marked at most)")
                check(game.call("room_effect", start=start)["ok"] == 1, f"{name}: room effect {start} starts (group {group})")
                game.run(2)
            moving = burst(f"{name}-moving", lambda: game.run(2))
            moved = [r for r in moving if r[2] > 0.5]
            marked = min((r[0] for r in moved), default=0)
            found = min((r[1] / r[0] for r in moved if r[0]), default=0)
            check(marked > 2000 and found > 0.95,
                  f"{name}: the frames it moves, its pixels are marked moving ({marked} or more) and the tracer has it where "
                  f"the raster draw does (the motion known on {found:.0%} of them or more)")
            steps = [r[2] for r in moving]
            check(any(s > 0.5 for s in steps) and any(s < 0.01 for s in steps),
                  f"{name}: motion on the frames it moves, none on the others (largest a GI update: "
                  f"{', '.join(f'{s:.1f}' for s in steps)})")
            if stop:
                exec(stop, {"game": game})
            game.run(wait)
            still = burst(f"{name}-still", lambda: game.run(1))
            game.run(40)
            still += burst(f"{name}-kept", lambda: game.run(1))
            check(still and max(r[2] for r in still) < 0.01 and min(r[1] for r in still) > 0,
                  f"{name}: stopped, no motion the frame after and on ({len(still)} GI updates; the largest "
                  f"{max((r[2] for r in still), default=0):.2f}), and still where the raster draw has it")
    finally:
        game.close()
    log = (out / "game.log").read_text(errors="replace")
    check("vkAllocateMemory failed" not in log and "[crash]" not in log, "no crash or graphics memory failure")
    print(("FAIL" if failures else "PASS") + ": the room's moving groups are where they are in the path tracer, with their motion")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
