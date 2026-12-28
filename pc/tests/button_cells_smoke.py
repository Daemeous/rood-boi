#!/usr/bin/env python3
"""The game's ○ / × cells follow the button roles in every primitive that
samples them (pc/src/button_roles.c pc_button_roles_texels; the walk's
sprites, boot_runtime.c rect_draw, and polygons, boot_gpu_polygons.inc
polygon_draw).

Synthetic, at the title screen (no game imagery): RPC item_draw loads a
picture into the two button cells of the field UI page (4-bit, page 12, rows
128 to 143: the ○ cell at u 32 all palette entry 1, the × cell at u 48 all
entry 2) and into their palette (entry 1 green, entry 2 red), then draws the
○ picture (item_draw button_cell: the item names the picture, button_roles.c
fills where it is) as a textured quad and as a sprite. The hardware target
(RPC gpu_dump) is read where they were drawn:

- Cross confirms off (RPC button_roles confirm_cross false; the title is the
  menus context): both show the ○ cell, green;
- on: both show the × cell, red (the polygon as the sprite does);
- RPC button_roles "drawn" counts each as the symbol shown.

    python3 pc/tests/button_cells_smoke.py [--out DIR]
"""
import argparse
import os
import pathlib
import re
import shutil
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402

failures = []


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


# Where the game keeps the two pictures (button_roles.c), for the test's own picture: the buttons' palette row, and the two cells' words
# on the field UI sheet (4-bit, page 12; 8 words a row, 4 texels a word; 16 rows).
CLUT_X, CLUT_Y = 944, 223
CELLS_X, CELLS_Y = 776, 128
GREEN, RED = 0x03E0, 0x001F
# Drawing region: VRAM (640, 256) .. (768, 512), unused at the title screen; coordinates relative to a draw offset far from any GTE
# projection, as flipped_sprite_smoke's.
BASE_X, BASE_Y = 640, 256
OFFSET_X, OFFSET_Y = BASE_X + 400, BASE_Y + 300
QUAD = (8, 8)     # where the textured quad's 16 x 16 is drawn (region-relative)
SPRITE = (40, 8)  # and the sprite's


def hex_words(words):
    return "".join(f"{w & 255:02x}{w >> 8:02x}" for w in words)


def xy(x, y):
    return [x - (OFFSET_X - BASE_X), y - (OFFSET_Y - BASE_Y)]


def items():
    """The ○ picture (RPC item_draw button_cell: button_roles.c fills its page, palette and texels) as a quad and as a sprite."""
    (qx, qy), (sx, sy) = QUAD, SPRITE
    return [{"kind": "poly", "xy": xy(qx, qy) + xy(qx + 16, qy) + xy(qx, qy + 16) + xy(qx + 16, qy + 16), "rgb": [128, 128, 128],
             "button_cell": "circle", "raw": True},
            {"kind": "sprite", "xy": xy(sx, sy), "button_cell": "circle", "size": [16, 16], "rgb": [128, 128, 128], "raw": True}]


def draw(game):
    palette = [0] * 16
    palette[1], palette[2] = GREEN, RED
    game.call("item_draw", texture_x=CLUT_X, texture_y=CLUT_Y, texture_w=16, texture_h=1, texture=hex_words(palette))
    cells = ([0x1111] * 4 + [0x2222] * 4) * 16  # (○ cell: entry 1; × cell: entry 2)
    reply = game.call("item_draw", texture_x=CELLS_X, texture_y=CELLS_Y, texture_w=8, texture_h=16, texture=hex_words(cells),
                      area_x=BASE_X, area_y=BASE_Y, area_w=128, area_h=256, offset_x=OFFSET_X, offset_y=OFFSET_Y, items=items())
    return reply["items"]


def colours(game, path):
    """The quad's and the sprite's pixels: (green, red, all) each, from the hardware target."""
    game.call("gpu_dump", path=str(path))
    im = np.asarray(Image.open(path).convert("RGB")).astype(int)
    path.unlink()
    k = im.shape[1] // 1024
    out = []
    for x, y in (QUAD, SPRITE):
        px = im[(BASE_Y + y) * k:(BASE_Y + y + 16) * k, (BASE_X + x) * k:(BASE_X + x + 16) * k]
        r, g, b = px[..., 0], px[..., 1], px[..., 2]
        out.append((int(((g > 200) & (r < 60) & (b < 60)).sum()), int(((r > 200) & (g < 60) & (b < 60)).sum()), r.size))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "button_cells"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-cells-{os.getpid()}.sock"
    game = Game.launch(fast=True, log=out / "game.log", socket_path=socket,
                       extra_env={"ROOD_GI": "0", "ROOD_WINDOW": "640x480"})
    try:
        game.wait_title()
        game.run(30)
        for on in (False, True):
            label = "on" if on else "off"
            roles = game.call("button_roles", confirm_cross=on)
            check(roles["context"] == "menus", f"{label}: the title is the menus context ({roles['context']})")
            before = roles["drawn"]["sprite"]
            check(draw(game) == len(items()), f"{label}: item_draw drew the quad and the sprite")
            drawn = game.call("button_roles")["drawn"]["sprite"]
            delta = {s: drawn[s] - before[s] for s in ("circle", "cross", "swapped")}
            want = {"circle": 0, "cross": 2, "swapped": 2} if on else {"circle": 2, "cross": 0, "swapped": 0}
            check(delta == want, f"{label}: the quad and the sprite counted as {'×' if on else '○'} ({delta})")
            for name, (green, red, total) in zip(("textured quad", "sprite"), colours(game, out / "target.ppm")):
                shown, other = (red, green) if on else (green, red)
                check(shown == total and other == 0,
                      f"{label}: the {name} shows the {'×' if on else '○'} cell ({green} green, {red} red of {total} pixels)")
        log = pathlib.Path(game.log).read_text(errors="replace")
        check("[crash]" not in log and not re.search(r"shader.*(error|fail)", log, re.I), "no crash or shader error in the log")
    finally:
        game.close()
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
