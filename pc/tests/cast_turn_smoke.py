#!/usr/bin/env python3
"""A held right stick turns the view drawn all through an action, as it does in the field (camera_stick.c).

    python3 pc/tests/cast_turn_smoke.py [--out DIR] [--only WORD]

Zone 9 room 18 with its enemies. The stick is held one way from the field, through the action and back into the field; every game
frame's turn of the view drawn (vs_view.viewMatrix) is held against the field's own turn at that stick: less than SHARE (three quarters) of it is
stuck, more than FAST of it is a swing. With action_camera on Stays put (stick left, Skip charging off) and on Original (stick right,
Skip charging on):
  - a spell cast through the menus, a second one as soon as the game takes it (the first one's framed view still easing back);
  - a spell with the stick first moved while it is cast;
  - a grimoire read for the first time: the spell, then the pose and the message of the ability won (camera modes 13 and 14);
  - a healing item, a Break Art;
  - his weapon drawn, the enemy killed by a blow, and the loot it leaves (camera mode 12).
What each caught before: the turn stood still where an action took the view over and gave it back (then ran at up to 1.75 times
its speed), through the pose and the message of an ability won, in the loot's first frames, and while the weapon was drawn.
The stick held up or down alone while a healing item ends: the view drawn goes on nearing or leaving Ashley in every game frame from the
camera's return into the field (it stood nearly still for five there; and Stays put zoomed out at two thirds of the speed).
The turn the player made stays: the follow camera has it afterwards, nothing turns it back once the stick is let go.
The game: the grimoire's run with the stick held from the casting on has the same modes, HP, MP and positions, vsync by vsync, as
the run without the stick. --out keeps the logs and the rows of a stuck run."""
import argparse
import json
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
import action_camera_smoke as framing  # noqa: E402
import camera_stick_action_smoke as stick  # noqa: E402
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402

FAST = 1.25  # and one that turns more than this of it swings
SHARE = 0.75  # a game frame that turns less than this of the field's turn is stuck
RAMP = 8  # vsyncs the stick's own easing takes (camera_stick.c: 0.06 s)
HEAD = 130  # world units: about Ashley's head over his feet
ZOOMS = (0.7, 1.4)  # inside the zoom's range, where it does not slow
ZOOM_SHARE = (0.5, 1.6)  # doublings a second, the stick held (the field's: 1, from 0.6 to 1.2 a frame by the game's whole angles and distances)
GRIMOIRE = 386  # a grimoire of the Misc list: reading it casts its spell and wins it
CURE = 323  # a healing item
SCHOOLS = (("warlock", 18), ("shaman", 6), ("sorcerer", 18), ("enchanter", 8))


def heading(matrix):
    m = struct.unpack_from("<9h", matrix, 0)
    return math.degrees(math.atan2(-m[6], -m[8]))


def angle(d):
    return (d + 180) % 360 - 180


class Watch:
    """Every vsync the game runs, sampled, with the stick held over it."""

    def __init__(self, g):
        self.g, self.real, self.rows, self.stick, self.on, self.pad = g, g.run, [], None, False, None
        g.run = self.run

    def hold(self, x, y=0.0):
        self.stick = (x, y) if x or y else None

    def start(self):
        self.rows, self.on = [], True

    def stop(self):
        self.on = False
        return self.rows

    def run(self, vsyncs):
        if not self.on:
            return self.real(vsyncs)
        for _ in range(vsyncs):
            if self.stick:
                self.g.call("input", right_stick=list(self.stick), vsyncs=2)
            r = self.real(1)
            self.rows.append(self.sample(r))
        return r

    def sample(self, status):
        g = self.g
        view = g.data("vs_view.viewMatrix", 32)
        c = g.call("camera_stick")
        a = c["action"]
        f = a.get("frame", {})
        look, place = (struct.unpack("<3i", g.data(f"vs_view.camera.{n}", 12)) for n in ("lookAt", "position"))
        return {"frame": status["battle_frame"], "vsync": status["vsync"], "yaw": heading(view), "eye": stick.eye_of(view),
                "mode": (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]), "menu": c["menu"], "own": a["yaw"],
                "game_yaw": math.degrees(math.atan2(place[0] - look[0], place[2] - look[2])),
                "away": f.get("away"), "weight": f.get("weight"), "releasing": a["releasing"], "drawn": a["drawn"], "arm": a["arm"],
                "zoom": a["zoom"] * c["zoom_applied"], "held": bool(self.stick), "stick": self.stick}


def frames_of(rows):
    """One row a game frame: the first vsync each is seen."""
    out = []
    for r in rows:
        if not out or r["frame"] != out[-1]["frame"]:
            out.append(r)
    return out


def judge(rows, rate):
    """Per camera mode: game frames, stuck ones, the longest stretch without a frame. rate: degrees a vsync, signed."""
    frames, modes, since = frames_of(rows), {}, None
    for before, r in zip(frames, frames[1:]):
        if not (before["held"] and r["held"]):
            since = None
            continue
        since = before["vsync"] if since is None else since
        n = r["vsync"] - before["vsync"]
        if before["vsync"] - since < RAMP:
            continue
        turn, want = angle(r["yaw"] - before["yaw"]), rate * n * (abs(r["stick"][0]) and 1)
        m = modes.setdefault("%d.%d" % tuple(r["mode"]) + (" " + r["menu"] if r["menu"] else ""), {"frames": 0, "stuck": [], "fast": [], "gap": 0})
        m["frames"] += 1
        m["gap"] = max(m["gap"], n)
        gone = turn * math.copysign(1, want) / abs(want)
        if gone < SHARE or gone > FAST:
            m["stuck" if gone < SHARE else "fast"].append({"vsync": r["vsync"] - rows[0]["vsync"], "turn": round(turn, 2), "want": round(want, 2), "n": n,
                               "own": round(angle(r["own"] - before["own"]), 2), "game": round(angle(r["game_yaw"] - before["game_yaw"]), 2),
                               "away": r["away"], "weight": r["weight"], "releasing": r["releasing"], "arm": r["arm"]})
    return modes


def field_rate(w, x, vsyncs=60):
    """Degrees a vsync the field turns with the stick at x, signed."""
    w.hold(x)
    w.start()
    w.run(vsyncs)
    frames = [r for r in frames_of(w.stop()) if r["vsync"] >= w.rows[0]["vsync"] + 2 * RAMP]
    w.hold(0)
    total = sum(angle(b["yaw"] - a["yaw"]) for a, b in zip(frames, frames[1:]))
    return total / (frames[-1]["vsync"] - frames[0]["vsync"])


def out_of_action(g, limit=1800, after=40):
    began = g.call("action")["started"]
    seen = field = 0
    for v in range(limit):
        g.run(1)
        mode = g.data("vs_battle_execMode", 1)[0]
        seen = seen or mode in (2, 4)
        if seen and mode == 1:
            field += 1
            if field >= after:
                return True
        elif seen and mode == 5:
            return True
        elif not seen and v > 240:
            return False
    return None


class Room:
    def __init__(self, out, room=None, original=False, store=None):
        import charge_skip_soak as soak
        self.r = framing.runner(out, original=original, room=room, cls=soak.Soak)
        self.g = g = self.r.g
        for name, size in SCHOOLS:
            for i in g.data(f"vs_battle_{name}SpellIds", size):
                g.store(f"vs_main_actions[{i}].unlocked", 1)
        g.run(4)
        g.pause()
        if store:
            g.call("action", load=str(store))
        self.w = Watch(g)

    def close(self):
        self.r.close()

    def spells(self):
        return sorted({i for name, size in SCHOOLS for i in self.g.data(f"vs_battle_{name}SpellIds", size) if i})

    def driven(self, action, x, y=0.0, actor=None, late=0, lead=20):
        """From the mark: the action with the stick held from before it (or first moved `late` vsyncs into it)."""
        g, w = self.g, self.w
        g.rewind()
        self.r.refill()
        if not late:
            w.hold(x, y)
        w.start()
        g.run(lead)
        reply = g.call("action", id=action) if actor is None else g.call("action", id=action, actor=actor)
        if not reply["accepted"]:
            w.hold(0)
            w.stop()
            return None, reply["why"]
        if late:
            g.run(late)
            w.hold(x, y)
        done = out_of_action(g)
        w.hold(0)
        rows = w.stop()
        return rows, "ended" if done else "never began" if done is False else "did not end"

    def spell_state(self):
        """The driver's spells start from the Magick menu's own state, caught once."""
        self.g.rewind()
        self.g.call("action", capture=True)
        self.r.refill()
        self.r.shell("magick")
        for _ in range(6):
            if self.r.ui()["magick"].get("sub") == "warlock":
                break
            self.g.press("r2", vsyncs=3, settle=4)
        self.r.act("capture")
        self.g.call("action", capture=False)

    def item(self, item):
        """The item chosen in Items > Misc with Ashley its target: the press that uses it."""
        g, r = self.g, self.r
        g.rewind()
        g.store_data("vs_main_inventory.misc[0].id", struct.pack("<HBB", item, 2, 1) + b"".join(struct.pack("<HBB", 0, 0, k) for k in range(2, 65)))
        r.refill()
        r.shell("items")
        for _ in range(8):
            if r.ui().get("items", {}).get("category") == "misc":
                break
            g.press("r2", vsyncs=3, settle=4)
        r.wait(lambda: r.ui()["items"]["list"] and not r.ui()["items"]["list"][0]["use_reason"].startswith("Loading"), 240, "the item listed", step=4)
        g.press("circle", vsyncs=3, settle=4)
        for _ in range(10):
            m = r.ui()["items"]
            if m.get("mode") == "actions" and m["actions"][m["action"]]["id"] == "use":
                break
            g.press("down", vsyncs=3, settle=4)
        return stick.at_target(r, f"item {item}")

    def held(self, confirm, x):
        """confirm's action with the stick held from the press to the field, and 40 vsyncs with it let go."""
        self.w.hold(x)
        self.w.start()
        confirm()
        done = out_of_action(self.g)
        self.w.hold(0)
        self.w.run(40)
        return self.w.stop(), "ended" if done else "did not end"


failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def held_all_through(out, name, rows, rate, through=()):
    modes = judge(rows, rate)
    seen = {m.split()[0] for m in modes}
    for mode in through:
        check(mode in seen, f"{name}: the run went through mode {mode}")
    stuck = {m: v["stuck"][0] for m, v in modes.items() if v["stuck"]}
    fast = {m: v["fast"][0] for m, v in modes.items() if v["fast"]}
    if stuck or fast:
        (out / (name.replace(" ", "_").replace(",", "") + ".rows")).write_text(json.dumps(rows))
    frames = sum(v["frames"] for v in modes.values())
    check(frames > 30 and not stuck, f"{name}: the view turned with the stick in every game frame ({frames}; "
          + (", ".join(f"mode {m}: {len(modes[m]['stuck'])} of {modes[m]['frames']} stuck" for m in stuck) or "none stuck") + ")")
    check(not fast, f"{name}: and never faster than {FAST} times the field's turn"
          + "".join(f"; mode {m}: {v['turn']} degrees for {v['want']}" for m, v in fast.items()))
    let_go = [r for r in rows if not r["held"]]
    if let_go:
        rest = [r for r in let_go if r["vsync"] >= let_go[0]["vsync"] + 2 * RAMP]
        back = max(abs(angle(r["yaw"] - rest[0]["yaw"])) for r in rest)
        check(back < 1, f"{name}: the stick let go, the turn stays ({back:.2f} degrees of drift)")


def acted(room, x):
    """The grimoire read, the stick at x from the casting on: per vsync the modes and every actor's HP, MP and position."""
    confirm, g, rows = room.item(GRIMOIRE), room.g, []
    slots = [n for n in range(16) if g.value(f"vs_battle_actors[{n}]") and g.value(f"vs_actors_actorRecords[{n}]")]
    confirm()
    casting = False
    for _ in range(1500):
        mode = (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])
        casting = casting or mode == (2, 5)
        if casting and mode[0] != 2:
            break
        rows.append((mode, [(g.value(f"vs_battle_actors[{n}]->stats.currentHP"), g.value(f"vs_battle_actors[{n}]->stats.currentMP"),
                             g.data(f"vs_actors_actorRecords[{n}]->instance.position", 12)) for n in slots]))
        if casting and x:
            g.call("input", right_stick=[x, 0], vsyncs=2)
        g.run(1)
    g.run(4)
    return rows


def zoomed(room, label, y):
    """The stick held up or down alone from the action's return into the field: the view drawn nears or leaves Ashley in every game frame."""
    g, w = room.g, room.w
    confirm = room.item(CURE)
    head = framing.feet(g, 0)
    head = (head[0], head[1] - HEAD, head[2])
    confirm()
    w.start()
    for _ in range(900):
        mode = (g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0])
        if not w.stick and mode[0] == 2 and mode[1] in (9, 10, 11):
            w.hold(0, y)
            w.rows = []
        g.run(1)
        if w.stick and len(w.rows) > 60:
            break
    w.hold(0)
    frames = [r for r in frames_of(w.stop()) if ZOOMS[0] < r["zoom"] < ZOOMS[1]]
    steps = [(b["mode"], math.log2(math.dist(b["eye"], head) / math.dist(a["eye"], head)) / (b["vsync"] - a["vsync"]) * 59.94 * y)
             for a, b in zip(frames, frames[1:])][2:]
    # (the original framing's own return moves the view too: its frames are the field's alone)
    steps = [rate for mode, rate in steps if mode[0] != 2 or label != "Original"]
    way = "out" if y > 0 else "in"
    check(len(steps) >= 8 and min(steps) > ZOOM_SHARE[0] and max(steps) < ZOOM_SHARE[1],
          f"{label}, a zoom {way} held while the action ends goes on in every game frame ({len(steps)}: "
          + (f"{min(steps):.2f} to {max(steps):.2f}" if steps else "none") + " doublings a second)")


def casts(out, original, x):
    room = Room(out, (9, 18), original)
    g, w = room.g, room.w
    try:
        g.call("skip_charging", mode="skip" if original else "off", who="all")
        for i in room.spells():
            g.store(f"vs_main_actions[{i}].unlocked", 1)
        g.run(60)
        g.mark()
        rate = field_rate(w, x)
        label = "Original" if original else "Stays put"
        check(abs(rate) * 59.94 > 100, f"{label}: the field turns {rate * 59.94:.0f} degrees a second")
        room.spell_state()
        rows, why = room.driven(54, x)
        held_all_through(out, f"{label}, a spell", rows, rate, ("2.5", "2.6", "2.7", "2.10"))

        # Again as soon as the game takes it.
        g.rewind()
        room.r.refill()
        w.hold(x)
        w.start()
        g.run(20)
        g.call("action", id=54)
        out_of_action(g, after=1)
        for _ in range(120):
            again = g.call("action", id=54)["accepted"]
            if again:
                break
            g.run(1)
        done = out_of_action(g)
        w.hold(0)
        g.run(40)
        check(again and done, f"{label}, two spells: the second one ran")
        held_all_through(out, f"{label}, two spells", w.stop(), rate)

        rows, why = room.driven(54, x, late=90)
        held_all_through(out, f"{label}, a spell, the stick first moved in it", rows, rate)
        rows, why = room.held(room.item(CURE), x)
        held_all_through(out, f"{label}, a healing item", rows, rate, ("2.5", "2.7"))
        g.rewind()
        room.r.refill()
        rows, why = room.held(framing.menu_action("art", room.r), x)
        held_all_through(out, f"{label}, a Break Art", rows, rate, ("2.7",))

        for y in (1.0, -1.0):
            zoomed(room, label, y)

        # The grimoire's spell not won yet, in the mark itself.
        g.rewind()
        for i in room.spells():
            g.store(f"vs_main_actions[{i}].unlocked", 0)
        g.run(4)
        g.mark()
        rows, why = room.held(room.item(GRIMOIRE), x)
        held_all_through(out, f"{label}, a grimoire read first", rows, rate, ("2.7", "2.13", "2.14"))
        if not original:
            still, turned = acted(room, 0), acted(room, x)
            first = next((i for i, (a, b) in enumerate(zip(still, turned)) if a != b), None)
            check(first is None and len(still) == len(turned) and any(m == (2, 14) for m, _ in still),
                  f"{label}, a grimoire read first: the game the same with the stick as without ({len(still)} and {len(turned)} vsyncs, first apart {first})")
    finally:
        room.close()


def blows(out, original, x):
    g = framing.boot_attack(out, 0, original)
    w = Watch(g)
    label = "Original" if original else "Stays put"
    try:
        rate = field_rate(w, x)
        g.rewind()
        g.store(f"vs_battle_actors[{framing.TARGET}]->stats.currentHP", 1)
        framing.place(g, "beside", 90)
        confirm = framing.swing(g)
        w.hold(x)
        w.start()
        confirm()
        loot = 0
        for _ in range(900):
            g.run(1)
            loot += w.rows[-1]["mode"] == (2, 12)
            if loot > 120:
                break
        w.hold(0)
        g.run(40)
        held_all_through(out, f"{label}, a killing blow", w.stop(), rate, ("2.7", "2.12"))

        # The weapon put away and drawn (field mode 10), from the field.
        g.rewind()
        w.hold(x)
        w.start()
        g.run(20)
        g.call("input", buttons=["cross"], vsyncs=3)
        g.run(90)
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(90)
        w.hold(0)
        g.run(40)
        held_all_through(out, f"{label}, his weapon put away and drawn", w.stop(), rate, ("10.0",))
    finally:
        g.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=pathlib.Path, default=OUT / "cast-turn")
    ap.add_argument("--only", default="", help="casts or blows, stays or original")
    args = ap.parse_args()
    stick.CARD = str(default_save())
    shutil.rmtree(args.out, ignore_errors=True)
    for original, x in ((False, 1.0), (True, -1.0)):
        for name, lane in (("casts", casts), ("blows", blows)):
            tag = f"{name}-{'original' if original else 'stays'}"
            if all(word in tag for word in args.only.split()):
                out = args.out / tag
                out.mkdir(parents=True, exist_ok=True)
                lane(out, original, x)
    print(f"{len(failures)} failures" if failures else "all passed", flush=True)
    return bool(failures)


if __name__ == "__main__":
    sys.exit(main())
