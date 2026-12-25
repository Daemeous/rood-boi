#!/usr/bin/env python3
"""The game side's requests into the renderer (pc/src/hw_calls.c) each have a definition and answer from the game thread: the RPC hw_calls
makes every one once. A renamed or dropped definition (the build also refuses one: build_boot.py allows no trap but SystemError) would abort
the game here. The native VRAM texture's handle is the one the editor's view, the path tracer and the probe GI take; it is a real texture
under OpenGL and 0 under Vulkan.

    python3 pc/tests/hw_calls_smoke.py [--card pc/build/test-card1.mcd]

Runs the field scene in render_thread 0, 1 and 2 (the request runs on the renderer's thread, after every record this thread made).

A redraw (RPC redraw: pc_hw_redraw_present; RPC ui_upscale redraw: pc_hw_redraw) draws with the settings as they are when it is asked,
not as the last present sent them: a native draw setting changed and the redraw asked with no present between (both requests in one
write: the game serves them back to back) draws the same picture as the same setting with a present between."""
import argparse
import json
import os
import pathlib
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
from checkpoints import launch_at  # noqa: E402

failures = []
results = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def pipelined(game, calls):
    """The requests written at once and their answers: the game serves the queued requests before it presents again."""
    lines = b""
    for method, params in calls:
        game.next_id += 1
        lines += (json.dumps({"jsonrpc": "2.0", "id": game.next_id, "method": method, "params": params}) + "\n").encode()
    game.file.write(lines)
    game.file.flush()
    answers = [json.loads(game.file.readline()) for _ in calls]
    for (method, _), answer in zip(calls, answers):
        if "error" in answer:
            raise RuntimeError(f"{method}: {answer['error']['message']}")
    return [answer["result"] for answer in answers]


def redraw_tests(game, out, thread):
    """Vertex snapping (a native draw setting) off and on, redrawn after a present and with none between."""
    def image(path):
        return np.asarray(Image.open(path).convert("RGB")).astype(np.int16)

    def shown(name):
        path = out / f"{name}.png"
        game.present_screenshot(str(path))
        return image(path)

    def dumped(name):
        return image(out / f"{name}.ppm")

    def settled(snap, name):
        """The setting, presents (they send it), then both redraws."""
        game.call("graphics", vertex_snap=snap)
        game.wait_presents(2)
        game.call("ui_upscale", redraw=str(out / f"{name}.ppm"))
        game.call("redraw")
        return shown(name), dumped(name)

    def at_once(snap, name):
        """The setting and a redraw in one write; the presents counted around them."""
        for _ in range(5):
            game.call("graphics", vertex_snap=1 - snap)
            game.wait_presents(2)
            first, _, _, _, last = pipelined(game, [("status", {}), ("graphics", {"vertex_snap": snap}),
                                                   ("ui_upscale", {"redraw": str(out / f"{name}.ppm")}), ("redraw", {}),
                                                   ("status", {})])
            if first["presents"] == last["presents"]:
                return shown(name), dumped(name)
            print(f"note: a present came between the requests ({first['presents']} -> {last['presents']}); again")
        raise RuntimeError("the requests were never served without a present between")

    on, on_dump = settled(1, "snap-on")
    off, off_dump = settled(0, "snap-off")
    moved = int((on != off).any(2).sum())
    check(moved > 100, f"render_thread {thread}: vertex snapping changes the redrawn picture ({moved} pixels)")
    for snap, (ref, ref_dump) in ((0, (off, off_dump)), (1, (on, on_dump))):
        got, got_dump = at_once(snap, f"at-once-{snap}")
        differ = int((got != ref).any(2).sum())
        differ_dump = int((got_dump != ref_dump).any(2).sum())
        check(differ == 0, f"render_thread {thread}: vertex_snap {snap} and RPC redraw with no present between draw it "
              f"({differ} pixels differ from the same setting redrawn after a present)")
        check(differ_dump == 0, f"render_thread {thread}: vertex_snap {snap} and RPC ui_upscale redraw with no present "
              f"between draw it ({differ_dump} pixels differ)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="hw-calls-"))
    gl = os.environ.get("ROOD_RENDERER") == "gl"
    for thread in (0, 1, 2) if not gl else (0,):
        os.environ["ROOD_RENDER_THREAD"] = str(thread)
        game = launch_at("save_room", card=args.card, fast=True)
        try:
            game.run(60)
            answer = game.call("hw_calls")
            print(answer)
            check(answer["display"][2] > 0 and answer["display"][3] > 0, f"render_thread {thread}: the display rectangle is answered {answer['display']}")
            check(answer["native_per_output"] > 0, f"render_thread {thread}: native pixels per output pixel {answer['native_per_output']}")
            check(answer["casters"] >= 0, f"render_thread {thread}: the casters ({answer['casters']}, serial {answer['caster_serial']})")
            check(answer["all_lists"] > 0, f"render_thread {thread}: the room's lists are answered ({answer['all_lists']})")
            check((answer["native_texture"] != 0) == gl, f"render_thread {thread}: the native texture handle ({answer['native_texture']}; a texture under OpenGL only)")
            game.run(5)  # (the game goes on: the requests aborted nothing)
            # The draw settings travel in the stream (hw_cmd.c C_SET_SETTINGS): a change on the game thread reaches the renderer's copy.
            def picture(name):
                game.run(6)
                path = out / f"{name}.png"
                game.present_screenshot(str(path))
                return np.asarray(Image.open(path).convert("RGB")).astype(np.int16)
            game.call("settings", apply=["perspective_textures 1", "smooth_textures 0"])
            base = picture("base")
            game.call("settings", apply=["perspective_textures 0"])
            affine = picture("affine")
            game.call("settings", apply=["perspective_textures 1", "smooth_textures 1"])
            smooth = picture("smooth")
            game.call("settings", apply=["perspective_textures 1", "smooth_textures 0"])
            again = picture("again")
            counts = [int((np.abs(base - other).max(2) > 8).sum()) for other in (affine, smooth, again)]
            print("diff pixels (affine, smooth, back again):", counts)
            check(counts[0] > 1000, f"render_thread {thread}: turning perspective-correct texturing off changes the picture ({counts[0]} pixels)")
            check(counts[1] > 1000, f"render_thread {thread}: turning texture smoothing on changes the picture ({counts[1]} pixels)")
            results.append(counts)
            redraw_tests(game, out, thread)
            check(results[-1] == results[0], f"render_thread {thread}: the same pictures as render_thread 0 ({results[-1]} against {results[0]})")
        finally:
            game.close()
    print("PASS: hw_calls_smoke" if not failures else f"FAIL: {len(failures)} check(s)")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
