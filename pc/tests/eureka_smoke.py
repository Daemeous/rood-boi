#!/usr/bin/env python3
"""Eureka in a room without traps (issue 73): Ashley casts Eureka (action 93) in Dream of the Holy Land
(zone 53 room 1) and the game carries on.

    python3 pc/tests/eureka_smoke.py [--card pc/build/test-saves] [--out DIR]

Eureka's targets are the room's traps (BATTLE vs_battle_collectEnvironmentActionTargets reads the list
vs_field_activeRoomTriggers returns). That room has none to offer, so the list comes back null with a
count of 0; the game reads it 0 times. The port's cast of that null to a plain pointer panicked
("cast causes pointer to be null") as the action was committed.

Needs a card whose first save is in the save room (skipped otherwise). Warps there with the room's
enemies (its caster acts too, so the menu is opened when the field is idle), learns Eureka (the Magick
command on), then through the modern menus: Magick, Sorcerer, Eureka, Circle, Circle on the target.
Checks: the action ran (6 MP spent) and ended (back in the field, a 2000-vsync watchdog), no panic or
crash in the log."""
import argparse
import os
import pathlib
import shutil
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import charge_skip_soak as soak  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402

ROOM = (53, 1)  # Dream of the Holy Land
EUREKA, EUREKA_MP, SCHOOL = 93, 6, "sorcerer"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "eureka_smoke").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))),
           "ROOD_PREFABS": str(out / "prefabs"), "ROOD_LIGHTING": str(out / "lighting"), "ROOD_GI": "0"}
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    if not os.environ.get("ROOD_OUT"):
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-eureka-{os.getpid()}.sock"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    snap = out / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env, socket_path=socket)
    try:
        reply = g.call("room_goto", zone=ROOM[0], room=ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(120)
        st = g.state()
        if not check(reply["ok"] and (st["zone"], st["room"]) == ROOM, "warped to Dream of the Holy Land (53/1)"):
            return 1
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()

    r = soak.Soak("eureka", snap, card, env, out, socket, fast=True)
    g = r.g
    try:
        g.call("ui_menu", modern=True)
        flags = g.data("vs_main_settings.menuFlags", 1)[0]
        g.store_data("vs_main_settings.menuFlags", bytes([flags | 1]))
        g.store(f"vs_main_actions[{EUREKA}].unlocked", 1)
        r.refill()
        # The room's caster keeps BATTLE in its action state much of the time: open the menu between its casts.
        for _ in range(20):
            r.wait(lambda: r.mode_now()[0] == 1, 3000, "the field (between the enemy's casts)", step=1)
            g.press("triangle", vsyncs=3, settle=4)
            try:
                r.wait(lambda: r.ui().get("visible") and r.mode_now()[1] == 0, 120, "")
                break
            except TimeoutError:
                pass
        r.shell("magick")
        for _ in range(6):
            if r.ui()["magick"].get("sub") == SCHOOL:
                break
            g.press("r2", vsyncs=3, settle=4)
        spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == SCHOOL)
        row = next(i for i, s in enumerate(spells) if s["id"] == EUREKA)
        for _ in range(24):
            c = r.ui()["magick"]["cursor"]
            if c == row:
                break
            g.press("down" if c < row else "up", vsyncs=3, settle=4)
        mp = g.value(r.actor2(0) + ".currentMP")
        res = r.run_action("Eureka")
        if check(res is not None and not res.get("refused"), "Eureka cast and back in the field"):
            check(g.value(r.actor2(0) + ".currentMP") == mp - EUREKA_MP, f"Eureka spent its {EUREKA_MP} MP")
        g.run(120)
        check(r.mode_now()[0] in (1, 2, 3), f"the battle runs on (mode {r.mode_now()})")
    except (TimeoutError, RuntimeError) as e:
        check(False, str(e))
    finally:
        r.close()
    log = pathlib.Path(r.g.log).read_text(errors="replace")
    check("[zig] panic" not in log and "[UNIMPLEMENTED]" not in log and "[crash]" not in log,
          "no panic, crash or unimplemented code")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
