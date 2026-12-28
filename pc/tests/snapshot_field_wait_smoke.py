#!/usr/bin/env python3
"""Save states are taken where the field waits, nowhere else (C9, D4; pc/src/snapshot.c pc_snapshot_point).

    python3 pc/tests/snapshot_field_wait_smoke.py [--card pc/build/test-saves]

A state resumes at the phase loop with the heap, port arena and stack where the system places them. Where the game
does not wait for the field (the title's and a load's moments), no state is taken. One game at the save room, held
outside the field wait (vs_main_phaseFieldWait 0, as at those moments, which the routes no longer reach: RPC snapshot
kind counts them, and snapshot_route_census_smoke requires none), then:
- RPC snapshot kind says "stack";
- RPC snapshot save to a path is refused, saying why, and writes no file;
- F5 with save states on says "Can't save state here" and writes no slot;
- RPC snapshot mark (the in-process rewind) still marks there, and a rewind to it lands;
- RPC snapshot autosave waits: no answer while the game is held, then one vsync on (the field waits again) the
  auto-snapshot is written, the answer names it, and the log says nothing of a refusal.
"""
import argparse
import os
import pathlib
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402

NOTICE = "Can't save state here"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(os.environ.get("ROOD_OUT") or rood_rpc.OUT) / "snapshot_field_wait"
    out.mkdir(parents=True, exist_ok=True)
    log = out / "game.log"
    settings = out / "settings.cfg"
    settings.write_text("save_states 1\n")
    autosnap, refused = out / "auto.snap", out / "refused.snap"
    for path in (autosnap, refused):
        path.unlink(missing_ok=True)
    slot = ROOT / "pc/save/states/slot1.snap"
    before = slot.stat().st_mtime_ns if slot.exists() else None
    kept = slot.read_bytes() if slot.exists() else None  # (the player's own: put back if a failing build writes over it)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def said():
        return [line.split("] ", 1)[1].strip() for line in log.read_text(errors="replace").splitlines()
                if line.startswith("[savestate] ")]

    game = checkpoints.launch_at("save_room", card=args.card, fast=True, log=log,
                                 extra_env={"ROOD_SETTINGS": str(settings), "ROOD_AUTOSNAP": str(autosnap)})
    try:
        game.call("settings", apply="save_states 1")
        check(game.call("snapshot", action="kind")["kind"] != "stack", "at the save room the field waits")
        game.store("vs_main_phaseFieldWait", 0)
        check(game.call("snapshot", action="kind")["kind"] == "stack", "held outside the field wait: kind stack")
        vsync0 = game.status()["vsync"]

        try:
            game.call("snapshot", action="save", path=str(refused))
            check(False, "RPC save outside the field wait is refused (it saved)")
        except rood_rpc.RpcError as e:
            check("field wait" in str(e) and not refused.exists(), f"RPC save outside the field wait is refused ({e})")

        game.call("system", key="f5", down=True)
        game.call("system", key="f5", down=False)
        for _ in range(40):  # (a paused game's window takes the press and polls the request: no vsync passes)
            lines = said()
            if lines[-1:] == [NOTICE]:
                break
            time.sleep(0.05)
        check(game.status()["vsync"] == vsync0, "no vsync passed while the press was taken")
        after = slot.stat().st_mtime_ns if slot.exists() else None
        check(lines[-1:] == [NOTICE] and after == before, f"F5 there: the notice, no slot written ({lines})")

        game.call("snapshot", action="mark")
        game.store("vs_main_phaseFieldWait", 0)  # (marked at the same moment: the rewind lands there)
        vsync = game.status()["vsync"]
        game.run(3)
        game.rewind()
        check(game.status()["vsync"] == vsync, f"the in-process rewind marks and lands there (vsync {vsync})")
        game.store("vs_main_phaseFieldWait", 0)

        answer = {}
        other = rood_rpc.Game(game.path)

        def autosave():
            try:
                answer["reply"] = other.call("snapshot", action="autosave")
            except Exception as e:  # noqa: BLE001 (reported below)
                answer["error"] = e

        waiter = threading.Thread(target=autosave)
        waiter.start()
        waiter.join(1.5)
        check(waiter.is_alive() and not autosnap.exists(), "the autosave waits while the game is outside the field wait")
        game.run(1)
        waiter.join(30)
        reply = answer.get("reply") or {}
        check(reply.get("saved") == str(autosnap) and reply.get("vsync") == vsync + 1 and autosnap.exists(),
              f"one vsync on, the autosave is written ({answer})")
        other.close()
        refusals = log.read_text(errors="replace").count("[snapshot] not saved")
        check(refusals == 1, f"the RPC save's refusal is the log's only one: none for the waiting autosave ({refusals})")
    finally:
        game.close()
        if kept is not None and (not slot.exists() or slot.stat().st_mtime_ns != before):
            slot.write_bytes(kept)
        elif kept is None:
            slot.unlink(missing_ok=True)
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: snapshot_field_wait_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
