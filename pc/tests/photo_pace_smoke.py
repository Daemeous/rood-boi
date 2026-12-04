#!/usr/bin/env python3
"""Photo mode's camera moves every field, as play does.

    python3 pc/tests/photo_pace_smoke.py [--card pc/build/test-card1.mcd]

In real time (paced, not --fast): the presents per second of play, then of the
shipped photo mode (rood.photo, F12) while its yaw key turns the camera. Each
camera step is a render (the game run from the held moment, rewound); its time
counts toward the field like a frame's own work, so the photo mode keeps the
play's rate. It did not: the pacing restarted after every render (a whole field
on top of it) and the paused loop waited its redraw period before starting one,
about 37 pictures a second against play's 60.

Each picture costs its render plus what surrounds it (the held moment's mark, the
rewind, the redraw: about 12 ms where the renders take 14, with the renderer thread
or without), so a render that fits in a field does not reach the play rate; what
the bug added was a whole field on top. The bound is on that surround: the period
of a picture less its render's measured time stays under a field and a quarter
(the fixed code about 11 to 13 ms, the bug 28 to 30). A loaded machine, or
render_thread 2 (a render's time is the renderer's own, the game waits for it),
slows the renders and moves the rate; the surround does not follow.

The camera also keeps the display's rate: turning, the presents per second and the
pictures per second (a render each) stay within reach of play's. They fell to about
25 a second against play's 60 when the texture provider's layers were filled by every
write (each camera step replays the held frame, and its replayed writes and the
rewind's whole-image resync were fed and rebuilt again each time) and returned to
about 45 to 55 when a replayed write that leaves the words as they are, and a restore
that puts back the image it has, write nothing. The bound is a floor on the best of
three windows, so another worker's load does not fail it (the regression's best was 30).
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
from checkpoints import launch_at  # noqa: E402

SECONDS = 3
FLOOR = 0.6  # of play's rate: the presents and the pictures a second turning (best of WINDOWS windows)
WINDOWS = 3
SURROUND = 1.25  # fields: the bug put a whole one (and the unmeasured work, 11 to 13 ms) on top of the render


def rate(g, seconds=SECONDS):
    """Presents per second, the photo renders' mean time (ms), and the renders (pictures) per second meanwhile."""
    s0, t0, ms = g.status()["presents"], time.monotonic(), []
    r0 = g.call("photo")["renders"]
    while time.monotonic() - t0 < seconds:
        ms.append(g.call("photo")["last_render_ms"])
        time.sleep(0.05)
    elapsed = time.monotonic() - t0
    return (g.status()["presents"] - s0) / elapsed, sum(ms) / len(ms), (g.call("photo")["renders"] - r0) / elapsed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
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
            play = rate(g)[0]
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
            photo, render_ms, _ = min(windows, key=lambda w: 1000 / w[0] - w[1])  # (the window with the least around each render)
            renders = g.call("photo")["renders"] - renders0
            check(renders > SECONDS * 20, f"the camera turned: a render per step ({renders} renders)")
            field_ms = 1000 / play
            surround = 1000 / photo - render_ms
            check(surround <= SURROUND * field_ms,
                  f"turning, {photo:.1f} pictures a second (play {play:.1f}; renders {render_ms:.1f} ms, so {surround:.1f} ms "
                  f"around each; the bug's {field_ms + 12:.1f} or more, the bound {SURROUND * field_ms:.1f})")
            best_presents = max(w[0] for w in windows)
            best_pictures = max(w[2] for w in windows)
            check(best_presents >= FLOOR * play,
                  f"turning, the display's rate: {best_presents:.1f} presents a second at best (play {play:.1f}, the floor {FLOOR * play:.1f})")
            check(best_pictures >= FLOOR * play,
                  f"turning, a new picture each: {best_pictures:.1f} renders a second at best (the floor {FLOOR * play:.1f})")
        finally:
            g.close()
    print(f"photo_pace_smoke: {'FAIL (%d failure(s))' % failures if failures else 'ok'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
