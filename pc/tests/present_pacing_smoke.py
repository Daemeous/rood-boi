#!/usr/bin/env python3
"""Display pacing's phases (T1 R5): with a simulated display refresh (ROOD_PRESENT_SIM_HZ=hz[:variation]: a fake vblank clock, no
waiting; the variation, a fraction, makes each interval longer or shorter at random as a variable refresh rate display does),
present_pacing display must give every image of a game field the phase its vblank puts it at: strictly later than the image
before, evenly spaced on the game's clock (the spacing is the refresh interval), and a number of images per field that follows
the refresh over the field rate (90 Hz: 1, 2, 1, 2; 144 Hz: 2, 3, 2, 3, 2). The numbers are read back from RPC present_stats
(order_violations, image_spacing_ms, images_per_field, recent), the same ones a run on a real display reports.

Settings nobody made show one image for every refresh (present_rate's default, Match display). A cap (present_rate 1..8) spreads its
images: on 240 Hz, 120 is every second refresh and 60 every fourth; on 144 Hz, which neither goes into, 120 is one refresh apart four times
and then two, 60 two or three. The real display's pacing is present_pace_probe's (ctest), which plays displays the machine has not got.

    python3 pc/tests/present_pacing_smoke.py
"""
import os
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
from rood_rpc import OUT, Game  # noqa: E402

FIELD_HZ = 59.94
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message)
    if not ok:
        failures.append(message)
    return ok


def capped(label, hz, rate, steps):
    """present_rate `rate` on `hz`: each image one of `steps` refreshes after the one before, at the cap's rate."""
    st = play(label, str(hz), rate)
    recent = st["recent"]
    apart = [((b[0] - a[0]) + (b[1] - a[1])) / FIELD_HZ * hz for a, b in zip(recent, recent[1:])]
    near = [round(step) for step in apart]
    check(all(abs(step - whole) < 0.02 for step, whole in zip(apart, near)) and set(near) == set(steps),
          f"{label}: images {sorted(set(near))} refreshes apart, wanted {sorted(steps)} ({near[:12]}...)")
    images = st["images_per_field"]["mean"] * FIELD_HZ
    check(abs(images - rate * 60) < 1.5, f"{label}: {images:.1f} images a second")
    if len(steps) == 1:
        spacing = st["image_spacing_ms"]  # (the refresh and the field drift apart: once in seconds a step is one refresh longer or shorter)
        check(spacing["stddev"] < 0.5, f"{label}: even spacing (deviation {spacing['stddev']:.3f} ms)")


def play(label, sim, rate):
    """present_stats of the title on the simulated display; rate None: a settings file nobody wrote."""
    settings = OUT / f"present-pacing-{label}.cfg"
    settings.unlink(missing_ok=True)
    game = Game.launch(socket_path=f"/tmp/rood-pace-{os.getpid()}-{label}.sock", log=str(OUT / f"present-pacing-{label}.log"),
                       extra_env={"ROOD_PRESENT_SIM_HZ": sim, "ROOD_SETTINGS": str(settings)}, fast=True)
    try:
        game.wait_title()
        if rate is not None:
            game.call("graphics", present_rate=rate)
        game.run(30)
        game.call("present_stats", reset=True)
        game.run(360)
        return game.call("present_stats")
    finally:
        game.close()


def run_case(label, sim, hz, variation, rate=0):
    st = play(label, sim, rate)
    interval = 1000.0 / hz
    spacing, per_field = st["image_spacing_ms"], st["images_per_field"]
    check(st["sim_hz"] == hz and st["pacing"] == 1, f"{label}: the simulated display at {hz} Hz drives display pacing")
    check(st["order_violations"] == 0, f"{label}: every image later than the one before ({st['order_violations']} violations)")
    check(abs(per_field["mean"] - hz / FIELD_HZ) < 0.05,
          f"{label}: {per_field['mean']:.3f} images a field (the refresh over the field rate: {hz / FIELD_HZ:.3f}); counts {per_field['counts']}")
    low, high = int(hz // FIELD_HZ), int(hz // FIELD_HZ) + 1
    used = [k + 1 for k, c in enumerate(per_field["counts"]) if c]
    check(set(used) <= {low, high} and (low == high or len(used) == 2 or hz == low * FIELD_HZ),
          f"{label}: fields hold {used} images (a whole number below and above the ratio)")
    tolerance = interval * (variation + 0.02)
    check(abs(spacing["mean"] - interval) < max(0.05, interval * 0.02),
          f"{label}: images {spacing['mean']:.3f} ms apart on the game's clock (the refresh interval {interval:.3f})")
    check(spacing["min"] > interval - tolerance and spacing["max"] < interval + tolerance,
          f"{label}: spacing within {tolerance:.3f} ms of the interval (min {spacing['min']:.3f}, max {spacing['max']:.3f})")
    check(variation or spacing["stddev"] < 0.02, f"{label}: even spacing (deviation {spacing['stddev']:.4f} ms)")
    phases = st["recent"]
    ok = all(0.0 <= p < 1.0 for _, p in phases) and all(
        (b[0] - a[0]) + (b[1] - a[1]) > 0 for a, b in zip(phases, phases[1:]))
    check(ok and len(phases) >= 24, f"{label}: the last {len(phases)} (field, phase) pairs rise and stay inside the field")


def main():
    run_case("90hz", "90", 90.0, 0.0)
    run_case("144hz", "144", 144.0, 0.0)
    run_case("vrr", "90:0.2", 90.0, 0.2)
    run_case("240hz-fresh", "240", 240.0, 0.0, rate=None)
    run_case("144hz-fresh", "144", 144.0, 0.0, rate=None)
    capped("240hz-120", 240, 2, [2])
    capped("240hz-60", 240, 1, [4])
    capped("144hz-120", 144, 2, [1, 2])
    capped("144hz-60", 144, 1, [2, 3])
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("PASS: present_pacing_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
