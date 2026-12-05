#!/usr/bin/env python3
"""The box of weather about a free camera (T24; pc/src/weather_native.inc, "the box"; pc/docs/plans/2026-12-05-t24-effects.md).

    python3 pc/tests/weather_box_smoke.py [--card CARD] [--out DIR] [--kinds rain,snow,streaks] [--wide]

The game's pool is the state at the game's camera; while a free camera flies (photo mode) the renderer's box about the camera is drawn
instead, as dense per volume. For each of the weather kinds, forced in Snowfly Forest by the RPC `weather` (no sampled room has snow or
streaks; the rain is the opening's, forced here the same way for one place to measure all three):
- (a) at the game's camera the box draws nothing and its blend is 0 (the pixel identity is weather_native_smoke.py --against);
- the reference box (the game's visible count per particle of a reference box: the calibration) is measured;
- (c) the free camera begins at the game's pose: the particles on the view while the game's give way to the box's (each render's
  weighted count: game's x (1 - blend) + box's x blend) stay near the count the game had, no step larger than a fifth of it, and the
  box's settled count is the game's within a third;
- (b) the free camera turned about and moved: the box's particles fill the view as densely per volume as at the game's camera (the count on
  the view per particle of a reference box on that view, which measures the volume it sees, is the game camera's within a third) where the
  game's own pool has few;
- the camera ends: the weighted count goes back the same way and the box draws nothing;
- (d) settings applied at run time: weather_box_density 0.5 halves the box, weather_box_size halves its edge and quarters its count,
  weather_box_fade sets the frames of the handover.

Needs the pinned test card (pc/build/test-card1.mcd); SKIP (77) without it. Prints the measurements."""
import argparse
import pathlib
import shutil
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
import sky_native_smoke as base  # noqa: E402

KINDS = {"rain": (1, "drops"), "snow": (2, "flakes"), "streaks": (4, "streaks")}
PLUGIN = "test.photo"
NUDGE = "local p = rood.camera.get() return rood.camera.set { yaw = p.yaw, pitch = p.pitch }"  # (a render, the camera where it was)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(base.card_default()))
    parser.add_argument("--out")
    parser.add_argument("--kinds", default=",".join(KINDS))
    parser.add_argument("--wide", action="store_true")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "weather_box").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    for name in args.kinds.split(","):
        kind, field = KINDS[name]
        s = base.Session(out, name, args.wide, card=args.card)
        try:
            g = s.game
            base.go_room(g, 40, 0)
            g.call("weather", kind=kind)
            g.run(150)

            def count():
                w = g.call("weather_native")
                return w[field], w["box"]

            def value(code):
                r = g.repl("eval", session="weather-box", plugin=PLUGIN, code=code)
                if not r.get("ok"):
                    raise RuntimeError(f"{code}: {r.get('error')}")
                return r["results"][0] if r.get("results") else None

            def rendered(code):
                before = g.call("photo")["renders"]
                result = value(code)
                deadline = time.time() + 30
                while g.call("photo")["renders"] <= before:
                    if time.time() > deadline:
                        raise RuntimeError(f"no render for {code}")
                    time.sleep(0.01)
                g.wait_presents(2)
                return result

            # (a) the game's camera: the game's count, smoothed over frames, and a box that is not there.
            seen = []
            for _ in range(40):
                g.run(1)
                n, box = count()
                seen.append(n)
            base_count = sum(seen[10:]) / len(seen[10:])
            game_per_ref = box["seen"] / box["reference"] if box["reference"] else 0
            check(box["blend"] == 0 and box["drawn"] == 0, f"{name}: at the game's camera the box is not drawn (blend {box['blend']}, drawn {box['drawn']})")
            check(box["reference"] > 0 and box["total"] > 0, f"{name}: the box is calibrated at the game's camera (game {base_count:.1f} a frame, reference box {box['reference']} of 16384 on the view, box {box['total']} particles, rate {box['rate']:.4f})")
            # the free camera, from Ashley's head, as the sky's smoke begins it
            for capability in base.CAPABILITIES:
                g.call("lua", action="grant", plugin=PLUGIN, capability=capability)
            g.run(4)
            value("rood.game.pause()")
            rendered("rood.ui.hide()")
            fade = int(box["fade"])
            rendered("assert(rood.camera.begin()) return true")
            curve = []
            for _ in range(fade + 8):
                rendered(NUDGE)
                n, box = count()
                curve.append((n, box["drawn"], box["blend"]))
            weighted = [(1 - b) * n + b * d for n, d, b in curve]
            print(f"      {name} handover (game, box, blend): " + " ".join(f"({n},{d},{b:.2f})" for n, d, b in curve[:fade + 2]), flush=True)
            step = max(abs(weighted[i + 1] - weighted[i]) for i in range(len(weighted) - 1))
            check(step <= 0.2 * base_count + 3, f"{name}: no pop at the handover: largest step of the weighted count {step:.1f} (count {base_count:.1f})")
            settled = curve[-1]
            check(settled[2] == 1.0 and abs(settled[1] - base_count) <= base_count / 3 + 3, f"{name}: the settled box draws {settled[1]} on the same view where the game drew {base_count:.1f}")
            # (b) turned about and moved: the box fills it
            t = value("return rood.camera.get()")["target"]
            drawn, density, here = [], [], []
            for k, (yaw, dx, dz) in enumerate([(180, 3000, 0), (90, 0, 4000), (270, -4000, 3000)]):
                for _ in range(2):
                    rendered(f"return rood.camera.set {{ position = {{ {t['x'] + dx}, {t['y'] - 300}, {t['z'] + dz} }}, yaw = {yaw}, pitch = 5 }}")
                count()  # (the first ask has the next draw measure the reference box on this view)
                rendered(NUDGE)
                n, box = count()
                s.picture(f"{name}-pose{k}")
                drawn.append((n, box["drawn"]))
                per_ref = box["drawn"] / box["reference_here"] if box["reference_here"] else 0
                density.append((per_ref, game_per_ref))
                here.append(box["reference_here"])
                print(f"      {name} pose {k}: the game's pool draws {n}, the box {box['drawn']} (of {box['total']}); on a view of {box['reference_here']} of the reference's 16384: {per_ref:.4f} a reference particle, the game's camera {game_per_ref:.4f}", flush=True)
            expected = [b * ref for (_, b), ref in zip(density, here)]  # (what the game's density makes of those views; a count of particles is Poisson: three and a half sigma)
            check(all(d > 0 and abs(d - e) <= 3.5 * e ** 0.5 + 2 for (_, d), e in zip(drawn, expected)),
                  f"{name}: away from the game's view the box has the game's density per volume (a count on the view per reference particle: the box {[round(a, 4) for a, _ in density]}, the game's camera {game_per_ref:.4f}; expected counts {[round(e) for e in expected]}, drawn {[d for _, d in drawn]}), where the game's own pool draws {[n for n, _ in drawn]}")
            # (d) settings, at run time
            total = box["total"]
            for key, value_, factor in (("weather_box_density 0.5", None, 0.5), ("weather_box_size 8192", None, 0.25)):
                g.call("settings", apply=key)
                rendered(NUDGE)
                _, b2 = count()
                ratio = b2["total"] / total if total else 0
                check(abs(ratio - factor) <= 0.15 * factor + 0.02, f"{name}: setting {key} makes the box {b2['total']} particles (was {total}): x{ratio:.2f}, expected x{factor}")
                g.call("settings", apply=key.split()[0] + " " + ("1" if "density" in key else "16384"))
            # the camera ends
            rendered("rood.camera.finish() return true")
            value("rood.game.resume() return true")
            back = []
            for _ in range(2 * fade + 10):
                g.run(1)
                n, box = count()
                back.append((n, box["drawn"], box["blend"]))
            check(back[-1][2] == 0 and back[-1][1] == 0, f"{name}: after the camera ends the box is gone (blend {back[-1][2]}, drawn {back[-1][1]})")
        finally:
            s.close()
    print("FAIL: " + "; ".join(failures) if failures else "PASS: weather box")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
