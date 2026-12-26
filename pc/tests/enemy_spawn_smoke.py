#!/usr/bin/env python3
"""Training spawns (pc/src/enemy_spawn.c, RPC spawn_enemy): any bestiary enemy spawned into a room of another zone.
Design: pc/docs/plans/2026-12-14-enemy-spawn.md.

    python3 pc/tests/enemy_spawn_smoke.py [--card pc/build/test-saves] [--out DIR]

From a copy of the card (skipped without one): the weapon drawn in the save room, then the Wine Cellar (zone 9 room 18)
by RPC room_goto with its enemies benched and no scripts, Ashley on the lower floor (cell 3, 9); the moment marked.

- the table: every bestiary entry resolves to its zone's record and ZUD (78 of 78)
- for each of a Goblin (zone 50: a humanoid with weapon and shield), a Bat (zone 28: a flier), a Minotaur (zone 12:
  a large two-handed one), a Ghost (zone 13) and a Wraith (zone 53) (two-part bodies, spell casters), from the marked
  moment:
  - aggressive: it spawns in a free slot 330 units in front of Ashley; its stats are its record's (the six limbs' HP and
    its kind; max HP, MP, STR, INT and AGL within the game's -10..10 spawn variation); it moves and attacks Ashley (his
    HP falls, or the Wraith's spell lowers his STR, INT and AGL) within 60 seconds (a short reach walks in first; the move is reported; the Ghost's first spell is
    harmless at home too); its own sounds (its model's AKAO block, RPC sfx "actors") are heard
  - passive: it stands (commandState held at 0x40) and Ashley's HP does not fall in 10 seconds
  - passive, in reach (a flier brought down to Ashley's height): Circle's target screen lists its body parts and not
    the room's benched enemies; its HP
    set to 1, the attack confirmed (again on a miss, up to four times) kills it
    (the slot empties), and the kill counts, the kill flags (the bestiary's), the weapon kills, the streak score and
    the loot list are unchanged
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

ROOM, CELL = (9, 18), [3, 0, 9, 0]
FIELD, ACTION = 1, 2  # vs_battle_execMode
ENEMIES = {12: "Goblin", 28: "Bat", 38: "Minotaur", 10: "Ghost", 11: "Wraith"}  # bestiary entry: name


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory (screenshots kept there)")
    parser.add_argument("--entries", help="bestiary entries to try, comma-separated (default: the three above)")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "enemy_spawn")
    if not ready:
        return 77
    out, card = ready
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))
    entries = [int(e) for e in args.entries.split(",")] if args.entries else list(ENEMIES)
    check = Checks()
    game = field_game(out, card)
    try:
        def val(path):
            return game.value(path)

        def safe(path):
            try:
                return game.value(path)
            except Exception:  # an empty slot
                return None

        def pos(slot):
            r = f"vs_actors_actorRecords[{slot}]->instance.position"
            return val(r + ".vx"), val(r + ".vz")

        def ashley_hp():
            return val("vs_battle_actors[0]->stats->currentHP")

        def ashley_stats():
            return [val(f"vs_battle_actors[0]->stats->{k}") for k in ("strength", "intelligence", "agility")]

        def score():
            """What a kill would change: the kill counts and flags (the bestiary's unlocks), the weapon kills, the
            streak score, the loot list."""
            return ([val(f"vs_main_scoredata.enemyKills[{i}]") for i in range(6)],
                    [val(f"vs_main_scoredata.enemyKillFlags[{i}]") for i in range(8)],
                    [val(f"vs_main_artsStatus.kills.weaponCategories[{i}]") for i in range(10)],
                    val("vs_main_scoredata.streakScore"), val("_lootListHead"))

        def spawn(entry, distance, passive):
            ax, az = pos(0)
            f = val("vs_actors_actorRecords[0]->instance.facing")
            a = (0xC00 - f) * 2 * math.pi / 4096  # facing = 0xC00 - atan2(dz, dx)
            game.call("spawn_enemy", entry=entry, passive=passive,
                      position=[int(ax + distance * math.cos(a)), int(az + distance * math.sin(a))])
            for _ in range(40):
                game.run(2)
                st = game.call("spawn_enemy", action="status")
                if st["phase"] == 0:
                    return st["slot"] if st["message"].startswith("spawned") else None
            return None

        # ---- the scene
        game.press("circle", vsyncs=3, settle=90)  # the weapon drawn in the save room
        game.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=False, scripts=False, cell=CELL)
        for _ in range(60):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(60)
        st = game.state()
        check((st["zone"], st["room"]) == ROOM and val("vs_battle_actors[0]->weaponDrawn") & 1,
              f"the scene: zone {st['zone']} room {st['room']}, weapon drawn")
        table = {e["entry"]: e for e in game.call("spawn_enemy", action="table")["table"]}
        bad = [(e, t["why"]) for e, t in table.items() if not t["ok"]]
        check(len(table) == 78 and not bad, f"the table: {78 - len(bad)} of 78 entries resolve {bad[:3]}")
        if check.failures:
            return check.finish("enemy_spawn_smoke")
        game.mark()

        for entry in entries:
            t = table[entry]
            name = f"{t['name']} (entry {entry}, zone {t['zone']} record {t['record']})"

            # ---- aggressive
            game.rewind()
            before = ashley_hp()
            slot = spawn(entry, 330, passive=False)
            check(slot is not None, f"{name}: spawned in slot {slot}")
            if slot is None:
                continue
            s = f"vs_battle_actors[{slot}]->stats->"
            stats = dict(hp=val(s + "maxHP"), mp=val(s + "maxMP"), str=val(s + "strength"), int=val(s + "intelligence"),
                         agl=val(s + "agility"), limb_hp=[val(f"{s}limbs[{i}].hp") for i in range(6)],
                         subtype=val(f"vs_battle_actors[{slot}]->subType"))
            # the game varies HP, MP, STR, INT and AGL by -10..10 at a spawn (vs_actors_applyActorInitialStats)
            near = all(abs(stats[k] - t[k]) <= 10 for k in ("hp", "mp", "str", "int", "agl"))
            check(near and stats["limb_hp"] == t["limb_hp"] and stats["subtype"] == t["subtype"]
                  and val(s + "currentHP") == stats["hp"],
                  f"{name}: the record's stats {stats} (record: HP {t['hp']} MP {t['mp']} STR {t['str']} INT {t['int']} "
                  f"AGL {t['agl']})")
            check(val(f"vs_battle_actors[{slot}]->roomSpawnIndex") == 0x60 + slot,
                  f"{name}: marked a training spawn ({val(f'vs_battle_actors[{slot}]->roomSpawnIndex'):#x})")
            start = pos(slot)
            game.run(30)
            if args.out:
                game.screenshot(str(out / f"{entry:02d}-{t['name'].replace(' ', '_')}.png"))
            moved = attacked = its = False
            stats0 = ashley_stats()
            game.call("sfx", reset=True)
            for _ in range(360):
                game.run(10)
                moved = moved or math.dist(pos(slot), start) > 32
                # its own attack (opcode 0x18) under way: the room's benched enemies stay out of it
                its = its or (val("vs_battle_execMode") == ACTION and val(f"vs_battle_actors[{slot}]->commandOpcode") == 0x18)
                # its effect on Ashley: HP lost, or (the Wraith's spell, as at home) STR, INT and AGL lowered
                attacked = attacked or ashley_hp() < before or any(a < b for a, b in zip(ashley_stats(), stats0))
                if attacked and its and val("vs_battle_execMode") == FIELD:
                    break
            # (a long reach, the Minotaur's, attacks from where it stands: the move is reported, the attack required)
            check(attacked and its, f"{name}: aggressive: its attack {its}, Ashley HP {before} -> {ashley_hp()}, "
                                    f"STR/INT/AGL {stats0} -> {ashley_stats()}, moved {moved}")
            heard = [i for sl, i, a in game.call("sfx")["actors"] if sl == slot and a]
            check(len(heard) >= 1, f"{name}: its own sounds heard (ids {sorted(set(heard))})")

            # ---- passive
            game.rewind()
            before = ashley_hp()
            slot = spawn(entry, 250, passive=True)
            check(slot is not None and val(f"vs_battle_actors[{slot}]->roomSpawnIndex") == 0x70 + slot,
                  f"{name}: passive spawn in slot {slot}")
            if slot is None:
                continue
            modes = set()
            for _ in range(20):
                game.run(30)
                modes.add(val("vs_battle_execMode"))
            check(ashley_hp() >= before and ACTION not in modes and val(f"vs_battle_actors[{slot}]->commandState") == 0x40,
                  f"{name}: passive: no attack in 10 s (Ashley {before} -> {ashley_hp()}, modes {sorted(modes)})")

            # ---- passive, in reach: targeted and killed, nothing counted
            game.rewind()
            kept = score()
            slot = spawn(entry, 110, passive=True)
            if slot is None:
                check(False, f"{name}: the close spawn")
                continue
            ay = val("vs_actors_actorRecords[0]->instance.position.vy")
            if val(f"vs_actors_actorRecords[{slot}]->instance.position.vy") < ay - 256:  # a flier: brought down to reach
                game.store(f"vs_actors_actorRecords[{slot}]->instance.position.vy", ay - 128)
            game.run(20)
            def open_screen():
                for _ in range(6):
                    game.press("circle", vsyncs=3, settle=40)
                    if game.call("battle_targets")["open"]:
                        game.run(20)
                        return game.call("battle_targets")
                return None

            opened = open_screen()
            limbs = sorted({x["limb"] for x in opened["targets"] if x["actor"] == slot}) if opened else []
            others = sorted({x["actor"] for x in opened["targets"] if x["actor"] != slot}) if opened else []
            check(len(limbs) >= 1 and not others,
                  f"{name}: the target screen lists its body parts {limbs} and no benched enemy {others}")
            if args.out and opened:
                game.screenshot(str(out / f"{entry:02d}-target.png"))
            game.store(f"vs_battle_actors[{slot}]->stats->currentHP", 1)
            attacks = 0
            while opened and attacks < 4:  # an attack can miss: again, up to four
                attacks += 1
                game.press("circle", vsyncs=3, settle=10)  # the attack confirmed
                for _ in range(60):
                    game.run(10)
                    if val("vs_battle_execMode") == FIELD:
                        break
                game.run(30)
                if safe(f"vs_battle_actors[{slot}]->id") is None:
                    break
                opened = open_screen()
            gone = safe(f"vs_battle_actors[{slot}]->id") is None
            check(gone, f"{name}: killed (slot {slot} emptied) in {attacks} attack(s)")
            game.run(60)
            check(score() == kept, f"{name}: no kill, kill flag, weapon kill, score or loot counted ({score() == kept})")
    finally:
        game.close()
    return check.finish("enemy_spawn_smoke")


if __name__ == "__main__":
    sys.exit(main())
