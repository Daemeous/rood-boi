#!/usr/bin/env python3
"""The first-person camera plugin (pc/plugins/rood.fps_camera; the host's eye view, pc/src/camera_stick.c "the eye view";
design pc/docs/plans/2026-12-17-fps-camera-design.md).

    python3 pc/tests/fps_camera_smoke.py [--card pc/build/test-saves] [--out DIR] [--main BINARY] [--shots DIR]

Zone 9 room 18 (camera_stick_action_smoke's room) with its enemies, from in-process marks:
  - off: the plugin off (its default), the weapon drawn, Ashley walked and turned: the eye view never engaged, held or
    drew, the view drawn is the game's own camera, its lens the game's, the cutaway and the room's near bucket the game's,
    every vsync. --main BINARY (a build of main) runs the same lane there: every vsync's spherical camera and view matrix
    must equal this build's;
  - on (its button, the port's action "fps_camera"): the view eases in to his eyes; the eye follows his head (the middle
    of his head's bones, fed each game frame) within the stabiliser's reach, and the view drawn is that eye; the lens is
    the plugin's field of view (the game's projection distance its own), the cutaway is off, the room's near bucket is
    the plugin's near plane;
  - depth of field (the owner's: physical, focus on the camera's subject): the plugin off, the third-person one on
    Ashley; at his eyes the first-person one instead (off unless dof_fp; on, focused on the depth at the view's centre);
  - his head: a few bones (hair, head, neck) hidden, the rest of his body drawn; looking down, the picture differs with
    the head shown (it would be in the way) and not;
  - walking: the left stick walks where the view looks (the right stick turned it), and standing his body turns to it;
  - attack and kill (Ashley moved out from the wall behind him, the Zombie put in front of him): the targeting sphere
    suspends the view; from the action's start (plus the ease) to its end the eye stays at his head (weight 1, drawn, the
    lens fixed against the action's zoom); back in the field the view is his eyes again and the right stick turns it;
  - suspended: the Triangle menu (suspended "menu", weight 0) and photo mode (F12: "free_camera") hand the camera back;
    the menu closed, the view returns; the button again: the player's camera back exactly.
Zone 29 room 3 (a corridor of the Keep): Ashley turned to eight headings and walked: every vsync the host's check finds
no room surface between his body's middle and the eye (RPC camera_eye blocked 0).
--shots writes a screenshot of each stage there."""
import argparse
import math
import os
import pathlib
import shutil
import struct
import sys
import time

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402
import camera_stick_action_smoke as action_smoke  # noqa: E402

ROOM = action_smoke.ROOM
CORRIDOR = (29, 3)
PLUGIN = "rood.fps_camera"
HEAD_REACH = 64.0  # world units: the eye from his head's middle now (forward 12, plus the stabiliser's lag behind a lunge:
#                   it keeps only bob's share of the head's quick motion, by design)
DRAWN = 4.0  # world units: the eye read back from the view matrix (fixed point) against the eye view's own
EASE_SLACK = 12  # vsyncs past the ease the weight may take to reach 1
PHOTO_VSYNCS, PHOTO_PRESENTS = 60, 600  # the longest photo mode may take to answer its key (it takes 1 to 3 vsyncs)
WALK_ERROR = 10.0  # degrees between the walk and the view's heading
DOF = {"dof": True, "dof_model": "physical", "dof_focus": "subject", "dof_fstop": 2, "dof_focus_speed": 0}  # (the owner's)

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def sample(g, host=True):
    """One vsync's camera numbers; host: also the eye view's state (RPC this build has)."""
    look = [c / 4096 for c in struct.unpack("<3i", g.data("vs_view.camera.lookAt", 12))]
    position = [c / 4096 for c in struct.unpack("<3i", g.data("vs_view.camera.position", 12))]
    raw = g.data("vs_view.viewMatrix", 32)
    return {"modes": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]),
            "spherical": struct.unpack("<4i", g.data("vs_battle_cameraCurrentSpherical", 16)), "view": raw.hex(),
            "eye": action_smoke.eye_of(raw), "game_eye": position, "look": look,
            "ey": g.call("camera_eye") if host else {}, "lens": g.call("camera_eye")["lens"] if host else {}}


def drawn_is_game(r):
    return math.dist(r["eye"], r["game_eye"]) <= 2.0


def head_numbers(r):
    """(the view drawn from the eye view's eye, that eye from his head's middle), world units."""
    ey = r["ey"]
    return round(math.dist(r["eye"], ey["eye"]), 1), round(math.dist(ey["eye"], ey["head"]), 1)


def worst(rows):
    """The rows' largest head_numbers, and the eye view's state at the worst."""
    if not rows:
        return None
    r = max(rows, key=lambda r: sum(head_numbers(r)))
    return head_numbers(r), r["ey"]["suspended"], r["ey"]["weight"], r["ey"]["drawn"], r["modes"]


def at_head(r):
    """The view drawn is the eye view's eye, and that eye is at his head."""
    ey = r["ey"]
    return ey["drawn"] and math.dist(r["eye"], ey["eye"]) <= DRAWN and math.dist(ey["eye"], ey["head"]) <= HEAD_REACH


def walk_lane(g, rows, host=True):
    """The weapon drawn, Ashley walked right then up, 300 vsyncs in all."""
    g.press("circle", 3, 30)
    for stick, n in (([0, 0], 120), ([1.0, 0], 40), ([0, 0], 40), ([0, -1.0], 40), ([0, 0], 60)):
        if stick != [0, 0]:
            g.call("input", left_stick=stick, vsyncs=n)
        for _ in range(n):
            g.run(1)
            rows.append(sample(g, host))


def photo_key(g, opens):
    """Photo mode's key pressed and let go at once, then the view's state once photo mode has answered: the press is kept until a game frame
    takes it to the plugin, and the game holds (or goes on) a frame or two later (PHOTO_VSYNCS or PHOTO_PRESENTS at most: held, no vsync passes)."""
    began = g.status()
    g.call("system", key="f12", down=True)
    g.call("system", key="f12", down=False)
    while g.call("photo")["phase"] != ("held" if opens else "running"):
        now = g.status()
        if now["vsync"] - began["vsync"] >= PHOTO_VSYNCS or now["presents"] - began["presents"] >= PHOTO_PRESENTS:
            check(False, f"photo mode {'opens' if opens else 'closes'} at one short press of its key")
            break
        time.sleep(0.002)
    return g.call("camera_eye")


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


def pixels(g, path):
    """The game's picture (RPC screenshot, a binary PPM) as bytes."""
    g.call("screenshot", path=str(path))
    data = path.read_bytes()
    fields, i = [], 0
    while len(fields) < 4:  # P6, width, height, maximum
        while data[i:i + 1].isspace():
            i += 1
        j = i
        while not data[j:j + 1].isspace():
            j += 1
        fields.append(data[i:j])
        i = j
    return data[i + 1:]


def heading_error(move, yaw):
    """Degrees between a move on the floor (dx, dz) and the view's heading at follow-camera yaw `yaw` (units)."""
    y = yaw * 2 * math.pi / 4096
    a = math.degrees(math.atan2(move[0], move[1]) - math.atan2(-math.sin(y), -math.cos(y)))
    return (a + 180) % 360 - 180


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--main", help="a build of main: the off lane must match it vsync by vsync")
    ap.add_argument("--shots", help="a directory for a screenshot of each stage")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    action_smoke.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "fps_camera").resolve()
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

    def set_setting(name, value):
        g.lua(f"rood.settings.set('plugin:{PLUGIN}/{name}', {value})", plugin=PLUGIN)

    def toggle():
        """Its button (Bindings > First-person camera: F10 here)."""
        g.call("system", key="f10", down=True)
        g.run(2)
        g.call("system", key="f10", down=False)
        g.run(2)

    def eased(limit):
        """Run until the eye view's weight is 1 (at most `limit` vsyncs): the vsyncs it took, or None."""
        for v in range(limit):
            g.run(1)
            if g.call("camera_eye")["weight"] >= 1:
                return v + 1
        return None

    try:
        g.call("settings", apply="bind_key_fps_camera f10")  # (no key by default)
        census.warp(g, *ROOM, enemies=True)
        g.run(60)
        check(g.lua_plugins()[PLUGIN]["enabled"] is False, "the plugin is off by default")
        g.call("post", layer="gameplay", clear="all", set=DOF, snap=True)
        g.run(20)
        r = g.call("post")
        check(not r["first_person"] and r["flags"] & 1 and r["subject"]["kind"] == "ashley" and r["focus"] > 16,
              f"off: the third-person depth of field, its subject Ashley (focus {r['focus']:.0f}, his depth {r['subject']['depth']:.0f})")
        g.call("post", layer="gameplay", clear="all", snap=True)
        g.pause()
        g.mark()

        # ---- off: as without the plugin
        rows = []
        walk_lane(g, rows)
        check(all(not r["ey"]["held"] and not r["ey"]["drawn"] and r["ey"]["weight"] == 0 for r in rows),
              f"off: the eye view never held the yaw nor drew ({len(rows)} vsyncs)")
        check(all(drawn_is_game(r) for r in rows), "off: the view drawn is the game's own camera every vsync")
        check(all(r["lens"]["drawn"] == r["lens"]["game"] for r in rows), "off: the lens drawn is the game's every vsync")
        check(all(r["ey"]["cutaway"] == 1 and r["ey"]["near_bucket"] == 8 for r in rows),
              "off: the cutaway and the room's near bucket are the game's every vsync")
        if args.main:
            other = off_rows(args.main, args.card, out / "main")
            mine = [(r["spherical"], r["view"]) for r in rows]
            same = sum(1 for a, b in zip(mine, other) if a == b)
            check(len(other) == len(mine) and same == len(mine),
                  f"off: the spherical camera and view matrix equal main's every vsync ({same}/{len(mine)})")
        g.rewind()

        # ---- on: its button puts the view at his eyes
        g.store("vs_actors_actorRecords[0]->instance.position.vz", g.value("vs_actors_actorRecords[0]->instance.position.vz") + 400)
        g.run(60)
        player = sample(g)
        enable(True)
        check(g.lua_plugins()[PLUGIN]["state"] == "loaded", "rood.fps_camera loads")
        g.run(10)
        check(g.call("camera_eye")["weight"] == 0, "on, its button not pressed: nothing changes")
        toggle()
        ease = setting("ease")
        took = eased(int(ease * 60) + EASE_SLACK + 4)
        check(took is not None and took <= ease * 60 + EASE_SLACK, f"its button: the view eases in ({took} vsyncs, ease {ease:.2f} s)")
        rows = []
        for _ in range(30):
            g.run(1)
            rows.append(sample(g))
        ey = rows[-1]["ey"]
        check(all(at_head(r) for r in rows),
              f"the view drawn is the eye at his head (worst {worst(rows)})")
        check(ey["vsyncs_since_pose"] <= 2 and ey["head_valid"], f"his head is fed each game frame ({ey['vsyncs_since_pose']} vsyncs)")
        fov = setting("fov")
        want = round(120 / math.tan(math.radians(fov) / 2))
        lens = rows[-1]["lens"]
        check(abs(lens["drawn"] - want) <= 1 and lens["game"] == g.value("vs_main_projectionDistance"),
              f"the lens: fov {fov} drawn with {lens['drawn']} (want {want}); the game's own stays {lens['game']}")
        check(ey["cutaway"] == 0 and ey["near_bucket"] == int(setting("near") / 4),
              f"the cutaway off, the room's near bucket the plugin's ({ey['near_bucket']})")
        shot("1-eyes")
        g.mark()  # the eye view on, the field

        # ---- depth of field: the first-person one (focus on what the view looks at), not the third-person one (its
        # subject, Ashley, is at the eye: it held the focus where the follow camera left it, blurring the view)
        g.call("post", layer="gameplay", clear="all", set=DOF, snap=True)
        g.run(20)
        r = g.call("post")
        check(r["first_person"] and not (r["flags"] & 1),
              f"depth of field: the first-person view's (the third-person one off here: first_person {r['first_person']}, "
              f"flags {r['flags']}, focus {r['focus']:.0f})")
        g.call("post", layer="gameplay", set={"dof_fp": True, "dof_fp_focus_speed": 0}, snap=True)
        g.run(30)
        r = g.call("post")
        probe = r["probe"]
        check(r["flags"] & 1 and probe["on"] and probe["uv"] == [0.5, 0.5] and probe["sz"] > 16
              and abs(r["focus"] - probe["sz"]) <= 0.05 * probe["sz"],
              f"first-person depth of field: focus on the view's centre (focus {r['focus']:.0f}, the depth there {probe['sz']:.0f})")
        g.call("post", layer="gameplay", clear="all", snap=True)
        g.rewind()

        # ---- his head hidden, his body drawn: looking down
        g.call("input", right_stick=[0, 1.0], vsyncs=40)
        g.run(50)
        ey = g.call("camera_eye")
        bones = ey["head_bones"]
        check(ey["pitch"] >= 60 and 1 <= bones <= 4 and ey["hidden_draws"] > 0,
              f"looking down ({ey['pitch']:.0f} degrees): {bones} of his bones hidden (hair, head, neck), the rest drawn")
        hidden = pixels(g, out / "down.ppm")
        shot("2-down")
        set_setting("hide_head", "false")
        g.run(6)
        shown = pixels(g, out / "down-head.ppm")
        shot("2-down-head")
        changed = sum(1 for a, b in zip(hidden[::3], shown[::3]) if abs(a - b) > 24)
        check(len(hidden) == len(shown) and changed > len(hidden) // 3 // 200,
              f"his head drawn would be in the way ({changed} pixels change with it shown)")
        set_setting("hide_head", "true")
        g.rewind()

        # ---- walking goes where the view looks; standing, his body turns to it
        best = None
        for k in range(8):
            g.rewind()
            if k:
                g.call("input", right_stick=[1.0, 0], vsyncs=18 * k)
                g.run(18 * k + 100)
            ey = g.call("camera_eye")
            turned = abs(((ey["facing"] - ey["yaw"]) + 2048) % 4096 - 2048) <= 24
            f0 = ey["feet"]
            g.call("input", left_stick=[0, -1.0], vsyncs=20)
            g.run(20)
            f1 = g.call("camera_eye")["feet"]
            move = (f1[0] - f0[0], f1[2] - f0[2])
            if math.hypot(*move) > 60 and (best is None or math.hypot(*move) > best[1]):
                best = (k, math.hypot(*move), heading_error(move, ey["yaw"]), turned, ey["yaw"])
        check(best is not None and abs(best[2]) <= WALK_ERROR and best[3],
              f"the left stick walks where the view looks (yaw {best and round(best[4])}: {best and best[1]:.0f} units, "
              f"{best and best[2]:.1f} degrees off) and standing his body had turned to the view ({best and best[3]})")
        g.rewind()

        # ---- an attack and a kill keep the eye at his head
        g.press("circle", 3, 30)  # battle mode
        check(g.lua("return rood.game.ashley().battle")["results"][0] is True and g.call("camera_eye")["weight"] == 1,
              "battle mode: still at his eyes (the weapon drawn from his eyes too)")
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
            r = sample(g)
            check(r["ey"]["suspended"] == "sphere", f"{name}: the targeting sphere suspends the view ({r['ey']['suspended']})")
            g.store("randIndex", 0)  # the strike lands
            g.call("input", buttons=["circle"], vsyncs=3)
            lane, start, field = [], None, None
            for v in range(2400):
                g.run(1)
                lane.append(sample(g))
                mode, camera = lane[-1]["modes"]
                if start is None and mode == 2 and 6 <= camera <= 11:
                    start = v
                if start is not None and shots and v == start + int(ease * 60) + 10:
                    shot(f"3-{name}")
                if start is not None and field is None and mode == 1:
                    field = v
                if field is not None and v - field >= int(ease * 60) + EASE_SLACK + 30:
                    break
            if not check(start is not None and field is not None, f"{name}: the action ran and the field came back"):
                g.rewind()
                continue
            settled = start + int(ease * 60) + EASE_SLACK
            action = [r for r in lane[settled:field] if r["modes"][0] == 2 and 6 <= r["modes"][1] <= 11]
            check(action and all(r["ey"]["weight"] == 1 and at_head(r) for r in action),
                  f"{name}: through the action the eye stays at his head ({len(action)} vsyncs; worst {worst(action)})")
            check(action and all(abs(r["lens"]["drawn"] - want) <= 1 for r in action),
                  f"{name}: the lens stays the plugin's through the action's zoom")
            last = lane[-1]
            check(last["ey"]["weight"] == 1 and at_head(last), f"{name}: back in the field the view is his eyes ({worst([last])})")
            check(all(not r["ey"]["inside"] for r in lane if r["ey"]["drawn"]), f"{name}: the eye never behind a room surface")
            for _ in range(600):  # (the Zombie's own action may run now: the field's stick waits for it)
                if g.data("vs_battle_execMode", 1)[0] == 1:
                    break
                g.run(1)
            yaw = g.call("camera_eye")["yaw"]
            g.call("input", right_stick=[1.0, 0], vsyncs=10)
            g.run(12)
            now = g.call("camera_eye")
            check(abs(((now["yaw"] - yaw) + 2048) % 4096 - 2048) > 20,
                  f"{name}: the right stick turns the view again ({yaw:.0f} -> {now['yaw']:.0f}; suspended {now['suspended']}, "
                  f"modes {sample(g, False)['modes']})")
            shot(f"4-{name}-after")
            g.rewind()

        # ---- menus and photo mode hand the camera back
        g.call("system", virtual_pad="north", down=True)
        g.run(4)
        g.call("system", virtual_pad="north", down=False)
        menu = None
        for _ in range(60):
            g.run(4)
            ey = g.call("camera_eye")
            if ey["suspended"] == "menu" and ey["weight"] == 0:
                menu = ey
                break
        check(menu is not None and drawn_is_game(sample(g)), "the Triangle menu suspends the view (weight 0, the game's camera)")
        shot("5-menu")
        for _ in range(10):
            g.call("system", virtual_pad="south", down=True)
            g.run(4)
            g.call("system", virtual_pad="south", down=False)
            g.run(12)
            if g.lua("return rood.game.mode()")["results"][0] == "battle":
                break
        check(eased(int(ease * 60) + EASE_SLACK + 30) is not None, "the menu closed: the view is back at his eyes")
        shot("6-menu-back")
        g.pause(False)
        ey = photo_key(g, True)
        check(ey["suspended"] == "free_camera", f"photo mode suspends the view and has the camera ({ey['suspended']})")
        ey = photo_key(g, False)
        check(ey["suspended"] != "free_camera", f"its key again gives the view back ({ey['suspended']})")
        g.pause()
        g.rewind()

        # ---- the button again: the player's camera back exactly
        g.press("cross", 3, 30)
        toggle()
        for _ in range(int(ease * 60) + 60):
            g.run(1)
        last = sample(g)
        check(last["ey"]["weight"] == 0 and not last["ey"]["held"], "its button again: the view eased out and let the yaw go")
        check(last["spherical"][0] == player["spherical"][0] and drawn_is_game(last)
              and last["lens"]["drawn"] == last["lens"]["game"] and last["ey"]["cutaway"] == 1,
              f"the player's yaw back exactly ({last['spherical'][0]} against {player['spherical'][0]}), the game's camera, lens and cutaway")
        g.rewind()

        # ---- a corridor: the eye never inside a wall
        census.warp(g, *CORRIDOR, enemies=False)
        g.run(60)
        toggle()  # (its button turned it off above: the plugin's own state is not rewound)
        check(eased(int(ease * 60) + EASE_SLACK + 60) is not None, "corridor: at his eyes")
        before = g.call("camera_eye")
        for i in range(8):
            g.call("input", right_stick=[1.0, 0], vsyncs=18)
            g.run(20)
            g.call("input", left_stick=[0, -1.0], vsyncs=45)
            g.run(45)
            g.run(20)
            if i in (0, 2, 4, 6):
                shot(f"7-corridor-{i}")
        after = g.call("camera_eye")
        checks = after["checks"] - before["checks"]
        blocked = after["blocked"] - before["blocked"]
        check(checks >= 200 and blocked == 0, f"corridor: no room surface between his body and the eye ({blocked} of {checks} vsyncs)")
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "fps_camera_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
