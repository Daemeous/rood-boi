#!/usr/bin/env python3
"""The camera during actions (pc/src/camera_stick.c "the action camera", pc/src/action_frame.h; setting action_camera).

    python3 pc/tests/action_camera_smoke.py [--card pc/build/test-saves] [--only attack,...] [--out DIR] [--pics]

By default the view stays the player's through an action and moves only as far as it must so the one acting and everyone acted on are
whole in the picture: back when it is too close, in when a standing body would be too small, sideways by the smallest shift. Lanes, each
at the player's zooms 0.6, 1.0 and the farthest (Select's far distance, zoomed out):
  attack   Ashley's base attack on an enemy 90 and 672 units away, the enemy beside, in front of and behind him, in 4:3 and 16:9
  item     a Cure Root on Ashley alone, by a wall (zone 48 room 4), 16:9
  spell    Solid Shock on an enemy; art: a Break Art on an enemy; enemy: an enemy's own attack on Ashley
  shake    Explosion, whose effect shakes the camera
  effects  Eureka and Mark Trap, whose effects move the camera
  stopped  Ashley's blow at an enemy 672 units away that a block stops
  after    an item, and the targeting put away, after such a blow: the last action's enemy is not in their view
  chest    a chest opened and closed, alone and after a blow in the next room: the view stays and frames nobody
  resumed  save states taken while a blow is framed: resumed, the view goes on as the uninterrupted game's; a damaged view is refused;
           loaded in the running game too
  turning  the stick held one way for minutes, in the field and in actions: every state saved on the way loads
  twice    an enemy's blow begun while the view eases back from another of his, or from Ashley's (the counter-blow)
  zoomed   the stick zooming during an action
  original the setting on Original: the item and the attack
Per vsync: the view matrix drawn, the lens it is drawn with, every drawn bone of both bodies (RPC actor_body; a build without it: a box
the size of a standing man). Checks:
  - once eased in and until the action ends, both bodies are inside the margin (picture_use at most 1 less the margin);
  - where the start had them framed already the view does not move at all;
  - the view's directions and the lens are the field's (shakes apart);
  - no vsync moves the eye further than the easing's own steepest step of the whole move, two vsyncs to a game frame;
  - the framing is solved once (0 solved again) in every lane;
  - after the action the follow camera's distance and zoom are exactly what they were, and so is the eye when Ashley stands where he did;
  - with the shake: the eye is moved from the framed one by the game's own shake;
  - Original: at zoom 1 and beyond the game's own view (the host draws none of its own); closer, both are in the picture."""
import argparse
import json
import math
import os
import pathlib
import shutil
import struct
import sys

import numpy as np

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import camera_stick_action_smoke as stick  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)  # 896 by 2176 units
TARGET = 2  # the enemy's slot
STAND = (786, 400)  # where Ashley stands, the enemy towards -x: the one line across the room no block or step stops a blow along
CHEST_ROOM = (9, 17)
BLOCKED = 600  # and this far along the wall a block stops it
MARGIN = 0.08
EASED = 30  # vsyncs from the action's start: action_camera_ease, 0.4 s, and a little
BONE = 8.0  # units about a bone's middle that must be in the picture too
BODY = (30, 195)  # a standing man's half width and height, for a build that does not tell its bodies
PEAK = math.pi / 2 / 24 * 2  # the easing's steepest step: a share of the move, for a game frame of two vsyncs
SLACK = 6.0  # units: the eye read back from a matrix of whole units and 4096ths
ZOOMS = {"near": (0.6, 0), "normal": (1.0, 0), "far": (1.5, 1)}
SIDES = {"beside": 0, "front": 1024, "behind": 3072}  # the follow camera's yaw; behind: the enemy on the camera's side of Ashley
ACTING = lambda m: m[0] == 2 and 4 <= m[1] <= 11

check, failures = stick.check, stick.failures
table = []
kept = {}  # the rows of the lanes that check their own


def settings(out, wide, original=False):
    env = stick.env_of(out)
    path = out / "settings.cfg"
    text = path.read_text() + (f"action_camera {int(original)}\n")
    if wide:
        text = text.replace("aspect 4:3", "aspect 16:9") + "view_aspect 16:9\n"
        env["ROOD_WINDOW"] = "854x480"
    path.write_text(text)
    env["ROOD_STATES_DIR"] = str(out / "states")
    return env


def feet(g, slot):
    return struct.unpack("<3h", g.data(f"vs_actors_actorRecords[{slot}]->instance.position", 6))


def bodies(g, slots):
    """World points of each slot's drawn body."""
    try:
        told = {b["slot"]: b for b in g.call("actor_body", slots=slots)["bodies"]}
    except Exception:  # a build before the RPC
        told = {}
    out = {}
    for slot in slots:
        f = feet(g, slot)
        if slot in told and told[slot]["points"]:
            out[slot] = [tuple(told[slot]["feet"][k] + p[k] for k in range(3)) for p in told[slot]["points"]] + [f]
        else:
            w, h = BODY
            out[slot] = [(f[0] + x, f[1] - y, f[2] + z) for x in (-w, w) for z in (-w, w) for y in (0, h)]
    return out


def picture_use(view, h, points, half):
    """The furthest any point lies from the picture's middle, 1 its edge."""
    m, t = struct.unpack_from("<9h", view, 0), struct.unpack_from("<3i", view, 20)
    worst = 0
    for p in points:
        c = [sum(m[r * 3 + k] * p[k] for k in range(3)) / 4096 + t[r] for r in range(3)]
        if c[2] < 16:
            return 99.0
        worst = max(worst, (abs(c[0]) + BONE) * h / c[2] / half, (abs(c[1]) + BONE) * h / c[2] / 112)
    return worst


def now(g, slots, half):
    view = g.data("vs_view.viewMatrix", 32)
    state = g.call("camera_stick")
    frame = state["action"].get("frame", {})
    h = frame.get("lens") or g.value("vs_main_projectionDistance")
    use = {s: picture_use(view, h, p, half) for s, p in bodies(g, slots).items()}
    return {"mode": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]), "eye": stick.eye_of(view), "basis": struct.unpack_from("<9h", view, 0),
            "h": h, "use": use, "stick": state, "feet": {s: feet(g, s) for s in slots}, "game_eye": [x / 4096 for x in struct.unpack("<3i", g.data("vs_view.camera.position", 12))]}


def drawn_eye(g):
    """The eye of the view the picture is drawn with (actor_native.c float_view: the matrix above is in whole units, 1 to 2 of them off)."""
    raw = g.data("float_view.rotation", 72) + g.data("float_view.translation", 24)
    return [float(x) for x in -np.linalg.inv(np.frombuffer(raw, "<f8", 9).reshape(3, 3)) @ np.frombuffer(raw, "<f8", 3, 72)]


def zoom_to(g, name):
    zoom, far = ZOOMS[name]
    for _ in range(4):
        if (g.call("camera_stick")["game_distance"] >= 0x900) == bool(far):
            break
        g.press("select", vsyncs=3, settle=40)
    for _ in range(200):
        c = g.call("camera_stick")
        want = min(zoom, c["room_zoom_max"]) if zoom > 1 else zoom
        if abs(c["zoom_target"] - want) < 0.02:
            break
        g.call("input", right_stick=[0.0, 1.0 if c["zoom_target"] < want else -1.0], vsyncs=2)
        g.run(2)
    g.run(30)


def record(g, slots, half, confirm, pic=None, limit=1500, extra=dict, during=lambda n: None):
    """The field's view, then per vsync from the confirming press to a second back in the field."""
    rows, start, target = [now(g, slots, half)], None, None
    confirm()
    field = None
    for v in range(limit):
        r = now(g, slots, half)
        r["v"] = v
        r.update(extra())
        rows.append(r)
        if start is None and ACTING(r["mode"]):
            start = len(rows) - 1
            first = "vs_battle_actionState->queue[0].targets[0]."
            target = g.data(first + "target.targetActor", 1)[0] if g.value(first + "kind") == 0 else None  # (a blow a block stops hits a place)
            rows[-1]["target"] = target
        if pic and start is not None and len(rows) - 1 - start in (EASED, 2 * EASED):
            g.call("screenshot", path=str(pic) + f"_{len(rows) - 1 - start}.ppm")
        if start is not None and r["mode"][0] == 1:
            field = len(rows) - 1 if field is None else field
            if len(rows) - 1 - field >= 60:
                break
        elif field is not None:
            break  # another action began
        if start is not None:
            during(len(rows) - 1 - start)
        g.run(1)
    if len(slots) > 2:  # every actor there was, until the action told its target
        for r in rows:
            r["use"] = {s: u for s, u in r["use"].items() if s in (0, target)}
    return rows, start, field


def stride(rows, i):
    """The eye's step into row i for a game frame of two vsyncs (a heavy effect's frames last longer, and ease as much further)."""
    step, held = math.dist(rows[i]["eye"], rows[i - 1]["eye"]), 1
    while i - 1 - held >= 0 and rows[i - 1]["eye"] == rows[i - 1 - held]["eye"] and held < 4:
        held += 1
    return step * 2 / max(2, held)


def apart(a, b):
    """Degrees between two directions."""
    return math.degrees(math.acos(max(-1, min(1, sum(x * y for x, y in zip(a, b)) / math.hypot(*a) / math.hypot(*b)))))


def judge(name, rows, start, field, shaken=False):
    if not check(start is not None and field is not None, f"{name}: the action ran and the field came back"):
        return
    # From the build the action camera first draws (the vsync the action begins in still shows the targeting's last step).
    start = next((i for i in range(start, field) if rows[i]["stick"]["action"].get("frame", {}).get("on")), start)
    before, last = rows[start - 1], field - 1
    while last > start and not ACTING(rows[last]["mode"]):
        last -= 1
    held = rows[start + EASED:last + 1]
    worst = {s: max(r["use"][s] for r in held) for s in before["use"]}
    frame = rows[last]["stick"]["action"].get("frame", {})
    moved = [math.dist(r["eye"], before["eye"]) for r in rows[start:last + 1]]
    steps = [stride(rows, i) for i in range(start, field + 40) if i < len(rows)]
    total = max(moved)
    back = max(math.dist(rows[i]["eye"], rows[last]["eye"]) for i in range(last, len(rows)))
    row = {"lane": name, "start use": max(before["use"].values()), "use": max(worst.values()), "move": total, "step": max(steps),
           "lens": sorted({r["h"] for r in held}), "again": frame.get("again")}
    table.append(row)
    # (a wall behind the camera that keeps it nearer than they need: whole in the picture, the margin given up)
    walled = frame.get("walled") and frame.get("framed", 0) < frame.get("bodies", 0)
    check(max(worst.values()) <= (1 if shaken or walled else 1 - MARGIN + 0.005), f"{name}: {'whole in the picture' if shaken or walled else 'whole inside the margin'}"
          f"{' (a wall stops the camera)' if walled else ''} ("
          + ", ".join(f"{'Ashley' if s == 0 else 'actor ' + str(s)} {before['use'][s]:.2f} -> {w:.2f}" for s, w in worst.items()) + ")")
    check({r["h"] for r in rows[start:field]} == {before["h"]}, f"{name}: the lens the field's ({before['h']}; {row['lens']})")
    if not shaken:
        turned = max(apart(r["basis"][k:k + 3], before["basis"][k:k + 3]) for r in rows[start:last + 1] for k in (0, 3, 6))
        check(turned <= 0.1, f"{name}: the view's directions the field's (off by {turned:.3f} degrees)")
        check(max(steps) <= PEAK * max(total, back) + SLACK, f"{name}: no jump (largest step {max(steps):.1f} of a move of {total:.0f}, {back:.0f} back)")
    if frame.get("still"):
        check(shaken or total <= 0.5, f"{name}: framed from the start: no movement ({total:.2f})")
    check(frame.get("again") == 0, f"{name}: framed once ({frame.get('again')} solved again)")
    a, b = rows[start - 1]["stick"], rows[-1]["stick"]
    check((a["zoom_applied"], a["zoom_target"], a["game_distance"]) == (b["zoom_applied"], b["zoom_target"], b["game_distance"]),
          f"{name}: the player's zoom afterwards ({a['zoom_applied']}, {b['zoom_applied']})")
    check(b["action"].get("frame", {}).get("weight", 0) == 0 and math.dist(rows[-1]["eye"], rows[-1]["game_eye"]) < 4,
          f"{name}: the follow camera's own view again afterwards")


def boot_attack(out, wide, original=False):
    from checkpoints import launch_at
    import effect_census as census
    out.mkdir(parents=True, exist_ok=True)
    g = launch_at("save_room", card=stick.card_copy(out), fast=True, log=out / "game.log", extra_env=settings(out, wide, original))
    census.warp(g, *ROOM, enemies=True)
    g.press("circle", 3, 30)  # the weapon drawn
    g.run(560)
    for n in ("currentRange", "currentRangeY", "currentRangeZ"):
        g.store("vs_battle_actors[0]->stats." + n, 30)
    for k, at in zip(("vx", "vz"), STAND):
        g.store(f"vs_actors_actorRecords[0]->instance.position.{k}", at)
    others(g)
    g.run(60)
    g.pause()
    g.mark()
    return g


def others(g):
    """Every enemy but the target at the room's far end, out of reach."""
    for slot in range(1, 16):
        if slot != TARGET and g.value(f"vs_actors_actorRecords[{slot}]"):
            g.store(f"vs_actors_actorRecords[{slot}]->instance.position.vz", 2080)


def place(g, side, reach):
    yaw = SIDES[side]
    g.store("vs_battle_cameraCurrentSpherical.values.yaw", yaw)
    g.store("vs_battle_cameraCurrentSpherical.delta.pitch", yaw)
    a, rec = feet(g, 0), f"vs_actors_actorRecords[{TARGET}]->instance.position"
    others(g)
    g.store(rec + ".vx", a[0] - reach)
    g.store(rec + ".vy", a[1])
    g.store(rec + ".vz", a[2])
    g.run(20)


def aimed(g):
    b = "vs_battle_actionState->"
    i = g.value(b + "highlightedTargetPreviewIndex") & 255
    return None if i >= 23 else (g.data(f"{b}previews[{i}].kind", 1)[0], g.data(f"{b}previews[{i}].actorId", 1)[0])


def swing(g):
    """The base attack on the target enemy, through the targeting sphere."""
    g.press("circle", 3, 30)
    for _ in range(40):
        at = aimed(g)
        if at and at[0] < 16 and at[1] == TARGET:  # (16: a chest's or a body's own number)
            break
        g.press("right", 3, 6)
    else:
        raise RuntimeError(f"the sphere never offered the enemy (last {aimed(g)})")
    g.run(20)

    def confirm():
        for _ in range(8):
            g.call("input", buttons=["circle"], vsyncs=3)
            for _ in range(10):
                g.run(1)
                if ACTING((g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])):
                    return
    return confirm


def attack(out, pics, original=False, wides=(0, 1), reaches=(90, 672), sides=tuple(SIDES), zooms=tuple(ZOOMS)):
    for wide in wides:
        g = boot_attack(out / ("wide" if wide else "narrow"), wide, original)
        try:
            for zoom in zooms:
                for reach in reaches:
                    for side in sides:
                        g.rewind()
                        name = f"attack{' original' if original else ''} {'16:9' if wide else '4:3'} {zoom} {reach} {side}"
                        try:
                            zoom_to(g, zoom)
                            place(g, side, reach)
                            run = record(g, [0, TARGET], 120 * 16 / 9 if wide else 160, swing(g), out / name.replace(" ", "_").replace(":", "x") if pics else None)
                        except RuntimeError as e:
                            check(False, f"{name}: {e}")
                            continue
                        check(run[1] is not None and run[0][run[1]]["target"] == TARGET, f"{name}: the blow is the enemy's (nothing between them)")
                        yield name, zoom, run
        finally:
            g.close()


def runner(out, wide=True, original=False, room=None, cls=None):
    """camera_stick_action_smoke's room with these settings."""
    kept = stick.env_of
    stick.env_of = lambda o: kept_settings(kept, o, wide, original)
    try:
        return stick.room_runner(out, cls, room)
    finally:
        stick.env_of = kept


def kept_settings(kept, out, wide, original):
    current, stick.env_of = stick.env_of, kept
    try:
        return settings(out, wide, original)
    finally:
        stick.env_of = current


def menu_action(kind, r):
    """The menus to the target, and the press that confirms (camera_stick_action_smoke's routes, without their lanes)."""
    caught = []
    kept, stick.marked = stick.marked, lambda g, confirm, hashes, binary: caught.append(confirm)
    runner_kept, stick.room_runner = stick.room_runner, lambda *a, **k: r
    close, r.close = r.close, lambda: None
    try:
        {"item": stick.item, "spell": stick.spell, "art": stick.art}[kind](None)
    finally:
        stick.marked, stick.room_runner, r.close = kept, runner_kept, close
    return caught[0]


def menu_lane(kind, out, pics, original=False, zooms=tuple(ZOOMS)):
    from charge_skip_soak import Soak
    for zoom in zooms:
        r = runner(out / zoom, original=original, room=stick.WALL_ROOM if kind == "item" else None, cls=Soak if kind == "art" else None)
        g = r.g
        try:
            zoom_to(g, zoom)
            confirm = menu_action(kind, r)
            slots = [0] if kind == "item" else [s for s in range(16) if g.value(f"vs_battle_actors[{s}]") and g.value(f"vs_actors_actorRecords[{s}]")]
            g.pause()
            yield f"{kind}{' original' if original else ''} 16:9 {zoom}", zoom, record(g, slots, 120 * 16 / 9, confirm, out / f"{kind}_{zoom}{'_original' if original else ''}" if pics else None)
        finally:
            r.close()


def enemy_blow(g):
    """The enemy's own attack started (RPC action: an action its ability table carries)."""
    stats = f"vs_battle_actors[{TARGET}]->stats"
    ids = sorted({g.value(f"{stats}.armor[{k // 4}][{k % 4}].id") for k in range(24)} - {0})

    def confirm():
        for i in ids:
            began = g.call("action")["started"]
            if not g.call("action", id=i, actor=TARGET)["accepted"]:
                continue
            for _ in range(60):
                g.run(1)
                if g.call("action")["started"] > began and ACTING((g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])):
                    return
    return confirm


def enemy(out, pics, zooms=tuple(ZOOMS)):
    """The enemy's own attack on Ashley."""
    g = boot_attack(out, 1)
    try:
        confirm = enemy_blow(g)
        for zoom in zooms:
            g.rewind()
            zoom_to(g, zoom)
            place(g, "beside", 90)
            name = f"enemy 16:9 {zoom}"
            yield name, zoom, record(g, [0, TARGET], 120 * 16 / 9, confirm, out / name.replace(" ", "_").replace(":", "x") if pics else None)
    finally:
        g.close()


EXPLOSION, WARD, EUREKA, MARK_TRAP = 107, 40, 93, 241


def driver(out):
    """camera_stick_action_smoke's room with every spell known and a cast on the enemy captured (RPC action): any spell from there."""
    import charge_skip_soak as soak
    r = runner(out, cls=soak.Soak)
    g = r.g
    for name, size in (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8)):
        for i in g.data(f"vs_battle_{name}SpellIds", size):
            g.store(f"vs_main_actions[{i}].unlocked", 1)
    g.run(4)
    g.pause()
    g.call("action", capture=True)
    r.refill()
    r.shell("magick")
    for _ in range(6):
        if r.ui()["magick"].get("sub") == "warlock":
            break
        g.press("r2", vsyncs=3, settle=4)
    r.act("capture")
    g.call("action", capture=False)
    for _ in range(300):
        if r.mode_now()[0] == 1:
            break
        g.run(4)
    g.run(120)
    return r


def driven(g, action):
    def confirm():
        began = g.call("action")["started"]
        # (Mark Trap is no menu's: started as an actor's own)
        if not (g.call("action", id=action, actor=0) if action == MARK_TRAP else g.call("action", id=action))["accepted"]:
            raise RuntimeError(f"action {action} refused")
        for _ in range(60):
            g.run(1)
            if g.call("action")["started"] > began and ACTING((g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])):
                return
    return confirm


def cast(r, action, zoom, pic=None):
    """One driven spell; per vsync the game's own shake too: its camera from the effects' camera."""
    g = r.g
    g.rewind()
    r.refill()
    zoom_to(g, zoom)
    return record(g, [0], 120 * 16 / 9, driven(g, action), pic, extra=lambda: {
        "shaking": g.data("vs_effects_enabledShakeChannels", 1)[0], "moving": g.value("vs_effects_cameraInterpolationMode"),
        "drawn_eye": drawn_eye(g), "own": [x / 4096 for x in struct.unpack("<3i", g.data("vs_effects_effectCamera.position", 12))]})


def shake(out, pics):
    """Explosion: the framed view moved by the game's own shake, and by nothing else."""
    r = driver(out)
    try:
        r.g.mark()
        for zoom in ZOOMS:
            name = f"shake 16:9 {zoom}"
            rows, start, field = kept[name] = cast(r, EXPLOSION, zoom, out / name.replace(" ", "_").replace(":", "x") if pics else None)
            judge(name, rows, start, field, shaken=True)
            if start is None or field is None:
                continue
            calm = [x for x in rows[start + EASED:field] if not x["shaking"]]
            shaken = [x for x in rows[start + EASED:field] if x["shaking"] and ACTING(x["mode"])]
            if not check(calm and len(shaken) > 10, f"{name}: the effect shook the camera ({len(shaken)} vsyncs)"):
                continue
            still = calm[0]["drawn_eye"]
            game = [[a - b for a, b in zip(x["game_eye"], x["own"])] for x in shaken]
            off = [math.dist([a - b for a, b in zip(x["drawn_eye"], still)], g) for x, g in zip(shaken, game)]
            check(max(off) <= 2, f"{name}: the view shakes as the game's camera does (up to {max(math.hypot(*g) for g in game):.1f} units; off by {max(off):.1f})")
    finally:
        r.close()


def effects(out, pics):
    """Eureka and Mark Trap move the camera themselves: their shot shown, eased in and out, the player's zoom in let out for it, so it is
    the shot of the same effect at zoom 1 (the game's own view); or the view staying."""
    r = driver(out)
    g = r.g
    shots = {}
    try:
        g.mark()
        for own, zoom in ((1, "normal"), (1, "near"), (0, "near")):
            for action, label in ((EUREKA, "Eureka"), (MARK_TRAP, "Mark Trap")):
                name = f"{label} 16:9 {zoom} {'its own shot' if own else 'view stays'}"
                g.call("camera_stick", action_camera_effects=own)
                try:
                    rows, start, field = kept[name] = cast(r, action, zoom, out / name.replace(" ", "_").replace(":", "x") if pics else None)
                except RuntimeError as e:
                    check(False, f"{name}: {e}")
                    continue
                if not check(start is not None and field is not None, f"{name}: the action ran and the field came back"):
                    continue
                act = [i for i in range(start, field) if ACTING(rows[i]["mode"])]
                away = [i for i in act if rows[i]["stick"]["action"]["frame"]["away"]]
                steps = [stride(rows, i) for i in range(start, field + 40)]
                game = [math.dist(rows[i]["game_eye"], rows[i - 1]["game_eye"]) for i in range(start, field + 40)]
                gap = max(math.dist(rows[i]["eye"], rows[i]["game_eye"]) for i in range(start, field))
                check(len(away) > 10, f"{name}: the effect moved the camera ({len(away)} vsyncs)")
                shown = [i for i in away if rows[i]["stick"]["action"]["frame"]["weight"] == 0][2:]
                if not own:
                    check(not shown, f"{name}: the view stays")
                    worst = max(rows[i]["use"][0] for i in act[EASED:])
                    check(worst <= 1 - MARGIN + 0.005, f"{name}: Ashley whole inside the margin ({worst:.2f})")
                elif zoom == "normal":
                    check(shown and all(math.dist(rows[i]["eye"], rows[i]["game_eye"]) < 4 for i in shown), f"{name}: its shot shown ({len(shown)} vsyncs)")
                    shots[label] = {i - start: rows[i] for i in shown}
                    print(f"note: {name}: the game's own shot has Ashley at {max(rows[i]['use'][0] for i in shown):.2f} (1 the picture's edge)", flush=True)
                else:
                    same = [i for i in shown if i - start in shots.get(label, {})]
                    off = max((math.dist(rows[i]["eye"], shots[label][i - start]["eye"]) for i in same), default=99)
                    check(len(same) > 10 and off <= 6, f"{name}: the shot is the one at zoom 1 ({len(same)} vsyncs, off by {off:.1f} units; Ashley at "
                          f"{max((rows[i]['use'][0] for i in shown), default=99):.2f})")
                check(max(steps) <= max(game) + PEAK * gap + SLACK, f"{name}: no jump (largest step {max(steps):.1f}, the game's camera {max(game):.1f}, apart {gap:.0f})")
                check(rows[-1]["stick"]["zoom_applied"] == rows[0]["stick"]["zoom_applied"], f"{name}: the player's zoom afterwards")
    finally:
        r.close()


def stopped(out, pics, wides=(0, 1), zooms=("near", "normal"), sides=tuple(SIDES)):
    """Ashley's blow at an enemy 672 units away that a block stops: the game's target is the spot it hits; he, the enemy he chose and the
    spot are in the picture."""
    def spot(g, half):
        first = "vs_battle_actionState->queue[0].targets[0]."
        if g.value(first + "kind") != 1:
            return {}
        at = struct.unpack("<3h", g.data(first + "target.targetActor", 6))
        h = g.call("camera_stick")["action"].get("frame", {}).get("lens") or g.value("vs_main_projectionDistance")
        return {"spot": picture_use(g.data("vs_view.viewMatrix", 32), h, [at], half)}
    for wide in wides:
        half = 120 * 16 / 9 if wide else 160
        g = boot_attack(out / ("wide" if wide else "narrow"), wide)
        try:
            for zoom in zooms:
                for side in sides:
                    g.rewind()
                    name = f"stopped {'16:9' if wide else '4:3'} {zoom} 672 {side}"
                    try:
                        g.store("vs_actors_actorRecords[0]->instance.position.vz", BLOCKED)
                        g.run(6)
                        zoom_to(g, zoom)
                        place(g, side, 672)
                        rows, start, field = kept[name] = record(g, [0, TARGET], half, swing(g), out / name.replace(" ", "_").replace(":", "x") if pics else None,
                                                                 extra=lambda: spot(g, half))
                    except RuntimeError as e:
                        check(False, f"{name}: {e}")
                        continue
                    check(start is not None and rows[start]["target"] is None, f"{name}: a block stops the blow")
                    judge(name, rows, start, field)
                    if start is not None and field is not None:
                        at = [r.get("spot", 99) for r in rows[start + EASED:field] if ACTING(r["mode"])]
                        check(at and max(at) <= 1 - MARGIN + 0.005, f"{name}: the spot it hits in the picture ({max(at, default=99):.2f})")
        finally:
            g.close()


def after(out, pics):
    """After a blow a block stopped: an item on himself is framed for Ashley alone; the targeting put away again (the game's recovery, with
    no action) keeps the view. Neither holds the last action's enemy or the spot it hit."""
    import skip_charging_smoke as smoke
    g = boot_attack(out, 1)
    snap = out / "room.snap"
    try:
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    r = smoke.Run("off", snap, out / "card1.mcd", settings(out, 1), out, None, fast=True)
    g = r.g
    try:
        r.prepare()
        g.call("skip_charging", pin=-1)
        g.pause()
        g.mark()
        for second in ("item", "put away"):
            g.rewind()
            name = f"after a stopped blow, {second}"
            g.store("vs_actors_actorRecords[0]->instance.position.vz", BLOCKED)
            g.run(6)
            zoom_to(g, "near")
            place(g, "beside", 672)
            rows, start, field = record(g, [0, TARGET], 120 * 16 / 9, swing(g))
            if not check(start is not None and field is not None and rows[start]["target"] is None, f"{name}: a block stops the blow"):
                continue
            held = max(x["stick"]["action"]["frame"]["bodies"] for x in rows[start:field])
            check(held == 3, f"{name}: the blow's view holds Ashley, the enemy and the spot ({held})")
            if second == "item":
                confirm = menu_action("item", r)
                g.pause()
            else:
                swing(g)

                def confirm():
                    for _ in range(8):
                        g.call("input", buttons=["cross"], vsyncs=3)
                        for _ in range(10):
                            if ACTING((g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])):
                                return
                            g.run(1)
            rows, start, field = kept[name] = record(g, [0], 120 * 16 / 9, confirm)
            if not check(start is not None and field is not None, f"{name}: it ran and the field came back"):
                continue
            act = [x for x in rows[start:field] if ACTING(x["mode"]) and x["stick"]["action"]["frame"]["on"]]
            held, want = sorted({x["stick"]["action"]["frame"]["bodies"] for x in act}), [1] if second == "item" else [0]
            check(held == want, f"{name}: the view holds {'Ashley alone' if want == [1] else 'nobody of the last action'} ({held} bodies, {len(act)} vsyncs)")
            if second != "item":
                moved = max(math.dist(x["eye"], act[0]["eye"]) for x in act)
                check(moved < 1, f"{name}: the view stays ({moved:.1f} units)")
    finally:
        r.close()


def chest(out, pics):
    """The save room's chest opened, its list read and closed, on "Stays put": in the room as entered the view never moves; after a blow in
    the next room, whose enemy the action queue still names, closing it frames nobody and the view stays the follow camera's own."""
    import effect_census as census
    for fought in (0, 1):
        g = boot_attack(out / ("fought" if fought else "calm"), 1)
        try:
            if fought:
                place(g, "beside", 672)
                rows, start, field = record(g, [0, TARGET], 120 * 16 / 9, swing(g))
                if not check(start is not None and field is not None and rows[start]["target"] == TARGET, "chest: a blow at an enemy before it"):
                    continue
            census.warp(g, *CHEST_ROOM)
            g.run(120)
            check(g.call("chest")["chests"][0]["opened"] == 0, "chest: the save room's, not opened yet")
            g.pause()
            g.mark()
            for zoom in ("near", "normal"):
                g.rewind()
                name = f"chest {'after a blow' if fought else 'alone'} {zoom}"
                zoom_to(g, zoom)
                rows = kept[name] = [now(g, [0], 120 * 16 / 9)]
                g.call("chest", open=0)
                listed = closed = None
                for v in range(3000):
                    g.run(1)
                    r = now(g, [0], 120 * 16 / 9)
                    rows.append(r)
                    if listed is None and g.value("vs_battle_menuState.currentMenu") == 0x0C:
                        listed = v
                    if listed is None:
                        continue
                    if closed is None and r["mode"][0] == 9 and v >= listed + 60 and (v - listed) % 40 == 0:
                        g.call("input", buttons=["cross"], vsyncs=3)
                    if closed is None and r["mode"][0] != 9:
                        closed = len(rows) - 1
                    if closed is not None and r["mode"][0] == 1 and len(rows) > closed + 90:
                        break
                if not check(closed is not None and rows[-1]["mode"][0] == 1, f"{name}: opened, its list read, closed, the field again"):
                    continue
                frames = [r["stick"]["action"].get("frame", {}) for r in rows]
                drawn = [f["bodies"] for f in frames if f.get("on")]
                check(not any(drawn), f"{name}: nobody framed ({len(drawn)} vsyncs of the closing's own view, bodies {sorted(set(drawn))})")
                check(bool(drawn), f"{name}: the closing is one the action camera looks at")
                since = closed - 1 if fought else 0
                moved = max(math.dist(r["eye"], rows[since]["eye"]) for r in rows[since:])
                check(moved < 2, f"{name}: the view stays {'as it closes' if fought else 'from the first press'} ({moved:.1f} units)")
                off = max(math.dist(r["eye"], r["game_eye"]) for r in rows)
                check(zoom != "normal" or off < 4, f"{name}: the follow camera's own view all along ({off:.1f} units off)")
        finally:
            g.close()


def yaw_of(row):
    """Which way the view drawn looks (radians)."""
    return math.atan2(row["basis"][6], row["basis"][8])


def load_here(g, snap):
    """The state loaded in the running, paused game as a player loads one (F9, slot 1): what the notice said, and the vsyncs run since the load."""
    slot = snap.parent / "states/slot1.snap"  # (settings: the game's own folder of states)
    log = pathlib.Path(g.log)
    from_line = len(log.read_text(errors="replace").splitlines())
    slot.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(snap, slot)
    try:
        g.call("settings", apply="save_states 1")
        g.call("system", key="f9", down=True)
        g.call("system", key="f9", down=False)
        for _ in range(8):
            g.run(1)
            lines = log.read_text(errors="replace").splitlines()[from_line:]
            said = [x.split("] ", 1)[1].strip() for x in lines if x.startswith("[savestate] ") and "Loading" not in x]
            loaded = [x for x in lines if x.startswith("[snapshot] loaded ")]
            if loaded:
                return said[0], g.call("status")["vsync"] - int(loaded[-1].rsplit(" ", 1)[1].rstrip(")"))
            if said and not said[-1].startswith("Loaded"):
                return said[-1], 0
        return "nothing", 0
    finally:
        slot.unlink(missing_ok=True)


def goes_on(g, name, rows, at, passed):
    """The game, `passed` vsyncs on from the state saved at rows[at], draws what the game that saved it drew, vsync by vsync."""
    off, game, last = [], [], min(2 * EASED, len(rows) - 1 - at)
    for k in range(max(passed, 1), last + 1):
        if k > passed:
            g.run(1)
        x, y = now(g, [0, TARGET], 120 * 16 / 9), rows[at + k]
        off.append(max(math.dist(x["eye"], y["eye"]), 0 if x["basis"] == y["basis"] and x["h"] == y["h"] else 99))
        game.append(math.dist(x["game_eye"], y["game_eye"]))
    check(len(off) >= EASED and max(off) < 0.01, f"{name}: the view drawn is the uninterrupted game's (off by at most {max(off, default=99):.2f} units "
          f"over {len(off)} vsyncs, from {passed} on)")
    check(max(game, default=99) == 0, f"{name}: the game's camera too (off by at most {max(game, default=99):.2f})")


def turning(out, pics):
    """The stick held one way for minutes, in the field and through actions of both framings, zoomed to both ends, and let go by R3: a state
    saved at any moment of it is one that loads."""
    g, saved, refused = boot_attack(out, 1), [], []

    def save(what):
        path = out / f"turning_{len(saved)}.snap"
        try:
            g.call("snapshot", action="save", path=str(path))
            saved.append((what, path))
        except Exception as e:
            refused.append(f"{what}: {e}")

    def hold(vsyncs, x, y, what, every):
        for v in range(0, vsyncs, 20):
            g.call("input", right_stick=[x, y], vsyncs=20)
            g.run(20)
            if v % every == 0:
                save(f"{what}, vsync {v}")
    try:
        hold(3600, 1.0, 0.0, "turning in the field", 600)
        before = g.call("camera_stick")
        wild = dict(speed=1e9, zoom_max=1e9, zoom_speed=1e9, action_camera_room=1e9)  # what a settings file may say
        g.call("camera_stick", **wild)
        for y in (1.0, -1.0):
            hold(60, 1.0, y, f"settings beyond every limit, zoom {y:+.0f}", 20)
        swing(g)()
        hold(120, 1.0, 1.0, "settings beyond every limit, an action", 20)
        g.call("camera_stick", speed=before["speed"], zoom_max=before["zoom_max"], zoom_speed=before["zoom_speed"], action_camera_room=25)
        for framing in (0, 1):
            g.call("camera_stick", action_camera=framing)
            for y in (-1.0, 1.0):
                g.rewind()
                g.call("camera_stick", action_camera=framing)
                place(g, "beside", 672)
                name = f"action {'original' if framing else 'stays'}, zoom {'in' if y < 0 else 'out'}"
                swing(g)()
                hold(160, 1.0, y, name, 40)
                g.press("r3", 4, 0)
                for k in range(6):
                    save(f"{name}, R3 and {k * 8} vsyncs")
                    g.run(8)
                hold(400, 1.0, y, name + ", on into the field", 80)
                g.run(60)
                save(name + ", let go")
        check(not refused, f"turning: every state was saved ({len(saved)}; refused: {refused[:3]})")
        bad = []
        for what, path in saved:
            said, _ = load_here(g, path)
            if not said.startswith("Loaded"):
                bad.append(f"{what}: {said}")
            path.unlink()
        check(len(saved) > 40 and not bad, f"turning: and every one loads ({len(saved) - len(bad)} of {len(saved)}; {bad[:4]})")
    finally:
        g.close()


def resumed(out, pics):
    """Save states taken while a blow is framed (the view easing in, held, and easing back in the field): each one resumed draws the view the
    game that saved it went on to draw, vsync by vsync, and its game camera is the same."""
    import skip_charging_smoke as smoke
    g, states, first_field = boot_attack(out, 1), {}, []

    def save(n):
        at = (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])
        if at[0] == 1:
            first_field.append(n)
        name = {EASED // 2: "easing in", 2 * EASED: "held"}.get(n) or ("easing back" if first_field and n == first_field[0] + 8 else None)
        if name:
            states[name] = out / f"{name.replace(' ', '_')}.snap", n
            g.call("snapshot", action="save", path=str(states[name][0]))
    try:
        zoom_to(g, "near")
        place(g, "beside", 672)
        rows, start, field = kept["resumed"] = record(g, [0, TARGET], 120 * 16 / 9, swing(g), during=save)
        check(sorted(states) == ["easing back", "easing in", "held"], f"resumed: the states saved ({sorted(states)})")
        for name, (snap, n) in states.items():  # loaded in the running game (F9), the player's view elsewhere by then
            g.run(30)
            g.call("input", right_stick=[1.0, 1.0], vsyncs=50)
            g.run(50)
            x, saved = now(g, [0, TARGET], 120 * 16 / 9), rows[start + n]
            turned = abs(math.remainder(yaw_of(x) - yaw_of(saved), 2 * math.pi))
            check(turned > 0.5 and math.dist(x["eye"], saved["eye"]) > 200, f"loaded, {name}: the view was turned and zoomed away before "
                  f"({math.degrees(turned):.0f} degrees, {math.dist(x['eye'], saved['eye']):.0f} units; zoom {x['stick']['zoom_applied']:.2f}, "
                  f"saved {saved['stick']['zoom_applied']:.2f})")
            said, passed = load_here(g, snap)
            if check(said.startswith("Loaded"), f"loaded, {name}: in the running game ({said})"):
                goes_on(g, f"loaded, {name}", rows, start + n, passed)
    finally:
        g.close()
    for name, (snap, n) in states.items():
        saved = rows[start + n]
        check(saved["stick"]["action"]["drawn"] == 1 and math.dist(saved["eye"], saved["game_eye"]) > 20,
              f"resumed, {name}: saved while the framed view is drawn ({math.dist(saved['eye'], saved['game_eye']):.0f} units from the game's)")
        r = smoke.Run("off", snap, out / "card1.mcd", settings(out, 1), out, None, fast=True)
        try:
            goes_on(r.g, f"resumed, {name}", rows, start + n, 0)
        finally:
            r.close()
    damaged(out, states["held"][0])


def damaged(out, snap):
    """A state file whose view holds a value it cannot have (not a number, out of range) is refused before anything is taken from it."""
    import snapshot_diff
    from rood_rpc import Game
    data = bytearray(snap.read_bytes())
    at = snapshot_diff.chunks_start(data)
    while True:
        tag, _, size = snapshot_diff.CHUNK.unpack_from(data, at)
        at += snapshot_diff.CHUNK.size
        if tag in (0, 8):
            break
        at += size
    if not check(tag == 8, "resumed: the file holds the view"):
        return
    for what, value in (("not a number", struct.pack("<f", math.nan)), ("out of range", struct.pack("<f", 1e12))):
        bad = bytearray(data)
        bad[at + 13 * 4:at + 14 * 4] = value  # (the yaw's rate: after nine ages and four flags)
        path, log = out / "damaged.snap", out / "damaged.log"
        path.write_bytes(bad)
        try:
            Game.launch(card=str(out / "card1.mcd"), fast=True, log=log, extra_env=settings(out, 1), snapshot=path).close()
            started = True
        except Exception:
            started = False
        check(not started and "a damaged view chunk" in log.read_text(errors="replace"), f"resumed: a view {what} is refused")


def zoomed(out, pics):
    """The stick's zoom during an action is the player's: the distance his from there on, carried into the field without a jump."""
    r = runner(out, room=stick.WALL_ROOM)
    g = r.g
    try:
        zoom_to(g, "normal")
        confirm = menu_action("item", r)
        g.pause()
        held = lambda n: g.call("input", right_stick=[0.0, -1.0], vsyncs=2) if 60 <= n < 100 else None
        rows, start, field = record(g, [0], 120 * 16 / 9, confirm, during=held)
        if not check(start is not None and field is not None, "zoomed: the action ran and the field came back"):
            return
        before, end = rows[start], rows[field - 1]["stick"]["action"]
        after = rows[-1]["stick"]["zoom_applied"]
        check(end["frame"]["own"] == 1 and end["zoom"] < 0.9, f"zoomed: the stick took the distance ({end['zoom']:.2f} of the player's)")
        check(abs(after - end["zoom"] * before["stick"]["zoom_applied"]) < 0.02, f"zoomed: the zoom he left is the field's ({after:.3f})")
        steps = [math.dist(rows[i]["eye"], rows[i - 1]["eye"]) for i in range(start, len(rows))]
        check(max(steps) < 60, f"zoomed: no jump (largest step {max(steps):.1f})")
    finally:
        r.close()


def original(out, pics):
    """The setting on Original: the game's view exactly at zoom 1 and beyond; closer, let out until everyone is in the picture."""
    def runs():
        yield from menu_lane("item", out / "item", pics, original=True)
        yield from attack(out / "attack", pics, original=True, wides=(1,), reaches=(384, 672), sides=("beside",))
    for name, zoom, (rows, start, field) in runs():
        kept[name] = rows, start, field
        if not check(start is not None and field is not None, f"{name}: the action ran and the field came back"):
            continue
        act = [r for r in rows[start:field] if ACTING(r["mode"])]
        if zoom != "near":
            check(all(r["stick"]["action"]["drawn"] == 0 and r["stick"]["action"]["floor"] == 1 for r in act), f"{name}: the game's own view")
            continue
        # (camera mode 11, the action's close: the game's own camera is on its way back to the field)
        worst = max(max(r["use"].values()) for r in act[2 * EASED:] if r["mode"][1] < 11)
        cut = [r for r, z in zip(act, [r["stick"]["zoom_applied"] * r["stick"]["action"]["floor"] for r in act])
               if r["mode"][1] == 11 and max(r["use"].values()) > 1 and z < 0.999]
        check(not cut, f"{name}: at the close nobody is cut by the player's zoom ({len(cut)} vsyncs)")
        first = max(max(r["use"].values()) for r in act)
        floors = [r["stick"]["action"]["floor"] for r in act]
        zooms = [r["stick"]["zoom_applied"] * f for r, f in zip(act, floors)]
        check(worst <= 1, f"{name}: everyone in the picture ({worst:.2f}; {first:.2f} while the game's camera moves; the zoom let out from "
              f"{act[0]['stick']['zoom_applied']:.2f} to {max(zooms):.2f})")
        check(max(zooms) <= 1.001, f"{name}: at most the game's own distance")
        check(rows[-1]["stick"]["zoom_applied"] == rows[0]["stick"]["zoom_applied"] and rows[-1]["stick"]["action"]["floor"] == 1,
              f"{name}: the player's zoom afterwards")


def twice(out, pics):
    """A blow, and an enemy's begun while the view still eases back from the first: on from where it is, no jump, and the player's view
    afterwards. The first an enemy's from the farthest zoom, and Ashley's own from close up (the counter-blow), with both settings."""
    for zoom, original, label in (("far", 0, "twice"), ("near", 0, "counter-blow"), ("near", 1, "counter-blow original")):
        g = boot_attack(out / label.replace(" ", "_"), 1, original)
        try:
            zoom_to(g, zoom)
            place(g, "front", 90)
            rows, drawn, second = [], [], enemy_blow(g)
            # How far from the player's own view: the framing's weight; Original: the zoom let out.
            out_by = lambda r: r["stick"]["action"]["floor"] - 1 if original else r["stick"]["action"]["frame"]["weight"]
            for part in range(2):
                (swing(g) if part == 0 and zoom == "near" else second)()
                most, acted = 0, False
                for v in range(900):
                    r = now(g, [0, TARGET], 120 * 16 / 9)
                    rows.append(r)
                    g.run(1)
                    acted |= ACTING(r["mode"])
                    most = max(most, out_by(r))
                    if acted and r["mode"][0] == 1 and (out_by(r) < 0.9 * most if part == 0 else out_by(r) == 0):
                        drawn.append(out_by(r))
                        break
            kept[label] = rows, 0, len(rows)
            check(len(drawn) == 2 and drawn[0] > 0, f"{label}: the second begun while the view eased back ({drawn})")
            steps = [stride(rows, i) for i in range(1, len(rows))]
            gaps = [math.dist(a["eye"], b["eye"]) for a in rows[::20] for b in rows[::20]]
            game = max(math.dist(rows[i]["game_eye"], rows[i - 1]["game_eye"]) for i in range(1, len(rows))) if original else 0
            check(max(steps) <= PEAK * max(gaps) + SLACK + game, f"{label}: no jump (largest step {max(steps):.1f} of moves up to {max(gaps):.0f}"
                  + (f", the game's camera {game:.1f})" if original else ")"))
            check(math.dist(rows[-1]["eye"], rows[-1]["game_eye"]) < 4 and rows[-1]["stick"]["zoom_applied"] == rows[0]["stick"]["zoom_applied"],
                  f"{label}: the follow camera's view and the player's zoom afterwards")
        finally:
            g.close()


JUDGED = {"twice": twice, "shake": shake, "effects": effects, "zoomed": zoomed, "stopped": stopped, "after": after, "chest": chest, "resumed": resumed, "turning": turning, "original": original}  # these check their own


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--only", default="attack,item,spell,art,enemy,stopped,after,chest,resumed,turning,shake,effects,zoomed,twice,original")
    ap.add_argument("--pics", action="store_true")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    stick.CARD = args.card
    out = (pathlib.Path(args.out) if args.out else OUT / "action_camera").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    lanes = {"attack": lambda: attack(out / "attack", args.pics), "enemy": lambda: enemy(out / "enemy", args.pics)}
    for kind in ("item", "spell", "art"):
        lanes[kind] = lambda kind=kind: menu_lane(kind, out / kind, args.pics)
    for name in args.only.split(","):
        if name in JUDGED:
            JUDGED[name](out / name, args.pics)
            for label, run in kept.items():
                (out / (label.replace(" ", "_").replace(":", "x") + ".json")).write_text(json.dumps(run))
            kept.clear()
            continue
        for label, zoom, (rows, start, field) in lanes[name]():
            (out / (label.replace(" ", "_").replace(":", "x") + ".json")).write_text(json.dumps([rows, start, field]))
            judge(label, rows, start, field)
    print(f"{'lane':44}{'use before':>11}{'after':>7}{'moved':>7}{'step':>6}  lens, solved again")
    for r in table:
        print(f"{r['lane']:44}{r['start use']:11.2f}{r['use']:7.2f}{r['move']:7.0f}{r['step']:6.1f}  {r['lens']} {r['again']}")
    print(f"{len(failures)} failure(s)" if failures else "action_camera_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
