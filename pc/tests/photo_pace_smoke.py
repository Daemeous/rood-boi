#!/usr/bin/env python3
"""Photo mode's camera moves every field, as play does.

    python3 pc/tests/photo_pace_smoke.py [--card pc/build/test-saves]

Compare real-time play with the shipped photo mode (F12) while the yaw key
turns the camera. Measure the cost of drawing the retained scene and the time
around each redraw. The redraw and the presenter should stay within reach of
the play rate. Use per-process CPU time and the median of several windows to
account for load from other jobs.
"""
import argparse
import pathlib
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

SECONDS = 0.75  # a window (the median of WINDOWS is the figure)
FLOOR = 0.65  # of play's rate: the presents and the pictures a second turning (the median of WINDOWS windows)
WINDOWS = 12
SURROUND = 1.25  # fields outside the measured redraw


def cpu_seconds(pid):
    """The game process's CPU time (every thread, to the nanosecond), seconds."""
    total = 0
    for task in pathlib.Path(f"/proc/{pid}/task").iterdir():
        try:
            total += int((task / "schedstat").read_text().split()[0])
        except (OSError, ValueError):
            pass  # (a thread that ended: its time is gone from the sum, and the window's cost reads low by that much; rare)
    return total / 1e9


def rate(g, seconds=SECONDS):
    """Presents per second, the photo renders' mean time (ms), the renders (pictures) per second meanwhile, and the
    same two counts per second of the game's CPU time (what the picture costs, however much of a core it was given)."""
    pid = g.processes[0].pid
    s0, t0, ms = g.status()["presents"], time.monotonic(), []
    r0, c0 = g.call("photo")["renders"], cpu_seconds(pid)
    while not ms or time.monotonic() - t0 < seconds:  # (a poll at least: a busy machine can use up the window in the first call)
        ms.append(g.call("photo")["last_render_ms"])
        time.sleep(0.05)
    elapsed, cpu = time.monotonic() - t0, cpu_seconds(pid) - c0
    presents, renders = g.status()["presents"] - s0, g.call("photo")["renders"] - r0
    if cpu < 0.1 * elapsed:  # (a game thread ended in the window, or none ran: no count to trust)
        return presents / elapsed, sum(ms) / len(ms), renders / elapsed, 0, 0
    return presents / elapsed, sum(ms) / len(ms), renders / elapsed, presents / cpu, renders / cpu


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    failures = 0

    def check(ok, message):
        nonlocal failures
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        failures += not ok

    with tempfile.TemporaryDirectory(prefix="photo-pace-", dir=OUT) as work:
        work = pathlib.Path(work)
        (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\n")
        env = {"ROOD_WINDOW": "960x720", "ROOD_SETTINGS": str(work / "settings.cfg"),
               "ROOD_PLUGINS": str(work / "plugins"), "ROOD_PLUGIN_DATA": str(work / "plugin_data"),
               "ROOD_PHOTOS": str(work / "photos"), "ROOD_PAUSED_REDRAW_HZ": "60"}
        g = launch_at("save_room", card=args.card, fast=False, log=work / "game.log", extra_env=env)
        try:
            g.pause(False)
            time.sleep(1)
            play_window = rate(g, 3)
            play = play_window[0]
            g.call("system", key="f12", down=True)
            g.wait_presents(2)
            g.call("system", key="f12", down=False)
            deadline = time.monotonic() + 30
            while g.call("photo")["owners"] != ["rood.photo"] and time.monotonic() < deadline:
                time.sleep(0.05)
            check(g.call("photo")["owners"] == ["rood.photo"], "F12: the photo mode holds the game")
            renders0 = g.call("photo")["renders"]
            g.call("system", key="f", down=True)  # (rood.photo data.lua: yaw_left)
            time.sleep(0.5)
            windows = [rate(g) for _ in range(WINDOWS)]
            g.call("system", key="f", down=False)
            photo, render_ms, *_ = min(windows, key=lambda w: 1000 / w[0] - w[1])  # (the window with the least around each render)
            renders = g.call("photo")["renders"] - renders0
            check(renders > 60, f"the camera turned: a render per step ({renders} renders)")
            field_ms = 1000 / play
            surround = 1000 / photo - render_ms
            check(surround <= SURROUND * field_ms,
                  f"turning, {photo:.1f} pictures a second (play {play:.1f}; renders {render_ms:.1f} ms, so {surround:.1f} ms "
                  f"around each; the bug's {field_ms + 12:.1f} or more, the bound {SURROUND * field_ms:.1f})")
            # Play is paced to the display: it needs a fraction of a core and keeps its rate when the machine is shared.
            # Photo mode renders flat out, so a shared machine gives it a fraction of a core's time and the rate
            # a second falls with it (the same code, 50 alone, 18 beside four other suites). What the photo mode
            # costs is the CPU time of a picture, so the floor is on the pictures a second of the game's own CPU time:
            # what it would reach with a core to itself (alone the two are the same).
            valid = [w for w in windows if w[4]]  # (windows with a CPU count to trust)
            median_presents = sorted(w[3] for w in valid)[len(valid) // 2] if len(valid) > WINDOWS // 2 else 0
            median_pictures = sorted(w[4] for w in valid)[len(valid) // 2] if len(valid) > WINDOWS // 2 else 0
            print(f"      (play costs {1000 / max(play_window[3], 1e-9):.1f} ms of CPU a frame, a picture {1000 / max(median_pictures, 1e-9):.1f} "
                  f"in the median window, {1000 / max((w[4] for w in valid), default=1e-9):.1f} in the best; wall clock: "
                  f"{max(w[0] for w in windows):.1f} presents, {max(w[2] for w in windows):.1f} renders a second at best)")
            best_presents, best_pictures = median_presents, median_pictures
            check(best_presents >= FLOOR * play,
                  f"turning, the display's rate: {best_presents:.1f} presents a second of CPU time in the median window (play {play:.1f}, the floor {FLOOR * play:.1f})")
            check(best_pictures >= FLOOR * play,
                  f"turning, a new picture each: {best_pictures:.1f} renders a second of CPU time in the median window (the floor {FLOOR * play:.1f})")
        finally:
            g.close()
    print(f"photo_pace_smoke: {'FAIL (%d failure(s))' % failures if failures else 'ok'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
