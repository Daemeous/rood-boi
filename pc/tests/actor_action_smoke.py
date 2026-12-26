#!/usr/bin/env python3
"""The action driver's actor actions (dev RPC `action` {id, actor}; pc/src/action_driver.c, pc_action_actor_entry in 146C.c).

    python3 pc/tests/actor_action_smoke.py [--card CARD] [--out DIR]

The game starts an enemy's ability by the actor command that names the entry of the enemy's ability table carrying it (row and column in
the command's first argument), and the cast reads that entry again for the caster's own sequence of the ability (a file of the enemy's
own data). The driver used to start the action with the argument the last command left (a movement's angle and speed): the cast then read
an entry past the table and asked for a sequence file that does not exist, and the game stopped. Unused slots of the action table (no
hits, no actor carries one) were accepted too, and two of them (166, 183) have stub effect files whose script reads transform definitions
the file does not hold.

Checks, in the zone 13 room 9 battle (a Hellhound, which carries Fire Breath) and the charging-skip room (zone 9 room 18, whose enemy
carries only the base attack):
- Fire Breath (147) by the Hellhound: accepted, carried, plays to its end (the game back to free) with the Hellhound's own sequence;
- Bloody Sin (181, Guildenstern's) by the zone 9 enemy, which does not carry it: accepted, not carried, starts, and the game keeps
  running (the effect then waits for the cues of Guildenstern's own sequence, which this enemy does not have: it does not end);
- the base attack (1) by the same enemy: carried;
- unused slots 166 and 183, by the enemy and by Ashley's menus' path: refused, saying why; the game still runs.

And in the zone 56 room 22 battle, whose enemy 2 has no weapon model: a break art (188), which that enemy does not carry, is refused,
saying why. A break art's bone trail follows the weapon's bones, and with no weapon model the game's bone lookup has no matrix for them (the
original reads through the null pointer; the port stopped on it). The game starts a break art only for an armed actor, so the driver does
too.

Needs the pinned test saves (pc/build/test-saves); SKIP (77) without it."""
import argparse
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

FIRE_BREATH, BLOODY_SIN, BASE_ATTACK = 147, 181, 1
UNUSED = (166, 183)
HELLHOUND_ROOM = (13, 9)
BREAK_ART = 188
UNARMED_ROOM, UNARMED_ENEMY = (56, 22), 2


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    import skip_charging_smoke as smoke
    from effect_census import warp
    from checkpoints import launch_at
    from rood_rpc import OUT

    out = (pathlib.Path(args.out) if args.out else OUT / "actor_action").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    def carriers(g, action):
        """The battle's actors that carry `action` in their ability tables."""
        found = []
        for slot in range(1, 16):
            stats = f"vs_battle_actors[{slot}]->stats"
            if g.value(f"vs_battle_actors[{slot}]") and g.value(stats):
                if any(g.value(f"{stats}.armor[{k // 4}][{k % 4}].id") == action for k in range(24)):
                    found.append(slot)
        return found

    def cast(g, action, actor, carried, what, ends=True):
        """Starts `action` for `actor`; checks the reply, that it starts and (`ends`) that the battle is free again after it."""
        before = g.call("action")["started"]
        reply = g.call("action", id=action, actor=actor)
        check(reply.get("carried") == carried, f"{what} is {'carried' if carried else 'not carried'}: {reply.get('carried')}")
        if not check(reply["accepted"], f"{what} is accepted {reply.get('why', '')}"):
            return
        for _ in range(60):
            g.run(2)
            if g.call("action")["started"] > before:
                break
        check(g.call("action")["started"] > before, f"{what} starts")
        if not ends:
            return
        for _ in range(150):
            g.run(6)
            if g.value("vs_battle_execMode") == 1:
                break
        check(g.value("vs_battle_execMode") == 1, f"{what} plays to its end (the battle is free again)")

    def session(tag, zone, room, approach):
        where = out / tag
        where.mkdir()
        card = where / "card1.mcd"
        from rood_rpc import save_copy  # noqa: E402
        save_copy(args.card, card)
        env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_OUT": str(where), "ROOD_AUDIO": "none"}
        g = launch_at("save_room", card=card, fast=True, log=where / "boot.log", extra_env=env)
        warp(g, zone, room, enemies=True)
        g.run(approach)
        g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
        return g

    g = session("hellhound", *HELLHOUND_ROOM, 300)
    try:
        slots = carriers(g, FIRE_BREATH)
        if check(bool(slots), f"an enemy of zone {HELLHOUND_ROOM[0]} room {HELLHOUND_ROOM[1]} carries Fire Breath"):
            cast(g, FIRE_BREATH, slots[0], True, f"Fire Breath by enemy {slots[0]}")
    finally:
        g.close()

    g = session("charging", *smoke.ROOM, smoke.APPROACH)
    try:
        enemy = 3
        check(g.call("action", id=BASE_ATTACK, actor=enemy).get("carried"), f"enemy {enemy} carries the base attack")
        g.run(400)
        for action in UNUSED:
            for who, params in ((f"enemy {enemy}", {"actor": enemy}), ("Ashley's menus' path", {})):
                reply = g.call("action", id=action, **params)
                check(not reply["accepted"] and "unused slot" in reply.get("why", ""), f"unused slot {action} by {who} is refused: {reply.get('why')!r}")
        g.run(60)
        check(not carriers(g, BLOODY_SIN), f"enemy {enemy} does not carry Bloody Sin")
        cast(g, BLOODY_SIN, enemy, False, f"Bloody Sin by enemy {enemy}", ends=False)
        frame = g.call("status")["battle_frame"]
        g.run(600)
        check(g.call("status")["battle_frame"] > frame, "the game still runs")
    finally:
        g.close()

    g = session("unarmed", *UNARMED_ROOM, 300)
    try:
        enemy = UNARMED_ENEMY
        check(bool(g.value(f"vs_battle_actors[{enemy}]")) and not g.value(f"vs_battle_wepModels[{enemy * 2}]"),
              f"zone {UNARMED_ROOM[0]} room {UNARMED_ROOM[1]} enemy {enemy} has no weapon model")
        reply = g.call("action", id=BREAK_ART, actor=enemy)
        check(not reply["accepted"] and "weapon" in reply.get("why", ""), f"break art {BREAK_ART} by unarmed enemy {enemy} is refused: {reply.get('why')!r}")
        frame = g.call("status")["battle_frame"]
        g.run(600)
        check(g.call("status")["battle_frame"] > frame, "the game still runs")
    finally:
        g.close()

    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
