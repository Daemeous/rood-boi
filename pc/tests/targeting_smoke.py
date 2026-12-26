#!/usr/bin/env python3
"""Battle targeting: the hooks (rood.battle, pc/src/battle_targeting.c), the optional rood.targeting plugin and the L2
shortcut menu's tap option (setting shortcut_menu). Design: pc/docs/plans/2026-12-14-targeting-plugin-design.md.

    python3 pc/tests/targeting_smoke.py [--card pc/build/test-saves] [--out DIR]

From a copy of the card (skipped without one): the save room's checkpoint, the weapon drawn, then the Wine Cellar's zone 9
room 18 (RPC room_goto with its enemies, no scripts): its two hostile humanoids (actors 2 and 3, five body parts each, hit
chances that differ by part) are put 130 units from Ashley at 40 degrees to one side and 20 to the other (their positions
stored over RPC), the moment marked; each case starts from it.

- plugin off: Circle opens the game's target screen; rood.battle.targets() is the screen's list (count, actors, limbs,
  hit chances: vs_battle_targetSphere's rows), the cursor is the game's own; plugin on, the event's choice is not made
- plugin on: the screen opens on the faced enemy (actor 3, 20 degrees) at its best body part (the highest hit, list order
  on a tie); Ashley turned toward actor 2 (the moment again, his facing stored) opens on actor 2's best part
- action mode: a tap of Circle (3 vsyncs) attacks with no screen (the list was hidden, no screen counted), the game's
  attack on the expected actor and limb: the action runs (field mode 2, camera past the target modes) and that enemy
  loses HP, the other does not; a hold (30 vsyncs, past 0.33 s) opens the usual screen, preselected; the plugin turned
  off ends action mode and a tap opens the game's screen as before
- spells (each learned alone, cast from its school's L2 shortcut in the original Magic list): a heal and a buff open on
  Ashley, the game's default (their list has him and the enemies: rood.battle.state().sides has self), not the faced
  enemy; a single-target spell at the enemy (no self) still opens on the faced enemy, actor 3
- the L2 shortcut menu: hold (default) shows it while L2 is held and closes on release; tap opens it on a tap, keeps it
  with L2 up, and closes it on L2 again and on Cross
"""
import argparse
import json
import math
import os
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)
FIELD, ACTION, SHORTCUTS = 1, 2, 6  # vs_battle_execMode
PLACE = {2: (40, 130), 3: (-20, 130)}  # actor: (degrees from Ashley's facing, distance)
# Spells (vs_main_actions): a heal and a buff (category 1: Ashley listed, the game's default), a single-target spell at the
# enemy (category 3: Ashley not listed). Each is learned alone for its case and cast from its school's L2 shortcut.
HEAL, BUFF, DRAIN = 96, 60, 55
SPELLS = range(54, 141)  # the spells' indices (type 1)
SCHOOL_BUTTONS = ["circle", "triangle", "square", "cross"]  # the L2 shortcuts 1..4: the four schools (✕ last: on an
# empty school it closes the tapped menu)
SPELL_ITEM = 20  # MENU0's first spell row
MP = "vs_battle_characterState->stats"  # Ashley's HUD record (currentMP, maxMP)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory (screenshots kept there)")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "targeting")
    if not ready:
        return 77
    out, card = ready
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))  # (run.py gives each suite its own)
    check = Checks()
    game = field_game(out, card)
    try:
        def val(path):
            return game.value(path)

        def bt():
            return game.call("battle_targets")

        def lua(code, plugin=None):
            r = game.lua(code, plugin=plugin)
            if not r.get("ok"):
                raise RuntimeError(f"lua: {r.get('error')}")
            results = r.get("results") or []
            return results[0] if results else None

        def mode():
            return val("vs_battle_execMode")

        def hp(actor):
            return val(f"vs_battle_actors[{actor}]->stats->currentHP")

        def enable(on):
            game.call("lua", action="enable", plugin="rood.targeting", enabled=on)
            game.run(4)

        def plugin_set(name, value):
            lua(f"rood.settings.set('plugin:rood.targeting/{name}', {json.dumps(value)})", plugin="rood.targeting")
            game.run(2)

        def open_screen():
            """Circle until the target screen is up (the field may be in a recovery for a frame or two)."""
            for _ in range(6):
                game.press("circle", vsyncs=3, settle=30)
                r = bt()
                if r["open"]:
                    game.run(20)  # the rows settle
                    return bt()
            return bt()

        def cancel():
            game.press("cross", vsyncs=3, settle=40)

        def place(facing_turn=0):
            """Ashley turned by `facing_turn` (12-bit units), the enemies at their places from his old facing."""
            ax = val("vs_actors_actorRecords[0]->instance.position.vx")
            az = val("vs_actors_actorRecords[0]->instance.position.vz")
            f = val("vs_actors_actorRecords[0]->instance.facing")
            for actor, (deg, dist) in PLACE.items():
                a = (0xC00 - (f + deg * 4096 // 360)) * 2 * math.pi / 4096  # facing = 0xC00 - atan2(dz, dx)
                game.store(f"vs_actors_actorRecords[{actor}]->instance.position.vx", int(ax + dist * math.cos(a)))
                game.store(f"vs_actors_actorRecords[{actor}]->instance.position.vz", int(az + dist * math.sin(a)))
            if facing_turn:
                game.store("vs_actors_actorRecords[0]->instance.facing", (f + facing_turn) & 0xFFF)

        def menu_items():
            if not val("vs_battle_menuItems"):
                return {}
            rows = game.table("vs_battle_menuItems[0]", 40, "state", "selected")
            return {i: (row["state"], row["selected"]) for i, row in enumerate(rows) if row["state"]}

        def cast_spell(action):
            """The spell `action` alone learned, MP full; L2 (tapped open) and its school's button opens the school's
            list (MENU0) on it; Circle: its target screen. The list (bt()) once the screen is up."""
            learned = {i: val(f"vs_main_actions[{i}].unlocked") for i in SPELLS}
            for i in SPELLS:
                if learned[i]:
                    game.store(f"vs_main_actions[{i}].unlocked", 0)
            game.store(f"vs_main_actions[{action}].unlocked", 1)
            top = max(val(MP + ".maxMP"), 200)
            game.store_data(MP + ".currentMP", struct.pack("<hh", top, top))
            for _ in range(4):  # (the field may not read L2 for a frame or two after the rewind)
                game.press("l2", vsyncs=3, settle=30)
                if mode() == SHORTCUTS:
                    break
            for button in SCHOOL_BUTTONS:  # (a school with nothing learned: the invalid sound, the shortcuts stay up)
                game.press(button, vsyncs=3, settle=20)
                for _ in range(25):
                    if SPELL_ITEM in menu_items():
                        break
                    game.run(4)
                if SPELL_ITEM in menu_items():
                    break
            for _ in range(100):  # the list's rows slide in
                items = menu_items()
                if SPELL_ITEM in items and all(st <= 1 for st, _ in items.values()):
                    break
                game.run(4)
            game.run(10)
            if SPELL_ITEM not in menu_items():
                return {"open": 0, "targets": [], "action": -1}  # (the school's list never opened)
            for _ in range(6):
                game.press("circle", vsyncs=3, settle=20)
                r = bt()
                if r["open"]:
                    game.run(20)
                    return bt()
            return bt()

        def best(targets, actor):
            mine = [t for t in targets if t["actor"] == actor]
            return max(mine, key=lambda t: (t["hit"], -t["index"]))["index"] if mine else None

        # ---- the scene
        game.press("circle", vsyncs=3, settle=90)  # the weapon drawn in the save room
        game.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(40)
        st = game.state()
        def allegiance(i):
            try:
                return val(f"vs_battle_actors[{i}]->allegiance")
            except Exception:  # an empty slot
                return None
        hostile = [i for i in range(1, 16) if allegiance(i) == 4]
        check((st["zone"], st["room"]) == ROOM and hostile[:2] == [2, 3] and val("vs_battle_actors[0]->weaponDrawn") & 1,
              f"the scene: zone {st['zone']} room {st['room']}, hostile actors {hostile}, weapon drawn")
        if check.failures:
            return check.finish("targeting_smoke")
        place()
        game.run(20)
        game.mark()
        check(lua("return type(rood.battle.targets)") == "function" and lua("return rood.battle.targets()") is None,
              "rood.battle: no list open in the field")

        # ---- plugin off: the game's screen and the list
        game.rewind()
        before = bt()
        r = open_screen()
        n = val("vs_battle_targetSphere->targetCount")
        rows = [(val(f"vs_battle_targetSphere->targetList0[{i}].actorId"), val(f"vs_battle_targetSphere->targetList0[{i}].limb"),
                 val(f"vs_battle_targetSphere->targetList0[{i}].hitChance")) for i in range(n)]
        listed = lua("local l = rood.battle.targets() local o = {} for i, t in ipairs(l) do "
                     "o[i] = {t.index, t.actor or -1, t.limb or -1, t.hit, t.angle, t.distance, t.enemy} end return o")
        state = lua("local s = rood.battle.state() return {count = s.count, action = s.action, hidden = s.hidden, "
                    "selected = s.selected, direct = s.direct}")
        check(r["open"] and n >= 4 and len(listed) == n
              and [(a, l, h) for _, a, l, h, *_ in listed] == rows and [x[0] for x in listed] == list(range(1, n + 1)),
              f"targets() is the screen's list: {n} entries {rows}")
        actors = sorted({a for a, _, _ in rows})
        check(actors == [2, 3] and len({h for _, _, h in rows}) > 1,
              f"both enemies listed, the hit chances differ by part (actors {actors})")
        angle = {a: ang for _, a, _, _, ang, _, _ in listed}
        check(abs(abs(angle[2]) - 40) < 3 and abs(abs(angle[3]) - 20) < 3 and angle[2] * angle[3] < 0,
              f"angles: actor 2 {angle[2]:.1f}, actor 3 {angle[3]:.1f} degrees, either side")
        check(state["count"] == n and state["action"] == 1 and state["direct"] and not state["hidden"]
              and state["selected"] == val("vs_battle_targetSphere->selectedTarget") + 1,
              f"state(): {state}")
        game_cursor = val("vs_battle_targetSphere->selectedTarget")
        log_seq = game.call("lua", action="log")["next"]
        check(bt()["events"] == before["events"] + 1 and bt()["selects"] == before["selects"],
              f"plugin off: the event fired, nothing selected; the game's cursor {game_cursor}")
        if args.out:
            game.screenshot(str(out / "screen-off.png"))
        cancel()
        check(mode() == FIELD, "Cross closes it")

        # ---- plugin on: the faced enemy's best part; turned, the other's
        enable(True)
        check(game.lua_plugins()["rood.targeting"]["state"] == "loaded", "rood.targeting loads")
        for name, value in (("facing", True), ("best_part", True), ("action_mode", False), ("cone", 60), ("hold", 0.33)):
            plugin_set(name, value)  # (its defaults, whatever an earlier run saved)
        check(bt()["action_mode"] == 0, "action mode is off until its switch is on")
        game.rewind()
        r = open_screen()
        listed = r["targets"]
        want = best(listed, 3)
        got = val("vs_battle_targetSphere->selectedTarget")
        check(r["open"] and got == want, f"facing + best part: the screen opens on actor 3's best part (entry {want}, got {got})")
        if args.out:
            game.screenshot(str(out / "screen-preselected.png"))
        cancel()
        game.rewind()
        place(facing_turn=40 * 4096 // 360)
        game.run(4)
        r = open_screen()
        want2 = best(r["targets"], 2)
        got = val("vs_battle_targetSphere->selectedTarget")
        check(r["open"] and got == want2 and want2 != want,
              f"Ashley turned toward actor 2: the screen opens on its best part (entry {want2}, got {got})")
        cancel()

        # ---- action mode: tap attacks, hold opens the screen
        plugin_set("action_mode", True)
        check(bt()["action_mode"] == 1 and abs(bt()["hold"] - 0.33) < 1e-6, f"action mode on, hold 0.33 ({bt()['hold']})")
        game.rewind()
        hp2, hp3 = hp(2), hp(3)
        b = bt()
        game.press("circle", vsyncs=3, settle=0)
        for k in range(120):
            game.run(2)
            if k in (8, 16, 24, 32) and args.out:
                game.screenshot(str(out / f"action-tap-{k * 2:02d}v.png"))  # the swing, vsyncs after the release
            if mode() == FIELD and k > 20:
                break
        a = bt()
        check(a["taps"] == b["taps"] + 1 and a["hidden_lists"] == b["hidden_lists"] + 1 and a["shown"] == b["shown"]
              and a["attacks"] == b["attacks"] + 1,
              f"a tap: one hidden list, no screen, one attack (taps {a['taps'] - b['taps']}, shown {a['shown'] - b['shown']})")
        expect_limb = next(t["limb"] for t in listed if t["index"] == want)
        check(a["last_actor"] == 3 and a["last_limb"] == expect_limb,
              f"the attack's entry: actor {a['last_actor']} limb {a['last_limb']} (want 3, {expect_limb})")
        check(hp(3) < hp3 and hp(2) == hp2, f"the game's attack landed on actor 3: HP {hp3} -> {hp(3)}, actor 2 {hp2} -> {hp(2)}")

        game.rewind()
        b = bt()
        game.hold("circle", 30)
        game.run(20)
        r = bt()
        got = val("vs_battle_targetSphere->selectedTarget") if r["open"] else None
        check(r["open"] and not r["hidden"] and r["holds"] == b["holds"] + 1 and r["shown"] == b["shown"] + 1
              and got == want, f"a hold: the usual screen, preselected (entry {got}, want {want})")
        game.run(10)
        if args.out:
            game.screenshot(str(out / "hold-screen.png"))
        cancel()

        # ---- spells: the action's own sides (rood.battle.state().sides): a heal and a buff start on Ashley, the
        # game's default, not on the faced enemy; a spell at the other side still opens on the faced enemy
        plugin_set("action_mode", False)
        game.call("ui_menu", modern=False)  # (the original Magic list, MENU0, opened by the L2 shortcut)
        game.call("settings", apply="shortcut_menu tap")
        for action, what, side in ((HEAL, "a heal", "self"), (BUFF, "a buff", "self"), (DRAIN, "a spell at the enemy", "enemy")):
            game.rewind()
            r = cast_spell(action)
            got = val("vs_battle_targetSphere->selectedTarget") if r["open"] else None
            entry = next((t for t in r["targets"] if t["index"] == got), None)
            sides = r.get("sides", 0)
            if side == "self":
                listed = sorted({t["actor"] for t in r["targets"]})
                check(r["open"] and r["action"] == action and sides & 1 and 0 in listed and 3 in listed,
                      f"{what} (action {action}): its list has Ashley and the enemies ({listed}), sides {sides:#x}")
                check(entry is not None and entry["actor"] == 0 and got == r["selected"],
                      f"{what}: the screen opens on Ashley, the game's default (entry {got}: {entry})")
            else:
                check(r["open"] and r["action"] == action and not sides & 1 and sides & 4,
                      f"{what} (action {action}): Ashley not listed, the enemy side (sides {sides:#x})")
                check(entry is not None and entry["actor"] == 3,
                      f"{what}: the screen opens on the faced enemy, actor 3 (entry {got}: {entry})")
            if args.out:
                game.screenshot(str(out / f"spell-{action}.png"))
            cancel()
            game.run(30)
        game.call("settings", apply="shortcut_menu hold")

        enable(False)
        check(bt()["action_mode"] == 0, "the plugin off ends action mode")
        errors = [line["text"] for line in game.call("lua", action="log")["lines"] if line["seq"] > log_seq
                  and line["level"] == "error"]
        check(not errors, f"no Lua errors while the plugin went on and off ({errors[:2]})")
        game.rewind()
        b = bt()
        r = open_screen()
        check(r["open"] and r["shown"] == b["shown"] + 1 and r["taps"] == b["taps"]
              and val("vs_battle_targetSphere->selectedTarget") == game_cursor,
              "plugin off: Circle opens the game's screen on the game's cursor")
        cancel()

        # ---- the L2 shortcut menu
        game.rewind()
        game.hold("l2", 20)
        held = mode()
        game.run(20)
        check(held == SHORTCUTS and mode() == FIELD, f"hold (default): open while held ({held}), closed on release ({mode()})")
        game.call("settings", apply="shortcut_menu tap")
        game.rewind()
        game.press("l2", vsyncs=3, settle=30)
        opened = mode()
        game.run(30)
        stays = mode()
        game.press("l2", vsyncs=3, settle=20)
        check(opened == SHORTCUTS and stays == SHORTCUTS and mode() == FIELD,
              f"tap: opens ({opened}), stays with L2 up ({stays}), L2 again closes ({mode()})")
        game.press("l2", vsyncs=3, settle=20)
        again = mode()
        game.press("cross", vsyncs=3, settle=20)
        check(again == SHORTCUTS and mode() != SHORTCUTS, f"tap: Cross closes it ({again} -> {mode()})")
        game.call("settings", apply="shortcut_menu hold")
    finally:
        game.close()
    return check.finish("targeting_smoke")


if __name__ == "__main__":
    sys.exit(main())
