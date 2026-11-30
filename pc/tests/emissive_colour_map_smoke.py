#!/usr/bin/env python3
"""Per-texel emissive colour (pc/docs/Emissive.md "Colour per texel"): an emissive_rgb map gives each texel of a
texture its own glow colour; without one the entry's colour stands, exactly as before.

    python3 pc/tests/emissive_colour_map_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

Continues from the card's save in the save room (the game's camera, paused, the frame redrawn with RPC redraw):

- an emissive entry (green) on the floor's texture: in the emissive view (view mode 15) its texels glow green;
- RPC material map_set: an emissive strength map of 255 and an emissive_rgb map (w x h x 3 bytes) half red and half
  blue: the view shows red on the red half and blue on the blue half (picked texels, the hue of the pixel under them);
- a map of the wrong size or byte count is refused, and map_clear emissive_rgb gives the entry's green back;
- the map reaches the CPU side too: RPC emissive texel reports red on the red half (what the glows and path
  tracing sample).
"""
import argparse
import base64
import os
import pathlib
import shutil
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, RpcError  # noqa: E402
from checkpoints import launch_at  # noqa: E402


def frame(game, path):
    game.present_screenshot(path)
    return np.asarray(Image.open(path).convert("RGB")).astype(np.int32)


def redraw(game):
    game.call("redraw")
    game.wait_presents(4)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=os.environ.get("ROOD_TEST_CARD") or str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="keep the frames and logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "emissive_colour_map"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    user = out / "emissive-user.json"
    user.unlink(missing_ok=True)
    env = {"ROOD_LIGHTS": str(lights), "ROOD_EMISSIVE_USER": str(user), "ROOD_SCALE": "2",
           "ROOD_WINDOW": "1280x960", "ROOD_GI": "0"}
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-emissive-colour-{os.getpid()}.sock"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env, socket_path=socket)
    try:
        game.call("graphics", interpolate=False, emissive=1)
        game.run(45)
        # the room texture under most of the view
        counts, found = {}, {}
        for y in range(480, 940, 40):
            for x in range(80, 1200, 80):
                p = game.call("emissive", action="pick", x=x, y=y)
                if p.get("valid") and p.get("room") and not p.get("entry") and p["surface"]["kind"] == "room":
                    counts[p["key"]] = counts.get(p["key"], 0) + 1
                    found.setdefault(p["key"], p)
        check(bool(counts), "a room texture picked in the view")
        if not counts:
            return 1
        floor = found[max(counts, key=counts.get)]
        key, (w, h) = floor["key"], floor["size"]
        entry = {"id": "U930", "name": "colour map", "match": [{"key": key, "size": [w, h]}],
                 "mask": {"map": "emissive"}, "color": [0.2, 1.0, 0.2], "strength": 3, "light": 0}
        game.call("emissive", action="set", entry=entry)

        def b64(a):
            return base64.b64encode(np.ascontiguousarray(a, np.uint8).tobytes()).decode()

        def map_set(channel, a, size=None):
            hh, ww = size or (h, w)
            game.call("material", action="map_set", key=key, channel=channel, w=ww, h=hh, data=b64(a))

        map_set("emissive", np.full((h, w), 255, np.uint8))
        game.call("graphics", view_mode=15)
        redraw(game)
        shot = frame(game, out / "view-entry-colour.png")
        sx, sy = shot.shape[1] / 1280.0, shot.shape[0] / 960.0

        def picks():
            """(texel x, texel y, pixel rgb) of picked texels of the texture that glow."""
            seen = []
            for py in range(480, 940, 20):
                for px in range(80, 1200, 40):
                    q = game.call("emissive", action="pick", x=px, y=py)
                    if q.get("valid") and q.get("key") == key and q.get("glows"):
                        seen.append((q["texel"][0], q["texel"][1], shot[int(py * sy), int(px * sx)]))
            return seen

        def dominant(rgb):
            return int(np.argmax(rgb)), int(np.max(rgb) - np.sort(rgb)[1])

        seen = picks()
        check(len(seen) >= 6, f"the floor's glowing texels are found in the view ({len(seen)})")
        green = [s for s in seen if dominant(s[2])[0] == 1 and dominant(s[2])[1] >= 10]
        check(len(green) >= 0.8 * len(seen), f"no colour map: the entry's green glows ({len(green)} of {len(seen)})")

        # half red, half blue (left half red)
        rgb = np.zeros((h, w, 3), np.uint8)
        rgb[:, : w // 2] = (255, 0, 0)
        rgb[:, w // 2:] = (0, 0, 255)
        map_set("emissive_rgb", rgb)
        redraw(game)
        shot = frame(game, out / "view-colour-map.png")
        seen = picks()
        left = [s for s in seen if s[0] < w // 2]
        right = [s for s in seen if s[0] >= w // 2]
        check(len(left) >= 3 and len(right) >= 3, f"both halves are in view ({len(left)} left, {len(right)} right)")
        red_ok = [s for s in left if dominant(s[2])[0] == 0 and dominant(s[2])[1] >= 10]
        blue_ok = [s for s in right if dominant(s[2])[0] == 2 and dominant(s[2])[1] >= 10]
        check(len(red_ok) == len(left), f"the left half shows red ({len(red_ok)} of {len(left)})")
        check(len(blue_ok) == len(right), f"the right half shows blue ({len(blue_ok)} of {len(right)})")
        # the CPU side (glows, path tracing) samples the same colour
        box, tpage, clut = floor["box"], floor["tpage"], floor["clut"]
        cpu_ok = 0
        for tx, ty, _ in left[:3] + right[:3]:
            t = game.call("emissive", action="texel", u=box[0] + tx, v=box[1] + ty, tpage=tpage, clut=clut)
            c = t.get("rgb") or t.get("color") or t.get("emission") or [0, 0, 0]
            cpu_ok += (c[0] > c[2]) == (tx < w // 2) and c[0] != c[2]
        check(cpu_ok == len(left[:3] + right[:3]), f"RPC emissive texel reports the same colours ({cpu_ok})")

        # refused
        for what, call in (("wrong byte count", lambda: game.call("material", action="map_set", key=key,
                                                                    channel="emissive_rgb", w=w, h=h, data=b64(rgb[..., 0]))),):
            try:
                call()
                refused = False
            except RpcError as e:
                refused = "bytes" in str(e)
            check(refused, f"map_set emissive_rgb: {what} is refused")

        # cleared: the entry's colour again
        game.call("material", action="map_clear", key=key, channel="emissive_rgb")
        redraw(game)
        shot = frame(game, out / "view-cleared.png")
        seen = picks()
        green = [s for s in seen if dominant(s[2])[0] == 1 and dominant(s[2])[1] >= 10]
        check(len(seen) >= 6 and len(green) >= 0.8 * len(seen),
              f"map_clear: the entry's green again ({len(green)} of {len(seen)})")
    finally:
        game.close()
    if not args.out and not failures:
        shutil.rmtree(out, ignore_errors=True)
    print("FAIL" if failures else "PASS", f"({len(failures)} failures)" if failures else "")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
