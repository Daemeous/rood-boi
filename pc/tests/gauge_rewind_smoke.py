#!/usr/bin/env python3
"""Native gauge presentation across plugin faults, plugin reloads and rewinds.

    python3 pc/tests/gauge_rewind_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144]

On a simulated display, with Ashley's HP draining by 24 a game frame (the bar moves on most images with the native presenter):
- a Lua error in the claim's draw (a claim made again in the plugin's sandbox whose draw raises): the game keeps running, the claim fails and the
  game draws the gauge, every image of the burst has the bar;
- the plugin reloaded: the native presenter resumes (the bar moves on most images);
- a plugin reload while it drains, and a rewind to a mark taken before the drain (a save state put back: engine reload needs the engine library
  build, which engine_reload_smoke has) while it drains: afterwards, with HP held, no image of the next frames shows the bar anywhere but where the held HP puts it (an in-between of the drain left
  over would show it part way; not checked after a rewind: the window holds the image it presented before it over the frames a state of before
  the rewind could reach), and the native presenter resumes on the next drain.

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
import numpy as np  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402

BOX = (0.03, 0.08, 0.25, 0.1)  # the HP bar, as gauge_present_smoke.py
failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def crop(frame):
    h, w, _ = frame.shape
    k = (4.0 / 3.0) / (w / h)
    return frame[int(BOX[1] * h):int(BOX[3] * h), int(BOX[0] * k * w):int(BOX[2] * k * w)]


def moves(frames):
    return sum(1 for i in range(1, len(frames)) if (crop(frames[i]) != crop(frames[i - 1])).any())


def drain(g, n=10):
    for i in range(n):
        g.store(D.ACTOR2 + ".currentHP", 300 - 24 * i)
        g.run(2)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/gauge_rewind")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    r = PS.Run(out, args.card, args.hz, True, tag="robust")
    g = r.g
    try:
        g.run(60)
        g.store(D.ACTOR2 + ".maxHP", 300)

        def fresh():
            g.store(D.ACTOR2 + ".currentHP", 300)
            g.run(4)

        def burst(action, count=40):
            return PS.burst(g, "robust", count, action, r.dir)

        fresh()
        base = burst(lambda: drain(g))
        check(moves(base) >= 16, f"native presentation: the bar changes on {moves(base)} of {len(base) - 1} image pairs")

        # a Lua error in the claim's draw
        g.repl(op="eval", plugin="rood.classic", code='rood.hud.claim("gauges", function(e, d) error("boom") end, { flavour = "classic" })')
        fresh()
        broken = burst(lambda: drain(g))
        check(g.value(D.ACTOR2 + ".currentHP") is not None, "a Lua error in the claim's draw: the game keeps running")
        stats = g.call("hud", action="stats")["kinds"]["gauges"]
        check(stats.get("fallback", 0) > 0,
              f"a Lua error in the claim's draw: the claim failed and the game draws the gauge (drawn by the game {stats.get('fallback')} times)")
        check(all(crop(f).std() > 8 for f in broken), "a Lua error in the claim's draw: every image has the bar")
        g.call("lua", action="reload", plugin="rood.classic")
        fresh()
        again = burst(lambda: drain(g))
        check(moves(again) >= 16, f"the plugin reloaded: the native presenter resumes ({moves(again)} of {len(again) - 1} image pairs change)")

        # a reload, a rewind and an engine reload while it drains: nothing of the drain is left over once HP is held
        def settle():
            g.store(D.ACTOR2 + ".currentHP", 150)
            g.run(12)
        # (HP held at the maximum: below it the game's own slow regeneration adds a point now and then, at a vsync that
        # depends on how long the start-up took, and the bar changes by it; the images run on past the action's last vsync)
        g.store(D.ACTOR2 + ".maxHP", 150)
        settle()
        held = burst(lambda: g.run(10))
        still = {crop(f).tobytes() for f in held}
        check(len(still) == 1, "HP held: one picture of the bar on every image")
        g.store(D.ACTOR2 + ".maxHP", 300)
        for what, event in (("a plugin reload", lambda: g.call("lua", action="reload", plugin="rood.classic")),
                            ("a rewind", None)):
            g.pause() if what == "a rewind" else None
            fresh()
            if what == "a rewind":
                g.mark()
            drain(g, 6)
            if what == "a rewind":  # (no check of the picture: the window holds the image it presented before the rewind until the game's
                g.rewind()          # frames after it arrive, over the frames a state of before the rewind could reach, so none can fail)
                g.store(D.ACTOR2 + ".currentHP", 300)
                g.run(6)
            else:
                event()
                g.store(D.ACTOR2 + ".currentHP", 300)
                g.run(6)
                after = burst(lambda: g.run(10))
                check(len({crop(f).tobytes() for f in after}) == 1,
                      f"{what} while it drains: with HP held no image of the next frames shows the bar part way ({len({crop(f).tobytes() for f in after})} pictures)")
            fresh()
            more = burst(lambda: drain(g))
            check(moves(more) >= 16, f"{what}: the native presenter resumes on the next drain ({moves(more)} of {len(more) - 1})")
    finally:
        r.close()
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
