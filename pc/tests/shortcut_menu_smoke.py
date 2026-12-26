#!/usr/bin/env python3
"""The shortcut menu's opening (setting shortcut_menu hold | tap; game/battle/battle_exec.zig field modes 1 and 6), driven
by RPC input in the classic and the modern UI.

    python3 pc/tests/shortcut_menu_smoke.py [--card pc/build/test-saves] [--out DIR]

From a copy of the card (skipped without one) in the save room, Ashley in the field, the moment marked; each case starts
from it.

- the setting: hold by default; RPC settings {apply} takes hold, tap, 0 and 1, and {get} answers with the name
- hold (the game's own): L2 held for 30 vsyncs, the field mode vsync by vsync: the menu opens once, stays open while L2
  is held and closes once after the release, about as long open as L2 was held; the same trace with the setting given
  as 0 (an older settings file) and in the modern UI. A tap opens it only for the tap
- tap: L2 tapped opens the menu, it stays open with L2 up (its overlay fully in) and L2 tapped again closes it; Cross
  with nothing on its slot (no spell learned) closes it; a chosen shortcut (a school with a spell: its list) leaves
  the menu, and once that list is cancelled the field is back with the menu closed. In both UIs
- weapon slots (qol_weapon_slots on): held, L2 + R2 shows the weapons as before and R2 alone does nothing; tapped open,
  R2 held shows the weapons, and released the shortcuts again with the menu still open
"""
import argparse
import sys

from analog_common import Checks, field_game, prepare

from test_saves import default_save  # noqa: E402
FIELD, SHORTCUTS = 1, 6  # vs_battle_execMode
HELD = 30  # vsyncs L2 is held for the hold trace
SPELLS = range(54, 141)  # vs_main_actions: the spells (type 1)
HEAL = 96
SCHOOL_BUTTONS = ["circle", "triangle", "square"]  # shortcuts 1..3 (Cross, 4, last: on an empty school it closes)
SPELL_ITEM = 20  # MENU0's first spell row


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory (screenshots kept there)")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "shortcut_menu")
    if not ready:
        return 77
    out, card = ready
    check = Checks()
    game = field_game(out, card)
    try:
        def mode():
            return game.value("vs_battle_execMode")

        def setting():
            return game.call("settings", get="shortcut_menu").get("line")

        def apply(value):
            game.call("settings", apply=f"shortcut_menu {value}")

        def start(modern):
            game.rewind()
            game.call("ui_menu", modern=modern)
            game.run(10)  # (the field may not read L2 for a frame or two after the rewind)

        def trace(vsyncs, total):
            """L2 held `vsyncs`, the field mode at each of `total` vsyncs from the press."""
            game.call("input", buttons=["l2"], vsyncs=vsyncs)
            modes = []
            for _ in range(total):
                game.run(1)
                modes.append(mode())
            return modes

        def runs(modes):
            """The modes as (mode, vsyncs) runs."""
            out = []
            for m in modes:
                if out and out[-1][0] == m:
                    out[-1][1] += 1
                else:
                    out.append([m, 1])
            return [tuple(r) for r in out]

        def tap_open():
            for _ in range(4):
                game.press("l2", vsyncs=3, settle=20)
                if mode() == SHORTCUTS:
                    return True
            return False

        def learn_only(action):
            for i in SPELLS:
                if game.value(f"vs_main_actions[{i}].unlocked"):
                    game.store(f"vs_main_actions[{i}].unlocked", 0)
            if action is not None:
                game.store(f"vs_main_actions[{action}].unlocked", 1)

        def menu_items():
            if not game.value("vs_battle_menuItems"):
                return {}
            rows = game.table("vs_battle_menuItems[0]", 40, "state", "selected")
            return {i: row["state"] for i, row in enumerate(rows) if row["state"]}

        check(mode() == FIELD, f"the field (mode {mode()})")
        game.mark()

        # ---- the setting
        check(setting() == "shortcut_menu hold", f"hold by default ({setting()!r})")
        for given, want in (("tap", "tap"), ("hold", "hold"), ("1", "tap"), ("0", "hold")):
            apply(given)
            check(setting() == f"shortcut_menu {want}", f"settings apply {given}: {setting()!r}")

        # ---- hold: the game's own
        start(False)
        classic = trace(HELD, HELD + 30)
        r = runs(classic)
        if r and r[0][0] == FIELD:  # (a vsync or two before the field reads the press)
            r = r[1:]
        check(len(r) == 2 and r[0][0] == SHORTCUTS and r[1][0] == FIELD and abs(r[0][1] - HELD) <= 2,
              f"hold: open once while L2 is held ({HELD} vsyncs), closed after the release: {r}")
        apply("0")
        start(False)
        legacy = trace(HELD, HELD + 30)
        check(legacy == classic, f"hold given as 0: the same trace ({runs(legacy)})")
        apply("hold")
        start(True)
        modern = trace(HELD, HELD + 30)
        check(modern == classic, f"hold, modern UI: the same trace ({runs(modern)})")
        start(False)
        tapped = runs(trace(3, 40))
        check(tapped[-1][0] == FIELD and sum(n for m, n in tapped if m == SHORTCUTS) <= 5,
              f"hold: a tap opens it only for the tap ({tapped})")
        if args.out:
            game.screenshot(str(out / "hold.png"))

        # ---- tap
        apply("tap")
        for modern in (False, True):
            ui = "modern" if modern else "classic"
            start(modern)
            opened = tap_open()
            game.run(120)
            stays = mode()
            step = game.value("vs_battle_shortcutHudAnimationStep")
            if args.out:
                game.screenshot(str(out / f"tap-{ui}.png"))
            game.press("l2", vsyncs=3, settle=20)
            check(opened and stays == SHORTCUTS and step == 0 and mode() == FIELD,
                  f"tap ({ui}): opens, stays with L2 up ({stays}, overlay step {step}), L2 again closes ({mode()})")

            start(modern)
            learn_only(None)
            opened = tap_open()
            game.press("cross", vsyncs=3, settle=20)
            check(opened and mode() == FIELD, f"tap ({ui}): Cross with nothing on its slot closes it ({mode()})")

            start(modern)
            learn_only(HEAL)
            opened = tap_open()
            listed = False
            for button in SCHOOL_BUTTONS:
                game.press(button, vsyncs=3, settle=20)
                for _ in range(25):
                    if SPELL_ITEM in menu_items():
                        break
                    game.run(4)
                if SPELL_ITEM in menu_items():
                    listed = True
                    break
            left = mode()
            if args.out:
                game.screenshot(str(out / f"tap-{ui}-school.png"))
            for _ in range(6):
                game.press("cross", vsyncs=3, settle=30)
                if mode() == FIELD and not menu_items():
                    break
            game.run(60)
            check(opened and listed and left != SHORTCUTS and mode() == FIELD,
                  f"tap ({ui}): a chosen shortcut leaves the menu (mode {left}); cancelled, the field with the menu "
                  f"closed ({mode()})")

        # ---- weapon slots
        game.call("weapon_slots", enabled=True)
        apply("hold")
        start(False)
        game.call("input", buttons=["l2", "r2"], vsyncs=40)
        game.run(30)
        both = game.call("weapon_slots")
        game.run(30)
        game.call("input", buttons=["r2"], vsyncs=30)
        game.run(20)
        r2 = game.call("weapon_slots")
        game.run(20)
        check(both["overlay"] == 1 and both["field_mode"] == SHORTCUTS and r2["overlay"] == 0
              and r2["field_mode"] == FIELD,
              f"hold: L2 + R2 shows the weapons ({both['overlay']}, mode {both['field_mode']}); R2 alone does not "
              f"({r2['overlay']}, mode {r2['field_mode']})")
        apply("tap")
        start(False)
        opened = tap_open()
        game.call("input", buttons=["r2"], vsyncs=40)
        game.run(30)
        held = game.call("weapon_slots")
        if args.out:
            game.screenshot(str(out / "tap-weapons.png"))
        game.run(40)
        released = game.call("weapon_slots")
        game.press("l2", vsyncs=3, settle=20)
        check(opened and held["overlay"] == 1 and held["field_mode"] == SHORTCUTS and released["overlay"] == 0
              and released["field_mode"] == SHORTCUTS and mode() == FIELD,
              f"tap: R2 held shows the weapons ({held['overlay']}), released the shortcuts with the menu open "
              f"({released['overlay']}, mode {released['field_mode']}); L2 closes it ({mode()})")
        game.call("weapon_slots", enabled=False)
        apply("hold")
    finally:
        game.close()
    return check.finish("shortcut_menu_smoke")


if __name__ == "__main__":
    sys.exit(main())
