#!/usr/bin/env python3
"""Every disc record of a file the game reads is a span by the time the game reads it (pc/src/asset_catalog.c pc_asset_spans).

    python3 pc/tests/asset_spans_smoke.py

A zone file (ZND) names its rooms' MPD files and its enemies' ZUD files, a room file (MPD) with a tiled background its
texture and layout file, each by the sector it starts at. The reader turns each into the file's id when it reads the zone
or the room. RPC asset_spans runs that translation over a copy of every zone and room file of the disc: every record
starts a file or is empty (one that does neither stops the game, which fails this test), and the counts of records that name
a file are the disc's: 967 of the zones' 1388 (933 MPD and 455 ZUD records, 421 empty), the 6 tiled backgrounds' 12.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT  # noqa: E402

ZONE_SPANS = 967  # the zones' MPD and ZUD records that name a file (T9 step 6 found each starts one)
ROOM_SPANS = 12   # the 6 tiled backgrounds' texture and layout records


def main():
    out = OUT / "asset_spans"
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("title", fast=True, log=out / "game.log", extra_env={"ROOD_WINDOW": "640x480", "ROOD_GI": "0"})
    try:
        r = g.call("asset_spans")
    finally:
        g.close()
    print(r)
    ok = r["files"] > 0 and r["zone_spans"] == ZONE_SPANS and r["room_spans"] == ROOM_SPANS
    print(("PASS: " if ok else "FAIL: ") + f"{r['files']} zone and room files, {r['zone_spans']} zone spans (want {ZONE_SPANS}), "
          f"{r['room_spans']} room spans (want {ROOM_SPANS})")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
