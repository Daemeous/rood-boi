#!/usr/bin/env python3
"""The screen fade layer on screens of 2D alone (T2, pc/docs/plans/2026-12-06-t2-native-ui.md, slice 1): a fade the game draws as a flat full-screen quad
over a screen with no camera is evaluated at every image of the display, from the level each game frame published, not shown as the game's step.

    python3 pc/tests/screen_fade_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144] [--scenes credits_skip]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ) with interp_ui_fades 1 (the default) and 0 (the control: the game's steps), the same
inputs, a burst of the images through the fade:

- with interp_ui_fades 1 the picture's mean luminance changes on (nearly) every image pair of the fade's stretch; with 0 it steps at the game's rate
  (at most 0.6 of the pairs at 144 Hz: 0.42 is the field's 60 a second);
- the first and the last picture of the burst are the same in both runs, and so is the game's memory (statics, heap, overlays);
- at 60 Hz (an image a vsync) every image the game has two vsyncs for has its image between: the fade still ends on the game's last picture.

credits_skip: the credits (a screen of 2D with no camera) skipped with Start: their picture fades to black by one full-screen subtract quad, a level a
game field (ENDING D4.c vs_ending_creditsFadeOutForSkip). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402

failures = []
OFF_AT_MOST = 0.6


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def credits_skip(g):
    if not g.call("ending")["requested"]:
        raise RuntimeError("the ending did not start")
    g.until(lambda: g.value("vs_ending_creditsElapsedFrames") >= 450, step=2, guard=160, what="the credits with the backdrop visible")

    def advance():
        g.run(5)
        g.call("input", buttons=["start"], vsyncs=4)
        g.run(165)

    return advance, 2.9


# name: (checkpoint, route: g -> (action, burst length in COUNTs), the share of changing image pairs the layer must reach at 144 Hz)
SCENES = {"credits_skip": ("save_room", credits_skip, 0.9)}


def play(out, card, hz, scene, fades):
    checkpoint, route, _ = SCENES[scene]
    r = PS.Run(out, card, hz, True, checkpoint=checkpoint, settings=f"interp_ui_fades {fades}\n", tag=f"screen_fade_{scene}_{fades}_{int(hz)}")
    try:
        g = r.g
        g.run(120)
        action, length = route(g)
        frames = PS.burst(g, "fade", int(PS.COUNT * length), action, r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


def run_scene(scene, out, card, hz):
    floor = SCENES[scene][2]
    on, on_state = play(out, card, hz, scene, 1)
    off, off_state = play(out, card, hz, scene, 0)
    check(len(on) >= 60 and len(off) >= 60, f"{scene}: both runs gave their images ({len(on)}, {len(off)})")
    r_on, _ = PS.luma_series(on, hz)
    r_off, _ = PS.luma_series(off, hz)
    print(f"  {scene}: luminance changes on {r_on.get('changing')} of the image pairs ({r_on.get('per_second')} a second) with interp_ui_fades 1, "
          f"{r_off.get('changing')} ({r_off.get('per_second')}) with 0", flush=True)
    check(on_state == off_state, f"{scene}: the game's memory (statics, heap, overlays) is the same with and without the layer")
    check(r_on.get("changing") is not None and r_on["changing"] >= floor,
          f"{scene}: with interp_ui_fades 1 the luminance changes on every image ({r_on.get('changing')}, at least {floor})")
    check(r_off.get("changing") is not None and r_off["changing"] <= OFF_AT_MOST,
          f"{scene}: with it 0 it steps at the game's rate ({r_off.get('changing')}, at most {OFF_AT_MOST})")
    n = min(len(on), len(off))
    check(not (on[0] != off[0]).any() and not (on[n - 1] != off[n - 1]).any(), f"{scene}: the first and the last picture are the same in both runs")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(PS.ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/screen_fade")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    for scene in args.scenes.split(","):
        run_scene(scene, out, args.card, args.hz)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
