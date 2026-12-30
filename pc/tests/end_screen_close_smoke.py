#!/usr/bin/env python3
"""Every screen of MENUF (the boss clear's congratulations, the time attack's, the cube puzzle's, and the heal bonus the game's ending adds to
the score, which draws nothing) opens, closes by pad and gives the field back, naming only images that are placed.

    python3 pc/tests/end_screen_close_smoke.py [--card pc/build/test-saves]

A test game stops at the first image named that is not placed (boot_sdk.c pc_image_fail); a player's logs it. A screen gives its
pictures up in the call that ends it, and the heal bonus places none.
"""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from analog_common import Checks, field_game, prepare  # noqa: E402
from test_saves import default_save  # noqa: E402

SCREENS = {3: "the heal bonus", 0: "the congratulations", 1: "the time attack's start", 2: "the time attack's end",
           4: "the cube puzzle's start", 5: "the cube puzzle's end", 6: "the cube puzzle's quit"}
MENUF, CLOSED = 15, 0x3F  # vs_battle_menuState.currentMenu


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory")
    args = parser.parse_args()
    ready = prepare(args.card, args.out, "end_screen_close")
    if not ready:
        return 77
    out, card = ready
    check, game = Checks(), None
    try:
        for submenu, name in SCREENS.items():
            if game is None:
                game = field_game(out, card)
            try:
                opened = game.call("menuf", submenu=submenu, boss=0)["opened"]
                seen = 0
                for _ in range(300):
                    menu = game.value("vs_battle_menuState.currentMenu") & 0x3F
                    seen += menu == MENUF
                    if menu == CLOSED:
                        break
                    game.press("circle", vsyncs=3, settle=9)
                game.run(60)
                closed = game.value("vs_battle_menuState.currentMenu") & 0x3F == CLOSED and game.value("vs_battle_execMode") == 1
                check(opened and closed and seen > 0, f"{name}: opened ({opened}), closed ({closed}), up for {seen} looks")
            except Exception as error:  # noqa: BLE001 (the game is gone)
                check(False, f"{name}: {str(error)[:120]}")
                game.close()
            log = pathlib.Path(game.log).read_text(errors="replace")
            wrong = [line for line in log.splitlines() if line.startswith("image:")]
            check(not wrong, f"{name}: every image it named was placed ({wrong[:1]})")
            if wrong:
                game.close()
                game = None
    finally:
        if game:
            game.close()
    return check.finish("end_screen_close_smoke")


if __name__ == "__main__":
    sys.exit(main())
