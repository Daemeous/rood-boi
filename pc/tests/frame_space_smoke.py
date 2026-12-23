#!/usr/bin/env python3
"""The game's writes by space (pc/src/gpu_hw.c pc_hw_space; pc/docs/plans/2026-12-22-t5-texture-space.md, A4 step 1): texture
space is what meets no frame in use (frames.c: a frame is in use from the game's first naming of it until vs_main_setFrames).
The renderer's target still takes every write; these cases hold what the later steps rely on.

    python3 pc/tests/frame_space_smoke.py

At the opening checkpoint, where only the game's two buffers are in use (RPC gpu_draw writes, RPC gpu_dump reads the target):
1. Census: 300 vsyncs of the opening's own play copy only within texture space (none touches a frame in use).
2. After many uploads all over texture space, a quad drawn in the buffer and copied out of it: the buffer keeps the quad and
   the copy has it; an image uploaded outside every frame's place and copied into the buffer shows there.
   The drawing area follows its frame: buffer 1's area set again after the buffers were made wider is clipped at its new place.
3. Widescreen: a copy out of the buffer makes a screen copy (a sprite sampling it at its place is a cover), and a copy in
   texture space over it ends it.
4. On Vulkan and OpenGL: a narrow image (a CLUT's width) uploaded over part of a stale cell (a quad drawn outside every frame),
   then sampled by a sprite (which reads the cell back): the texture memory and the sprite have the image, not the quad.
5. 64 bits, the engine library (build_boot.py --engine-library): after an RPC reload the renderer is sent the frames in use
   again (an upload into the buffer counts as a write to a frame).
"""
import os
import pathlib
import shutil
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import checkpoints  # noqa: E402
import rood_rpc  # noqa: E402

failures = []
RED = (255, 0, 0)
GREEN = 0x03E0  # (15-bit texel)
BUFFER = (0, 0, 320, 224)  # the drawing area the writes use (inside buffer 0 at any of the game's buffer sizes)


def check(ok, what):
    print(("ok:   " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def xy(x, y):
    return (x & 0xFFFF) | ((y & 0xFFFF) << 16)


def word_hex(words):
    return "".join(f"{w & 255:02x}{(w >> 8) & 255:02x}{(w >> 16) & 255:02x}{(w >> 24) & 255:02x}" for w in words)


def upload(game, x, y, w, h, texel):
    game.call("gpu_draw", texture_x=x, texture_y=y, texture_w=w, texture_h=h,
              texture=f"{texel & 255:02x}{texel >> 8:02x}" * (w * h))


def packet(game, words, area=BUFFER):
    return game.call("gpu_draw", area_x=area[0], area_y=area[1], area_w=area[2], area_h=area[3], offset_x=area[0],
                     offset_y=area[1], packet=word_hex(words))


def quad(x, y, w, h, rgb):
    return [0x28000000 | rgb[2] << 16 | rgb[1] << 8 | rgb[0], xy(x, y), xy(x + w, y), xy(x, y + h), xy(x + w, y + h)]


def copy(sx, sy, dx, dy, w, h):
    return [0x80 << 24, xy(sx, sy), xy(dx, dy), xy(w, h)]


def target(game, work):
    path = work / "target.ppm"
    game.call("gpu_dump", path=str(path))
    image = np.asarray(Image.open(path).convert("RGB")).astype(int)
    path.unlink()
    return image, image.shape[1] // 1024


def area_is(image, scale, x, y, w, h, rgb):
    """Every pixel of VRAM rectangle (x, y, w, h) of the target within 8 of rgb (one internal pixel in from each edge)."""
    part = image[y * scale + 1:(y + h) * scale - 1, x * scale + 1:(x + w) * scale - 1]
    return bool(part.size) and int(np.abs(part - np.array(rgb)).max()) <= 8


def sprite(tpage, u, v, w, h):
    return [0xE1000000 | tpage, 0x65808080, xy(0, 0), u | v << 8, w | h << 16]


def trace_lines(log, u, v, timeout=10.0):
    """The widescreen trace of the sprite sampling texels (u, v) of the page: the game writes its log on its own time, so this
    waits for the line rather than reading the log once."""
    marker = f"uv {u},{v}-"
    deadline = time.monotonic() + timeout
    while True:
        text = pathlib.Path(log).read_text(errors="replace")
        lines = [line for line in text.splitlines() if line.startswith("[widescreen trace] code 0x65") and marker in line]
        if lines or time.monotonic() > deadline:
            return lines
        time.sleep(0.1)


def static_cases(work):
    socket = f"/tmp/rood-frame-space-{os.getpid()}.sock"
    game = checkpoints.launch_at("opening", fast=True, socket_path=socket, log=work / "game.log",
                                 extra_env=checkpoints._base_env(work))
    try:
        # 1. Census of the opening's own writes.
        before = game.call("vram_stream")["spaces"]
        game.run(300)
        after = game.call("vram_stream")["spaces"]
        moved = {k: [a - b for a, b in zip(after[k], before[k])] for k in after}
        print(f"writes by space over 300 vsyncs (texture, frame[, between]): {moved}")
        check(sum(moved["copy"]) > 0 or sum(moved["upload"]) > 0, "the opening wrote VRAM while it played")
        check(moved["copy"][1] == 0 and moved["copy"][2] == 0, f"every copy stayed in texture space ({moved['copy']})")

        # 2. Many uploads over texture space (below the buffers, and right of them up to the top), then a copy out of the buffer.
        for i in range(80):
            upload(game, (i % 40) * 16, 300 + (i // 40) * 120, 4, 4, 0x7C00)
        upload(game, 960, 8, 4, 4, 0x7C00)
        packet(game, quad(16, 16, 32, 32, RED) + copy(16, 16, 650, 300, 32, 32))
        image, scale = target(game, work)
        check(area_is(image, scale, 16, 16, 32, 32, RED), "after 81 uploads in texture space, a copy out of the buffer leaves its quad")
        check(area_is(image, scale, 650, 300, 32, 32, RED), "and the copy's destination has it")

        # (and) An image in texture space outside every frame's place (x 320..512, y 256..512) copied into the buffer.
        upload(game, 400, 300, 32, 32, GREEN)
        packet(game, copy(400, 300, 64, 16, 32, 32))
        image, scale = target(game, work)
        check(area_is(image, scale, 64, 16, 32, 32, (0, 248, 0)),
              "an image uploaded to texture space and copied into the buffer shows there")

        # (and) The drawing area follows its frame's place: buffer 1 lies right of buffer 0, as wide as the buffers were made. Buffer 1's
        # area (local 0, 0, 256, 224) drawn, the buffers made 128 wider, the same local area set again (RPC gpu_draw: the frame holding
        # it looked up): the renderer clips at buffer 1's new place, not where the same frame and area lay before.
        width = game.value("vs_main_frames[0].w")
        wider = width + 128
        try:
            packet(game, quad(0, 0, 256, 224, RED), area=(width, 0, 256, 224))
            game.store("vs_main_frames[0].w", wider)
            game.store("vs_main_frames[1].w", wider)
            packet(game, quad(0, 0, 256, 224, (0, 0, 255)), area=(wider, 0, 256, 224))
            image, scale = target(game, work)
            check(area_is(image, scale, wider, 16, 256, 200, (0, 0, 255)),
                  f"buffer 1's area set again after the buffers were made wider ({width} -> {wider}) is drawn at its new place")
        finally:
            game.store("vs_main_frames[0].w", width)
            game.store("vs_main_frames[1].w", width)

        # 3. A screen copy ended by a copy in texture space (widescreen: a screen copy's sprite is a cover).
        game.call("graphics", widescreen=True)
        page_x, page_y = 640, 256
        tpage = (page_x // 64) | 1 << 4 | 2 << 7  # 15-bit texels
        control, d = (672, 464), (736, 464)  # (a sprite's read-back of stale cells ends screen copies too: the control comes last)
        game.call("graphics", widescreen_trace=8)
        packet(game, copy(0, 0, d[0], d[1], 32, 32))
        packet(game, copy(page_x, d[1], d[0], d[1], 32, 32))
        packet(game, sprite(tpage, d[0] - page_x, d[1] - page_y, 32, 32))
        after = trace_lines(game.log, d[0] - page_x, d[1] - page_y)
        packet(game, copy(0, 0, control[0], control[1], 32, 32))
        packet(game, sprite(tpage, control[0] - page_x, control[1] - page_y, 32, 32))
        before = trace_lines(game.log, control[0] - page_x, control[1] - page_y)
        check(after and not after[-1].endswith(": cover"),
              f"a copy in texture space over a copy of the screen ends it: a sprite sampling it is not a cover ({after[-1:]})")
        check(before and before[-1].endswith(": cover"), f"(control: one sampling a copy of the screen at its place is: {before[-1:]})")
    finally:
        game.close()


def stale_case(work, renderer):
    socket = f"/tmp/rood-frame-space-stale-{os.getpid()}.sock"
    game = checkpoints.launch_at("opening", fast=True, socket_path=socket, log=work / f"stale-{renderer}.log",
                                 extra_env=dict(checkpoints._base_env(work), ROOD_RENDERER=renderer))
    try:
        cell = (384, 320, 64, 16)  # (one stale cell, outside every frame's place)
        packet(game, quad(0, 0, 64, 16, RED), area=cell)
        upload(game, 400, 320, 16, 4, GREEN)
        tpage = (cell[0] // 64) | 1 << 4 | 2 << 7  # 15-bit texels, page 384,256
        packet(game, sprite(tpage, 400 - 384, 320 - 256, 16, 4))
        texels = game.call("texmem", x=400, y=320, w=16, h=4)["hex"]
        check(texels == f"{GREEN & 255:02x}{GREEN >> 8:02x}" * 64,
              f"{renderer}: a narrow upload over a stale cell stays in the texture memory after a sprite reads the cell back")
        image, scale = target(game, work)
        check(area_is(image, scale, 0, 0, 16, 4, (0, 248, 0)), f"{renderer}: and the sprite shows it")
    finally:
        game.close()


def reload_case(work):
    if os.environ.get("ROOD_ARCH") != "64":
        print("SKIP: the engine library is 64-bit only (run with ROOD_ARCH=64)")
        return
    import engine_reload_smoke as base
    base.build()
    library = work / "librood_engine.so"
    shutil.copyfile(base.DEV / "librood_engine.so", library)
    rood_rpc.BINARY = base.DEV / "rood_host"
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # (the split build's pinned layout differs from the static binary's snapshots)
    os.environ["ROOD_SYMBOLS"] = str(base.DEV / "rood_host")
    env = dict(checkpoints._base_env(work), ROOD_ENGINE_LIBRARY=str(library))
    game = checkpoints.launch_at("opening", fast=True, socket_path=f"/tmp/rood-frame-space-reload-{os.getpid()}.sock",
                                 log=work / "reload.log", extra_env=env)
    try:
        def frame_uploads():
            game.call("gpu_dump", path=str(work / "sync.ppm"))  # (the records applied)
            return game.call("vram_stream")["spaces"]["upload"][1]
        before = frame_uploads()
        upload(game, 140, 100, 16, 16, GREEN)
        check(frame_uploads() == before + 1, "before the reload, an upload into the buffer is a write to a frame")
        reply = game.call("reload")
        check(bool(reply.get("reloaded")), f"RPC reload swapped the library ({reply.get('generation')})")
        before = frame_uploads()
        upload(game, 100, 100, 16, 16, GREEN)
        check(frame_uploads() == before + 1, "after it, one is too (the new renderer was sent the frames in use)")
        image, scale = target(game, work)
        check(area_is(image, scale, 100, 100, 16, 16, (0, 248, 0)), "and the target has it")
    finally:
        game.close()


def main():
    work = pathlib.Path(os.environ.get("ROOD_OUT") or rood_rpc.OUT) / "frame_space"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    static_cases(work)
    for renderer in ("vulkan", "gl"):
        stale_case(work, renderer)
    reload_case(work)
    if failures:
        print(f"{len(failures)} check(s) failed")
        return 1
    print("all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
