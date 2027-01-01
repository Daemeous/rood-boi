#!/usr/bin/env python3
"""The depth of field's camera handovers never blur Ashley (post_profile.cpp: a subject change whose new in-focus zone
holds Ashley keeps him inside the zone while the focus moves; dof_subject_hold_ashley).

    python3 pc/tests/dof_handover_smoke.py [--card pc/build/test-saves] [--shots DIR]

Deterministic (RPC-exact stepping), 960 x 720, no lights or path tracing, on the renderer selected (ROOD_RENDERER).
On every presented image (one vsync at a time) the in-focus zone the post reply reports (focus .. focus_far) is
checked against Ashley's chest depth (from his position and the game's camera), and the blur that leaves him
(the lens's far_px times the zone's miss) must be nothing:

1. Ashley's attack (zone 9 room 18, the targeting sphere, then the attack; the default rules: the zone around
   Ashley and his target): from the first image of the action, through the camera's return, to 1.5 s after it.
   The targeting sphere's focus on the target is the rules' choice and is not part of this; its handover to the
   action is: before the fix the zone still held the target's plane for the first ~10 images of the attack.
2. An enemy's action (zone 48 room 10, the rules `actor`: a single plane on the caster): the camera's return to
   Ashley, to 1.5 s after it: the focus eases from the caster to Ashley over dof_subject_speed, so before the
   fix his plane was a second behind the camera for ~15 images. (During the action the caster's plane is the
   rules' choice.)
3. The tunable: dof_subject_hold_ashley 0 gives the old behaviour (Ashley out of the zone on some image of the
   return), so the check is the setting's doing.
No crash, shader error or post message. --shots saves pictures (game imagery: keep them local).
"""
import argparse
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
from dof_subject_smoke import ROOM, TARGET_ROOM, chest_depth  # noqa: E402

# The user's own lens (f/2, a 0.6 m Ashley, the game's field of view), the camera subject focus, the rules at their
# defaults (the rules are set per leg).
LENS = {"dof": True, "dof_model": "physical", "dof_fstop": 2, "dof_focal_length": 0, "dof_ashley_height": 0.6,
        "dof_max_blur": 14, "dof_near_blur": 1, "dof_focus_speed": 0.15}
SECOND = 60  # vsyncs
BLUR_LIMIT = 0.1  # pixels (of a 720-line picture) of blur on Ashley's chest allowed (the ordinary focus lag on his own motion is a few hundredths)
failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def ashley_blur(post, ashley):
    """The blur radius in pixels (of a 720-line picture) at Ashley's chest depth: the lens's far radius times the
    zone's miss (the shaders: nothing between the zone's edges, the miss from the nearer or the farther edge outside)."""
    near = post["focus"]
    far = post["focus_far"] if post["focus_far"] > near else near
    if not (near > 0 and ashley):
        return 0.0
    px = post["lens"]["far_px"]
    if ashley < near:
        return px * (1 - near / ashley)
    if ashley > far:
        return px * (1 - far / ashley)
    return 0.0


def image(game, record, i, shots, name, every):
    """The presented image of the vsync just run (kept when --shots, every `every` images)."""
    if shots and i % every == 0:
        game.present_screenshot(shots / f"{name}-{i:04d}.png")


def watch(game, name, begin, stop, limit, shots=None, every=4):
    """Step a vsync at a time until begin(post) holds, then record each image until stop(rows) says it is done
    (at most `limit` vsyncs): [(vsync, post, ashley chest depth, blur px)], or None when begin never held."""
    rows = []
    started = False
    for i in range(limit):
        game.run(1)
        post = game.call("post")
        if not started:
            if not begin(post):
                continue
            started = True
            first = i
        a = chest_depth(game, 0)
        # The present may show this vsync's camera or the last one's: the zone must hold Ashley at one of the two
        # (the blur is the lesser; a handover that misses him by a whole vsync of motion or more still fails).
        blur = ashley_blur(post, a)
        if rows:
            blur = min(blur, ashley_blur(post, rows[-1][2]), key=abs)
        rows.append((i - first, post, a, blur))
        image(game, post, i - first, shots, name, every)
        if stop(rows):
            return rows
    return rows if started else None


def worst(rows):
    k = max(range(len(rows)), key=lambda j: abs(rows[j][3]))
    return rows[k]


def describe(rows, label):
    n, post, a, blur = worst(rows)
    s = post["subject"]
    return (f"{label}: {len(rows)} images, worst blur {abs(blur):.2f} px on image {n} (mode {s['mode']}, {s['kind']}, "
            f"zone {post['focus']:.0f}..{post['focus_far']:.0f}, Ashley {a:.0f})")


def settle_room(game, zone_room):
    game.call("room_goto", zone=zone_room[0], room=zone_room[1], enemies=True, scripts=False)
    for _ in range(80):
        game.run(20)
        if game.call("room_goto", action="status")["phase"] in (0, 4):
            break


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--shots", help="save pictures here (game imagery: keep local)")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no pinned test card", card)
        return 77
    out = OUT / "dof_handover"
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots) if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="dof-handover-", dir=out))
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
    print("PASS: Ashley stays inside the in-focus zone through the attack's start and the camera's return")
    return 0


def run(game, shots):
    game.call("graphics", aa="off")
    game.call("post", layer="gameplay", clear="all", set=LENS, snap=True)
    if os.environ.get("DOF_HANDOVER_HOLD") == "0":  # (proof that the checks fail without the fix: expect FAILs)
        game.call("post", layer="gameplay", set={"dof_subject_hold_ashley": False}, snap=True)
    t = game.call("post")["target"]
    check(t.get("dof_subject_hold_ashley") is True,
          f"dof_subject_hold_ashley is on by default ({t.get(chr(100)+"of_subject_hold_ashley")})")

    # ---- 1. Ashley's attack ----
    settle_room(game, TARGET_ROOM)
    game.press("circle", 3, 30)  # the weapon drawn
    game.run(600)  # the nearer Zombie comes
    game.hold(["right", "down"], 50)
    game.press("circle", 3, 2)  # the targeting sphere
    game.run(60)
    game.press("circle", 3, 2)  # the attack
    # (the images from the first of the action to 1.5 s after the camera's return)
    rows = watch(game, "ashley", lambda p: p["subject"]["why"] == "ashley_action", returned_plus(SECOND * 3 // 2), 900,
                 shots)
    if rows is None:
        check(False, "Ashley's attack begins within 900 vsyncs")
        return
    modes = [r[1]["subject"]["mode"] for r in rows]
    check(11 in modes and rows[-1][1]["subject"]["mode"] != 11,
          f"the attack ran to the camera's return (mode 11 on image {modes.index(11) if 11 in modes else '-'}, "
          f"{len(rows)} images)")
    n, post, a, blur = worst(rows)
    check(abs(blur) <= BLUR_LIMIT, describe(rows, "Ashley's attack, his chest in the zone on every image"))
    ret = modes.index(11) if 11 in modes else 0
    after = [r for r in rows if r[0] >= ret]
    check(max(abs(r[3]) for r in after) <= BLUR_LIMIT,
          describe(after, "after the camera's return"))
    game.run(120)

    # ---- 2. an enemy's action, the single plane on the caster ----
    game.call("post", layer="gameplay", set={"dof_subject_others": "actor", "dof_subject_ashley": "actor"}, snap=True)
    settle_room(game, ROOM)
    game.run(120)
    rows = watch(game, "enemy", lambda p: p["subject"]["why"] == "action" and p["subject"]["mode"] >= 7,
                 returned_plus(SECOND * 3 // 2), 1500, shots)
    if rows is None:
        check(False, "an enemy acts within 1500 vsyncs")
        return
    modes = [r[1]["subject"]["mode"] for r in rows]
    ret = modes.index(11) if 11 in modes else None
    check(ret is not None, f"the enemy's action ran to the camera's return (image {ret}, {len(rows)} images)")
    if ret is None:
        return
    during = rows[:ret]
    blur_during = max(abs(r[3]) for r in during)
    after = []  # (until the next action begins: its caster's plane is the rules' choice)
    for r in rows[ret:]:
        if r[1]["subject"]["why"] != "field" and r[0] > ret + 20:
            break
        after.append(r)
    check(len(after) > 40 and max(abs(r[3]) for r in after) <= BLUR_LIMIT,
          describe(after, "after the enemy's action, Ashley's chest in the zone on every image"))
    print(f"     (the caster's plane during the action, the rules' choice: Ashley {blur_during:.2f} px soft)")

    # ---- 3. the tunable ----
    game.call("post", layer="gameplay", set={"dof_subject_hold_ashley": False}, snap=True)
    game.run(120)
    rows = watch(game, "off", lambda p: p["subject"]["why"] == "action" and p["subject"]["mode"] >= 7,
                 returned_plus(SECOND * 3 // 2), 1500)
    if rows is None:
        check(False, "another enemy action within 1500 vsyncs (hold off)")
    else:
        modes = [r[1]["subject"]["mode"] for r in rows]
        ret = modes.index(11) if 11 in modes else 0
        off = max(abs(r[3]) for r in rows[ret:ret + 40])
        check(off > 0.1, f"dof_subject_hold_ashley off: Ashley is soft on the return again ({off:.2f} px)")
    game.call("post", layer="gameplay", clear="all", snap=True)


def returned_plus(vsyncs):
    """A stop rule: `vsyncs` images after the camera's return (mode 11) began."""
    def stop(rows):
        modes = [r[1]["subject"]["mode"] for r in rows]
        return 11 in modes and len(rows) - modes.index(11) > vsyncs
    return stop


if __name__ == "__main__":
    sys.exit(main())
