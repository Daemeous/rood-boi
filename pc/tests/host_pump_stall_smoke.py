#!/usr/bin/env python3
"""A window system that holds its event pump (a compositor round trip, a Windows modal loop while the title bar is dragged) does not
delay the game (T1 W1, pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md): the pump runs on the window thread, the game on its
own, and the game reaches every field's deadline on time.

    python3 pc/tests/host_pump_stall_smoke.py [--seconds 6] [--stall 80:5]

Private Xvfb (the X11 pump), paced at 59.94 Hz (not --fast). ROOD_TEST_PUMP_STALL=ms:every sleeps the event pump ms every that many
pumps; the game runs `seconds` of fields from the title and RPC present_stats field_start_late_ms says how late the game reached its
paced fields. Fails when a field started more than 40 ms late (with the pump on the game's thread every stall did), or when the pump
did not stall during the run (the log's "[test] event pump stall" lines: the injection must be live for the result to mean anything).
A control run without the stall is printed alongside. Each run also reports the presents' cost (ROOD_PERF queue_present): on Xvfb
a Vulkan present is a CPU copy that grows with the window (rood_rpc.py keeps the window small there), and when fields are late with presents
slower than half a field, the failure names the display rather than the pump."""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game  # noqa: E402

LATE_LIMIT_MS = 40
PRESENT_SLOW_MS = 8  # half a field: a present this slow is named as the likely cause of late fields


def run(label, stall, seconds):
    log = OUT / f"host-pump-stall-{label}.log"
    env = {"ROOD_SETTINGS": str(OUT / f"host-pump-stall-{label}.cfg"), "ROOD_PERF": "1"}
    if stall:
        env["ROOD_TEST_PUMP_STALL"] = stall
    game = Game.launch(headless="xvfb", log=str(log), extra_env=env, fast=False)
    try:
        game.wait_title()
        game.run(30)
        before = len(re.findall(r"\[test\] event pump stall", pathlib.Path(log).read_text(errors="replace")))
        game.call("present_stats", reset=True)
        game.call("perf", reset=True)
        game.run(int(seconds * 59.94))
        stats = game.call("present_stats")
        present_ms = game.call("perf")["cpu_sections"]["queue_present"]
        after = len(re.findall(r"\[test\] event pump stall", pathlib.Path(log).read_text(errors="replace")))
    finally:
        game.close()
    late = stats["field_start_late_ms"]
    print(f"{label}: {late['paced']} paced fields, latest {late['max']:.2f} ms late, over 4/20/40 ms: "
          f"{late['over_4']}/{late['over_20']}/{late['over_40']}; pump stalls during the run: {after - before}; "
          f"present {present_ms:.2f} ms a frame")
    return late, after - before, present_ms


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--seconds", type=float, default=6)
    parser.add_argument("--stall", default="80:5", help="ms:every pumps")
    args = parser.parse_args()
    control = run("control", "", args.seconds)
    late, stalls, present_ms = run("stalled", args.stall, args.seconds)
    failures = []
    if stalls < 5:
        failures.append(f"the event pump stalled {stalls} times during the run (ROOD_TEST_PUMP_STALL not live?)")
    if late["paced"] < args.seconds * 59.94 * 0.9:
        failures.append(f"only {late['paced']} paced fields")
    if late["over_40"]:
        failures.append(f"{late['over_40']} fields started more than {LATE_LIMIT_MS} ms late (latest {late['max']:.1f} ms): " + (
            f"presents took {present_ms:.1f} ms a frame: the display sets the pace, not the pump (Xvfb copies each image on the CPU; "
            "is ROOD_WINDOW large?)" if max(present_ms, control[2]) > PRESENT_SLOW_MS else "the window's event pump delays the game"))
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    print("PASS: the game kept its field deadlines while the window's event pump stalled")
    return 0


if __name__ == "__main__":
    sys.exit(main())
