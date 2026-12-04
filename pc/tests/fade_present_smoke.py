#!/usr/bin/env python3
"""Fades at the display's rate (T2 slice 4: pc/docs/plans/2026-12-01-t2-display-rate.md): the title's fade-out, a door's screen fade and the Items
screen's background fade are continuous ramps, one new level on every presented image, and not one step a game frame.

    python3 pc/tests/fade_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144] [--scenes title,door,items,items_out]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run) with interp_ui_fades 1 (the default) and 0 (the fade
as the game steps it), the same inputs, a burst of the images through the fade; the picture's mean luminance of each image is the series
(present_steps.luma_series: the share of the image pairs of the fade's stretch, the picture not black, that changed it):

- with interp_ui_fades 1 the series changes on (nearly) every image pair: this FAILS on a fade stepped at the game's frames (that is 0.2 to 0.5);
- with it 0 it does not (the control: the measurement sees the game's steps, 30 or 60 a second at 144 Hz);
- the title's fade only falls (it never brightens between two images), and the first and last pictures of the burst are the same in both runs;
- the game's memory (RPC snapshot hash: statics, heap, overlays) is the same in both runs;
- title, on a 60 Hz simulated display (an image a vsync, nothing between): every image is the same with interp_ui_fades 1 and 0 (the picture at the
  game's frames is today's), but the one between in the two-vsync game frame the fade starts in.

--pics DIR keeps each scene's luminance series (text). SKIP (77) without the pinned test card."""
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


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def title(g):
    """Start on the title's item: the picture fades to black over 64 game frames."""
    return lambda: (g.call("input", buttons=["start"], vsyncs=4), g.run(100)), 2.4


def door(g):
    state = g.state()
    rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
    return lambda: (g.call("room_goto", zone=state["zone"], room=rooms[0]["room"]), g.run(200)), 3.0


def items(g):
    import classic_parity as cp
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, cp.ITEMS_COMMAND)
    return lambda: (g.press("circle", vsyncs=2, settle=0), g.run(40)), 1.0


def items_out(g):
    """Items closing: its picture fades out, then the field's brightness comes back."""
    import classic_parity as cp
    from menu_nav import top_command
    PS.open_menu(g)
    g.run(40)
    top_command(g, cp.ITEMS_COMMAND)
    g.press("circle", vsyncs=2, settle=0)
    g.run(80)
    return lambda: (g.press("cross", vsyncs=2, settle=0), g.run(40)), 1.0


# name: (checkpoint, route: g -> (action, burst length in COUNTs), the series' fraction of changing pairs with the fades on at least)
SCENES = {
    "title": ("title", title, 0.9),
    "door": ("save_room", door, 0.85),
    "items": ("save_room", items, 0.8),
    "items_out": ("save_room", items_out, 0.8),
}
OFF_AT_MOST = 0.6  # the control: a fade stepped at the game's frames changes on 0.2 to 0.5 of the image pairs at 144 Hz


def play(out, card, hz, scene, fades, interp=True):
    checkpoint, route, _ = SCENES[scene]
    r = PS.Run(out, card, hz, interp, checkpoint=checkpoint, settings=f"interp_ui_fades {fades}\n", tag=f"fade_{scene}_{fades}_{int(hz)}")
    try:
        g = r.g
        g.run(120 if checkpoint != "title" else 30)
        action, length = route(g)
        frames = PS.burst(g, "fade", int(PS.COUNT * length), action, r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


ITEMS_OUT_STEP = 0.5  # (the ramp's slope is about 0.9 levels an image)


def cut_at_jump(frames):
    mean = [float(f.astype("float32").mean()) for f in frames]
    low = mean.index(min(mean))
    end = next((i for i in range(low, len(mean) - 1) if mean[i + 1] - mean[i] > 4.0), len(mean) - 1)
    return frames[:end + 1]


def run_scene(scene, out, card, hz, pics):
    _, _, floor = SCENES[scene]
    on, on_state = play(out, card, hz, scene, 1)
    off, off_state = play(out, card, hz, scene, 0)
    check(len(on) >= 60 and len(off) >= 60, f"{scene}: both runs gave their images ({len(on)}, {len(off)})")
    if scene == "items_out":
        # The picture falls to black and the field comes back from it (the fade the game runs: eight game frames), then the field's own lighting
        # settles over a second (not a fade: stays at the game's steps, see the plan's "Stays stepped"): the series is cut at its first jump
        # upward of more than 4 levels, where the ramp ends and that begins.
        whole = on, off
        on, off = (cut_at_jump(x) for x in (on, off))
    step = ITEMS_OUT_STEP if scene == "items_out" else PS.LUMA_STEP
    r_on, mean_on = PS.luma_series(on, hz, step)
    r_off, mean_off = PS.luma_series(off, hz, step)
    print(f"  {scene}: luminance changes on {r_on.get('changing')} of the image pairs ({r_on.get('per_second')} a second) with interp_ui_fades 1, "
          f"{r_off.get('changing')} ({r_off.get('per_second')}) with 0", flush=True)
    check(on_state == off_state, f"{scene}: the game's memory (statics, heap, overlays) is the same with and without the ramp")
    check(r_on.get("changing") is not None and r_on["changing"] >= floor,
          f"{scene}: with interp_ui_fades 1 the luminance changes on every image ({r_on.get('changing')}, at least {floor}): a continuous ramp")
    check(r_off.get("changing") is not None and r_off["changing"] <= OFF_AT_MOST,
          f"{scene}: with it 0 it steps at the game's rate ({r_off.get('changing')}, at most {OFF_AT_MOST})")
    if scene == "items_out":
        on, off = whole
    n = min(len(on), len(off))
    check(not (on[0] != off[0]).any() and not (on[n - 1] != off[n - 1]).any(),
          f"{scene}: the first and the last picture are the same in both runs")
    if scene == "title":
        fall = [float(x) for x in mean_on]
        fall = fall[:next((i for i, x in enumerate(fall) if x < 0.05), len(fall)) + 1]  # (to black: what comes after is the next screen)
        rise = max((b - a for a, b in zip(fall[:-1], fall[1:])), default=0.0)
        check(rise <= 0.05, f"{scene}: the fade never brightens between two images (largest rise {rise:.3f})")
    if pics:
        pathlib.Path(pics).mkdir(parents=True, exist_ok=True)
        (pathlib.Path(pics) / f"{scene}.txt").write_text("on  " + " ".join(f"{x:.2f}" for x in mean_on) + "\noff " + " ".join(f"{x:.2f}" for x in mean_off) + "\n")


def run_at_game_rate(out, card):
    """A 60 Hz display shows an image a game frame: nothing is between, so the fade is the game's own picture on every image."""
    on, on_state = play(out, card, 60.0, "title", 1)
    off, off_state = play(out, card, 60.0, "title", 0)
    n = min(len(on), len(off))
    differ = [i for i, (a, b) in enumerate(zip(on[:n], off[:n])) if (a != b).any()]
    _, mean = PS.luma_series(off, 60.0)
    start = next((i for i in range(n - 1) if abs(mean[i + 1] - mean[i]) > PS.LUMA_STEP), 0)
    # (the game frame the fade starts in lasts two vsyncs, after the title's full frame: the one image between, as a 3D frame of two vsyncs has)
    check(n >= 60 and len(differ) <= 1 and all(abs(i - start) <= 2 for i in differ),
          f"title at 60 Hz: every image but the fade's first is the same with interp_ui_fades 1 and 0 ({len(differ)} of {n} differ, at {differ}; the fade starts at {start})")
    check(on_state == off_state, "title at 60 Hz: the game's memory is the same too")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(PS.ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the luminance series here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/fade_present")).resolve()
    out.mkdir(parents=True, exist_ok=True)
    scenes = args.scenes.split(",")
    for scene in scenes:
        run_scene(scene, out, args.card, args.hz, args.pics)
    if "title" in scenes:
        run_at_game_rate(out, args.card)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
