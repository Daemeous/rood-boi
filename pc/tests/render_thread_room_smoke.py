#!/usr/bin/env python3
"""Exercise room publication while async Vulkan presents are in flight."""
import argparse
import json
import os
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import Game, OUT, RpcError  # noqa: E402
from card_fixtures import fixture, save_name  # noqa: E402
from ui_data_smoke import menu7_driver  # noqa: E402


def require(condition, description):
    if not condition:
        raise RpcError(description)
    print(f"ok: {description}", flush=True)


def location(game):
    state = game.state()
    return state.get("zone"), state.get("room")


def in_field(game, room, limit=900):
    """Run until the player has the field in `room`: the room's transition over and BATTLE's
    field mode (vs_battle_execMode 1), where Triangle opens the menu. The room id changes
    when the room loads, before its fade-in: a menu press then is not taken."""
    for _ in range(0, limit, 10):
        if (location(game) == room and game.value("vs_battle_screenTransitionStep") == 0
                and game.value("vs_battle_execMode") == 1):
            return True
        game.run(10)
    return False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=pathlib.Path, required=True)
    parser.add_argument("--fatal-guards", action="store_true")
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    out = pathlib.Path(tempfile.mkdtemp(prefix="render-thread-room-", dir=OUT))
    card = out / "card1.mcd"
    fixture("one", args.card, card)
    saves = out / "saves"
    lights = out / "lights"
    lights.mkdir()
    log = out / "game.log"
    game = Game.launch(fast=True, log=log,
                       socket_path=f"/tmp/rood-rt-room-{os.getpid()}.sock",
                       extra_env={"ROOD_RENDERER": "vulkan", "ROOD_RENDER_THREAD": "2", "ROOD_GI": "0",
                                  "ROOD_SCALE": "1", "ROOD_WINDOW": "640x480", "ROOD_LIGHTS": str(lights),
                                  "ROOD_PRESENT_CANARY_CALLS": "1", "ROOD_RENDER_GUARD_FATAL": str(int(args.fatal_guards)),
                                  "ROOD_RENDER_JITTER": "7:200:350", "ROOD_CARD1": "", "ROOD_CARD2": "",
                                  "ROOD_SAVE_DIR": str(saves), "ROOD_SAVE_IMPORT1": str(card),
                                  "ROOD_SAVE_IMPORT2": ""})
    try:
        game.call("settings", apply="load_screen always")
        game.wait_title()
        game.call("ui_menu", modern=False)
        thread = game.call("render_thread")
        require(thread["mode"] == 2 and thread["active"] and not thread["direct"], f"async Vulkan renderer active ({thread})")
        game.run(1592)
        require(location(game)[0] == 20, f"title idle cutscene entered zone 20 ({location(game)})")
        game.press("start", vsyncs=4, settle=360)
        game.press("start", vsyncs=4, settle=90)
        for _ in range(2):  # Continue, the newest save (the list comes straight up)
            game.press("circle", vsyncs=3, settle=90)
        require(in_field(game, (9, 17)), f"Continue entered the save room, the field the player's ({location(game)})")
        menu = menu7_driver(game, "async room load", out)
        menu.open_data()
        menu.chooser(0)
        menu.file_rows(0)  # the NEW row (file 2)
        writes = menu.writes()
        menu.press("circle", settle=4)
        menu.wait(lambda: menu.writes() > writes, "native save written")
        saved = saves / "slot1" / f"{save_name(2)}.json"
        menu.wait(saved.exists, "native save committed after the temporary write")
        document = json.loads(saved.read_bytes())
        require(document["version"] == 1 and isinstance(document["state"], dict)
                and isinstance(document["storage"], dict), "the save menu wrote a new native JSON save")
        game.run(30)
        menu.press("circle", settle=10)
        menu.back_out()
        menu.close_menu()
        game.call("room_goto", zone=9, room=16)
        for _ in range(35):
            game.run(20)
            if location(game) == (9, 16) and game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        require(in_field(game, (9, 16)), f"door entered 9:16, the field the player's ({location(game)})")
        menu.open_data()
        menu.chooser(1)
        menu.file_rows(0)  # the load list starts with the newest save
        menu.press("circle", settle=4)
        require(in_field(game, (9, 17)), f"Load returned to the saved room, the field the player's ({location(game)})")
        require(not game.call("render_thread")["direct"], "no direct renderer hooks during the route")
    finally:
        game.close()
        guards = [line for line in log.read_text(errors="replace").splitlines()
                  if "[present-canary]" in line or "from the renderer thread (refused)" in line]
        require(not guards, f"no renderer guard hits in {log}: {guards}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
