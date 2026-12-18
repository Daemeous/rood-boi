#!/usr/bin/env python3
"""The over-the-shoulder camera plugin (pc/plugins/rood.ots_camera; the host's shoulder view, pc/src/camera_stick.c "the
shoulder view"; design pc/docs/plans/2026-12-17-ots-camera-design.md).

    python3 pc/tests/ots_camera_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--main BINARY] [--shots DIR]

Zone 9 room 18 (camera_stick_action_smoke's room) with its enemies, from in-process marks:
  - off: the plugin off (its default), the weapon drawn, Ashley walked and turned: the shoulder view never engaged, held
    or drawn, and the view drawn is the game's own camera every vsync. --main BINARY (a build of main) runs the same lane
    there: every vsync's spherical camera and view matrix must equal this build's;
  - on: the right stick's zoom taken in first (the player's zoom), the plugin on, the weapon sheathed: the view eases in
    (weight rising to 1 within ease_in plus slack, never falling), the follow camera's yaw turns behind Ashley (his facing),
    the eye moves in closer than the game's; it is on with the weapon sheathed and stays on drawn and sheathed again; the
    plugin turned off: the weight eases to 0, the yaw is the player's exactly, the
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
Zone 9 room 18 without its enemies, sheathed then drawn: Ashley run into its corners, along and up its steps and turned
back on himself (ROUTE): every vsync the eye is at least CLOSEST from his middle, never behind a room surface, the view
turned by no more than the recentre's speed (the right stick idle: no swing round in front of him), Ashley in the frame
(about the third line with the arm out), and the eye moves at most STEP a vsync but for a collision pull-in; then the
right stick's free orbit (yaw and tilt move and stay; the tilt stops at pitch_min / pitch_max), R3's recentre, the
recentre after the stick's idle delay while he walks (no faster than recentre_speed), and L3's eased shoulder swap;
sheathed, the Triangle menu suspends the view.
--shots writes a screenshot of each stage there."""
import argparse
import json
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


# The route: Ashley run into corners, along and up the steps, turned back on himself (a direction held from rest and
# changed while held); (left stick, vsyncs).
ROUTE = [([0, -1.0], 90), ([1.0, 0], 60), ([0, 1.0], 90), ([-1.0, 0], 90), ([0, -1.0], 60), ([1.0, 1.0], 60), ([0, 0], 30),
         ([0, 1.0], 60), ([0, 0], 40), ([-1.0, 0], 40), ([0, 0], 30), ([1.0, -1.0], 60), ([0, 0], 30)]
CLOSEST = 100.0  # world units: the eye never nearer Ashley's middle than this (the rig's own arm is 620)
# world units: the largest move of the eye in a vsync, a collision pull-in apart (pulled in at once): main's arm let all
# the way out the vsync after a pull-in to 0 moved it 600
STEP = 160.0
HALF_FOV = (15.5, 12.3)  # degrees either side (x, y) of the view's centre at the game's lens (512; 4:3): Ashley in the frame


def framed(r, ashley):
    """Ashley's head or middle inside the view drawn (the eye toward the shoulder view's target)."""
    eye, target = r["eye"], r["sh"]["target"]
    f = [target[k] - eye[k] for k in range(3)]
    n = math.sqrt(sum(c * c for c in f))
    f = [c / n for c in f]
    right = [-f[2], 0, f[0]]
    rn = math.hypot(right[0], right[2])
    right = [c / rn for c in right]
    up = [right[1] * f[2] - right[2] * f[1], right[2] * f[0] - right[0] * f[2], right[0] * f[1] - right[1] * f[0]]
    for height in (75, 140):
        v = [ashley[0] - eye[0], ashley[1] - height - eye[1], ashley[2] - eye[2]]
        z = sum(v[k] * f[k] for k in range(3))
        x = sum(v[k] * right[k] for k in range(3))
        y = sum(v[k] * up[k] for k in range(3))
        if z > 60 and abs(math.degrees(math.atan2(x, z))) <= HALF_FOV[0] and abs(math.degrees(math.atan2(y, z))) <= HALF_FOV[1]:
            return True
    return False


def screen_x(r, ashley):
    """Ashley's middle across the view drawn: 0 the centre, +-1 the edges (4:3, the lens drawn)."""
    eye, target = r["eye"], r["sh"]["target"]
    f = [target[k] - eye[k] for k in range(3)]
    n = math.sqrt(sum(c * c for c in f))
    f = [c / n for c in f]
    right = [-f[2], 0, f[0]]
    rn = math.hypot(right[0], right[2])
    right = [c / rn for c in right]
    v = [ashley[0] - eye[0], ashley[1] - 110 - eye[1], ashley[2] - eye[2]]
    z = sum(v[k] * f[k] for k in range(3))
    x = sum(v[k] * right[k] for k in range(3))
    half = math.atan(math.tan(math.radians(r["sh"]["fov"] or 26.4) / 2) * 4 / 3)
    return x / max(z, 1) / math.tan(half)


def to_field(g, most=900):
    """Run until the field (exec mode 1: no action of anyone's under way); the vsyncs it took, None past `most`."""
    for v in range(most):
        if g.data("vs_battle_execMode", 1)[0] == 1 and g.data("_cameraMode", 1)[0] == 0:
            return v
        g.run(1)
    return None


def orbit_lane(g, shot, setting):
    """The right stick's free orbit (yaw and tilt move and stay; the tilt's limits), the recentre after the stick's idle
    delay while he moves, R3's recentre and L3's shoulder swap."""
    def yaw():
        return g.call("camera_shoulder")["yaw"]

    lost = []

    def run(n, what):
        """n vsyncs, Ashley in the frame each one (else noted under `what`)."""
        for _ in range(n):
            g.run(1)
            r = sample(g)
            ashley = [g.value(f"vs_actors_actorRecords[0]->instance.position.v{c}") for c in "xyz"]
            if not framed(r, ashley) or r["sh"]["inside"]:
                lost.append(what)

    def deg(a, b):
        return math.remainder(b - a, 4096) * 360 / 4096

    pitch, lo, hi = setting("pitch"), setting("pitch_min"), setting("pitch_max")
    delay, speed = setting("recentre"), setting("recentre_speed")
    g.run(30)
    y0 = yaw()
    g.call("input", right_stick=[1.0, 0], vsyncs=40)
    run(60, "turned")  # (the damped rate settles)
    y1 = yaw()
    run(120, "turned")  # standing, the stick idle past the recentre's delay: it stays
    y2 = yaw()
    check(abs(deg(y0, y1)) >= 45 and abs(deg(y1, y2)) <= 1,
          f"orbit: the right stick turns the view ({deg(y0, y1):.0f} degrees) and it stays there standing "
          f"({deg(y1, y2):.1f} degrees in 2 s)")
    shot("8-orbit-turned")
    g.call("input", right_stick=[0, 1.0], vsyncs=150)
    run(170, "tilted high")
    top = g.call("camera_shoulder")["orbit"][1]
    g.run(60)
    stays = g.call("camera_shoulder")["orbit"][1]
    check(abs(pitch + top - hi) <= 0.5 and abs(stays - top) <= 0.5,
          f"orbit: the tilt stops at the highest ({pitch + top:.1f} against {hi}) and stays ({pitch + stays:.1f})")
    shot("8-orbit-high")
    g.call("input", right_stick=[0, -1.0], vsyncs=200)
    run(220, "tilted low")
    low = g.call("camera_shoulder")["orbit"][1]
    check(abs(pitch + low - lo) <= 0.5, f"orbit: the tilt stops at the lowest ({pitch + low:.1f} against {lo})")
    shot("8-orbit-low")
    # R3: back behind him and level at once
    g.press("r3", 3, 0)
    g.run(90)
    sh = g.call("camera_shoulder")
    check(abs(sh["orbit"][0]) <= 2 and abs(sh["orbit"][1]) <= 0.5,
          f"R3: the view back behind him ({sh['orbit'][0]:.1f} degrees, tilt {sh['orbit'][1]:.1f})")
    # the recentre: turned away, then walked sideways: still for the delay, then back behind him at most `speed`
    g.call("input", right_stick=[1.0, 0], vsyncs=30)
    g.run(30)
    g.run(40)  # (the stick's damped turn settles)
    begin = yaw()
    g.call("input", left_stick=[1.0, 0], vsyncs=int(delay * 60) + 150)
    track = []
    for _ in range(int(delay * 60) + 150):
        g.run(1)
        sh = g.call("camera_shoulder")
        track.append((sh["yaw"], sh["moving"], sh["orbit"][0]))
    waited = int(delay * 60) - 50  # (the stick last turned the view 40 vsyncs before the walk)
    held = max(abs(deg(track[0][0], y)) for y, _, _ in track[:waited])  # (from the walk's first vsync: the turn settled)
    moved = abs(deg(begin, track[-1][0]))
    walking = sum(1 for _, m, _ in track if m)
    fastest = max(abs(deg(a[0], b[0])) for a, b in zip(track, track[1:]))
    check(held <= 1 and moved >= 20 and fastest <= speed * 2 / 59.94 + 0.5,
          f"recentre: still while the stick's idle delay runs ({held:.1f} degrees in {waited} vsyncs), then swings "
          f"behind him as he walks ({moved:.0f} degrees; fastest {fastest:.1f} a vsync, {speed:.0f} a second; moving "
          f"{walking} of {len(track)} vsyncs, {track[-1][2]:.0f} degrees from his facing at the end)")
    shot("8-recentred")
    # L3: the other shoulder, eased; and back
    before = g.call("camera_shoulder")["side_now"]
    g.press("l3", 3, 0)
    sides = []
    for _ in range(int(setting("swap_time") * 60) + 20):
        g.run(1)
        sides.append(g.call("camera_shoulder")["side_now"])
    check(abs(sides[-1] + before) <= 0.5 and all(abs(b - a) <= abs(before) * 0.5 for a, b in zip(sides, sides[1:])),
          f"L3: the camera moves to the other shoulder ({before:.0f} -> {sides[-1]:.0f}) smoothly")
    shot("8-swapped")
    g.press("l3", 3, 0)
    g.run(int(setting("swap_time") * 60) + 20)
    check(abs(g.call("camera_shoulder")["side_now"] - before) <= 0.5, "L3 again: back to the first shoulder")
    check(not lost, f"orbit: Ashley in the frame and the eye out of the room every vsync turned and tilted "
          f"({len(lost)} not: {sorted(set(lost))})")


def route_lane(g, name, shot, recentre_speed):
    """The route: every vsync the eye stays clear of Ashley and of the room, behind his side, him in view."""
    rows = []
    for stick, n in ROUTE:
        if stick != [0, 0]:
            g.call("input", left_stick=stick, vsyncs=n)
        for _ in range(n):
            g.run(1)
            r = sample(g)
            ashley = [g.value(f"vs_actors_actorRecords[0]->instance.position.v{c}") for c in "xyz"]
            r["ashley"] = ashley
            r["middle"] = math.dist(r["eye"], [ashley[0], ashley[1] - 75, ashley[2]])
            r["side"] = abs(turn_units(r["spherical"][0], facing(g))) * 360 / 4096
            r["screen_x"] = screen_x(r, ashley)
            r["framed"] = framed(r, ashley)
            rows.append(r)
            if len(rows) % 30 == 0:
                shot(f"7-{name}-{len(rows):03d}")
    on = [r for r in rows if r["sh"]["drawn"] and r["sh"]["weight"] == 1]
    closest = min(on, key=lambda r: r["middle"])
    check(len(on) == len(rows), f"{name}: the view on the whole route ({len(on)} of {len(rows)} vsyncs)")
    check(closest["middle"] >= CLOSEST, f"{name}: the eye never nearer Ashley than {CLOSEST:.0f} (closest {closest['middle']:.0f})")
    check(not any(r["sh"]["inside"] for r in rows), f"{name}: the eye never behind a room surface")
    # the right stick idle: the view turns by the recentre alone (no swing round in front of him as he turns back)
    most = recentre_speed * 2 / 59.94 + 0.5  # degrees a vsync (the follow camera ticks every other vsync)
    turns = [abs(turn_units(a["spherical"][0], b["spherical"][0])) * 360 / 4096 for a, b in zip(rows, rows[1:])]
    check(max(turns) <= most, f"{name}: the view turns at most the recentre's {recentre_speed:.0f} degrees a second "
          f"(largest {max(turns):.1f} degrees a vsync; at most {most:.1f})")
    xs = sorted(abs(r["screen_x"]) for r in on if r["sh"]["placed"] >= r["sh"]["wanted"] - 1)
    if xs:
        mid = xs[len(xs) // 2]
        check(0.2 <= mid <= 0.45, f"{name}: Ashley about the third line, the arm out (median {mid:.2f} of the half-width "
              f"from the centre; the line at 0.33; {len(xs)} vsyncs)")
    unframed = [i for i, r in enumerate(rows) if not r["framed"]]
    check(not unframed, f"{name}: Ashley in the frame every vsync ({len(unframed)} not"
          f"{', first at ' + str(unframed[0]) if unframed else ''})")
    steps = [math.dist(b["eye"], a["eye"]) for a, b in zip(rows, rows[1:]) if b["sh"]["pulls"] == a["sh"]["pulls"]]
    pulls = rows[-1]["sh"]["pulls"] - rows[0]["sh"]["pulls"]
    check(max(steps) <= STEP, f"{name}: the eye moves at most {STEP:.0f} a vsync but for a pull-in (largest {max(steps):.0f}; "
          f"{pulls} pull-ins)")
    return rows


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

        # ---- on: in whenever the plugin is on (sheathed, then drawn), back to the player's camera when it is turned off
        if g.lua("return rood.game.ashley().battle")["results"][0]:
            g.press("cross", 3, 30)
        g.call("input", right_stick=[0, -1.0], vsyncs=40)  # the player's zoom: in
        g.run(70)
        g.call("input", right_stick=[0.6, 0], vsyncs=20)  # and a turn of their own
        g.run(50)
        player = sample(g)
        check(player["zoom"] < 0.9 and player["offset"] == 1, f"the player's own camera: zoom {player['zoom']:.2f}, turned")
        enable(True)
        check(g.lua_plugins()[PLUGIN]["state"] == "loaded", "rood.ots_camera loads")
        ease_in = setting("ease_in")
        # on with the weapon sheathed (owner, 2026-12-18: whenever the plugin is on), then battle mode; the game's inputs
        # and their vsyncs are main's (the weapon drawn 10 vsyncs in, the lanes below begin 131 after it): the room's
        # Zombie answers the drawn weapon, and the lanes are timed to begin before it strikes
        g.run(10)
        early = sample(g)
        check(g.lua("return rood.game.ashley().battle")["results"][0] is False and 0 < early["sh"]["weight"] < 1,
              f"on, the weapon sheathed: the view comes in (weight {early['sh']['weight']:.2f})")
        shot("1-sheathed")
        g.press("circle", 3, 0)  # (3 vsyncs: the game reads the pad every other vsync; 1 is lost on the odd one)
        ease = [early]
        for _ in range(int(ease_in * 60) + 120):
            g.run(1)
            ease.append(sample(g))
            if shots and len(ease) in (6, 12, 18, 24, 36):
                shot(f"2-ease-{len(ease):02d}")
        weights = [r["sh"]["weight"] for r in ease]
        full = next((i for i, w in enumerate(weights) if w >= 1), None)
        check(full is not None and 10 + full <= ease_in * 60 + EASE_SLACK,
              f"the view eases in ({10 + (full or 0)} vsyncs from on, ease_in {ease_in:.2f} s)")
        check(all(b >= a for a, b in zip(weights, weights[1:])), "the ease in never falls back")
        battle = g.lua("return rood.game.ashley().battle")["results"][0]
        dips = sorted({(r["modes"], r["sh"]["suspended"]) for r in ease[full or 0:] if r["sh"]["weight"] < 1 or not r["sh"]["drawn"]})
        check(battle is True and not dips, f"battle mode: the view stays on (battle {battle}; off in {dips})")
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

        g.press("cross", 3, 0)  # sheathed: the view stays
        g.run(60)
        check(g.call("camera_shoulder")["weight"] == 1, "Cross sheathes: the view stays on")
        ease_out = setting("ease_out")
        enable(False)
        back = []
        for _ in range(int(ease_out * 60) + 90):
            g.run(1)
            back.append(sample(g))
        last = back[-1]
        check(last["sh"]["weight"] == 0 and not last["sh"]["held"], "the plugin off: the view eased out and let the yaw go")
        check(last["spherical"][0] == player["spherical"][0],
              f"the player's yaw back exactly ({last['spherical'][0]} against {player['spherical'][0]})")
        check(abs(last["zoom"] - player["zoom"]) < 1e-6 and last["offset"] == player["offset"],
              f"the player's zoom and stick state back ({last['zoom']:.3f}, offset {last['offset']})")
        check(drawn_is_game(last), "the view drawn is the game's camera again")
        check(last["sh"]["lens"]["drawn"] == last["sh"]["lens"]["game"], "the lens drawn is the game's again")
        shot("9-plugin-off")
        enable(True)
        g.rewind()

        # ---- an attack and a kill end at the shoulder view without overshoot: Ashley out from the wall behind him first
        g.store("vs_actors_actorRecords[0]->instance.position.vz", g.value("vs_actors_actorRecords[0]->instance.position.vz") + 400)
        g.run(60)
        PS.enemy_near(g)
        g.run(30)
        # The room's Zombie strikes at Ashley in its own time (camera modes 7, 9, 11 with no input of his: its action);
        # the lanes begin in the field between its strikes, so the Circle, Triangle and F12 below are his own.
        field_now = to_field(g)
        check(field_now is not None, f"the field between the Zombie's strikes ({field_now} vsyncs)")
        g.mark()
        for name, kill in (("attack", False), ("kill", True)):
            if kill:
                for i in range(1, 16):
                    if g.value(f"vs_battle_actors[{i}]"):
                        g.store(f"vs_battle_actors[{i}]->stats.currentHP", 1)
            battle = g.lua("return rood.game.ashley().battle")["results"][0]
            g.call("input", buttons=["circle"], vsyncs=3)  # the targeting sphere
            opening = []
            for _ in range(30):
                g.run(1)
                opening.append(sample(g))
            sphere = opening[-1]
            seen = [r["modes"] for i, r in enumerate(opening) if not i or opening[i - 1]["modes"] != r["modes"]]
            check(sphere["sh"]["suspended"] == "sphere", f"{name}: the targeting sphere suspends the view ({sphere['sh']['suspended']}; "
                  f"modes in turn {seen}, battle {battle}, weight {sphere['sh']['weight']}, engaged {sphere['sh']['engaged']})")
            g.store("randIndex", 0)  # the strike lands
            g.call("input", buttons=["circle"], vsyncs=3)
            lane, close, field, loot = [], None, None, None
            for v in range(2400):
                g.run(1)
                lane.append(sample(g))
                mode, camera = lane[-1]["modes"]
                if close is None and mode == 2 and camera == 11:
                    close = v
                    shot(f"4-{name}-close")
                if close is not None and loot is None and mode == 2 and camera == 12:
                    # the Zombie dropped loot (its drop rolls the game's random numbers at its death): the loot menu
                    # suspends the view ("loot"); left (Cross, Yes) as a player would
                    loot = v
                    shot(f"4-{name}-loot")
                    import classic_parity as CP
                    CP.loot_input(g, limit=900)
                    g.press("cross", vsyncs=3, settle=6)
                    CP.loot_pick(g, 30)  # leave: Yes
                if close is None and mode == 2 and 6 <= camera <= 9 and shots and not (shots / f"4-{name}-action.png").exists():
                    shot(f"4-{name}-action")
                if close is not None and field is None and mode == 1:
                    field = v
                if field is not None and v - field >= RETURN:
                    break
            runs = [r["modes"] for i, r in enumerate(lane) if not i or lane[i - 1]["modes"] != r["modes"]]
            if not check(close is not None and field is not None, f"{name}: the action closed and the field came back "
                         f"(close {close}, field {field}; modes in turn {runs[:24]})"):
                g.rewind()
                continue
            # The arm the view asks for (before camera collision, which may only shorten it): the ease's own return.
            at_close = lane[close - 1]["sh"]["wanted"]
            final = lane[(loot - 1) if loot is not None else -1]["sh"]["wanted"]
            window = [r["sh"]["wanted"] for r in lane[close:loot]] or [at_close]  # (to the loot menu, where it eases out and back)
            if loot is not None:
                check(lane[loot]["sh"]["suspended"] == "loot" or lane[loot + 1]["sh"]["suspended"] == "loot",
                      f"{name}: the loot menu suspends the view")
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
        to_field(g)
        g.call("system", virtual_pad="north", down=True)
        g.run(4)
        g.call("system", virtual_pad="north", down=False)
        menu, seen = None, []
        for _ in range(60):
            g.run(4)
            r = sample(g)
            if not seen or seen[-1] != r["modes"]:
                seen.append(r["modes"])
            if r["sh"]["suspended"] == "menu" and r["sh"]["weight"] == 0:
                menu = r
                break
        check(menu is not None, f"the Triangle menu suspends the view (weight 0; modes in turn {seen}, last {r['modes']}, {r['sh']['suspended']}, "
              f"weight {r['sh']['weight']}, engaged {r['sh']['engaged']}, since step {r['sh']['vsyncs_since_step']})")
        for _ in range(10):
            g.call("system", virtual_pad="south", down=True)
            g.run(4)
            g.call("system", virtual_pad="south", down=False)
            g.run(12)
            if g.lua("return rood.game.mode()")["results"][0] == "battle":
                break
        g.run(int(ease_in * 60) + 20)
        check(sample(g)["sh"]["weight"] == 1, "the menu closed: the view is back")
        to_field(g)
        g.pause(False)
        g.call("system", key="f12", down=True)
        g.wait_presents(2)
        g.call("system", key="f12", down=False)
        g.wait_presents(4)
        sh = g.call("camera_shoulder")
        check(sh["suspended"] == "free_camera", f"photo mode suspends the view and has the camera ({sh['suspended']}; weight "
              f"{sh['weight']}, since step {sh['vsyncs_since_step']}, modes {g.data('vs_battle_execMode', 1)[0]}, "
              f"{g.data('_cameraMode', 1)[0]})")
        if sh["suspended"] == "free_camera":  # (closed again only if it opened: else F12 would open it here)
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

        # ---- corners and steps (zone 9 room 18 without its enemies), sheathed and drawn
        census.warp(g, *ROOM, enemies=False)
        g.run(60)
        for drawn in (False, True):
            if g.lua("return rood.game.ashley().battle")["results"][0] != drawn:
                g.press("circle" if drawn else "cross", 3, 30)
            g.run(int(ease_in * 60) + 30)
            name = "drawn" if drawn else "sheathed"
            rows = route_lane(g, name, shot, setting("recentre_speed"))
            (out / f"route-{name}.json").write_text(json.dumps(
                [{k: r[k] for k in ("eye", "ashley", "middle", "side", "framed", "sh", "spherical")} for r in rows]))
        census.warp(g, *ROOM, enemies=False)  # (back where the warp puts him: room to walk)
        g.run(60)
        orbit_lane(g, shot, setting)
        # the Triangle menu suspends the view with the weapon sheathed too
        g.press("cross", 3, 30)
        g.call("system", virtual_pad="north", down=True)
        g.run(4)
        g.call("system", virtual_pad="north", down=False)
        menu = None
        for _ in range(60):
            g.run(4)
            sh = g.call("camera_shoulder")
            if sh["suspended"] == "menu" and sh["weight"] == 0:
                menu = sh
                break
        check(menu is not None, "sheathed: the Triangle menu suspends the view (weight 0)")
    finally:
        g.close()
    print(f"{len(failures)} failure(s)" if failures else "ots_camera_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
