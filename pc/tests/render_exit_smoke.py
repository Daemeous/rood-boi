#!/usr/bin/env python3
"""Every way the game ends, with the renderer thread on (T1: render_thread.c, pc_rt_finish; 64 bits, Linux).

    python3 pc/tests/render_exit_smoke.py        (the thread's mode: ROOD_RENDER_THREAD, default 2)

A game with the thread running (async: frames posted without waiting) ends five ways, each within a few seconds and with no crash line:
- RPC quit (the path the window's close button and SDL_EVENT_QUIT, the options menu's quit and a plugin's quit all take: pc_quit):
  exit code 0, the thread drained and stopped before the device went ("renderer thread stopped" in the log);
- exit() from the game's own thread (the checkpoint exits and the error exits, no quit_exit): the exit handler ends the thread first (the same
  log line), run through --title-checkpoint here;
- SIGTERM, SIGINT and SIGHUP from outside: the process takes the default action (nothing is torn down: the kernel ends every thread together),
  after the "[exit] signal" note: killed by that signal, not hung;
- a fatal signal (SIGSEGV sent from outside): the crash handler prints its line and the process dies by the signal.
"""
import os
import pathlib
import resource
import signal
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import rood_rpc  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)
    return ok


def log_of(game):
    return pathlib.Path(game.log).read_text(errors="replace")


def launch():
    mode = os.environ.get("ROOD_RENDER_THREAD", "2")
    game = rood_rpc.Game.launch(fast=True, extra_env={"ROOD_RENDER_THREAD": mode})
    game.run(40)  # (frames in flight: the title's drawing)
    return game, game.processes[0]


def ended(proc, seconds=20):
    try:
        return proc.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        proc.kill()
        return None


def thread_line(text):
    return "[render] renderer thread started" in text


def main():
    mode = os.environ.get("ROOD_RENDER_THREAD", "2")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))  # (the children inherit: a crash test leaves no core file)
    # RPC quit (pc_quit: the window close, SDL_EVENT_QUIT, the options menu's quit)
    game, proc = launch()
    started = thread_line(log_of(game))
    check(started, f"the renderer thread runs (render_thread {mode})")
    try:
        game.call("quit")
    except Exception:
        pass
    code = ended(proc)
    text = log_of(game)
    check(code == 0, f"quit: exit code 0 (got {code})")
    check("[render] renderer thread stopped" in text, "quit: the thread was drained and stopped (pc_rt_finish)")
    check("[crash]" not in text, "quit: no crash line")
    # exit() on the game's thread with the thread running (the title checkpoint's exit(0): only the exit handler ends the thread)
    log = ROOT / "pc/build/render_exit.log"
    game = rood_rpc.Game.launch(fast=True, log=str(log), args=["--title-checkpoint"], extra_env={"ROOD_RENDER_THREAD": mode})
    try:
        for _ in range(40):  # (the game is paused at launch: stepped to the title menu, where it exits)
            game.run(60)
    except Exception:
        pass
    code = ended(game.processes[0], 20)
    check(code == 0, f"exit(): exit code 0 (got {code})")
    text = log.read_text(errors="replace")
    check("title checkpoint reached" in text, "exit(): the game ended through exit(0) at the title")
    check(thread_line(text), "exit(): the renderer thread was running")
    check("[render] renderer thread stopped" in text, "exit(): the exit handler ended the thread (pc_rt_finish)")
    check("[crash]" not in text, "exit(): no crash line")
    log.unlink(missing_ok=True)
    # signals from outside
    for sig in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        game, proc = launch()
        proc.send_signal(sig)
        code = ended(proc, 10)
        text = log_of(game)
        check(code == -sig, f"{sig.name}: the process died by the signal, not hung (got {code})")
        check("[exit] signal" in text and "[crash]" not in text, f"{sig.name}: noted, no crash line")
    game, proc = launch()
    proc.send_signal(signal.SIGSEGV)
    code = ended(proc, 10)
    text = log_of(game)
    check(code == -signal.SIGSEGV, f"SIGSEGV: the process died by the signal (got {code})")
    check("[crash] signal 11" in text, "SIGSEGV: the crash handler's line")
    print("FAIL" if failures else "PASS: render_exit_smoke")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
