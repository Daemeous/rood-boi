#!/usr/bin/env python3
"""The screen fade layer on screens of 2D alone (T2, pc/docs/plans/2026-12-06-t2-native-ui.md, slice 1): a fade the game draws as a flat full-screen quad
over a screen with no camera is evaluated at every image of the display, from the level each game frame published, not shown as the game's step.

    python3 pc/tests/screen_fade_smoke.py [--card pc/build/test-saves] [--out DIR] [--hz 144] [--scenes credits_skip]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ) from a mark, the same inputs: at the display's rate, with every image pinned to
its game frame's tick, and with interpolation off (the game's memory) (present_steps.scene_rates), a burst of the images through the fade; and
again on a display at twice the field rate (present_steps.check_ticks):

- the picture's mean luminance changes on (nearly) every image pair of the fade's stretch at the display's rate;
- the game's memory (statics, heap, overlays) is the same once the fade is done, with and without drawing at the display's rate (hashes: the
  ending's overlays come and go, which ends a digest's ranges);
- on the display at twice the field rate every game-frame picture is one of the images, and the settled image is the game frame's own.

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
from test_saves import default_save  # noqa: E402
import present_steps as PS  # noqa: E402

failures = []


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
SCENES_LENGTH = {"credits_skip": 2.9}  # (the burst, in COUNTs: the route's own)


def scene_steps(scene):
    """(setup(g), act(g)) of a scene."""
    route = SCENES[scene][1]
    length = {}

    def setup(g):
        g.run(120)
        length["action"], length["n"] = route(g)
    return setup, lambda g: length["action"]()


def play(out, card, hz, scene):
    """The scene at the display's rate and its game-frame pictures (present_steps.scene_rates)."""
    setup, act = scene_steps(scene)
    return PS.scene_rates(out, card, hz, f"screen_fade_{scene}_{int(hz)}", setup, act, int(PS.COUNT * SCENES_LENGTH[scene]),
                          per_vsync=False, checkpoint=SCENES[scene][0])


TICK_COUNT = 360  # images on the display at twice the field rate (180 vsyncs: the whole fade and the black after it)


def run_scene(scene, out, card, hz):
    floor = SCENES[scene][2]
    on, game, same_memory, state, _ = play(out, card, hz, scene)
    check(len(on) >= 60 and len(game) >= 60, f"{scene}: both bursts gave their images ({len(on)}, {len(game)})")
    r_on, _ = PS.luma_series(on, hz)
    print(f"  {scene}: luminance changes on {r_on.get('changing')} of the image pairs ({r_on.get('per_second')} a second)", flush=True)
    check(same_memory, f"{scene}: the game's memory is the same with and without drawing at the display's rate ({state.get('ticks')})")
    check(r_on.get("changing") is not None and r_on["changing"] >= floor,
          f"{scene}: the luminance changes on every image ({r_on.get('changing')}, at least {floor})")
    setup, act = scene_steps(scene)
    PS.check_ticks(check, scene, out, card, f"screen_fade_{scene}", setup, act, TICK_COUNT, checkpoint=SCENES[scene][0])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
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
