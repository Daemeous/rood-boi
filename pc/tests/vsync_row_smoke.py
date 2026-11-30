#!/usr/bin/env python3
"""Vertical sync and Frame pacing (Options > Display): under display pacing (present_pacing 1, the default) vsync is held on, whatever
the setting says: the row's choice is kept (and saved) but pc_vsync_get and the Vulkan presenter's present mode stay on (FIFO).
With classic pacing (present_pacing 0) vsync off really is off (mailbox or immediate) and on is FIFO again. Read back through
RPC system (display: vsync, vsync_effective, vsync_held, present_pacing, present_mode). The row model (greyed with its reason,
Frame pacing freeing it) is checked in ui_settings_probe (ctest).

    python3 pc/tests/vsync_row_smoke.py
"""
import os
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from rood_rpc import OUT, Game  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)
    return ok


def main():
    cfg = OUT / "vsync-row.cfg"
    cfg.unlink(missing_ok=True)
    game = Game.launch(socket_path=f"/tmp/rood-vsync-{os.getpid()}.sock", log=str(OUT / "vsync-row.log"),
                       extra_env={"ROOD_SETTINGS": str(cfg)})
    try:
        game.wait_title()

        def display():
            game.run(8)  # the presenter follows at its next present
            return game.call("system")["display"]

        def mode_is(d, names, what):
            if d["present_mode"] == "none":
                print(f"note: {what}: no swapchain here (headless), present mode not read")
                return True
            return check(d["present_mode"] in names, f"{what}: present mode {d['present_mode']} (one of {names})")

        d = display()
        check(d["present_pacing"] == 1 and d["vsync_held"] and d["vsync_effective"], f"display pacing holds vsync on ({d})")
        mode_is(d, ("fifo",), "display pacing")
        game.call("system", vsync=False)
        d = display()
        check(not d["vsync"] and d["vsync_held"] and d["vsync_effective"],
              f"vsync off under display pacing: the choice kept, still held on ({d})")
        mode_is(d, ("fifo",), "display pacing, vsync 0")
        check(game.call("settings", get="vsync").get("line") == "vsync 0", "the settings line keeps the choice (vsync 0) while it is held")
        game.call("system", vsync=True)
        check(game.call("settings", get="vsync").get("line") == "vsync 1", "and vsync 1 when chosen")
        game.call("system", vsync=False)

        game.call("settings", apply="present_pacing 0")
        d = display()
        check(d["present_pacing"] == 0 and not d["vsync_held"] and not d["vsync_effective"],
              f"classic pacing: vsync really off ({d})")
        mode_is(d, ("mailbox", "immediate"), "classic pacing, vsync 0")
        game.call("system", vsync=True)
        d = display()
        check(d["vsync_effective"] and not d["vsync_held"], f"classic pacing, vsync on ({d})")
        mode_is(d, ("fifo",), "classic pacing, vsync 1")
        game.call("system", vsync=False)
        game.call("settings", apply="present_pacing 1")
        d = display()
        check(d["vsync_held"] and d["vsync_effective"] and not d["vsync"], f"back to display pacing: held on again ({d})")
        mode_is(d, ("fifo",), "display pacing again")
    finally:
        game.close()
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: vsync_row_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
