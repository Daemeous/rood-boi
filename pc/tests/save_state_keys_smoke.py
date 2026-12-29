#!/usr/bin/env python3
"""The save state keys with the setting off (pc/src/savestate_slots.c pc_savestate_actions).

    python3 pc/tests/save_state_keys_smoke.py [--card pc/build/test-saves]

save_states is off by default, and the keys do nothing then. A press must still
say so. One game at the save room with save_states 0, then:
- F5 (save the slot) pressed and released twice: the notice that tells the
  player to enable save states in Options is said once per press (the game log's
  "[savestate]" lines), and nothing else is said;
- the slot's file (slot1.snap in the test's own ROOD_STATES_DIR) is not written: it is absent or unchanged;
- F9 (load the slot): the same notice, and no load (the game's vsync goes on
  from where it was).
"""
import argparse
import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402

NOTICE = "Enable save states in Options"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(os.environ.get("ROOD_OUT") or rood_rpc.OUT) / "save_state_keys"
    out.mkdir(parents=True, exist_ok=True)
    log = out / "game.log"
    settings = out / "settings.cfg"
    settings.write_text("save_states 0\n")
    slot = out / "states/slot1.snap"
    before = slot.stat().st_mtime_ns if slot.exists() else None
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def said():
        return [line.split("] ", 1)[1].strip() for line in log.read_text(errors="replace").splitlines()
                if line.startswith("[savestate] ")]

    game = checkpoints.launch_at("save_room", card=args.card, fast=True, log=log,
                                 extra_env={"ROOD_SETTINGS": str(settings), "ROOD_STATES_DIR": str(slot.parent)})
    try:
        game.call("settings", apply="save_states 0")
        for _ in range(2):
            game.call("system", key="f5", down=True)
            game.run(4)
            game.call("system", key="f5", down=False)
            game.run(4)
        game.run(10)
        lines = said()
        check(lines == [NOTICE, NOTICE], f"F5 twice with save states off: the notice once a press ({lines})")
        after = slot.stat().st_mtime_ns if slot.exists() else None
        check(after == before, f"no save state written ({slot.relative_to(ROOT)}: {before} -> {after})")
        vsync = game.status()["vsync"]
        game.call("system", key="f9", down=True)
        game.run(4)
        game.call("system", key="f9", down=False)
        game.run(4)
        lines = said()
        moved = game.status()["vsync"] - vsync
        check(lines == [NOTICE] * 3 and moved == 8, f"F9: the notice, and no load ({lines[2:]}; {moved} vsyncs on)")
    finally:
        game.close()
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: save_state_keys_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
