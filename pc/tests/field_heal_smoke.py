#!/usr/bin/env python3
"""A spell cast from the menu in the field heals, plays its effect and gives the control back, also after a tap
on L1/R1 left the camera's turn near its line.

    python3 pc/tests/field_heal_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

The cast waits for the camera to settle (combat camera phase 4: no turn under way, BATTLE 146C.c
handle_combat_camera_zoom). The follow camera's L1/R1 turn steps by its delta.distance, which a room entry leaves 0
and which speeds up only while the camera is further than 0x78 from the turn's target; the right stick leaves the
yaw between two lines, where a short tap on L1 starts a turn within 0x78 of its target: a turn that never moved,
and a cast that never began (HP unchanged, no effect, no control, the game running on). Continues the card into
the save room and, for Heal (action 96, unlocked here), with the yaw between two lines:
  - the camera turn after the tap ends (delta.yaw back to 0) and lands on a line;
  - the cast from the magick tab ends (the field mode back) within 1500 vsyncs, HP is higher, MP lower, the
    effect ran (an action effect instance seen), and Ashley walks again (position changes under the D-pad).
--out keeps the logs."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402

HEAL = 96
UNLOCK = range(88, 104)  # the actions around Heal (the school's spells are found in the magick tab)
SPHERICAL = "vs_battle_cameraCurrentSpherical"
STUCK_YAW = 0x790  # 0x70 below the 0x800 line: a tap on L1 aims at it from within 0x78


def card_default():
    env = os.environ.get("ROOD_TEST_CARD")
    return pathlib.Path(env) if env else ROOT / "pc/build/test-card1.mcd"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(card_default()))
    parser.add_argument("--out", help="keep the logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "field_heal").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_LIGHTS": str(lights), "ROOD_PREFABS": str(out / "prefabs"), "ROOD_LIGHTING": str(out / "lighting"),
           "ROOD_GI": "0"}
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    if not os.environ.get("ROOD_OUT"):  # Continue reads the card only with ROOD_OUT set (run.py sets it)
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-fieldheal-{os.getpid()}.sock"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env, socket_path=socket)
    r = smoke.Run.__new__(smoke.Run)  # (the suite's helpers on this game)
    r.g, r.mode, r.setting, r.holds = g, "field-heal", "off", {}
    try:
        def spherical():
            return struct.unpack("<8i", g.data(SPHERICAL, 32))

        def tap_near_line(button):
            """The yaw between two lines (the stick's), a tap on `button`: the turn must end on a line."""
            for field, value in (("values.yaw", STUCK_YAW), ("delta.pitch", STUCK_YAW), ("delta.yaw", 0),
                                 ("delta.distance", 0)):  # (a room entry leaves the step 0)
                g.store(f"{SPHERICAL}.{field}", value)
            g.run(4)
            g.call("input", buttons=[button], vsyncs=1)
            g.run(120)
            values, delta = spherical()[:4], spherical()[4:]
            return check(delta[0] == 0 and values[0] & 0x1FF == 0,
                         f"{button} tapped at yaw {STUCK_YAW:#x}: the turn ended on a line (yaw {values[0]:#x}, "
                         f"turn {delta[0]})")

        g.call("ui_menu", modern=True)
        g.call("skip_charging", mode="off")
        for action in UNLOCK:
            g.store(f"vs_main_actions[{action}].unlocked", 1)
        a2 = r.actor2(0)
        g.store_data(a2 + ".currentMP", struct.pack("<hh", 50, 50))
        tap_near_line("l1")
        tap_near_line("r1")
        g.store(f"{SPHERICAL}.values.yaw", STUCK_YAW)  # the state the owner's game was in: a tap on L1 in a room
        g.store(f"{SPHERICAL}.delta.pitch", STUCK_YAW)
        g.store(f"{SPHERICAL}.delta.distance", 0)
        g.call("input", buttons=["l1"], vsyncs=1)
        g.run(4)

        def cast(action, heals):
            g.store(a2 + ".currentHP", 60)
            g.store_data(a2 + ".currentMP", struct.pack("<hh", 50, 50))
            r.shell("magick")
            schools = r.ui()["magick"]["schools"]
            school = next((x for x in schools if any(s["id"] == action for s in x["spells"])), None)
            if not check(school is not None, f"action {action} is in the magick tab"):
                return []
            name = next(s["name"] for s in school["spells"] if s["id"] == action)
            for _ in range(8):
                if r.ui()["magick"].get("sub") == school["id"]:
                    break
                g.press("r2", vsyncs=3, settle=4)
            row = next(i for i, s in enumerate(school["spells"]) if s["id"] == action)
            for _ in range(24):
                if r.ui()["magick"]["cursor"] == row:
                    break
                g.press("down", vsyncs=3, settle=4)
            hp0, mp0 = r.stats(0)[:2]
            try:
                g.press("circle", vsyncs=3, settle=1)
                r.wait(lambda: r.mode_now() == (2, smoke.CLOSED), 300, f"{name}: the target")
                g.run(20)
                for _ in range(6):
                    g.call("input", buttons=["circle"], vsyncs=3)
                    g.run(4)
                    if r.camera_mode() not in (1, 3):
                        break
                    g.run(36)
                peak = 0
                for _ in range(1500):
                    g.run(1)
                    peak = max(peak, g.value("vs_effects_primaryInstances"))
                    if r.mode_now()[0] == 1:
                        break
                done = r.mode_now()[0] == 1
                g.run(30)
                hp1, mp1 = r.stats(0)[:2]
                check(done, f"{name} ended: the field mode is back (execMode {r.mode_now()[0]}, camera mode "
                            f"{r.camera_mode()}, camera turn {spherical()[4]})")
                check(mp1 < mp0 and (hp1 > hp0 or not heals), f"{name}: HP {hp0} -> {hp1}, MP {mp0} -> {mp1}")
                check(peak > 0, f"{name}: the effect ran (instances {peak:#x})")
                x0 = g.state()["player"]["x"], g.state()["player"]["z"]
                for button in ("up", "right", "down", "left"):
                    g.hold(button, 40)
                x1 = g.state()["player"]["x"], g.state()["player"]["z"]
                check(x0 != x1, f"{name}: Ashley walks again: {x0} -> {x1}")
            except TimeoutError as e:
                check(False, f"{name} never finished: {e}")
            return [x["id"] for x in school["spells"]]

        school = cast(HEAL, True)
        for action in [x for x in school if x != HEAL][:2]:  # (the stuck camera again, as before the first)
            g.store(f"{SPHERICAL}.values.yaw", STUCK_YAW)
            g.store(f"{SPHERICAL}.delta.pitch", STUCK_YAW)
            g.store(f"{SPHERICAL}.delta.yaw", 0)
            g.store(f"{SPHERICAL}.delta.distance", 0)
            g.call("input", buttons=["l1"], vsyncs=1)
            g.run(4)
            cast(action, False)
    finally:
        g.close()
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("field_heal_smoke: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
