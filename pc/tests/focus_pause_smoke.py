#!/usr/bin/env python3
"""A window that loses the focus holds the game; the focus coming back runs it on from the same vsync.

    python3 pc/tests/focus_pause_smoke.py

Private Xvfb (X11 key events as window_smoke, but with the focus told through RPC focus, the compositor's stand-in):
  - focus lost: status focus_hold, and the game's vsync and battle frame stop while the window keeps presenting
    (the last frame again) and answering RPC; a key pressed and let go meanwhile reaches nothing: after the focus
    returns the title menu has not moved, and the next Up does move it;
  - focus gained: the game runs again from where it stopped;
  - settings pause_unfocused 0: no hold; ROOD_WINDOW_NOFOCUS (a test or benchmark window): never a hold, with the
    focus told lost all the same, and the keyboard still dead."""
import os, subprocess, sys, time, pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Deadline, Game  # noqa: E402

SEND_KEY = str(OUT / "send_key")
OUT.mkdir(parents=True, exist_ok=True)
subprocess.run(["gcc", str(ROOT / "pc/tests/send_key.c"), "-lX11", "-o", SEND_KEY], check=True)


def until(what, test, seconds=60):
    deadline = Deadline(seconds)
    while not deadline.passed():
        value = test()
        if value:
            return value
        time.sleep(0.02)
    raise AssertionError("timed out: " + what)


def tap(game, name, frames=6):
    """A key down for `frames` of the game's vsyncs (a press that is more than a flicker), then up."""
    env = dict(os.environ, DISPLAY=game.display)
    subprocess.run([SEND_KEY, name, "down"], env=env, check=True)
    start = game.status()["vsync"]
    until("vsyncs under the key", lambda: game.status()["vsync"] >= start + frames, 10)
    subprocess.run([SEND_KEY, name, "up"], env=env, check=True)


def blind_tap(game, name):
    """A key down and up with the game not running (nothing to wait on)."""
    env = dict(os.environ, DISPLAY=game.display)
    subprocess.run([SEND_KEY, name, "down"], env=env, check=True)
    time.sleep(0.15)
    subprocess.run([SEND_KEY, name, "up"], env=env, check=True)
    time.sleep(0.15)


def launch(name, env):
    log = OUT / f"focus-pause-{name}.log"
    game = Game.launch(headless="xvfb", log=str(log), extra_env=dict(env, ROOD_CONTROLLER="none"))
    until("the title", lambda: "TITLE MENU READY" in log.read_text(errors="replace"), 120)
    game.logfile = log
    return game


def item3(game):
    return "[title] selected menu item 3" in game.logfile.read_text(errors="replace")


def running(game, frames=20):
    start = game.status()["vsync"]
    until("the game running", lambda: game.status()["vsync"] >= start + frames, 20)


def case_pause():
    game = launch("pause", {})
    try:
        running(game)
        assert not game.status()["focus_hold"]
        game.call("focus", focused=False)
        until("the hold", lambda: game.status()["focus_hold"], 10)
        time.sleep(0.2)
        held = game.status()
        time.sleep(0.6)
        later = game.status()
        assert later["vsync"] == held["vsync"] and later["battle_frame"] == held["battle_frame"], (held, later)
        assert later["window_presents"] > held["window_presents"], "the window stopped presenting its last frame"
        blind_tap(game, "Up")
        game.call("focus", focused=True)
        until("the release", lambda: not game.status()["focus_hold"], 10)
        resumed = game.status()["vsync"]
        assert resumed - later["vsync"] <= 2, (later, resumed)
        running(game, 40)
        assert not item3(game), "a key pressed while the window had no focus moved the title menu"
        tap(game, "Up")
        until("Up to reach the menu", lambda: item3(game), 10)
        # the setting: off, the game runs on without the focus
        game.call("settings", apply="pause_unfocused 0")
        game.call("focus", focused=False)
        time.sleep(0.3)
        assert not game.status()["focus_hold"]
        running(game, 30)
        game.call("settings", apply="pause_unfocused 1")
        until("the hold again", lambda: game.status()["focus_hold"], 10)
        game.call("focus", focused=None)  # the platform's word again (a bare Xvfb: none, the window counts as focused)
        until("the release", lambda: not game.status()["focus_hold"], 10)
        running(game, 20)
    finally:
        game.close()


def case_nofocus():
    game = launch("nofocus", {"ROOD_WINDOW_NOFOCUS": "1"})
    try:
        running(game)
        game.call("focus", focused=False)
        time.sleep(0.3)
        assert not game.status()["focus_hold"], "a test window held the game"
        running(game, 40)
        blind_tap(game, "Up")
        running(game, 20)
        assert not item3(game), "the keyboard reached a window that was told it has no focus"
        game.call("input", buttons=["up"], vsyncs=6)  # developer input still drives it
        until("RPC Up to reach the menu", lambda: item3(game), 10)
    finally:
        game.close()


case_pause()
case_nofocus()
print("PASS: an unfocused window holds the game (vsync and battle frame stand, the window presents, no key reaches it, "
      "it runs on from the same vsync); pause_unfocused 0 and test windows never hold")
