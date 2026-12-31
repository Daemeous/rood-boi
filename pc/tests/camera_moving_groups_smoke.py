#!/usr/bin/env python3
"""The room's moving groups do not stop the camera's arms (pc/src/camera_stick.c solid).

The camera's collision reads the captured room, where a moving group (a lift, a door, a script's object) stays at the
place it had when the room was captured. Zone 24 room 2's lift had risen with Ashley on it: its ghost, 256 units under
his feet, pulled the eye view in, by up to 122 units in a frame and to no reach at all, as he looked around. The arms now
leave the moving groups out wherever they are (taken where they are, they never reached an arm either, and one that did
would push the camera in with a jump as it passed).

Continues from a copy of the card into zone 24 room 2 (Room Browser warp, no scripts), engages the eye view (RPC
camera_eye) and turns it a full turn each way with the right stick. Checks, per frame:

- Ashley stands on the lift where it rose (RPC scene: group 0 is a moving group away from its captured place);
- the eye's reach never falls short of the wanted reach (nothing stops it);
- the reach never drops by more than 20 units from one frame to the next."""
import argparse
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the log here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "camera_moving_groups"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    (out / "settings.cfg").write_text("camera_stick 1\n")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env={
        "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_WINDOW": "640x480",
        "ROOD_SCALE": "1"})
    rows = []
    try:
        game.call("room_goto", zone=24, room=2, enemies=False, scripts=False)
        for _ in range(100):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        state = game.state()
        check((state["zone"], state["room"]) == (24, 2), f"warped to zone 24 room 2 ({state['zone']}/{state['room']})")
        lift = next((m for m in game.call("scene").get("moving", []) if m["group"] == 0), None)
        risen = lift and abs(lift["now"][1] - lift["captured"][1]) > 100
        check(bool(risen), f"Ashley stands on the lift away from where it was captured ({lift})")
        game.call("camera_eye", engaged=True)
        game.run(40)
        for turn in (1, -1):
            for _ in range(250):
                game.call("input", right_stick=[turn * 0.4, 0], vsyncs=2)
                game.run(2)
                eye = game.call("camera_eye")
                rows.append((eye["reach"], eye["wanted"]))
        game.call("camera_eye", engaged=False)
        game.run(10)
    finally:
        game.close()
    short = sum(reach < wanted - 1 for reach, wanted in rows)
    drops = [rows[i - 1][0] - rows[i][0] for i in range(1, len(rows))]
    check(rows and short == 0, f"the eye's reach is never short of the wanted reach ({short} of {len(rows)} frames; least "
                               f"{min((r for r, _ in rows), default=0):.0f})")
    check(rows and max(drops) <= 20, f"the reach never drops by more than 20 units in a frame (largest {max(drops, default=0):.1f})")
    log = (out / "game.log").read_text(errors="replace")
    check("[crash]" not in log, "no crash")
    print(("FAIL" if failures else "PASS") + ": the room's moving groups do not stop the camera's arms")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
