#!/usr/bin/env python3
"""cursor_autohide (pc/src/cursor_autohide.c): the mouse cursor hides while the
gamepad was the last device used.

    python3 pc/tests/cursor_autohide_smoke.py

Headless; devices are injected into SDL's queue (RPC system pad / mouse / key)
and the state read back from the system reply's "cursor":
  - default: cursor_autohide controller, shown, last device none;
  - a gamepad button hides it; mouse motion within cursor_motion_px does not
    bring it back, motion past it does; a click and a wheel step do; a key
    does; a stick push (the pad injection gives the full travel) hides it;
  - an SDL gamepad (its virtual joystick: the real pad's event path) hides it,
    and it stays hidden ("hidden" is what SDL shows, not only what is wanted);
  - the F1 overlay open (key F1): shown with the gamepad last, hidden again
    when it closes;
  - cursor_autohide off: never hidden, whatever the device;
  - it is a saved setting: off is written to the settings file and loads back."""
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402


def main():
    out = OUT / "cursor_autohide"
    out.mkdir(parents=True, exist_ok=True)
    settings = out / "settings.cfg"
    settings.unlink(missing_ok=True)
    card = OUT / "test-card1.mcd"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = Game.launch(fast=True, card=str(card), log=out / "game.log",
                       extra_env={"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_SETTINGS": str(settings)})
    try:
        game.wait_title()

        def cursor(**params):
            reply = game.call("system", **params)
            game.run(2)  # the window's tick applies what the events changed
            return game.call("system")["cursor"]

        def shown(c):
            return c["hidden"] is False

        c = game.call("system")["cursor"]
        check(c["autohide"] == "controller" and shown(c), f"default: controller, shown ({c})")
        c = cursor(pad="south", down=True)
        check(c["last_device"] == "pad" and c["hidden"], f"a gamepad button hides the cursor ({c})")
        cursor(pad="south", down=False)
        c = cursor(mouse=[100, 100], button=1, down=False)
        check(c["last_device"] == "mouse" and shown(c), f"the mouse shows it ({c})")
        cursor(pad="south", down=False)
        c = cursor(pad="south", down=True)
        cursor(pad="south", down=False)
        check(c["hidden"], "hidden again after a button")
        c = cursor(mouse=[102, 101], button=1, down=False)
        check(c["hidden"], f"a movement within cursor_motion_px leaves it hidden ({c})")
        c = cursor(mouse=[140, 100], button=1, down=False)
        check(shown(c), f"a larger movement shows it ({c})")
        cursor(pad="south", down=True)
        c = cursor(pad="south", down=False)
        check(c["hidden"], "hidden")
        c = cursor(mouse=[140, 100], button=0, wheel=1)
        check(shown(c), f"a wheel step shows it ({c})")
        cursor(pad="south", down=True)
        cursor(pad="south", down=False)
        c = cursor(key="x", down=True)
        cursor(key="x", down=False)
        check(shown(c) and c["last_device"] == "keyboard", f"a key shows it ({c})")
        # a gamepad through SDL (its virtual joystick: the events a real pad's driver sends, pumped on the window thread)
        c = cursor(mouse=[300, 300], button=1, down=False)
        check(shown(c) and c["last_device"] == "mouse", f"the mouse shows it before the SDL gamepad ({c})")
        cursor(virtual_pad="south", down=True)
        c = cursor(virtual_pad="south", down=False)
        check(c["last_device"] == "pad" and c["hidden"], f"an SDL gamepad's button hides the cursor ({c})")
        game.run(30)
        c = cursor()
        check(c["hidden"], f"and it stays hidden while the game runs ({c})")
        cursor(mouse=[340, 300], button=1, down=False)
        cursor(virtual_pad="leftx", down=True)
        c = cursor(virtual_pad="leftx", down=False)
        check(c["last_device"] == "pad" and c["hidden"], f"an SDL gamepad's stick hides it ({c})")
        # the overlay
        cursor(pad="south", down=True)
        c = cursor(pad="south", down=False)
        check(c["hidden"], "hidden before the overlay")
        cursor(key="f1", down=True)
        c = cursor(key="f1", down=False)
        check(shown(c), f"the F1 overlay open: shown ({c})")
        cursor(pad="south", down=True)
        c = cursor(pad="south", down=False)
        check(shown(c), f"the overlay open keeps it shown after a button ({c})")
        cursor(key="f1", down=True)
        c = cursor(key="f1", down=False)
        check(c["last_device"] == "keyboard" and shown(c), f"closed with the key (keyboard last) ({c})")
        cursor(pad="south", down=True)
        c = cursor(pad="south", down=False)
        check(c["hidden"], f"hidden again with the overlay closed ({c})")
        # off
        game.call("settings", apply="cursor_autohide 0")
        c = cursor(pad="south", down=True)
        cursor(pad="south", down=False)
        c = cursor()
        check(c["autohide"] == "off" and shown(c) and c["last_device"] == "pad", f"off: never hidden ({c})")
        game.call("settings", apply="cursor_autohide 1")
        c = cursor()
        check(c["hidden"], f"on again: hidden (the last device was the gamepad) ({c})")
        game.call("settings", action="save")
        text = settings.read_text()
        check("cursor_autohide 0" not in text, "the default is not written")
        game.call("settings", apply="cursor_autohide 0")
        game.call("settings", action="save")
        check("cursor_autohide 0" in settings.read_text(), "off saved")
        game.call("settings", apply="cursor_autohide 1")
        game.call("settings", action="load")
        c = cursor()
        check(c["autohide"] == "off", f"and loads back ({c})")
    finally:
        game.close()
    if failures:
        print(f"{len(failures)} failed")
        sys.exit(1)
    print("cursor_autohide_smoke: all passed")


if __name__ == "__main__":
    main()
