#!/usr/bin/env python3
"""An actor past slot 9 has no weapon model records (game/battle/weapon_records.zig), and nothing it does lands in another's.

    python3 pc/tests/weapon_records_smoke.py [--card pc/build/test-saves] [--out DIR]

vs_battle_wepModels holds two records for each of actors 0-9. A two-part enemy's second part takes its first part's slot + 4, and its
display flags are set with the first's (vs_actors_setActorDisplayFlags follows companionSlot). The original read the second part's
weapon records past the table: here those words are the actor records (vs_battle_wepModels[24 + k] is vs_actors_actorRecords[k]), so a
second part in slot 13 set its weapons' "shown" bit in records 2 and 3 (record 3's texture slot count one more, its release then one
slot too many), and one in slot 12 in Ashley's records 0 and 1.

In the save room's next room (records 0, 2 and 3 loaded), for a two-part enemy in slots 8 and 9 (its second part in 12 and 13): the
records 0-3 after the spawn equal, byte for byte, the same records at the same vsync with no spawn (from one mark). An armed enemy
asked for in slot 12 is refused, saying why.
"""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare, warp  # noqa: E402
from rood_rpc import RpcError  # noqa: E402
from test_saves import default_save  # noqa: E402

ROOM = (9, 18)
RECORDS = range(4)  # (the records a second part in 12 or 13 read as its weapons': 24-27)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "weapon_records")
    if not ready:
        return 0
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    try:
        check(warp(game, *ROOM), "the save room's next room")
        table = game.call("spawn_enemy", action="table")["table"]
        two = next((e for e in table if e.get("ok") and e.get("two_part")), None)
        check(two is not None, f"a two-part bestiary entry ({two and two['name']})")
        game.mark()
        start = game.status()["vsync"]

        def records():
            return {k: game.data(f"vs_actors_actorRecords[{k}][0]") if game.value(f"vs_actors_actorRecords[{k}]") else None for k in RECORDS}

        for first in (8, 9):
            game.rewind()
            game.call("spawn_enemy", entry=two["entry"], passive=True, slot=first)
            for _ in range(60):
                game.run(2)
                if game.call("spawn_enemy", action="status")["phase"] == 0:
                    break
            message = game.call("spawn_enemy", action="status")["message"]
            second = first + 4
            check(message.startswith("spawned") and game.value(f"vs_actors_actorRecords[{second}]"),
                  f"{two['name']} in slot {first}, its second part in {second} ({message})")
            game.run(30)  # (its flags set again as it settles)
            at = game.status()["vsync"]
            spawned = records()
            game.rewind()
            game.run(at - start)
            alone = records()
            for k in RECORDS:
                a, b = spawned[k], alone[k]
                differ = [i for i in range(min(len(a or b""), len(b or b""))) if a[i] != b[i]] if a and b else []
                check((a is None) == (b is None) and not differ,
                      f"second part in {second}: record {k} byte for byte as with no spawn at vsync {at} (bytes differing: {differ[:8]})")
        game.rewind()
        # (an armed one-part entry: its record names a blade or a shield; the table's first that the spawn refuses at 12)
        refused = None
        for e in table:
            if not e.get("ok") or e.get("two_part"):
                continue
            try:
                game.call("spawn_enemy", entry=e["entry"], passive=True, slot=12)
            except RpcError as error:
                refused = (e["name"], str(error))
                break
            for _ in range(60):
                game.run(2)
                if game.call("spawn_enemy", action="status")["phase"] == 0:
                    break
            game.rewind()
        check(refused is not None and "only slots 1 to 9" in refused[1],
              f"an armed enemy asked for in slot 12 is refused, saying why ({refused})")
    finally:
        game.close()
    return check.finish("weapon_records_smoke")


if __name__ == "__main__":
    sys.exit(main())
