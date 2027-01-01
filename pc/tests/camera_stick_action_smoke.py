#!/usr/bin/env python3
"""The right stick's free view during actions (pc/src/camera_stick.c "the free view during an action").

    python3 pc/tests/camera_stick_action_smoke.py [--card pc/build/test-saves] [--out DIR] [--main BINARY]

During an action the game holds its camera; the stick orbits and zooms the view drawn about the action camera's own look-at
(vs_render_buildCameraViewMatrix), the game's camera and the matrix the game reads stay its own, and when the action ends the
follow camera takes the turn over.

Zone 9 room 18 with its enemies (skip_charging_smoke.py's room), four actions: Ashley's attack on the Zombie put in front of
him (present_steps.enemy_near), a Solid Shock cast through the modern menus (skip_charging_smoke.Run), a Break Art (202,
break_art_particles_smoke.py's) through the modern Abilities menu and a Cure Root (Items > Misc) on Ashley. Each from an
in-process mark just before the confirming press, three times: no stick, then the stick held right and down once the action's
camera runs (field mode 2, camera mode 4 or later), then the stick held right from the press to the field. Per vsync the view drawn (vs_view.viewMatrix: its eye), the game's own camera
(position, look-at, angles, the spherical values), the battle's modes, every actor's HP, MP and position, and the random index.
Checks, per action:
  - no stick: the free view never drawn (RPC camera_stick action.drawn 0) and the view drawn is the game's camera's;
  - the stick: the free view drawn, its eye turned well away from the no-stick run's (more than 30 degrees about the look-at);
  - the game: every vsync of the action, modes, game camera, actors and random index the same with the stick as without (the
    game never reads the free view; from the field's first frame the follow camera is turned by the handover);
  - the release: back in the field the follow camera took the turn over (action.handovers), its yaw turned by the orbit; the
    view drawn moves no more from one vsync to the next across the release than the no-stick run's camera does (plus slack);
  - held through: every game frame of the action (each camera mode: the camera's move to the caster, casting, the effect, the
    camera's return) the orbit turns the way the stick holds it, by at least half the orbit speed's turn, and the free view is
    drawn. Before, a step that showed more of what lies past the room's built geometry than the game's own view did was
    refused and the orbit eased back toward the game's view against the stick: in this room a spell's or an item's effect
    (camera mode 7) held it still for its whole length.
  - the zoom: the stick's zoom during the action, times the follow camera's, is the follow camera's own afterwards (before, it
    eased back to the zoom the action began with);
  - an action begun in the field afterwards waits for the game's camera to reach it, from wherever the player's zoom has it: with
    a zoom kept it is released a frame or two sooner or later, as with any zoom made in the field. So the zooming run is
    compared up to that action, and a run with the turn alone through all of it;
  - the distance: held through, the eye stays at the game's own distance from the look-at (nothing zoomed out), within 5%, in the
    wall lane: zone 48 room 4, a Cure Root on Ashley at the Continue place, a wall 236 units from the look-at on one side. Before,
    the turn past that wall pulled the view in to a quarter of the distance in one vsync (the action's arm stopped before
    any drawn surface near the look-at; the field's follow camera never comes nearer than the game's own distance). This
    lane is judged on the held run alone: the room's ambient particles draw random numbers by where the view faces, as they
    do for a turn in the field, so its random index is not the same with the stick as without.
The lanes above run with the setting action_camera on Original, the game's own framing, which they judge the stick against. The lanes
of STAYS run again with it on Stays put (action_camera_smoke.py judges that framing): the same checks of the stick, but for the two
that measure against the game's distance and an untouched view; and the game through the action, every vsync, is the Original's.
--main BINARY (a build of main) runs each action's no-stick lane there too: every vsync's view matrix, game state (modes,
camera, actors, random index) and VRAM digest (RPC snapshot hash; its heap, statics and overlay hashes take in host state and
code, which differ between builds) must equal this build's. --out keeps the logs."""
import argparse
import json
import math
import os
import pathlib
import shutil
import struct
import sys
import tempfile

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)
STICK = [1.0, 0.35]  # right (the orbit) and a little down (zoom out)
STICK_VSYNCS = 50
TURN = [1.0, 0.0]  # the turn alone
HELD = [1.0, 0.0]  # the stick held right through the action (the orbit alone)
WALL_ROOM = (48, 4)  # where the warp leaves Ashley a wall is 236 units from the look-at
ZOOM_KEEP = 0.02  # the zoom after the action against the one the stick left
DISTANCE_KEEP = 0.05  # of the game's distance (the camera's own move lags the matrix by a step)
HELD_SHARE = 0.5  # of the orbit speed's turn each game frame
AFTER = 60  # vsyncs sampled back in the field
TURNED = 30  # degrees: the stick's eye at least this far round from the game's
SLACK = 24.0  # world units: a release step beyond the game's own camera's

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def eye_of(raw):
    """The eye (world units) of a GTE view matrix (9 shorts, pad, 3 ints): -M^-1 t."""
    m = struct.unpack_from("<9h", raw, 0)
    t = struct.unpack_from("<3i", raw, 20)
    a = [[m[r * 3 + c] / 4096.0 for c in range(3)] for r in range(3)]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
           + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    if abs(det) < 1e-12:
        return (0.0, 0.0, 0.0)
    inv = [[(a[(c + 1) % 3][(r + 1) % 3] * a[(c + 2) % 3][(r + 2) % 3] - a[(c + 1) % 3][(r + 2) % 3] * a[(c + 2) % 3][(r + 1) % 3]) / det
            for c in range(3)] for r in range(3)]
    return tuple(-sum(inv[r][k] * t[k] for k in range(3)) for r in range(3))


def sample(g, hashes=False):
    view = g.data("vs_view.viewMatrix", 32)
    actors = []
    for slot in range(16):
        if g.value(f"vs_battle_actors[{slot}]"):
            a2 = f"vs_battle_actors[{slot}]->stats"
            actors.append((slot, g.value(a2 + ".currentHP"), g.value(a2 + ".currentMP")))
    places = []
    for i in range(17):
        if g.value(f"vs_actors_actorRecords[{i}]"):
            places.append(struct.unpack("<3h4xh", g.data(f"vs_actors_actorRecords[{i}]->instance.position", 12)))
    game = {"modes": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]),
            "camera": (g.data("vs_view.camera.position", 12).hex(), g.data("vs_view.camera.lookAt", 12).hex(),
                       g.data("vs_view.camera.angles", 12).hex(), g.data("vs_battle_cameraCurrentSpherical", 16).hex()),
            "actors": actors, "places": places, "rand": g.value("randIndex")}
    row = {"game": game, "view": view.hex(), "eye": eye_of(view), "look": struct.unpack("<3i", g.data("vs_view.camera.lookAt", 12)),
           "stick": g.call("camera_stick"), "facing": struct.unpack("<I", g.data("vs_view.firstPersonViewFacing", 4))[0],
           "yaw": struct.unpack("<3i", g.data("vs_view.camera.angles", 12))[1]}
    if hashes:
        row["images"] = g.call("snapshot", action="hash")["images"]
    return row


STAYS = ("attack", "item")  # the lanes run with the view staying put too
CAMERA = "original"  # the setting action_camera of the lanes running


def lane(g, confirm, stick, hashes=False):
    """From the mark: the confirming press, then vsync by vsync to AFTER vsyncs back in the field."""
    rows = []
    confirm()
    pressed = False
    field = None
    for v in range(3000):
        g.run(1)
        row = sample(g, hashes)
        rows.append(row)
        execmode, cammode = row["game"]["modes"]
        if stick and not pressed and execmode == 2 and cammode >= 4:
            g.call("input", right_stick=stick, vsyncs=STICK_VSYNCS)
            pressed = True
        if execmode == 1 and v > 20:
            field = v if field is None else field
            if v - field >= AFTER:
                break
    return rows, field


def held_lane(g, confirm):
    """From the mark: the stick held right from the confirming press to the field; per vsync the modes and the orbit."""
    rows = []
    confirm()
    for v in range(3000):
        g.call("input", right_stick=HELD, vsyncs=4)
        g.run(1)
        a = g.call("camera_stick")["action"]
        modes = (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])
        look = [x / 4096 for x in struct.unpack("<3i", g.data("vs_view.camera.lookAt", 12))]
        place = [x / 4096 for x in struct.unpack("<3i", g.data("vs_view.camera.position", 12))]
        rows.append({"distance": math.dist(eye_of(g.data("vs_view.viewMatrix", 32)), look), "game_distance": math.dist(place, look),
                     "modes": modes, "yaw": a["yaw"], "steps": a["steps"], "drawn": a["drawn"], "releasing": a["releasing"],
                     "vsync": v})
        if modes[0] == 1 and v > 20:
            break
    return rows


def judge_held(name, rows, speed):
    """Each game frame of the action the orbit turns as the stick holds it (right: its yaw falls)."""
    acting = lambda m: (m[0] == 2 and 4 <= m[1] <= 11) or m[0] == 4
    steps, last = {}, None
    for i in range(1, len(rows)):
        r = rows[i]
        if r["steps"] == rows[i - 1]["steps"] or not acting(r["modes"]):
            last = None if not acting(r["modes"]) else last
            continue
        if last is not None:
            turn = (r["yaw"] - rows[last]["yaw"] + 180) % 360 - 180
            want = -speed * (r["vsync"] - rows[last]["vsync"]) / 59.94
            steps.setdefault(r["modes"][1], []).append((turn, want, r["drawn"]))
        last = i
    if CAMERA == "original":  # (staying put, the distance is the framing's, not the game's)
        off = [(r["vsync"], round(r["distance"]), round(r["game_distance"])) for r in rows
               if acting(r["modes"]) and r["drawn"] and abs(r["distance"] / r["game_distance"] - 1) > DISTANCE_KEEP]
        check(not off, f"{name}, held: the view turns at the game's own distance ({len(off)} vsyncs off by more than "
              f"{DISTANCE_KEEP:.0%}{': vsync, eye, game ' + str(off[:3]) if off else ''})")
    total = sum(len(x) for x in steps.values())
    check(total > 20, f"{name}, held: the orbit stepped through the action ({total} game frames, camera modes {sorted(steps)})")
    for mode, xs in sorted(steps.items()):
        refused = [(round(t, 2), round(w, 2)) for t, w, d in xs if not d or t > w * HELD_SHARE]
        check(not refused, f"{name}, held: camera mode {mode}: the orbit turns with the stick every game frame ({len(xs)}; "
              f"{len(refused)} not{': turn/wanted ' + str(refused[:4]) if refused else ''})")


def yaw_about(eye, look):
    return math.degrees(math.atan2(eye[0] - look[0] / 4096.0, eye[2] - look[2] / 4096.0))


def judge(name, still, moved):
    (a, field_a), (b, field_b) = still, moved
    check(field_a is not None and field_b is not None, f"{name}: the action ran and the field came back")
    if field_a is None or field_b is None:
        return
    if CAMERA == "original":
        check(all(r["stick"]["action"]["drawn"] == 0 for r in a), f"{name}, no stick: the free view never drawn")
    drawn = [r for r in b if r["stick"]["action"]["drawn"]]
    check(len(drawn) > 10, f"{name}, the stick: the free view drawn ({len(drawn)} vsyncs)")
    n = min(len(a), len(b))
    turned = max((abs((yaw_about(b[i]["eye"], b[i]["look"]) - yaw_about(a[i]["eye"], a[i]["look"]) + 180) % 360 - 180)
                  for i in range(n) if b[i]["stick"]["action"]["drawn"]), default=0)
    check(turned > TURNED, f"{name}: the stick turned the view drawn {turned:.1f} degrees round the look-at")
    # Through the action: from the field's first frame the follow camera takes the turn over (the handover), and the game's
    # camera is then turned as the stick turns it in the field.
    action = min(n, field_a, field_b)
    same = [i for i in range(action) if a[i]["game"] != b[i]["game"]]
    check(not same, f"{name}: the game's modes, camera, actors and random index the same every vsync of the action with the stick "
          f"({action} vsyncs{'; first differs at ' + str(same[0]) + ': ' + json.dumps(a[same[0]]['game']) + ' / ' + json.dumps(b[same[0]]['game']) if same else ''})")
    # The cutaway is the view's: the facing bits (scene_submit.zig, which also hands that yaw to the cutaway angle) are those
    # of the game's yaw turned by the orbit, every vsync the free view is drawn.
    def bits(yaw):
        out = 0
        for c in (0x9C0, 0x840, 0x900):  # left, right, front: two may share a sector
            out |= 1 << (((c - yaw) & 0xFFF) >> 9)
        return out
    def boundary(yaw):  # within a unit of a sector's edge the rounding of the orbit's yaw decides
        return any(abs(((c - yaw) & 0x1FF) - 256) > 254 for c in (0x9C0, 0x840, 0x900))
    turned_rows = [r for r in b[:action] if r["stick"]["action"]["drawn"] and r["stick"]["action"]["yaw"]]
    free_yaw = lambda r: (r["yaw"] + round(r["stick"]["action"]["yaw"] * 4096 / 360)) & 0xFFF
    if CAMERA != "original":  # the framed view's yaw is its own, not the game's turned: that of the view drawn, looking from the eye
        def free_yaw(r):
            forward = struct.unpack_from("<9h", bytes.fromhex(r["view"]), 0)[6:9]
            return round(math.atan2(-forward[0], -forward[2]) * 4096 / (2 * math.pi)) & 0xFFF
    wrong = [r for r in turned_rows if (r["facing"] & 255) != bits(free_yaw(r)) and not boundary(free_yaw(r))]
    check(turned_rows and not wrong, f"{name}: the cutaway's facing is the free view's yaw ({len(turned_rows)} vsyncs turned, "
          f"{len(wrong)} not)")
    # After it: only the camera turned by the handover; the modes, actors and random index stay the same.
    rest = lambda r: {k: v for k, v in r["game"].items() if k != "camera"}
    until = next((i for i in range(action, n) if 2 in (a[i]["game"]["modes"][0], b[i]["game"]["modes"][0])), n)  # the next action
    after = [i for i in range(action, until) if rest(a[i]) != rest(b[i])]
    check(not after, f"{name}: back in the field the modes, actors and random index the same as without the stick ({until - action} vsyncs"
          f"{'; first differs at ' + str(after[0]) if after else ''})")
    end = b[-1]["stick"]["action"]
    check(end["handovers"] >= 1 and abs(end["yaw"]) < 0.1, f"{name}: back in the field the follow camera took the turn over "
          f"(handovers {end['handovers']}, orbit left {end['yaw']:.3f} degrees)")
    zoom = lambda r: r["stick"]["zoom_applied"] * r["stick"]["action"]["zoom"]
    left, kept = zoom(b[action - 1]), [zoom(r) for r in b[action:]]
    check(abs(left / zoom(b[0]) - 1) > ZOOM_KEEP and all(abs(z / left - 1) <= ZOOM_KEEP for z in kept) and end["zoom"] == 1,
          f"{name}: the zoom the stick set during the action is the follow camera's after it ({zoom(b[0]):.3f} before, {left:.3f} at its "
          f"end, {min(kept):.3f}..{max(kept):.3f} back in the field)")
    yaw_a = struct.unpack("<i", bytes.fromhex(a[-1]["game"]["camera"][3])[:4])[0]
    yaw_b = struct.unpack("<i", bytes.fromhex(b[-1]["game"]["camera"][3])[:4])[0]
    check((yaw_b - yaw_a) % 4096 != 0, f"{name}: the follow camera's yaw turned by the orbit ({yaw_a} -> {yaw_b})")

    def steps(rows, lo, hi):
        return [math.dist(rows[i]["eye"], rows[i - 1]["eye"]) for i in range(max(1, lo), min(hi, len(rows)))]
    window = (field_b - 30, field_b + 30)
    worst_b = max(steps(b, *window), default=0)
    worst_a = max(steps(a, field_a - 30, field_a + 30), default=0)
    check(worst_b <= worst_a * 1.5 + SLACK, f"{name}: the view moves on smoothly across the release (largest step "
          f"{worst_b:.1f} units against the game camera's own {worst_a:.1f})")


def judge_turned(name, still, turned):
    """The turn alone: the game the same every vsync sampled, the action, the field and an action begun there alike."""
    (a, field_a), (b, field_b) = still, turned
    n, action = min(len(a), len(b)), min(field_a or 0, field_b or 0)
    part = lambda r, i: {k: v for k, v in r["game"].items() if i < action or k != "camera"}
    off = [i for i in range(n) if part(a[i], i) != part(b[i], i)]
    check(action > 0 and any(r["stick"]["action"]["drawn"] for r in b) and not off, f"{name}, the turn alone: the game's modes, actors "
          f"and random index the same every vsync, and its camera through the action ({n} vsyncs, {action} of the action"
          f"{'; first differs at ' + str(off[0]) if off else ''})")


def main_lane(binary, name, drive, out):
    """The no-stick lane in another build (a build of main), from its own boot."""
    import rood_rpc
    mine = rood_rpc.BINARY
    rood_rpc.BINARY = pathlib.Path(binary)
    try:
        return drive(out / f"main-{name}", hashes=True, binary=str(binary))
    finally:
        rood_rpc.BINARY = mine


def attack(out, hashes=False, binary=None):
    """Ashley's attack on the Zombie: (no stick rows, stick rows), or the no-stick rows alone with --main."""
    import present_steps as PS
    from checkpoints import launch_at
    import effect_census as census
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("save_room", card=card_copy(out), fast=True, log=out / "game.log", extra_env=env_of(out))
    try:
        census.warp(g, *ROOM, enemies=True)
        g.press("circle", 3, 30)  # the weapon drawn
        g.run(560)
        PS.enemy_near(g)
        g.call("input", buttons=["circle"], vsyncs=3)  # the targeting sphere
        g.run(30)
        return marked(g, lambda: g.call("input", buttons=["circle"], vsyncs=3), hashes, binary)
    finally:
        g.close()


def room_runner(out, cls=None, room=None):
    """The casters' room with an enemy near (skip_charging_smoke's), as a runner on its snapshot."""
    import skip_charging_smoke as smoke
    from checkpoints import launch_at
    import effect_census as census
    out.mkdir(parents=True, exist_ok=True)
    card = card_copy(out)
    env = env_of(out)
    snap = out / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env)
    try:
        census.warp(g, *(room or smoke.ROOM), enemies=True)
        g.run(smoke.APPROACH - 60)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    r = (cls or smoke.Run)("off", snap, card, env, out, None, fast=True)
    r.prepare()
    # No RNG pin: it reseeds at each action's end from a host count the in-process rewind does not restore, so the second
    # lane's field would draw other numbers than the first's.
    r.g.call("skip_charging", pin=-1)
    return r


def at_target(r, what):
    """From the focused row: Circle, then the target; the confirm presses Circle until the action's camera leaves aiming."""
    import skip_charging_smoke as smoke
    g = r.g
    g.press("circle", vsyncs=3, settle=1)
    r.wait(lambda: r.mode_now() == (2, smoke.CLOSED), 300, f"{what}: the target")
    g.run(20)

    def confirm():
        # The target takes the press once its cursor settles: pressed again until the action's camera leaves aiming.
        for _ in range(6):
            g.call("input", buttons=["circle"], vsyncs=3)
            g.run(4)
            if g.data("_cameraMode", 1)[0] not in (1, 3):
                return
            g.run(36)
    return confirm


def spell(out, hashes=False, binary=None):
    """Solid Shock through the modern menus, at the target: the same."""
    import skip_charging_smoke as smoke
    r = room_runner(out)
    g = r.g
    try:
        r.shell("magick")
        for _ in range(6):
            if r.ui()["magick"].get("sub") == "warlock":
                break
            g.press("r2", vsyncs=3, settle=4)
        spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == "warlock")
        row = next(i for i, x in enumerate(spells) if x["id"] == smoke.SOLID_SHOCK)
        for _ in range(24):
            if r.ui()["magick"]["cursor"] == row:
                break
            g.press("down", vsyncs=3, settle=4)
        return marked(g, at_target(r, "Solid Shock"), hashes, binary)
    finally:
        r.close()


ART, ART_CATEGORY = 202, 5  # a Break Art of the sword category's first four (break_art_particles_smoke's)


def art(out, hashes=False, binary=None):
    """A Break Art through the modern Abilities menu, at the target: the same."""
    import skip_charging_smoke as smoke
    from charge_skip_soak import Soak
    r = room_runner(out, Soak)
    g = r.g
    try:
        action, category = ART, ART_CATEGORY
        row = action - (smoke.FIRST_ART + (category - 1) * 4)
        g.store("vs_battle_characterState->equippedWeaponCategory", category)
        g.store(r.actor2(0) + ".weapon.blade.category", category % 10)
        g.store(f"vs_main_artsStatus.artsLearned[{category % 10}]", 4)
        for learned in range(action - row, action - row + 4):
            g.store(f"vs_main_actions[{learned}].unlocked", 1)
        r.refill()
        if not g.value("vs_battle_characterState->weaponDrawn") & 1:
            g.press("circle", vsyncs=3, settle=60)
        r.shell("abilities")
        for _ in range(4):
            if r.ab()["sub"] == "arts":
                break
            g.press("r2", vsyncs=3, settle=4)
        if r.ab()["category"] != category:
            if r.ab()["mode"] == "arts":
                g.press("left", vsyncs=3, settle=4)
            for _ in range(10):
                if r.ab()["category"] == category:
                    break
                g.press("up", vsyncs=3, settle=4)
        if r.ab()["mode"] != "arts":
            g.press("circle", vsyncs=3, settle=4)
            r.wait(lambda: r.ab()["mode"] == "arts", 20, "the arts")
        for _ in range(8):
            cursor = r.ab()["art"]
            if cursor == row:
                break
            g.press("down" if cursor < row else "up", vsyncs=3, settle=4)
        r.wait(lambda: r.ab()["categories"][category - 1]["arts"][row]["usable"], 240, f"art {action} usable", step=4)
        return marked(g, at_target(r, f"Break Art {action}"), hashes, binary)
    finally:
        r.close()


def wall(out, hashes=False, binary=None):
    """The Cure Root with a wall beside Ashley: the same (the turn passes it)."""
    return item(out, hashes, binary, WALL_ROOM)


def item(out, hashes=False, binary=None, room=None):
    """A Cure Root (Items > Misc, the first row) on Ashley through the modern menus: the same."""
    r = room_runner(out, room=room)
    g = r.g
    try:
        r.shell("items")
        for _ in range(8):
            if r.ui().get("items", {}).get("category") == "misc":
                break
            g.press("r2", vsyncs=3, settle=4)
        g.press("circle", vsyncs=3, settle=4)  # the first row: a Cure Root stack
        for _ in range(10):
            m = r.ui()["items"]
            if m.get("mode") == "actions" and m["actions"][m["action"]]["id"] == "use":
                break
            g.press("down", vsyncs=3, settle=4)
        return marked(g, at_target(r, "Cure Root"), hashes, binary)
    finally:
        r.close()


def marked(g, confirm, hashes, binary):
    g.pause()
    if binary:
        return lane(g, confirm, None, True)
    g.mark()
    still = lane(g, confirm, None, hashes)
    g.rewind()
    moved = lane(g, confirm, STICK)
    g.rewind()
    turned = lane(g, confirm, TURN)
    g.rewind()
    held = held_lane(g, confirm)
    return still, moved, turned, held


CARD = None


def card_copy(out):
    card = out / "card1.mcd"
    save_copy(CARD, card)
    return card


def env_of(out):
    (out / "settings.cfg").write_text("render_thread 2\nui_menus 0\naspect 4:3\n"
                                     + ("action_camera 1\n" if CAMERA == "original" else ""))
    for d in ("prefabs", "lighting"):
        (out / d).mkdir(exist_ok=True)
    return {"ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_TEST_INTERPOLATE": "0", "ROOD_AUDIO": "none", "ROOD_WINDOW": "640x480", "ROOD_GI": "0",
            "ROOD_LIGHTS": tempfile.mkdtemp(prefix="lights-", dir=out), "ROOD_PREFABS": str(out / "prefabs"),
            "ROOD_LIGHTING": str(out / "lighting")}


def stays_put(name, drive, out, original):
    """The lane with the view staying put: the stick's checks, and the game's action the same as with Original."""
    global CAMERA
    CAMERA = "stays"
    try:
        still, moved, turned, held = drive(out / f"{name}-stays")
        label = f"{name}, stays put"
        judge(label, still, moved)
        judge_turned(label, still, turned)
        judge_held(label, held, still[0][0]["stick"]["speed"])
        (a, field_a), (b, field_b) = original, still
        n = min(field_a or 0, field_b or 0)
        off = [i for i in range(n) if a[i]["game"] != b[i]["game"]]
        check(n > 0 and field_a == field_b and not off, f"{label}: the game's modes, camera, actors and random index are the Original's every "
              f"vsync of the action ({n}{'; first differs at ' + str(off[0]) if off else ''})")
    finally:
        CAMERA = "original"


def main():
    global CARD
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--main", help="a build of main: the no-stick lanes must match it every vsync")
    ap.add_argument("--only", default="attack,spell,art,item,wall")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "camera_stick_action").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    drives = {"attack": attack, "spell": spell, "art": art, "item": item, "wall": wall}
    for name in args.only.split(","):
        still, moved, turned, held = drives[name](out / name, hashes=bool(args.main))
        (out / f"{name}.json").write_text(json.dumps({"still": still, "moved": moved, "turned": turned, "held": held}))
        if name != "wall":
            judge(name, still, moved)
            judge_turned(name, still, turned)
        judge_held(name, held, still[0][0]["stick"]["speed"])
        if name in STAYS and not args.main:
            stays_put(name, drives[name], out, still)
        if args.main:
            rows, _ = main_lane(args.main, name, drives[name], out)
            mine = still[0]
            n = min(len(rows), len(mine))
            views = [i for i in range(n) if rows[i]["view"] != mine[i]["view"]]
            check(len(rows) == len(mine) and not views, f"{name}: every vsync's view matrix as main's ({n} vsyncs, "
                  f"{len(rows)} / {len(mine)}{'; first differs at ' + str(views[0]) if views else ''})")
            games = [i for i in range(n) if rows[i]["game"] != mine[i]["game"]]
            check(not games, f"{name}: every vsync's game state as main's{'; first differs at ' + str(games[0]) if games else ''}")
            vram = [i for i in range(n) if rows[i]["images"] != mine[i]["images"]]
            check(not vram, f"{name}: every vsync's VRAM as main's{'; first differs at ' + str(vram[0]) if vram else ''}")
    print(f"{len(failures)} failure(s)" if failures else "camera_stick_action_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
