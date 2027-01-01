#!/usr/bin/env python3
"""Depth of field on a character's face (post_profile.cpp actor_zone; pc/docs/Post_Processing.md "Focus on").

    python3 pc/tests/dof_face_smoke.py [--card pc/build/test-saves] [--shots DIR]

Deterministic (RPC-exact stepping), 960 x 720, no lights or path tracing, on the renderer selected (ROOD_RENDERER).
The save room (checkpoint `save_room`, needs the card), field play, depth of field on with its defaults (the camera
subject, the physical lens). The free camera stands close to Ashley and high, looking down at him (the owner's
report: his head much nearer the camera than his middle, and soft):

1. The defaults: Focus on is `head` and Body in focus 1.
2. The subject is Ashley and its focus point is his head: the reported depth is within 2% of his head's view depth,
   measured independently from the eye view's head (camera_stick.c: the middle of his head bones as drawn) and the
   game camera, while his centre (his tracked position, 96 units up) is more than 5% deeper.
3. The in-focus zone holds his body: his head, his chest and his centre are all inside [focus, focus_far], so no
   part of him is blurred.
4. The choices are data: Focus on `centre` gives his tracked centre (the old focus), `chest` a point between, and
   Body in focus 0 a single plane at his head.
No crash, shader error or post message. --shots saves pictures (game imagery: keep them local).
"""
import argparse
import math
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
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from dof_subject_smoke import CHEST, actor_feet, view  # noqa: E402

# The close high view: the free camera this far from his feet across the floor and this high above them, looking
# at his centre (world units, y down; Ashley is 180 tall).
ACROSS, ABOVE = 260, 420
POINT = 0.02  # the focus point's allowed error, as a share of his head's depth
SETTLE = 90  # vsyncs for a post change to blend in and the focus to settle
failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def plane(post):
    """The in-focus zone is a single plane (its edges eased apart by less than 0.5%)."""
    return abs(post["focus_far"] - post["focus"]) <= 0.005 * post["focus"]


def close_high(game, feet, yaw=0):
    """The free camera close above Ashley, looking down at his centre."""
    a = math.radians(yaw)
    pitch = math.degrees(math.atan2(ABOVE - CHEST, ACROSS))
    game.call("editor_camera", x=feet[0] - math.sin(a) * ACROSS, y=feet[1] - ABOVE, z=feet[2] - math.cos(a) * ACROSS,
              yaw=yaw, pitch=-pitch)
    game.run(SETTLE)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--shots", help="save pictures here (game imagery: keep local)")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no pinned test card", card)
        return 77
    out = OUT / "dof_face"
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots) if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="dof-face-", dir=out))
    (work / "lights").mkdir()
    save_copy(card, work / "card1.mcd")
    settings = work / "settings.txt"
    settings.write_text("ui_menus 0\nwidescreen 0\nqol_skip_charging 0\ncamera_stick 0\n")
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(work / "lights"), "ROOD_GI": "0", "ROOD_SCALE": "2",
           "ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0"}
    if os.environ.get("ROOD_RENDERER") == "vulkan" and os.environ.get("VK_LAYER_PATH"):
        env["ROOD_VK_VALIDATE"] = "1"
    game = launch_at("save_room", card=str(work / "card1.mcd"), fast=True, log=out / "game.log", extra_env=env)
    try:
        run(game, shots)
    finally:
        game.close()
    text = pathlib.Path(game.log).read_text(errors="replace")
    bad = [line for line in text.splitlines() if "validation:" in line or "[crash]" in line or "shader" in line
           and "error" in line.lower() or "[post]" in line]
    check(not bad, "no crash, shader error, validation or post message" + (f": {bad[:3]}" if bad else ""))
    shutil.rmtree(work, ignore_errors=True)
    if failures:
        print(f"FAIL: {len(failures)} checks failed")
        return 1
    print("PASS: a close high view of Ashley focuses on his head and keeps his whole body in focus")
    return 0


def run(game, shots):
    game.call("graphics", aa="off")
    t = game.call("post")["target"]
    check(t.get("dof_focus_on") == "head" and t.get("dof_focus_body") == 1,
          f"defaults: Focus on head ({t.get('dof_focus_on')}), Body in focus 1 ({t.get('dof_focus_body')})")
    game.call("post", layer="gameplay", clear="all", set={"dof": True}, snap=True)
    # The eye view's head (independent of the depth of field): engaged once, it follows his head bones from then on.
    game.call("camera_eye", engaged=True)
    game.run(40)
    game.call("camera_eye", engaged=False)
    game.run(60)
    feet = actor_feet(game, 0)
    close_high(game, feet)
    eye = game.call("camera_eye")
    check(eye["head_valid"] == 1, "the eye view knows his head")
    r = game.call("post")
    if shots:
        game.present_screenshot(str(shots / "close-high.png"))
    head = float(view(game, eye["head"])[0][2])
    centre = float(view(game, (feet[0], feet[1] - CHEST, feet[2]))[0][2])
    s = r["subject"]
    focus, far = r["focus"], r["focus_far"]
    print(f"     depths (GTE SZ): head {head:.1f}, centre {centre:.1f}; subject point {s['depth']:.1f}, "
          f"zone [{focus:.1f}, {far:.1f}]")
    check(centre > head * 1.05, f"the view is close and high: his centre ({centre:.0f}) is >5% deeper than his head "
          f"({head:.0f})")
    check(s["kind"] == "ashley" and abs(s["depth"] - head) <= POINT * head,
          f"the subject is Ashley ({s['kind']}) and its focus point is his head: {s['depth']:.1f} vs {head:.1f} "
          f"(his centre {centre:.1f})")
    a = r.get("ashley", {})
    chest = a.get("chest", -1)
    check(a.get("skeleton") is True and abs(a.get("head", -1) - head) <= POINT * head and head < chest < centre,
          f"the readout: his head {a.get('head')}, chest {chest}, centre {a.get('centre')} (skeleton "
          f"{a.get('skeleton')})")
    inside = [x for x in (head, chest, centre) if x > 0 and focus * 0.999 <= x <= far * 1.001]
    check(len(inside) == 3, f"his head, chest and centre are inside the in-focus zone [{focus:.1f}, {far:.1f}] "
          f"({head:.1f}, {chest:.1f}, {centre:.1f})")

    # The choices are data (each change blends in over the profile's blend time and the focus pull: settled after
    # SETTLE vsyncs).
    try:
        game.call("post", layer="gameplay", set={"dof_focus_on": "centre", "dof_focus_body": 0}, snap=True)
    except Exception as e:  # a build without the fields
        check(False, f"Focus on and Body in focus are post fields ({e})")
        return
    game.run(SETTLE)
    r = game.call("post")
    check(abs(r["subject"]["depth"] - centre) <= 0.01 * centre and plane(r),
          f"Focus on centre, Body 0: the plane at his centre ({r['subject']['depth']:.1f} vs {centre:.1f}; zone "
          f"[{r['focus']:.1f}, {r['focus_far']:.1f}])")
    game.call("post", layer="gameplay", set={"dof_focus_on": "chest"}, snap=True)
    game.run(SETTLE)
    d = game.call("post")["subject"]["depth"]
    check(head < d < centre, f"Focus on chest: between his head and his centre ({d:.1f})")
    game.call("post", layer="gameplay", set={"dof_focus_on": "head"}, snap=True)
    game.run(SETTLE)
    r = game.call("post")
    check(abs(r["focus"] - head) <= POINT * head and plane(r),
          f"Focus on head, Body 0: the plane at his head ({r['focus']:.1f} vs {head:.1f})")
    game.call("post", layer="gameplay", set={"dof_focus": "ashley", "dof_focus_body": 1}, snap=True)
    game.run(SETTLE)
    r = game.call("post")
    check(r["focus"] <= head * 1.001 and r["focus_far"] >= centre * 0.999,
          f"On Ashley: the same zone, his head to his centre inside [{r['focus']:.1f}, {r['focus_far']:.1f}]")
    game.call("editor_camera", off=1)


if __name__ == "__main__":
    sys.exit(main())
