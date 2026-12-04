#!/usr/bin/env python3
"""No seams open between a room's polygons without vertex snapping, at 4x internal resolution.

    python3 pc/tests/vertex_seams_smoke.py [--card pc/save/card1.mcd] [--out DIR]

Unsnapped, the sub-unit gaps between a room's groups once showed as seams at 4x (the groups' origins were derived
from the game's matrices, which truncate them to whole view units; Native_Rendering.md "Positions"). From a copy of
the card (skipped without one), warped to a few rooms with the game's own camera at 4x, the depth view (far is black)
is taken with vertex_snap 1 and 0 (pc/tools/vertex_seams.py seam_pixels: black pixels a closing along a row or a
column fills, gaps of at most three pixels between surface on both sides). The smooth picture has no more of them than the
snapped one beyond 10% and a few pixels (the rooms have a few of their own: gratings, polygons that really
leave a gap), and none show beyond that in the pictures (--out keeps them, the gaps in red)."""
import argparse
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from analog_common import Checks, field_game, prepare  # noqa: E402
from weapon_slots_smoke import default_card  # noqa: E402
import vertex_seams as vs  # noqa: E402

ROOMS = [(9, 17), (45, 0), (34, 0)]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_card()))
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "vertex_seams")
    if not ready:
        return 77
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    try:
        check(game.call("graphics")["vertex_snap"] is False, "smooth is the default (vertex_snap 0)")
        for zone, room in ROOMS:
            r = vs.measure(game, out, zone, room, print)
            if not r:
                check(False, f"zone {zone} room {room}: warped to and measured")
                continue
            check(r[0] <= r[1] * 1.1 + 40,
                  f"zone {zone} room {room}: {r[0]} gap pixels smooth, {r[1]} snapped ({r['share0'] * 100:.3f}% / {r['share1'] * 100:.3f}%)")
    finally:
        game.close()
    log = pathlib.Path(game.log).read_text(errors="replace")
    check("[crash]" not in log and "[vk] validation:" not in log, "no crash or validation message")
    return check.finish("vertex_seams_smoke")


if __name__ == "__main__":
    sys.exit(main())
