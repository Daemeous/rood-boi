#!/usr/bin/env python3
"""The depth of field's camera subject "actor and target" (dof_subject_others / dof_subject_ashley `actor_target`,
the default; pc/docs/Post_Processing.md, post_profile.cpp subject_depth): one in-focus zone spanning the acting
actor's and its targets' view depths, not one plane.

    python3 pc/tests/dof_range_smoke.py [--card pc/build/test-saves] [--shots DIR]

Deterministic (RPC-exact stepping), 960 x 720, no lights or path tracing, on the renderer selected (ROOD_RENDERER).
Zone 48 room 10 (the battle corpus recipe enemy_cast_wait): an enemy casts at Ashley, a long lens wide open.

1. The default rules are `actor_target`. During the cast (_cameraMode 5) the subject readout reports both actors
   (the performer and the action's target) and a range (near, far) containing both chest depths; the focus is
   the range's near edge and focus_far its far edge; the range eased there (not a jump).
2. The presented picture: the caster's and Ashley's pixels (at their depths in the depth view) are both sharp with
   the range, and Ashley's are softer with the rules on "the actor" (the single plane on the caster).
3. The single plane is today's picture: with the rules on "the actor" (near = far) the picture equals one focused
   by hand (dof_focus manual) at that depth.
4. The margin and the cap are data: margin 0 gives exactly the two chest depths; a cap smaller than their
   distance keeps the actor and reaches only that far.
5. After the action the subject is Ashley again, the range collapsed.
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
from post_smoke import edge_energy, masks, redrawn  # noqa: E402
from dof_smoke import depth_sz  # noqa: E402
from dof_subject_smoke import ROOM, LENS, chest_depth, screen_box, step_until  # noqa: E402

failures = []


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--shots", help="save pictures here (game imagery: keep local)")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print("SKIP: no pinned test card", card)
        return 77
    out = OUT / "dof_range"
    out.mkdir(parents=True, exist_ok=True)
    shots = pathlib.Path(args.shots) if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)

    def save(name, image):
        if shots:
            Image.fromarray(np.clip(image, 0, 255).astype(np.uint8)).save(shots / f"{name}.png")

    work = pathlib.Path(tempfile.mkdtemp(prefix="dof-range-", dir=out))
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
        run(game, out, save)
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
    print("PASS: actor and target: one in-focus zone over both actors; the single plane unchanged")
    return 0


def run(game, out, save):
    game.call("graphics", aa="off")
    ranged = {k: v for k, v in LENS.items() if not k.startswith("dof_subject_")}  # the rules at their defaults
    game.call("post", layer="gameplay", clear="all", set=ranged, snap=True)
    t = game.call("post")["target"]
    check(t["dof_subject_others"] == "actor_target" and t["dof_subject_ashley"] == "actor_target",
          f"default rules: actor and target ({t['dof_subject_others']}, {t['dof_subject_ashley']})")
    game.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
    for _ in range(80):
        game.run(20)
        if game.call("room_goto", action="status")["phase"] in (0, 4):
            break
    r = step_until(game, lambda r: r["subject"]["why"] == "field" and not r["subject"]["pulling"], 120)
    check(r is not None, "the room's field play: the subject is Ashley, a single plane")
    if r:
        s = r["subject"]
        check(s["near"] == s["far"] and r["focus_far"] == r["focus"] if "focus_far" in r else True,
              f"field: no range (near {s['near']}, far {s['far']})")
    before = r["focus"] if r else 0
    track = []
    r = step_until(game, lambda r: r["subject"]["why"] == "action", 900, track)
    if r is None:
        check(False, "an enemy acts within 900 vsyncs")
        return
    r = step_until(game, lambda r: r["subject"]["mode"] == 5 and not r["subject"]["pulling"], 600, track)
    if r is None:
        check(False, "the cast (mode 5) with the focus settled")
        return
    game.run(20)
    r = game.call("post")
    s = r["subject"]
    caster, target = s["performer"], s["action_target"]
    d_caster, d_target = chest_depth(game, caster), chest_depth(game, target)
    lo, hi = min(d_caster, d_target), max(d_caster, d_target)
    check(caster > 0 and target >= 0 and abs(d_caster - d_target) > 0.04 * lo,
          f"the cast: the caster {caster} (SZ {d_caster:.0f}) and its target {target} (SZ {d_target:.0f}) differ in depth")
    check(s["kind"] == "actor_target" and s["actor"] == caster and target in s["targets"],
          f"the readout reports both actors: kind {s['kind']}, actor {s['actor']}, targets {s['targets']}")
    check(s["near"] <= lo * 1.005 and s["far"] >= hi * 0.995 and s["far"] > s["near"],
          f"the range [{s['near']:.0f}, {s['far']:.0f}] contains both depths [{lo:.0f}, {hi:.0f}]")
    check(abs(r["focus"] - s["near"]) < 0.005 * s["near"] and abs(r["focus_far"] - s["far"]) < 0.005 * s["far"],
          f"the focus is the range: {r['focus']:.0f} .. {r['focus_far']:.0f}")
    way = [x["focus_far"] for x in track if x["subject"]["kind"] == "actor_target"]
    start, end = before, s["far"]
    a, b = sorted((start, end))
    between = [x for x in way if a + 0.1 * (b - a) < x < b - 0.1 * (b - a)]
    check(len(between) >= 3 or abs(end - start) < 0.1 * end,
          f"the range eases ({start:.0f} -> {end:.0f}): " + ", ".join(f"{x:.0f}" for x in way[:10]))

    # ---- the presented picture (the focus follows at once from here: the rule changes below show in full) ----
    game.call("post", layer="gameplay", set={"dof_subject_speed": 0, "dof_focus_speed": 0}, snap=True)
    both = redrawn(game, out / "both")
    save("actor-and-target", both)
    _, _, depth = masks(game, out)
    sz = depth_sz(depth)
    game.call("post", layer="gameplay", set={"dof_subject_others": "actor", "dof_subject_ashley": "actor"}, snap=True)
    single = redrawn(game, out / "single")
    save("actor-only", single)
    sing = game.call("post")
    ss = sing["subject"]
    check(ss["kind"] == "actor" and ss["near"] == ss["far"] and sing["focus_far"] == sing["focus"],
          f"rules on the actor: a single plane (near {ss['near']}, far {ss['far']}, focus {sing['focus']})")
    energy = {}
    for slot, name in ((caster, "the caster"), (target, "the target")):
        box, centre = screen_box(game, slot, both.shape)
        d = chest_depth(game, slot)
        own = box & (np.abs(sz - d) < 0.04 * d)
        if own.sum() > 200:
            energy[name] = (edge_energy(both, own), edge_energy(single, own))
        else:
            energy[name] = None
        print(f"     {name} around {centre}: {int(own.sum())} pixels at its depth: {energy[name]}")
    check(all(e is not None for e in energy.values()), "both actors' pixels found at their depths")
    if all(e is not None for e in energy.values()):
        c, tg = energy["the caster"], energy["the target"]
        check(tg[0] > 1.1 * tg[1], f"the target is sharp with the range: edge energy {tg[0]:.1f} vs {tg[1]:.1f} "
              "with the caster alone")
        check(c[0] > 0.9 * c[1], f"the caster stays sharp: {c[0]:.1f} vs {c[1]:.1f}")

    # ---- the single plane is today's picture ----
    game.call("post", layer="gameplay", set={"dof_focus": "manual", "dof_focus_depth": sing["focus"]}, snap=True)
    by_hand = redrawn(game, out / "manual")
    diff = np.abs(single.astype(np.int16) - by_hand.astype(np.int16))
    check(diff.max() <= 3 and diff.mean() < 0.02,
          f"near = far is the single plane: the picture equals one focused by hand (max diff {diff.max()}, mean {diff.mean():.4f})")
    game.call("post", layer="gameplay", set={"dof_focus": "subject", "dof_subject_others": "actor_target",
                                            "dof_subject_ashley": "actor_target"}, snap=True)

    # ---- the margin and the cap are data ----
    game.call("post", layer="gameplay", set={"dof_subject_range_margin": 0}, snap=True)
    game.run(2)
    s = game.call("post")["subject"]
    check(abs(s["near"] - lo) < 0.01 * lo and abs(s["far"] - hi) < 0.01 * hi,
          f"margin 0: the range is the two chest depths ([{s['near']:.0f}, {s['far']:.0f}] vs [{lo:.0f}, {hi:.0f}])")
    cap = (hi - lo) / 2
    game.call("post", layer="gameplay", set={"dof_subject_range_max": cap}, snap=True)
    game.run(2)
    s = game.call("post")["subject"]
    span = s["far"] - s["near"]
    check(span <= cap * 1.01 and s["near"] <= d_caster * 1.01 and s["far"] >= d_caster * 0.99,
          f"cap {cap:.0f}: the zone ({span:.0f} deep) keeps the caster ({d_caster:.0f}) and reaches only that far")
    game.call("post", layer="gameplay", set={"dof_subject_range_margin": 0.08, "dof_subject_range_max": 0,
                                            "dof_subject_speed": 0.4, "dof_focus_speed": 0.15}, snap=True)

    # ---- after the action ----
    r = step_until(game, lambda r: r["subject"]["kind"] == "ashley" and r["subject"]["why"] == "field"
                   and not r["subject"]["pulling"] and abs(r["focus_far"] - r["focus"]) < 0.01 * r["focus"], 900)
    if r is None:
        check(False, "after the action the subject is Ashley again, the range collapsed")
    else:
        s = r["subject"]
        check(s["near"] == s["far"] and abs(r["focus_far"] - r["focus"]) < 0.01 * r["focus"],
              f"after the action: Ashley, a single plane (focus {r['focus']:.0f} .. {r['focus_far']:.0f})")
    game.call("post", layer="gameplay", clear="all", snap=True)


if __name__ == "__main__":
    sys.exit(main())
