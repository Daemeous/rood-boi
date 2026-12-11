#!/usr/bin/env python3
"""A debug picture the game cannot write is skipped, never fatal (boot_runtime.c write_display).

    python3 pc/tests/out_unwritable_smoke.py

The game keeps the displayed frame as loading.ppm in ROOD_OUT at its 100th and 400th presented frames and at exit. With ROOD_OUT
missing, that write once called exit(1); the exit hook then tried the same write and exited again inside exit, and the game died of a
segmentation fault on its way out. The game is started with ROOD_OUT pointing at a folder that does not exist, runs past both
writes at the title, and quits: it must still be running before the quit, exit with status 0, say once that the picture is not kept,
and log no crash."""
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import Game, RpcError  # noqa: E402

failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)


def main():
    work = pathlib.Path(tempfile.mkdtemp(prefix="out-unwritable-"))
    missing = work / "missing"
    log = work / "game.log"
    game = Game.launch(log=log, extra_env={"ROOD_OUT": str(missing), "ROOD_SETTINGS": str(work / "settings.cfg"),
                                           "ROOD_LIGHTS": str(work / "lights")}, fast=True)
    try:
        game.run(600)  # (past the 100th and 400th presented frames)
        check(game.status()["presents"] > 400, "the game ran past its 400th presented frame")
    except RpcError as e:
        check(False, f"the game ran past its 400th presented frame ({e})")
    finally:
        try:
            game.call("quit", to="desktop")
        except Exception:
            pass
        code = None
        try:
            code = game.processes[0].wait(timeout=30)
        except subprocess.TimeoutExpired:
            game.processes[0].kill()
    text = log.read_text(errors="replace")
    check(code == 0, f"the game quits with status 0 (status {code})")
    check("[crash]" not in text, "no crash in the log")
    check(text.count("cannot write") == 1, f"the unwritable picture is reported once ({text.count('cannot write')} times)")
    if not failures:
        shutil.rmtree(work, ignore_errors=True)
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
