#!/usr/bin/env python3
"""The engine reload with the renderer thread on (64 bits, Linux; build_boot.py --engine-library, pc/src/engine_reload.c, render_thread.c).

    python3 pc/tests/engine_reload_render_smoke.py [--card pc/build/test-saves]    (the thread's mode: ROOD_RENDER_THREAD, default 2)

The reload drains the renderer thread and ends it before the library is unloaded (the thread runs in it); the library loaded next starts its own at
its first use. Per scene (a fight, the original menu open) a game reloads in the middle and another never does, and 90 vsyncs later:
- the game state (RPC snapshot hash) is the same and the picture is the same;
- the image presented after each of the first HELD vsyncs after the reload (through the restore hold and past it) is a picture, not black:
  the image presented last before the reload (the hold keeps it) or the game's next frames (close to the last of them). Before the window's
  picture was carried (engine_reload.c "window_picture") the new device's window image was black, and the hold presented it;
- the hold (RPC render_stats restore_held after each of those vsyncs) lasts exactly while the renderer has finished fewer than the frames
  in flight at the reload and the two begun after it (render_stats restore_frames; present_steps.hold_check) (an image is drawn between the newest frame and the one before: gpu_hw.c pc_hw_restore_held): the frames in flight
  (render_stats restore_partial, the frames finished after the reload that were begun before it) are IN_FLIGHT, the frame the game had
  built and not drawn at the vsync it reloaded at. Every image after the hold is the game's that never reloaded;
- a second reload sent while the first runs (the first's reply poll, pc_rpc_reloaded, reads it: the next library unloads in the same vsync,
  before it has presented): both go through at one vsync, and the images after them are pictures as above (the carried picture is handed
  on, not lost);
- positive control: an edited library forces affine texturing when the renderer consumes the draw settings.
  The picture changes after the reload.
Then 10 reloads in a row: every one goes through, no crash, the resident memory after each reload does not grow by more than LEAK_LIMIT MB
a reload (a least-squares slope over the 10, so not hung on the figure before the first), and
every reload ended one thread and started the next (the game log).
"""
import argparse
import json
import os
import pathlib
import re
import subprocess
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
import engine_reload_smoke as base  # noqa: E402
import present_steps as PS  # noqa: E402

FRAMES = 90
HELD = 10  # vsyncs from the reload on, an image after each: the hold and the game's frames after
IN_FLIGHT = 1  # game frames in flight at a reload (see the docstring)
MATCH = 8  # a pixel differs above this (0..255, any channel)
NEAR = 0.05  # the share of an image's pixels that may differ from the nearer of the picture before the reload and the last
RELOADS = 10
# MB a reload. Measured (fight scene, 10 reloads, this slope): with engine_host.c's trim of what the old generation freed, 0.8 to 3.6 (10
# runs); without it 35 to 66 (8 runs). Unfixed, a generation's freed blocks (about 90 MB: glibc's mmap threshold has risen past them, so they
# are arena memory) stay resident, in another arena each reload, until every arena holds some (about 1.1 GB). The old limit, 64 MB a reload
# from the figure before the first, failed only when that start was low enough for the ceiling to reach it (470 -> 1116 MB: 64.6), so most
# unfixed runs passed it.
LEAK_LIMIT = 16
DEV = base.DEV
check = base.check


def edited_library(work):
    """Build a library that forces the renderer's perspective setting off."""
    manifest = json.loads((DEV / "engine_library.json").read_text())
    unit = next(u for u in manifest["units"] if u["object"].endswith("/gpu_hw.o"))
    obj = work / "gpu_hw_edit.o"
    command = list(unit["command"])
    command[command.index("-o") + 1] = str(obj)
    source = ROOT / "pc/src/gpu_hw.c"
    private = work / source.name
    text = source.read_text()
    setting = "pc_hw_draw_perspective = v[0],"
    if text.count(setting) != 1:
        raise RuntimeError("renderer perspective setting assignment changed")
    private.write_text(text.replace(setting, "pc_hw_draw_perspective = 0,"))
    command = [str(private) if a in (str(source), str(source.relative_to(ROOT))) else a for a in command]
    if str(private) not in command:
        raise RuntimeError("engine build command does not compile gpu_hw.c")
    subprocess.run(command + ["-I", str(source.parent)], cwd=ROOT, check=True)
    link = [str(obj) if a == unit["object"] or a == str(ROOT / unit["object"]) else a for a in manifest["link"]]
    library = work / "librood_engine.edit.so"
    link[-1] = str(library)
    subprocess.run(link, cwd=ROOT, check=True)
    return library


def launch(work, name, card, mode):
    library = work / f"{name}.so"
    base.shutil.copyfile(DEV / "librood_engine.so", library)
    env = dict(checkpoints._base_env(work), ROOD_ENGINE_LIBRARY=str(library), ROOD_RENDER_THREAD=str(mode),
               ROOD_SETTINGS=str(work / f"{name}.ini"), ROOD_CARD1=str(card), ROOD_CARD2=str(work / "card2.mcd"),
               ROOD_PLUGINS=str(work / "plugins"), ROOD_PLUGIN_DATA=str(work / "plugin_data"))
    (work / f"{name}.ini").write_text(
        "qol_skip_charging 0\nui_menus 0\ninterpolate 1\npresent_rate 4\nperspective_textures 1\n"
    )
    game = checkpoints.launch_at("save_room", card=card, fast=True, socket_path=f"/tmp/rood-reload-{os.getpid()}-{name}.sock",
                                 log=work / f"{name}.log", extra_env=env)
    return game, library


def scene(game, kind):
    if kind == "fight":
        game.call("room_goto", zone=48, room=10, enemies=True, scripts=False)
        for _ in range(80):
            game.run(20)
            if game.call("room_goto", action="status")["phase"] in (0, 4):
                break
        game.run(40)
    else:
        game.run(60)
        game.press("triangle", vsyncs=3, settle=30)
        game.press("down", vsyncs=3, settle=10)


def picture(game, path):
    game.run(1)
    game.present_screenshot(str(path))
    return np.asarray(Image.open(path).convert("RGB")).astype(np.int16)


def frac_differ(a, b):
    return float((np.abs(a - b).max(2) > MATCH).mean())


def first_images(game, work, name, before):
    """The image presented after each of the HELD vsyncs from the reload on; each must be a picture: close to `before` (the one presented
    last before the reload, which the restore hold keeps) or to the last of them (the game's frames after the hold). Returns the images and
    how many of them the hold kept."""
    images, steps = [], []
    for i in range(HELD):
        images.append(picture(game, work / f"{name}-after-{i}.png"))
        st = game.call("render_stats")
        steps.append((st.get("restore_held"), st.get("restore_frames"), st.get("restore_partial")))
    ok, held, what = PS.hold_check(steps, IN_FLIGHT)
    check(ok, f"{name}: the restore hold: {what}")
    last, floor = images[-1], before.mean() / 2
    report = []
    for i, image in enumerate(images):
        near = min(frac_differ(image, before), frac_differ(image, last))
        report.append(f"{i}: mean {image.mean():.1f} off {near:.3f}")
        ok = image.shape == before.shape and image.mean() >= floor and near <= NEAR
        if not ok:
            break
    check(ok, f"{name}: the images of the {HELD} vsyncs after the reload are the picture before it or the frames after "
          f"(mean >= {floor:.1f}, at most {NEAR:.0%} of pixels off the nearer; {', '.join(report)})")
    return images, held


def reload_twice(game):
    """A reload, and a second sent while the first runs: the first's reply poll (pc_rpc_reloaded) reads it, and the next library unloads
    again in the same vsync. Their replies, in order."""
    ids = []
    for k in range(2):
        game.next_id += 1
        ids.append(game.next_id)
        game.file.write((json.dumps({"jsonrpc": "2.0", "id": game.next_id, "method": "reload"}) + "\n").encode())
        game.file.flush()
        if not k:
            time.sleep(0.1)  # (the first is taken at the next vsync's poll; the swap takes 300 ms and more)
    replies = {}
    for _ in ids:
        reply = json.loads(game.file.readline())
        replies[reply.get("id")] = reply.get("result") or reply.get("error", {})
    return [replies.get(i, {}) for i in ids]


def twice(work, card, mode):
    name = "fight-twice"
    game, library = launch(work, name, card, mode)
    try:
        scene(game, "fight")
        before = picture(game, work / f"{name}-before.png")
        replies = reload_twice(game)
        ok = all(r.get("reloaded") for r in replies)
        check(ok and replies[1].get("generation") == replies[0].get("generation", 0) + 1
              and replies[0].get("vsync") == replies[1].get("vsync"),
              f"{name}: two reloads at one vsync ({[(r.get('generation'), r.get('vsync')) for r in replies]})")
        first_images(game, work, name, before)
    finally:
        game.close()


def play(work, kind, card, mode, reload=False, edit=None):
    name = f"{kind}-{'edit' if edit else 'reload' if reload else 'plain'}"
    game, library = launch(work, name, card, mode)
    try:
        scene(game, kind)
        before = picture(game, work / f"{name}-before.png")
        if edit:
            base.swap(edit, library)
        ran, first, held = 0, None, 0
        if reload or edit:
            reply = game.call("reload")
            check(reply.get("reloaded"), f"{name}: the reload went through ({reply.get('ms')} ms)")
            if not edit:
                first, held = first_images(game, work, name, before)
                ran = HELD
        else:  # (the same vsyncs' images, for the reloaded game's after its hold)
            first = [picture(game, work / f"{name}-after-{i}.png") for i in range(HELD)]
            ran = HELD
        game.run(FRAMES - ran)
        state, vsync = base.state(game)
        image = picture(game, work / f"{name}.png")
        return state, vsync, image, first, held
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if os.environ.get("ROOD_ARCH") != "64":
        print("SKIP: the engine library is 64-bit only (run with ROOD_ARCH=64)")
        return 0
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    mode = int(os.environ.get("ROOD_RENDER_THREAD", "2"))
    base.build()
    work = pathlib.Path(os.environ.get("ROOD_OUT") or rood_rpc.OUT) / "engine_reload_render"
    base.shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    rood_rpc.BINARY = DEV / "rood_host"
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    os.environ["ROOD_SYMBOLS"] = str(DEV / "rood_host")
    card = work / "card1.mcd"
    base.save_copy(args.card, card)
    edit = edited_library(work)
    results = {}
    for kind in ("fight", "menu"):
        plain = play(work, kind, card, mode)
        reloaded = play(work, kind, card, mode, reload=True)
        results[kind] = (plain, reloaded)
        check(plain[1] == reloaded[1] and plain[0] == reloaded[0], f"{kind}: the state {FRAMES} vsyncs after a reload equals the game that never reloaded (vsync {plain[1]})")
        diff = int((np.abs(plain[2] - reloaded[2]).max(2) > 8).sum())
        check(diff == 0, f"{kind}: the picture after the reload equals the one without it ({diff} pixels differ)")
        after = [int((np.abs(a - b).max(2) > MATCH).sum()) for a, b in zip(plain[3][reloaded[4]:], reloaded[3][reloaded[4]:])]
        check(after and not any(after), f"{kind}: every image after the hold equals the game's that never reloaded ({after})")
    twice(work, card, mode)
    edited = play(work, "fight", card, mode, edit=edit)
    plain_image = results["fight"][0][2]
    diff = int((np.abs(plain_image - edited[2]).max(2) > 8).sum())
    check(diff > 1000, f"positive control: an engine edit shows after the reload ({diff} pixels differ)")
    # Ten reloads in a row.
    game, library = launch(work, "loop", card, mode)
    try:
        scene(game, "fight")
        pid = game.processes[0].pid
        resident = []
        for i in range(RELOADS):
            reply = game.call("reload")
            check(reply.get("reloaded"), f"reload {i + 1} of {RELOADS} (generation {reply.get('generation')}, {reply.get('ms')} ms)")
            game.run(30)
            resident.append(base.rss_mb(pid))
        growth = float(np.polyfit(np.arange(RELOADS), resident, 1)[0])
        check(growth < LEAK_LIMIT, f"resident memory after each reload {resident[0]:.0f} .. {resident[-1]:.0f} MB: {growth:.1f} MB per reload "
              f"({' '.join(f'{r:.0f}' for r in resident)})")
        text = (work / "loop.log").read_text(errors="replace")
        check("[crash]" not in text, "no crash in the log")
        # What the old library held is freed at its unload (engine_alloc.c, engine_host.c rood_alloc_release): the heap in use stops growing (it was
        # 3 MB a reload: lists, meshes, the Lua state of every generation stayed).
        use = [float(m) for m in re.findall(r"heap after the reload: ([0-9.]+) MB in use", text)]
        if check(len(use) >= RELOADS, f"the host reports the heap after each reload ({len(use)})"):
            grow = (use[-1] - use[3]) / (len(use) - 4)
            check(grow < 0.4, f"the heap in use after a reload: {use[3]:.1f} -> {use[-1]:.1f} MB: {grow:.2f} MB per reload")
            freed = re.findall(r"the old library's heap: (\d+) blocks \(([0-9.]+) MB\) freed, (\d+) kept", text)
            check(len(freed) >= RELOADS, f"every unload freed what the library held ({len(freed)}; {freed[-1] if freed else '-'})")
        if mode >= 1:
            starts, stops = text.count("renderer thread started"), text.count("renderer thread stopped")
            check(stops >= RELOADS and starts >= stops, f"every reload ended a renderer thread and the next started one ({starts} started, {stops} stopped)")
    finally:
        game.close()
    if base.failures:
        print(f"{len(base.failures)} check(s) failed")
        return 1
    print("PASS: engine_reload_render_smoke")
    return 0


if __name__ == "__main__":
    sys.exit(main())
