#!/usr/bin/env python3
"""Cast the two Break Arts with zero-height particle emitters in a seeded battle."""
import argparse
from pathlib import Path

from charge_skip_soak import OUT, Soak, launch_at, smoke


def cast(runner, action, category):
    g = runner.g
    first = smoke.FIRST_ART + (category - 1) * 4
    row = action - first
    g.store("vs_battle_characterState->equippedWeaponCategory", category)
    g.store(runner.actor2(0) + ".weapon.blade.category", category % 10)
    g.store(f"vs_main_artsStatus.artsLearned[{category % 10}]", 4)
    for learned in range(first, first + 4):
        g.store(f"vs_main_actions[{learned}].unlocked", 1)
    runner.refill()

    runner.shell("abilities")
    for _ in range(4):
        if runner.ab()["sub"] == "arts":
            break
        g.press("r2", vsyncs=3, settle=4)
    if runner.ab()["category"] != category:
        if runner.ab()["mode"] == "arts":
            g.press("left", vsyncs=3, settle=4)
        for _ in range(10):
            if runner.ab()["category"] == category:
                break
            g.press("up", vsyncs=3, settle=4)
    if runner.ab()["mode"] != "arts":
        g.press("circle", vsyncs=3, settle=4)
        runner.wait(lambda: runner.ab()["mode"] == "arts", 20, "the arts")
    for _ in range(8):
        cursor = runner.ab()["art"]
        if cursor == row:
            break
        g.press("down" if cursor < row else "up", vsyncs=3, settle=4)
    assert (runner.ab()["category"], runner.ab()["art"]) == (category, row)

    def selected():
        return runner.ab()["categories"][category - 1]["arts"][row]

    assert selected()["id"] == action
    runner.wait(lambda: selected()["usable"], 240, f"art {action} usable", step=4)
    outcome = runner.run_action(f"Break Art {action}")
    assert outcome and not outcome.get("refused"), (action, outcome)
    assert outcome["stats"]["action"] == action, (action, outcome["stats"])
    clean = outcome["clean"]
    assert clean["camera"] == 0 and not clean["effects"] and not clean["background"], (action, clean)
    print(f"Break Art {action} completed in {outcome['vsyncs']} vsyncs")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path, required=True)
    args = parser.parse_args()

    out = OUT / "break_art_particles"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    from rood_rpc import save_copy  # noqa: E402
    save_copy(args.card, card)
    log = out / "game.log"
    g = launch_at("save_room", card=str(card), fast=True, log=log,
                  extra_env={"ROOD_GI": "0", "ROOD_INTERPOLATE": "0", "ROOD_WINDOW": "960x720"})
    runner = object.__new__(Soak)
    runner.g = g
    runner.mode = "break_art_particles"
    try:
        g.call("room_goto", hold=True, zone=smoke.ROOM[0], room=smoke.ROOM[1], enemies=True, scripts=False)
        runner.wait(lambda: g.call("room_goto", action="status")["phase"] in (0, 4),
                    1600, "warp", step=20)
        g.run(smoke.APPROACH)
        g.call("ui_menu", modern=True)
        g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
        g.store("vs_main_settings.information", 1)
        g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
        if not g.value("vs_battle_characterState->weaponDrawn") & 1:
            g.press("circle", vsyncs=3, settle=60)
        g.mark()
        for action, category in ((202, 5), (210, 7)):
            g.rewind()
            cast(runner, action, category)
    finally:
        g.close()

    game_log = log.read_text()
    for plugin in ("PLG149.BIN", "PLG157.BIN"):
        assert f"[overlay] open EFFECT/{plugin}" in game_log, f"{plugin} did not load"
    assert "[UNIMPLEMENTED]" not in game_log


if __name__ == "__main__":
    main()
