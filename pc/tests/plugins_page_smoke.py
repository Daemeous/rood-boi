#!/usr/bin/env python3
"""Options > Plugins (the game's own Option screen, classic look; rood.options' page made from rood.plugins.list): the optional plugins
listed with one switch each, the core ones (rood.classic, rood.options, ... : manifest `optional` unsaid or false) not, and a switch
taking effect at once, saved as plugin_enabled in settings.cfg.

    python3 pc/tests/plugins_page_smoke.py [--card CARD] [--out DIR]

From a copy of the card (skipped without one), the save room, the classic menus, ROOD_SETTINGS on a fresh file:
  - the Option list has the Plugins page; its rows are the optional plugins (rood.storage, Storage extras; Crafting; Targeting) and none of the core ones
  - rood.storage off: MENU3's misc action menu ends at Sort (Down from it wraps to Use)
  - Circle on its row: On, the plugin loaded without a restart, settings.cfg says plugin_enabled rood.storage 1; the Items action menu
    now has Send to storage after Sort (Down from Sort lands on it)
  - Circle again: Off, unloaded, plugin_enabled rood.storage 0, the action menu is the original's again
  --out keeps a picture of the page (on and off)."""
import argparse
import json
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from card_fixtures import default_save  # noqa: E402
from menu_nav import top_command  # noqa: E402
import ui_items_smoke as items  # noqa: E402

OPTION_COMMAND = 7
VANILLA_ROWS = 9
ROW = "plugin:rood.options/on_rood_storage"
CRAFTING_ROW = "plugin:rood.options/on_rood_crafting"
TARGETING_ROW = "plugin:rood.options/on_rood_targeting"


class Timeout(Exception):
    pass


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "plugins_page").resolve()
    out.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="plugins-", dir=out))
    card = work / "card1.mcd"
    shutil.copyfile(args.card, card)
    settings = work / "settings.cfg"
    (work / "lights").mkdir()
    env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(settings), "ROOD_LIGHTS": str(work / "lights"), "ROOD_GI": "0",
           "ROOD_PLUGINS": str(work / "plugins"), "ROOD_PLUGIN_DATA": str(work / "plugin-data"), "ROOD_OUT": str(out)}
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    a = items.Session("plugins", out, card, env, bool(args.out))
    game = a.g
    try:
        game.call("ui_menu", modern=False)
        game.call("lua", action="enable", plugin="rood.storage", enabled=False)  # (the session enables it for its suites)
        a.prepare()

        def opt():
            return game.call("options")["classic"]

        def wait(screen, limit=900):
            for _ in range(limit):
                o = opt()
                if o["screen"] == screen and o["ready"]:
                    return o
                game.run(1)
            raise Timeout(f"options screen {screen}: {json.dumps(opt())[:300]}")

        def press(button):
            game.press(button, vsyncs=2, settle=2)

        def state():
            return game.lua_plugins()["rood.storage"]["state"]

        def sort_then_down():
            """Down from Sort in MENU3's misc action menu: Use (0) when Sort is last, the plugin's row (4) when there is one."""
            a.o_open()
            a.o_actions(items.MISC_C, 0, items.discard_action(items.MISC_C) + 2)
            a.press("down")
            got = a.o_action_index()
            a.press("cross")
            a.press("cross")
            a.press("triangle", settle=30)  # (the menu closes)
            a.g.run(30)
            return got

        def to_page():
            game.press("triangle", vsyncs=3, settle=30)
            top_command(game, OPTION_COMMAND)
            press("circle")
            o = wait("list")
            index = VANILLA_ROWS + o["entries"].index("rood.options/plugins")
            for _ in range(40):
                if wait("list")["list_focus"] == index:
                    break
                press("down")
            press("circle")
            o = wait("page")
            for _ in range(len(o["rows"])):  # (the page opens on its first row: Crafting, then Storage extras)
                if o["focus_id"] == ROW:
                    break
                press("down")
                o = wait("page")
            return o

        def leave_options():
            press("cross")
            wait("list")
            press("triangle")
            for _ in range(300):
                if opt()["screen"] == "none":
                    break
                game.run(1)
            game.run(30)

        check(state() == "off" and sort_then_down() in (None, 0),
              "rood.storage off: the misc action menu ends at Sort (Down from it wraps to Use)")
        o = to_page()
        ids = [r["id"] for r in o["rows"]]
        check(ROW in ids and o["focus_id"] == ROW, f"Options > Plugins lists Storage extras ({ids})")
        check(not any("rood_options" in i or "rood_classic" in i or "rood_hud" in i for i in ids),
              "the core plugins (rood.classic, rood.options, rood.hud) are not on the page")
        check(next(r for r in o["rows"] if r["id"] == ROW)["value"].lower() == "off", "its switch reads Off")
        crafting = [r for r in o["rows"] if r["id"] == CRAFTING_ROW]
        check(len(crafting) == 1 and crafting[0]["value"].lower() == "off",
              f"crafting_listed: Options > Plugins lists Crafting, off ({crafting})")
        targeting = [r for r in o["rows"] if r["id"] == TARGETING_ROW]
        check(len(targeting) == 1 and targeting[0]["value"].lower() == "off",
              f"targeting_listed: Options > Plugins lists Targeting, off ({targeting})")
        if args.out:
            game.run(20)
            game.present_screenshot(out / "plugins-page-off.png")
        press("circle")
        o = wait("page")
        check(next(r for r in o["rows"] if r["id"] == ROW)["value"].lower() == "on", "Circle: On")
        for _ in range(120):
            if state() == "loaded":
                break
            game.run(2)
        check(state() == "loaded", f"rood.storage loaded without a restart ({state()})")
        for _ in range(120):
            if settings.exists() and "plugin_enabled rood.storage 1" in settings.read_text().splitlines():
                break
            game.run(2)
        check("plugin_enabled rood.storage 1" in (settings.read_text() if settings.exists() else "").splitlines(),
              "settings.cfg: plugin_enabled rood.storage 1")
        if args.out:
            game.run(20)
            game.present_screenshot(out / "plugins-page-on.png")
        leave_options()
        check(sort_then_down() == 4, "the Items action menu has Send to storage after Sort")
        to_page()
        press("circle")
        o = wait("page")
        check(next(r for r in o["rows"] if r["id"] == ROW)["value"].lower() == "off", "Circle again: Off")
        for _ in range(120):
            if state() == "off":
                break
            game.run(2)
        check(state() == "off", f"rood.storage unloaded ({state()})")
        check("plugin_enabled rood.storage 0" in settings.read_text().splitlines(), "settings.cfg: plugin_enabled rood.storage 0")
        leave_options()
        check(sort_then_down() in (None, 0), "the action menu is the original's again")
    except (Timeout, TimeoutError) as e:
        check(False, f"timed out: {e}")
    finally:
        game.close()
    if not args.out:
        shutil.rmtree(work, ignore_errors=True)
    print("PASS" if not failures else f"FAIL: {len(failures)} check(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
