#!/usr/bin/env python3
"""The battle range disk: the filled floor circle of the targeting sphere (pc/src/range_disk.c, scaled.frag range_disk_add; setting range_disk).

    python3 pc/tests/range_disk_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--room ZONE ROOM]

The game fills the circle from one translucent line per scanline, cut by the collision map's tiles (BATTLE vs_battle_cacheSphereTerrainRow: each
tile's flags and heights decide whether it keeps its piece of the fill), so the fill had tile-shaped holes wherever neighbouring tiles differ.
With range_disk decal (the default) the presenter paints the circle itself, clipped only by the scene's depth. The room is the Wine Cellar's
stairs (zone 9 room 18), Explosion's target (the area-targeting sphere, the circle at its plane), at 1280x720 on Vulkan, GI off, no interpolation.

The collision map under the circle is changed before the sphere opens (a checkerboard of its tiles flagged "no floor": the flag the game reads
for the fill and nothing the picture draws), the same route played in each run:

- decal: the picture with the collision map changed is the picture without (the disk does not read the tiles), and the disk is there (its
  pixels: the picture against the picture with the disk's strength 0), whole: no holes inside it beyond what stands in front of the floor;
- classic: the game's lines: the same changed tiles change the fill (the control: the check above can fail), and the fill is drawn.

--out keeps the pictures (game imagery: keep it out of git). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import struct
import sys
import tempfile

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import numpy as np  # noqa: E402
from PIL import Image  # noqa: E402
from scipy import ndimage  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from card_fixtures import card_guard, default_save  # noqa: E402
import narrowed_2d_smoke as N  # noqa: E402
import ui_magick_smoke  # noqa: E402

WINDOW = (1280, 720)
REACH = 5            # tiles around Ashley whose collision flags are changed
NO_FLOOR = 0x40      # _mpdRoomSection3 unk0_5 bit 1: the tile is left out of the fill (cacheSphereTerrainRow)
SAME_MAX = 0.0005    # share of the picture's pixels that may differ between two draws of the same disk
DISK_MIN = 0.03      # the disk's share of the picture, at least
HOLES_MAX = 0.08     # decal: enclosed holes as a share of the disk (what stands in front of the floor: Ashley, the stairs' risers)
CONTROL_MIN = 0.01   # classic: share of the picture that changes with the tiles (the control)

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def scramble(g, state):
    """Flag a checkerboard of the tiles around Ashley as 'no floor' in the room's collision map (section 3)."""
    width = g.value("vs_battle_roomData.collisionMapSection[0].width")
    tx, tz = state["player"]["x"] >> 7, state["player"]["z"] >> 7
    base = "vs_battle_roomData.section3[0]"
    changed = 0
    for z in range(max(0, tz - REACH), tz + REACH + 1):
        for x in range(max(0, tx - REACH), min(width, tx + REACH + 1)):
            if (x + z) & 1:
                continue
            offset = (z * width + x) * 4
            word = struct.unpack("<I", g.data(base, 4, offset=offset))[0]
            g.store_data(base, struct.pack("<I", word | NO_FLOOR), offset=offset)
            changed += 1
    return changed


def play(card, out, name, mode, tiles, strength=True, room=(9, 18)):
    """One run: Explosion's target in `room`; the presented picture with the sphere open (an RGB array)."""
    env = {"ROOD_WINDOW": f"{WINDOW[0]}x{WINDOW[1]}", "ROOD_WIDESCREEN": "1", "ROOD_GI": "0",
           "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=out)}
    b = N.Caster(name, out, card, env)
    g = b.g
    try:
        N.look(g)
        b.prepare()
        g.call("room_goto", zone=room[0], room=room[1], enemies=False, scripts=False)
        for _ in range(100):
            g.run(5)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(60)
        lines = [f"range_disk {mode}"]
        if not strength:
            lines += ["range_disk_top 0", "range_disk_bottom 0"]
        got = g.call("settings", apply=lines, get="range_disk")
        print(f"  {name}: {got.get('line')}", flush=True)
        if tiles:
            print(f"  {name}: {scramble(g, g.state())} tiles flagged", flush=True)
        g.call("ui_menu", modern=True)
        b.shell_open("warlock")
        b.shell_row(ui_magick_smoke.explosion_row(b))
        b.shell_level(0)
        g.press("circle", vsyncs=3, settle=1)
        if b.wait_targeting() is None:
            raise RuntimeError(f"{name}: no targeting")
        g.call("ui_menu", modern=False)
        g.run(80)  # the sphere opens, the rows are cached
        g.wait_presents(2)
        return np.asarray(Image.open(g.present_screenshot(out / f"{name}.png")).convert("RGB")).astype(np.int16)
    finally:
        b.close()


def changed(a, b, level=6):
    return (np.abs(a - b).max(axis=2) > level)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the pictures here")
    parser.add_argument("--room", type=int, nargs=2, default=(9, 18), metavar=("ZONE", "ROOM"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "range_disk"
    out.mkdir(parents=True, exist_ok=True)
    os.environ.pop("ROOD_SETTINGS", None)
    room = tuple(args.room)
    with card_guard(out / "cards", source=args.card) as cards:
        card = cards.card1
        decal = play(card, out, "decal", "decal", False, room=room)
        decal_tiles = play(card, out, "decal-tiles", "decal", True, room=room)
        bare = play(card, out, "decal-bare", "decal", False, strength=False, room=room)
        classic = play(card, out, "classic", "classic", False, room=room)
        classic_tiles = play(card, out, "classic-tiles", "classic", True, room=room)
    pixels = decal.shape[0] * decal.shape[1]
    disk = changed(decal, bare)
    share = disk.sum() / pixels
    check(share >= DISK_MIN, f"decal: the disk is drawn ({share:.1%} of the picture)")
    moved = changed(decal, decal_tiles).sum() / pixels
    check(moved <= SAME_MAX, f"decal: the changed collision tiles change nothing ({moved:.4%} of the picture; at most {SAME_MAX:.2%})")
    closed = ndimage.binary_closing(disk, structure=np.ones((3, 3)))
    holes = ndimage.binary_fill_holes(closed) & ~closed
    hole_share = holes.sum() / max(closed.sum(), 1)
    check(hole_share <= HOLES_MAX, f"decal: one disk, no tile-shaped holes ({hole_share:.1%} of it enclosed and bare; at most {HOLES_MAX:.0%})")
    fill = ((classic[..., 1] - classic[..., 0] > 25) & (classic[..., 1] - classic[..., 2] > 25)).sum() / pixels
    check(fill >= DISK_MIN / 2, f"classic: the game's fill is drawn ({fill:.1%} green)")
    control = changed(classic, classic_tiles).sum() / pixels
    check(control >= CONTROL_MIN, f"classic: the same tiles change its fill ({control:.1%} of the picture; the control)")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
