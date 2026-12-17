#!/usr/bin/env python3
"""The over-the-shoulder camera plugin (pc/plugins/rood.ots_camera; the host's shoulder view, pc/src/camera_stick.c "the
shoulder view"; design pc/docs/plans/2026-12-17-ots-camera-design.md).

    python3 pc/tests/ots_camera_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--main BINARY] [--shots DIR]

Zone 9 room 18 (camera_stick_action_smoke's room) with its enemies, from in-process marks:
  - off: the plugin off (its default), the weapon drawn, Ashley walked and turned: the shoulder view never engaged, held
    or drawn, and the view drawn is the game's own camera every vsync. --main BINARY (a build of main) runs the same lane
    there: every vsync's spherical camera and view matrix must equal this build's;
  - on: the right stick's zoom taken in first (the player's zoom), the plugin on, the weapon drawn: the view eases in
    (weight rising to 1 within ease_in plus slack, never falling), the follow camera's yaw turns behind Ashley (his facing),
    the eye moves in closer than the game's; Cross sheathes: the weight eases to 0, the yaw is the player's exactly, the
    stick's zoom is the player's, the view drawn is the game's camera again;
  - keep the body in view (Ashley moved out from the wall behind him, below a raised step): the collision lift raises
    the eye until occlusion's rays see all of him (not hidden: no see-through);
  - attack and kill (Ashley moved out from the wall behind him, the Zombie put in front of him): the targeting sphere
    suspends the view; from the action's close (camera mode 11) to RETURN vsyncs into the field the arm the view asks for
    (before camera collision, which only shortens it) stays between the action's own and the shoulder view's (within
    TOLERANCE: no overshoot), the eye is never behind a room surface, and it ends at the shoulder view (weight 1, drawn);
  - suspended: the Triangle menu (suspended "menu", weight 0) and photo mode (F12: "free_camera", its own camera) hand
    the camera back; the menu closed, the view returns.
Zone 29 room 3 (a corridor of the Keep): the weapon drawn, Ashley turned to eight headings and walked: every vsync the
host's check finds no room surface between the look-at and the eye (camera collision; RPC camera_shoulder blocked 0).
--shots writes a screenshot of each stage there."""
import argparse
import math
import os
import pathlib
import shutil
import struct
import sys

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
import camera_stick_action_smoke as action_smoke  # noqa: E402

ROOM = action_smoke.ROOM
CORRIDOR = (29, 3)
PLUGIN = "rood.ots_camera"
RETURN = 120  # vsyncs sampled back in the field
TOLERANCE = 24.0  # world units
EASE_SLACK = 12  # vsyncs past ease_in the weight may take to reach 1
FOV = 50  # degrees: the lens check's field of view

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def sample(g, host=True):
    """One vsync's camera numbers; host: also the shoulder view's and the stick's state (RPC this build has)."""
    look = [c / 4096 for c in struct.unpack("<3i", g.data("vs_view.camera.lookAt", 12))]
    position = [c / 4096 for c in struct.unpack("<3i", g.data("vs_view.camera.position", 12))]
    raw = g.data("vs_view.viewMatrix", 32)
    eye = action_smoke.eye_of(raw)
    sh = g.call("camera_shoulder") if host else {}
    stick = g.call("camera_stick") if host else {"zoom_target": None, "offset": None}
    return {"modes": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]),
            "spherical": struct.unpack("<4i", g.data("vs_battle_cameraCurrentSpherical", 16)), "view": raw.hex(),
            "eye": eye, "game_eye": position, "look": look, "distance": math.dist(eye, look),
            "game_distance": math.dist(position, look), "sh": sh, "zoom": stick["zoom_target"], "offset": stick["offset"]}


def drawn_is_game(r):
    return math.dist(r["eye"], r["game_eye"]) <= 2.0


def facing(g):
    return g.value("vs_actors_actorRecords[0]->instance.facing") & 0xFFF


def turn_units(a, b):
    return (a - b + 2048) % 4096 - 2048


def walk_lane(g, rows, host=True):
    """The weapon drawn, Ashley walked right then up, 300 vsyncs in all."""
    g.press("circle", 3, 30)
    for stick, n in (([0, 0], 120), ([1.0, 0], 40), ([0, 0], 40), ([0, -1.0], 40), ([0, 0], 60)):
        if stick != [0, 0]:
            g.call("input", left_stick=stick, vsyncs=n)
        for _ in range(n):
            g.run(1)
            rows.append(sample(g, host))


def off_rows(binary, card, out):
    """The off lane in another build (--main): its rows."""
    import effect_census as census
    import rood_rpc
    from checkpoints import launch_at
    out.mkdir(parents=True, exist_ok=True)
    mine = rood_rpc.BINARY
    rood_rpc.BINARY = pathlib.Path(binary)
    try:
        g = launch_at("save_room", card=action_smoke.card_copy(out), fast=True, log=out / "main.log",
                      extra_env=action_smoke.env_of(out))
    finally:
        rood_rpc.BINARY = mine
    try:
        census.warp(g, *ROOM, enemies=True)
        g.run(60)
        rows = []
        walk_lane(g, rows, host=False)
        return [(r["spherical"], r["view"]) for r in rows]
    finally:
        g.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    ap.add_argument("--out")
    ap.add_argument("--main", help="a build of main: the off lane must match it vsync by vsync")
    ap.add_argument("--shots", help="a directory for a screenshot of each stage")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    action_smoke.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "ots_camera").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))  # (run.py gives each suite its own)
    shots = pathlib.Path(args.shots).resolve() if args.shots else None
    if shots:
        shots.mkdir(parents=True, exist_ok=True)
    import present_steps as PS
    import effect_census as census
    from checkpoints import launch_at
    g = launch_at("save_room", card=action_smoke.card_copy(out), fast=True, log=out / "game.log", extra_env=action_smoke.env_of(out))

    def shot(name):
        if shots:
            g.screenshot(str(shots / f"{name}.png"))

    def enable(on):
        g.call("lua", action="enable", plugin=PLUGIN, enabled=on)

    def setting(name):
        r = g.lua(f"return rood.settings.get('plugin:{PLUGIN}/{name}')", plugin=PLUGIN)
        return r["results"][0]

    try:
        census.warp(g, *ROOM, enemies=True)
        g.run(60)
        check(g.lua_plugins()[PLUGIN]["enabled"] is False, "the plugin is off by default")
        g.pause()
        g.mark()

        # ---- off: battle mode as without the plugin
        rows = []
        walk_lane(g, rows)
        check(all(not r["sh"]["held"] and not r["sh"]["drawn"] and r["sh"]["weight"] == 0 for r in rows),
              f"off: the shoulder view never held the yaw nor drew ({len(rows)} vsyncs)")
        check(all(drawn_is_game(r) for r in rows), "off: the view drawn is the game's own camera every vsync")
        check(all(r["sh"]["lens"]["drawn"] == r["sh"]["lens"]["game"] for r in rows),
              "off: the lens drawn is the game's projection distance every vsync")
        if args.main:
            other = off_rows(args.main, args.card, out / "main")
            mine = [(r["spherical"], r["view"]) for r in rows]
            same = sum(1 for a, b in zip(mine, other) if a == b)
            check(len(other) == len(mine) and same == len(mine),
                  f"off: the spherical camera and view matrix equal main's every vsync ({same}/{len(mine)})")
        g.rewind()

        # ---- keep the body in view: here (Ashley moved out from the wall, the Zombie near) a raised step stands between
        # a low shoulder eye and Ashley's legs (the game's own camera sees them behind it too): the collision lift
        # raises the eye until occlusion's rays see all of his body (nothing of him seen through the step)
        g.store("vs_actors_actorRecords[0]->instance.position.vz", g.value("vs_actors_actorRecords[0]->instance.position.vz") + 400)
        g.run(60)
        PS.enemy_near(g)
        g.run(30)
        before = g.call("occlusion")["subjects"][0]
        enable(True)
        g.press("circle", 1, 0)
        g.run(150)
        ashley = g.call("occlusion")["subjects"][0]
        sh = g.call("camera_shoulder")
        check(before["rays_blocked"] > 0 and sh["weight"] == 1 and sh["lifted"] > 1 and ashley["rays_blocked"] == 0
              and ashley["fade"] == 0,
              f"a step before Ashley (rays blocked {before['rays_blocked']} from the game's camera): the eye rises "
              f"({sh['lifted']:.1f} degrees) until his body is seen (rays blocked {ashley['rays_blocked']}, "
              f"fade {ashley['fade']})")
        shot("0-step-body-seen")
        enable(False)
        g.rewind()

        # ---- on: in on entering battle mode, back to the player's camera on leaving it
        g.call("input", right_stick=[0, -1.0], vsyncs=40)  # the player's zoom: in
        g.run(70)
        g.call("input", right_stick=[0.6, 0], vsyncs=20)  # and a turn of their own
        g.run(50)
        player = sample(g)
        check(player["zoom"] < 0.9 and player["offset"] == 1, f"the player's own camera: zoom {player['zoom']:.2f}, turned")
        enable(True)
        check(g.lua_plugins()[PLUGIN]["state"] == "loaded", "rood.ots_camera loads")
        ease_in = setting("ease_in")
        g.run(10)
        check(sample(g)["sh"]["weight"] == 0, "on, the weapon sheathed: nothing changes")
        shot("1-field")
        g.press("circle", 1, 0)
        ease = []
        for _ in range(int(ease_in * 60) + 120):
            g.run(1)
            ease.append(sample(g))
            if shots and len(ease) in (6, 12, 18, 24, 36):
                shot(f"2-ease-{len(ease):02d}")
        weights = [r["sh"]["weight"] for r in ease]
        first = next((i for i, w in enumerate(weights) if w > 0), None)
        full = next((i for i, w in enumerate(weights) if w >= 1), None)
        check(first is not None and full is not None and full - first <= ease_in * 60 + EASE_SLACK,
              f"battle mode: the view eases in ({first} -> {full} vsyncs, ease_in {ease_in:.2f} s)")
        check(all(b >= a for a, b in zip(weights, weights[1:])), "the ease in never falls back")
        end = ease[-1]
        behind = turn_units(end["spherical"][0], facing(g))
        check(abs(behind) <= 24, f"the follow camera's yaw is behind Ashley ({end['spherical'][0]} against facing {facing(g)})")
        check(end["distance"] < end["game_distance"] - 200 and end["sh"]["drawn"],
              f"the eye is in close ({end['distance']:.0f} against the game's {end['game_distance']:.0f})")
        shot("3-battle")
        check(end["sh"]["lens"]["drawn"] == end["sh"]["lens"]["game"],
              f"the default field of view ({setting('fov')}) is the game's lens ({end['sh']['lens']})")
        g.mark()  # battle mode, the shoulder view on

        # ---- the lens: the field of view drawn; the game's projection distance stays its own
        g.lua(f"rood.settings.set('plugin:{PLUGIN}/fov', {FOV})", plugin=PLUGIN)
        g.run(8)
        lens = g.call("camera_shoulder")["lens"]
        want = round(120 / math.tan(math.radians(FOV) / 2) * lens["game"] / 512)
        check(abs(lens["drawn"] - want) <= 1 and lens["game"] == g.value("vs_main_projectionDistance") == 512,
              f"fov {FOV}: drawn with {lens['drawn']} (want {want}); the game's own stays {lens['game']}")
        shot("3-battle-fov")
        g.lua(f"rood.settings.set('plugin:{PLUGIN}/fov', 26.4)", plugin=PLUGIN)
        g.rewind()

        g.press("cross", 3, 0)  # sheathe
        back = []
        for _ in range(int(setting("ease_out") * 60) + 90):
            g.run(1)
            back.append(sample(g))
        last = back[-1]
        check(last["sh"]["weight"] == 0 and not last["sh"]["held"], "Cross: the view eased out and let the yaw go")
        check(last["spherical"][0] == player["spherical"][0],
              f"the player's yaw back exactly ({last['spherical'][0]} against {player['spherical'][0]})")
        check(abs(last["zoom"] - player["zoom"]) < 1e-6 and last["offset"] == player["offset"],
              f"the player's zoom and stick state back ({last['zoom']:.3f}, offset {last['offset']})")
        check(drawn_is_game(last), "the view drawn is the game's camera again")
        check(last["sh"]["lens"]["drawn"] == last["sh"]["lens"]["game"], "the lens drawn is the game's again")
        shot("9-left-battle-mode")
        g.rewind()

        # ---- an attack and a kill end at the shoulder view without overshoot: Ashley out from the wall behind him first
        g.store("vs_actors_actorRecords[0]->instance.position.vz", g.value("vs_actors_actorRecords[0]->instance.position.vz") + 400)
        g.run(60)
        PS.enemy_near(g)
        g.run(30)
        g.mark()
        for name, kill in (("attack", False), ("kill", True)):
            if kill:
                for i in range(1, 16):
                    if g.value(f"vs_battle_actors[{i}]"):
                        g.store(f"vs_battle_actors[{i}]->stats.currentHP", 1)
            g.call("input", buttons=["circle"], vsyncs=3)  # the targeting sphere
            g.run(30)
            sphere = sample(g)
            check(sphere["sh"]["suspended"] == "sphere", f"{name}: the targeting sphere suspends the view ({sphere['sh']['suspended']})")
            g.store("randIndex", 0)  # the strike lands
            g.call("input", buttons=["circle"], vsyncs=3)
            lane, close, field = [], None, None
            for v in range(2400):
                g.run(1)
                lane.append(sample(g))
                mode, camera = lane[-1]["modes"]
                if close is None and mode == 2 and camera == 11:
                    close = v
                    shot(f"4-{name}-close")
                if close is None and mode == 2 and 6 <= camera <= 9 and shots and not (shots / f"4-{name}-action.png").exists():
                    shot(f"4-{name}-action")
                if close is not None and field is None and mode == 1:
                    field = v
                if field is not None and v - field >= RETURN:
                    break
            if not check(close is not None and field is not None, f"{name}: the action closed and the field came back"):
                g.rewind()
                continue
            # The arm the view asks for (before camera collision, which may only shorten it): the ease's own return.
            at_close = lane[close - 1]["sh"]["wanted"]
            final = lane[-1]["sh"]["wanted"]
            window = [r["sh"]["wanted"] for r in lane[close:]]
            lo, hi = min(at_close, final) - TOLERANCE, max(at_close, final) + TOLERANCE
            check(min(window) >= lo and max(window) <= hi,
                  f"{name}: from the close the arm stays between the action's {at_close:.0f} and the shoulder's {final:.0f} "
                  f"(widest {max(window):.0f}, closest {min(window):.0f})")
            check(all(not r["sh"]["inside"] for r in lane if r["sh"]["drawn"]), f"{name}: the eye never behind a room surface")
            tail = [r["distance"] for r in lane[-20:]]
            check(lane[-1]["sh"]["weight"] == 1 and lane[-1]["sh"]["drawn"] and max(tail) - min(tail) <= TOLERANCE,
                  f"{name}: it ends at the shoulder view (weight {lane[-1]['sh']['weight']}, settled within {max(tail) - min(tail):.0f})")
            shot(f"5-{name}-after")
            g.rewind()

        # ---- menus and photo mode hand the camera back
        g.call("system", virtual_pad="north", down=True)
        g.run(4)
        g.call("system", virtual_pad="north", down=False)
        menu = None
        for _ in range(60):
            g.run(4)
            r = sample(g)
            if r["sh"]["suspended"] == "menu" and r["sh"]["weight"] == 0:
                menu = r
                break
        check(menu is not None, "the Triangle menu suspends the view (weight 0)")
        for _ in range(10):
            g.call("system", virtual_pad="south", down=True)
            g.run(4)
            g.call("system", virtual_pad="south", down=False)
            g.run(12)
            if g.lua("return rood.game.mode()")["results"][0] == "battle":
                break
        g.run(int(ease_in * 60) + 20)
        check(sample(g)["sh"]["weight"] == 1, "the menu closed: the view is back")
        g.pause(False)
        g.call("system", key="f12", down=True)
        g.wait_presents(2)
        g.call("system", key="f12", down=False)
        g.wait_presents(4)
        sh = g.call("camera_shoulder")
        check(sh["suspended"] == "free_camera", f"photo mode suspends the view and has the camera ({sh['suspended']})")
        g.call("system", key="f12", down=True)
        g.wait_presents(2)
        g.call("system", key="f12", down=False)
        g.wait_presents(4)
        g.pause()
        g.rewind()

        # ---- a corridor: the eye never inside a wall
        g.press("cross", 3, 30)  # sheathed first: the warp's Circle draws the weapon
        census.warp(g, *CORRIDOR, enemies=False)
        g.run(60)
        g.press("circle", 3, 30)
        check(g.lua("return rood.game.ashley().battle")["results"][0] is True, "corridor: battle mode")
        g.run(int(ease_in * 60) + 30)
        before = g.call("camera_shoulder")
        headings = [[math.sin(a * math.pi / 4), -math.cos(a * math.pi / 4)] for a in range(8)]
        for i, stick in enumerate(headings):
            g.call("input", left_stick=stick, vsyncs=45)
            g.run(45)
            g.run(30)
            if i in (0, 2, 4, 6):
                shot(f"6-corridor-{i}")
        after = g.call("camera_shoulder")
        checks = after["checks"] - before["checks"]
        blocked = after["blocked"] - before["blocked"]
        check(checks >= 200 and blocked == 0,
              f"corridor: no room surface between the look-at and the eye ({blocked} of {checks} vsyncs; "
              f"{after['pulls'] - before['pulls']} pull-ins)")
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "ots_camera_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
