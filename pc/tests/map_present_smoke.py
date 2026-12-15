#!/usr/bin/env python3
"""The classic map screen at the display's rate (T2 slice 3: pc/docs/plans/2026-12-01-t2-display-rate.md): the rooms of MENU5's map are drawn again by the
claim's own draw function (rood.classic's M.at.map_rooms, d.map_rooms: the game's own room draw from a camera) at the image's moment between two game
frames, the camera's rotation, zoom and pan a straight line between the two game frames', and at the game's own frames the picture is the game's.

    python3 pc/tests/map_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144] [--scenes pan,rotate,zoom] [--pics DIR] [--extras]

Each scene is played on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run) from one mark, the same inputs: at the display's
rate, with every image pinned to its game frame's tick (the game frame's own picture) and with interpolation off (the game's memory)
(present_steps.scene_rates); and again on a display at twice the field rate (present_steps.check_ticks):

- the game's memory (statics, heap, overlays) is the same, vsync by vsync, with and without drawing at the display's rate;
- on the display at twice the field rate every game-frame picture is one of the images, and the settled image is the game frame's own;
- the picture changes on about twice the images or more while it moves, the game-frame pictures only at the game's frames (30 a second);
- a well-travelled save (every room and area visited) at the Map after the field menu was opened, closed and opened again, panned, in render thread 0 and 2: the game lives
  (its phase list holds 1230 markers: more than the arena it was built in);
- --extras: the scenes again with the PS1-resolution screen copy.

--pics DIR keeps the images of each scene: game imagery, keep it out of git. SKIP (77) without the pinned test card."""
import argparse
import numpy as np
import pathlib
import shutil
import sys

import os
os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402
import text_present_smoke as T  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402
from menu_nav import top_command, MAP_COMMAND  # noqa: E402

check = T.check
COUNT = 120


def open_map(g):
    """The field menu's Map command, opened and settled (present_steps.map_screen's way)."""
    g.run(120)
    for _ in range(8):
        if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
            break
        g.press("triangle", vsyncs=3, settle=40)
    g.run(40)
    top_command(g, MAP_COMMAND)
    g.call("input", buttons=["circle"], vsyncs=3)
    g.run(100)


def moves(buttons, vsyncs):
    return lambda g: (g.call("input", buttons=buttons, vsyncs=vsyncs), g.run(40))


# name: (what the pad does, what moves)
SCENES = {
    "pan": dict(act=moves(["right"], 30), what="the D-pad pans the map"),
    "rotate": dict(act=moves(["l2", "right"], 30), what="L2 + Right turns the map"),
    "zoom": dict(act=moves(["r2", "up"], 12), what="R2 + Up zooms the map in"),
}


def play(out, card, hz, scene):
    return PS.scene_rates(out, card, hz, f"map_{scene}", open_map, SCENES[scene]["act"], COUNT)


TICK_COUNT = 160  # images on the display at twice the field rate (80 vsyncs: the move and the rest after it)


def rate(frames, hz):
    return PS.analyse(frames, hz, {"map": (0.0, 0.0, 1.0, 1.0)})[0]["map"].get("per_second")


def save_pics(pics, scene, tag, frames):
    from PIL import Image
    d = pathlib.Path(pics) / scene / tag
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for i, f in enumerate(frames):
        Image.fromarray(f).save(d / f"{i:03d}.png")


def run_scene(scene, out, card, hz, pics):
    moving, game, same_memory, state, _ = play(out, card, hz, scene)
    check(len(moving) >= 40 and len(game) >= 40, f"{scene}: both bursts gave their images ({len(moving)}, {len(game)})")
    check(same_memory, f"{scene}: the game's memory is the same, vsync by vsync, with and without drawing at the display's rate ({state.get('ticks')} ticks)")
    PS.check_ticks(check, scene, out, card, f"map_{scene}", open_map, SCENES[scene]["act"], TICK_COUNT)
    moves_on, moves_game = rate(moving, hz), rate(game, hz)
    print(f"  the picture changes {moves_on} a second at the display's rate, {moves_game} in the game-frame pictures", flush=True)
    # (the game steps the zoom every other frame, and the pad's pan in bursts: between two frames with a change the picture has nothing to move to)
    # 2.5 under the native capture; the PS1-resolution copy's held picture changes on every frame, about 1.95 (so 1.9 there)
    ratio = 2.5 if os.environ.get("ROOD_SCREEN_COPY", "1") == "1" else 1.9
    check(moves_on is not None and moves_game is not None and moves_on >= 40.0 and moves_on >= ratio * moves_game,
          f"{scene}: the picture changes on about twice the images or more while it moves ({moves_on} a second, the game's {moves_game})")
    check(moves_game is not None and moves_game <= 45.0, f"{scene}: the game-frame pictures change only at the game's frames ({moves_game} a second)")
    if pics:
        save_pics(pics, scene, "display", moving)
        save_pics(pics, scene, "game", game)


def crowded_map(out, card, hz, thread):
    """The owner's route with a well-travelled save (every room and area visited: the map draws about 1230 markers, a phase list's arena held 1024): the field
    menu opened, closed, opened again, the Map, the map panned. The game must live through it (the list had written past its arena over the statics
    after it, and the next menu element's draw read a garbage command pointer: SIGSEGV at the Map, in render thread 0 and 2 alike)."""
    r = PS.Run(out, card, hz, True, settings=f"render_thread {thread}\n", tag=f"map_crowded_{thread}")
    try:
        g = r.g
        g.run(120)
        for i in range(16):
            g.store(f"vs_main_mapStatus.roomFlags[{i}]", -1)
        for i in range(2):
            g.store(f"vs_main_mapStatus.areaFlags[{i}]", -1)
        for round_ in range(2):
            for _ in range(8):
                if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
                    break
                g.press("triangle", vsyncs=3, settle=40)
            g.run(40)
            if round_ == 0:
                for _ in range(8):
                    if g.value("vs_battle_menuState.currentMenu") & 0x3F == 0x3F:
                        break
                    g.press("triangle", vsyncs=3, settle=40)
                g.run(40)
        top_command(g, MAP_COMMAND)
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(100)
        frames = PS.burst(g, "crowded", 60, lambda: SCENES["pan"]["act"](g), r.dir)
        check(len(frames) >= 40, f"render thread {thread}: the well-travelled map was panned and presented ({len(frames)} images), the game alive")
        check(g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F, f"render thread {thread}: the map is still the screen")
    except Exception as e:  # (the game gone: the RPC connection closed)
        check(False, f"render thread {thread}: the well-travelled map: {type(e).__name__}: {e}")
    finally:
        r.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(D.default_card()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the images here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    parser.add_argument("--extras", action="store_true", help="also with the PS1-resolution screen copy")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/map_present")).resolve() / "map_present"
    out.mkdir(parents=True, exist_ok=True)
    # (the native render-target capture, the default, and the PS1-resolution copy: the afterimage samples the game's previous frame either way)
    for thread in (0, 2):
        crowded_map(out, args.card, args.hz, thread)
    for copy in ("1", "0") if args.extras else ("1",):
        os.environ["ROOD_SCREEN_COPY"] = copy
        for scene in args.scenes.split(","):
            print(f"screen_copy {copy}: {scene}", flush=True)
            run_scene(scene, out, args.card, args.hz, args.pics)
    print("FAIL" if T.failures else "PASS", flush=True)
    return 1 if T.failures else 0


if __name__ == "__main__":
    sys.exit(main())
