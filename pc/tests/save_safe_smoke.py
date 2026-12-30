#!/usr/bin/env python3
"""Whether the game can be saved now, off a save point too, and the reason when it cannot (pc/src/save_safe.c,
room_state.c; RPC save_safe; design: pc/docs/plans/2026-12-25-save-anywhere-design.md). The rules alone: save_safe_probe.

    python3 pc/tests/save_safe_smoke.py [--card pc/build/test-saves] [--cases a,b] [--out DIR]

From a copy of the card (skipped without one), in the save room. Room Browser warps are ended (room_goto clear) once
arrived, or every answer would be `warped`; that one is its own case.

  clear      the save room reads ok, no hostiles, no kinds: the negative control of every refusal
  menu       the field menu open: menu, and ok for the field it is over; closed: ok; Lua's rood.game.save_safe answers
             as the field does
  disabled   the game's own saveDisabled, and the prologue (introState 2) (both stored: the save room's own scripts clear
             the first, and no card is in the prologue)
  hostile    a Bat spawned: hostile, 1; killed off the list by a rewind: ok
  boss       the Minotaur: hostile too (there is no list of bosses)
  jump       a jump reads falling until he lands
  time_attack its flag alone (stored: the course is started from the title's extras, which this card has not)
  warped     while a Room Browser warp holds, whatever the room
  timer      a room whose entry script starts a countdown
  crate      a room with crates: room_state; one carried: carrying; put down: room_state; a jump at it: climbing, then on_crate
  door       a door opened in a crate room: busy while it opens, then mechanisms beside crates
  trap       a floor trap walked onto: trap until it is over, and no menu opens meanwhile; the traps off (the control): nothing
  game_over  his HP gone: game_over, then the event to the game over screen, never ok
  traps, platform  a room with each and no enemies: room_state, that kind
  drops      a room's own enemy, its drop made certain (its drop rate stored), killed with the weapon: no frame from the
             blow to the closed loot screen reads ok, the loot is reported, and after it the room reads ok
  script     the same fight in a room whose script shows other parts of it once its enemy is dead: refused after it too
  event      a cutscene: event
"""
import argparse
import math
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare  # noqa: E402
from test_saves import default_save  # noqa: E402

FIELD, CLOSED = 1, 0x3F  # vs_battle_execMode, vs_battle_menuState.currentMenu
BAT, MINOTAUR = 28, 38   # bestiary entries
ASHLEY = "vs_actors_actorRecords[0]->instance."
# (zone, room)
CRATES, TRAPS, PLATFORM, TIMER, LONE_ENEMY, LONE_BOSS = (13, 10), (22, 8), (22, 7), (28, 4), (53, 20), (53, 5)


class Room:
    def __init__(self, game):
        self.g = game

    def safe(self):
        return self.g.call("save_safe")

    def code(self):
        return self.safe()["code"]

    def codes(self, frames, step=2, also=None):
        """Every answer over `frames`, each change once."""
        seen = []
        for _ in range(frames // step):
            self.g.run(step)
            s = self.safe()
            item = (s["code"], *s["kinds"]) if also else s["code"]
            if not seen or seen[-1] != item:
                seen.append(item)
        return seen

    def goto(self, room, cell=None, scripts=True, enemies=False, clear=True):
        extra = {"cell": cell} if cell else {}
        self.g.call("room_goto", zone=room[0], room=room[1], scripts=scripts, enemies=enemies, **extra)
        for _ in range(300):
            self.g.run(4)
            if self.g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        if clear:
            self.g.call("room_goto", action="clear")
        self.g.run(120)
        st = self.g.state()
        return (st["zone"], st["room"]) == room

    def place(self, x, y, z, facing):
        for axis, v in zip("xyz", (x, y, z)):
            self.g.store(f"{ASHLEY}position.v{axis}", v)
        self.g.store(ASHLEY + "facing", facing)
        self.g.run(20)

    def jump(self, heading, frames):
        """A running jump toward `heading` with the stick held: every answer."""
        seen = []
        for k in range(frames // 4):
            yaw = self.g.value("vs_battle_cameraCurrentSpherical.values.yaw")
            r = math.radians(((heading - yaw) % 4096) * 360 / 4096)
            press = {"buttons": ["square"]} if k in (1, 2) else {}
            self.g.call("input", vsyncs=2, left_stick=[math.sin(r), -math.cos(r)], **press)
            self.g.run(2)
            seen.append(self.code())
        return seen


def case_clear(t, check):
    s = t.safe()
    check(s["ok"] and s["code"] == s["field_code"] == "ok" and s["hostiles"] == 0 and s["kinds"] == [] and s["save_point"],
          f"the save room: {s}")
    seen = t.codes(120)
    check(seen == ["ok"], f"standing there for 120 frames: {seen}")


def case_menu(t, check):
    t.g.press("triangle", vsyncs=3, settle=40)
    s = t.safe()
    check((s["code"], s["field_code"]) == ("menu", "ok") and not s["ok"], f"the menu open: {s['code']}, over {s['field_code']}")
    lua = t.g.lua("return rood.game.save_safe()")
    check(lua.get("results") == [True, "ok"], f"rood.game.save_safe over the menu: {lua}")
    for _ in range(4):
        if t.g.value("vs_battle_menuState.currentMenu") == CLOSED:
            break
        t.g.press("triangle", vsyncs=3, settle=30)
    t.g.run(30)
    check(t.code() == "ok", f"closed: {t.code()}")


def case_disabled(t, check):
    for flag, value in (("saveDisabled", 1), ("introState", 2)):
        t.g.rewind()
        t.g.store("vs_main_stateFlags." + flag, value)
        t.g.run(4)
        s = t.safe()
        check((s["code"], s["field_code"]) == ("disabled", "disabled"), f"{flag} {value}: {s['code']}, {s['field_code']}")


def case_time_attack(t, check):
    t.g.store("vs_main_stateFlags.timeAttackActive", 1)
    t.g.run(4)
    check(t.code() == "time_attack", f"the flag set: {t.code()}")


def spawned(t, check, entry, name):
    a = (0xC00 - t.g.value(ASHLEY + "facing")) * 2 * math.pi / 4096
    x, z = t.g.value(ASHLEY + "position.vx"), t.g.value(ASHLEY + "position.vz")
    t.g.call("spawn_enemy", entry=entry, passive=True, position=[int(x + 250 * math.cos(a)), int(z + 250 * math.sin(a))])
    for _ in range(60):
        t.g.run(2)
        if t.g.call("spawn_enemy", action="status")["phase"] == 0:
            break
    t.g.run(10)
    s = t.safe()
    check((s["code"], s["field_code"], s["hostiles"]) == ("hostile", "hostile", 1),
          f"{name} in the room: {s['code']}, {s['hostiles']} hostile")
    t.g.rewind()
    t.g.run(4)
    check(t.code() == "ok", f"without it: {t.code()}")


def case_hostile(t, check):
    spawned(t, check, BAT, "a Bat")


def case_boss(t, check):
    spawned(t, check, MINOTAUR, "the Minotaur")


def case_jump(t, check):
    t.g.call("input", vsyncs=4, buttons=["square"])
    seen = t.codes(100)
    check(seen == ["falling", "ok"], f"a jump: {seen}")


def case_warped(t, check):
    check(t.goto(PLATFORM, clear=False), "warped")
    check(t.code() == "warped", f"while the warp holds: {t.code()}")


def case_timer(t, check):
    check(t.goto(TIMER), f"zone {TIMER[0]} room {TIMER[1]}")
    seen = t.codes(240)
    check("timer" in seen and "ok" not in seen, f"the countdown: {seen}")


def one_kind(t, check, room, kind, changes=[]):
    check(t.goto(room), f"zone {room[0]} room {room[1]}")
    s = t.safe()
    check((s["code"], s["field_code"], s["kinds"], s["changes"]) == ("room_state", "room_state", [kind], changes),
          f"{s['code']}: {s['kinds']}, {s['changes']}")


def case_traps(t, check):
    one_kind(t, check, TRAPS, "traps")


def case_trap(t, check):
    g = t.g
    check(t.goto(TRAPS), "the room with traps")
    x, z, layer, kind = (g.value(f"vs_battle_roomData.section9[0].{k}") for k in ("tileX", "tileZ", "floorLayer", "kind"))
    for off in (0, 1):  # walked onto; then the control: the game's own flag that turns floor traps off
        t.goto(TRAPS, cell=[x, layer, z + 1, 2048])
        g.store("vs_main_stateFlags.floorTrapsDisabled20", off)
        seen, menus = [t.code()], []
        for k in range(300):
            if not menus and k < 40 and g.value(ASHLEY + "position.vz") > z * 128 + 32:  # (onto the tile, the next one down z)
                r = math.radians((-g.value("vs_battle_cameraCurrentSpherical.values.yaw") % 4096) * 360 / 4096)
                g.call("input", vsyncs=2, left_stick=[math.sin(r), -math.cos(r)])
            g.run(2)
            s = t.code()
            if s != seen[-1]:
                seen.append(s)
            if s == "trap":
                if len(menus) == 20:
                    g.present_screenshot(str(OUT_DIR / "trap.png"))
                if len(menus) % 8 == 0:
                    g.call("input", vsyncs=3, buttons=["triangle"])
                menus.append(g.value("vs_battle_menuState.currentMenu"))
        at = g.value(ASHLEY + "position.vz") // 128
        if off:
            check(seen == ["room_state"] and at == z, f"the traps off, he stands on it (row {at} from {z + 1}): {seen}")
        else:
            check(seen[:2] == ["room_state", "trap"] and "ok" not in seen and seen[-1] == "room_state" and set(menus) == {CLOSED},
                  f"a trap (kind {kind}) stepped on: {seen}, no menu opens meanwhile ({len(menus)} answers)")


def case_game_over(t, check):
    g = t.g
    g.store("vs_battle_actors[0]->stats->currentHP", 0)
    seen = []
    for _ in range(600):
        g.run(4)
        s = t.safe()
        if not seen or seen[-1] != (s["code"], s["field_code"]):
            seen.append((s["code"], s["field_code"]))
        if g.value("vs_main_stateFlags.gameOver"):
            break
    g.run(240)
    s = t.safe()
    seen.append((s["code"], s["field_code"]))
    g.present_screenshot(str(OUT_DIR / "game-over.png"))
    check(seen[0] == ("game_over", "game_over") and g.value("vs_main_stateFlags.gameOver") == 1 and not any("ok" in c for c in seen),
          f"his HP gone, to the game over screen: {seen}")


def case_platform(t, check):
    one_kind(t, check, PLATFORM, "mechanisms", ["platform"])


def case_crate(t, check):
    t.goto(CRATES, cell=[4, 0, 3, 3])  # facing a crate on the next tile
    s = t.safe()
    check((s["code"], s["kinds"]) == ("room_state", ["crates"]), f"beside a crate: {s['code']}, {s['kinds']}")
    t.g.call("input", vsyncs=8, buttons=["cross"])
    seen = t.codes(150)
    check(seen[-1] == "carrying" and "ok" not in seen, f"lifted: {seen}")
    t.g.call("input", vsyncs=8, buttons=["cross"])
    seen = t.codes(150)
    check(seen[-1] == "room_state" and "ok" not in seen, f"put down: {seen}")
    seen = t.jump(3072, 40)
    t.g.run(60)
    seen.append(t.code())
    check({"climbing", "on_crate"} <= set(seen) and seen[-1] == "on_crate" and "ok" not in seen, f"climbed onto it: {seen}")


def case_door(t, check):
    t.goto(CRATES, cell=[1, 0, 3, 1])
    t.g.call("input", vsyncs=8, buttons=["cross"])
    seen = t.codes(400, also=True)
    check(t.g.value("vs_battle_roomData.sectionA[0].interaction.door.isOpen") == 1 and ("busy", "crates", "mechanisms") in seen
          and seen[-1] == ("room_state", "crates", "mechanisms"), f"a door opened: {seen}")
    check(t.safe()["changes"] == ["parts", "door"], f"its record and its parts, swapped for the open ones, are the change: {t.safe()['changes']}")


def fight(t, check, room, end):
    """The room's one enemy killed and its loot taken; the last answer is `end`."""
    g = t.g
    g.press("circle", vsyncs=3, settle=90)  # the weapon drawn
    check(t.goto(room, enemies=True), f"zone {room[0]} room {room[1]}")
    slot = next((i for i in range(1, 16) if alive(g, i)), 0)
    s = t.safe()
    check(slot and (s["code"], s["hostiles"], s["kinds"]) == ("hostile", 1, []), f"its enemy (slot {slot}): {s}")
    if not slot:
        return
    enemy, at = f"vs_battle_actors[{slot}]->stats->", f"vs_actors_actorRecords[{slot}]->instance.position.v"
    g.store(enemy + "randomDropItem.id", 323)
    g.store(enemy + "randomDropItem.dropRate", 255)
    seen = []

    def watch(frames, until=lambda s: False):
        for _ in range(frames // 2):
            g.run(2)
            s = t.safe()
            item = (s["code"], *s["kinds"])
            if not seen or seen[-1] != item:
                seen.append(item)
            if until(s):
                return True
        return False

    def loot_open():
        return g.value("vs_battle_menuState.currentMenu") != CLOSED

    for _ in range(8):  # an attack can miss
        g.store(ASHLEY + "position.vx", g.value(at + "x") - 100)
        for axis in "yz":
            g.store(ASHLEY + "position.v" + axis, g.value(at + axis))
        g.store(enemy + "currentHP", 1)
        for _ in range(4):
            g.press("circle", vsyncs=3, settle=30)
            if g.call("battle_targets")["open"]:
                break
        g.press("circle", vsyncs=3, settle=2)
        g.run(60)
        if watch(1200, lambda s: s["hostiles"] == 0 or g.value("vs_battle_execMode") == FIELD) and t.safe()["hostiles"] == 0:
            break
    opened = watch(1200, lambda s: loot_open())
    watch(300)
    check(t.safe()["hostiles"] == 0 and opened, f"killed, its loot offered: {t.safe()}")
    check(any("drops" in s for s in seen) and not any(s[0] == "ok" for s in seen), f"from the blow on, never ok: {seen}")
    seen.clear()
    g.press("square", vsyncs=3, settle=60)  # Take all
    watch(3000, lambda s: (s["code"], *s["kinds"]) == end)
    watch(200)
    check(seen[-1] == end and not loot_open() and (end[0] == "ok" or ("ok",) not in seen), f"taken: {seen}")


def case_drops(t, check):
    fight(t, check, LONE_ENEMY, ("ok",))


def case_script(t, check):
    fight(t, check, LONE_BOSS, ("room_state", "mechanisms"))
    check(t.safe()["changes"] == ["parts"], f"by the parts shown: {t.safe()['changes']}")


def alive(g, i):
    try:
        return g.value(f"vs_battle_actors[{i}]->stats->currentHP") > 0
    except Exception:  # an empty slot
        return False


def case_event(t, check):
    t.g.call("cutscene", action="start", scene="evt-0001")
    seen = t.codes(400, step=4)
    check("event" in seen and "ok" not in seen[seen.index("event") if "event" in seen else 0:], f"a cutscene: {seen}")


CASES = {name[5:]: f for name, f in list(globals().items()) if name.startswith("case_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--cases", help="comma-separated (default: all)")
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "save_safe")
    if not ready:
        return 77
    out, card = ready
    global OUT_DIR
    OUT_DIR = out
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))
    check = Checks()
    game = field_game(out, card)
    try:
        t = Room(game)
        game.mark()
        for name in args.cases.split(",") if args.cases else CASES:
            game.rewind()
            game.run(4)
            CASES[name](t, lambda ok, message, name=name: check(ok, f"{name}: {message}"))
    finally:
        game.close()
    return check.finish("save_safe_smoke")


if __name__ == "__main__":
    sys.exit(main())
