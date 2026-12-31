#!/usr/bin/env python3
"""A moving room group's captured triangles follow its record through a full travel.

The room's triangles are captured once, at the places the groups had then (pc/src/scene_capture.c). The readers that use
them (the shadow maps, the probe field, the glows) take a moving group where it is now through its motion against the
captured place (pc_scene_group_motion, pc_scene_motions: from its record in the loaded room block). RPC scene reports
each moving group with the centre of its captured triangles where captured and where the motion puts it now.

Continues from a copy of the card into zone 9 room 5 (Room Browser warp, no scripts), whose platform (section 12, group 2)
travels a loop, and samples the scene and the group's record (position at +4) through the whole loop. Checks:

- the platform is reported moving, with its captured centre;
- through the loop the centre moves with the record: where it is now less the record's position stays the same (within a
  unit), so the motion is the record's travel, not stale and not lagging;
- the loop was covered: the record travelled more than 300 units and came back near where it started."""
import argparse
import os
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402

GROUP = 2
RECORD = "vs_battle_roomData.geometrySection[0]"  # (the groups' 64-byte records follow a 4-byte count)
SAMPLES, STEP = 70, 12


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the log here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "room_group_follow"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    os.environ.pop("ROOD_SETTINGS", None)
    game = launch_at("save_room", card=card, fast=True, log=out / "game.log",
                     extra_env={"ROOD_WINDOW": "640x480", "ROOD_SCALE": "1", "ROOD_AUDIO": "none"})
    rows = []
    try:
        game.call("room_goto", zone=9, room=5, enemies=False, scripts=False)
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        state = game.state()
        check((state["zone"], state["room"]) == (9, 5), f"warped to zone 9 room 5 ({state['zone']}/{state['room']})")
        game.run(10)
        for _ in range(SAMPLES):
            scene = game.call("scene")
            record = struct.unpack("<3i", game.data(RECORD, 12, offset=4 + GROUP * 0x40 + 4))
            entry = next((m for m in scene.get("moving", []) if m["group"] == GROUP), None)
            rows.append((record, entry))
            game.run(STEP)
    finally:
        game.close()
    found = [(r, e) for r, e in rows if e]
    check(rows and len(found) == len(rows), f"the platform (group {GROUP}) is reported moving ({len(found)} of {len(rows)} samples)")
    if found:
        offsets = [[e["now"][k] - r[k] for k in range(3)] for r, e in found]
        spread = max(max(o[k] for o in offsets) - min(o[k] for o in offsets) for k in range(3))
        check(spread < 1.0, f"its captured centre moves with its record: now less the record's position stays within a unit "
                            f"(spread {spread:.2f})")
        records = [r for r, _ in found]
        reach = max(sum((a[k] - records[0][k]) ** 2 for k in range(3)) ** 0.5 for a in records)
        back = min(sum((a[k] - records[0][k]) ** 2 for k in range(3)) ** 0.5 for a in records[len(records) // 2:])
        check(reach > 300 and back < 64, f"the loop was covered: the record travelled {reach:.0f} units (more than 300) and "
                                         f"came back within {back:.0f} of its start (64)")
    log = (out / "game.log").read_text(errors="replace")
    check("[crash]" not in log, "no crash")
    print(("FAIL" if failures else "PASS") + ": a moving room group's captured triangles follow its record")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
