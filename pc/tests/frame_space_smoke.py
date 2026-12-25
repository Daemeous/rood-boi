#!/usr/bin/env python3
"""The game's writes by space (pc/src/gpu_hw.c pc_hw_space; pc/docs/plans/2026-12-22-t5-texture-space.md, A4 step 1): texture
space is what meets no frame in use (frames.c: a frame is in use from the game's first naming of it until vs_main_setFrames).
Texture space is the texture memory's alone (step 6): the target takes writes there only where frames are in use, and nothing reads
texture space from it. The game runs with ROOD_SPACE_CHECK=1 (a draw or a fill without pixels in texture space stops it).

    python3 pc/tests/frame_space_smoke.py

At the opening checkpoint, where only the game's two buffers are in use (RPC gpu_draw writes, RPC gpu_dump reads the target, and
the texture memory where no frame is in use):
1. Census: 300 vsyncs of the opening's own play copy only within texture space (none touches a frame in use).
2. After many uploads all over texture space, a quad drawn in the buffer and copied out of it: the buffer keeps the quad and
   the copy has it; an image uploaded outside every frame's place and copied into the buffer shows there.
   The drawing area follows its frame: buffer 1's area set again after the buffers were made wider is clipped at its new place.
3. Widescreen: a copy out of the buffer makes a screen copy (a sprite sampling it at its place is a cover), and a copy in
   texture space over it ends it.
   Recorded ops are filed under the frame the game named for the drawing area (one sharing buffer 0's place, one whose corner lies
   in buffer 1), and a batch's texels under the frame the game decided where it drew them (the drawing area's first, else the first
   in use that holds them: an area named after it, before the batch is flushed, does not change that); after an in-process rewind the
   filing is a fresh run's from the same state. Texels whole in one frame though their corner lies in another (x 600..680: buffer 1 and the
   title menu's frame overlap) are filed under the one that holds them.
   A draw still batched when its frame leaves use (the title menu's frame, the buffers alone again) is drawn with the frames it
   came before, and the texture memory has it.
   A frame drawn in whose place does not line up with the 64 x 16 stale cells (the title's copyright line) leaves no stale cell
   when it leaves use.
   In a game of its own (nothing dumped first): a sprite sampling texels the game put in texture space, after a fill over part
   of them, is redrawn as it was drawn live (a replay reads no texture space from its target).
4. On Vulkan and OpenGL, without the check: a narrow image (a CLUT's width) uploaded over part of a cell a quad was drawn into
   outside every frame, then sampled by a sprite: the texture memory and the sprite have the image, not the quad (the target's
   texels there are unused: never read back). With the check, that quad stops the game, naming it.
5. Over the target's corner (it reaches only to the far corner of the frames in use): a StoreImage and a copy whose rectangles cross
   a frame's edge into texture space have the pixels drawn in the frame.
6. 64 bits, the engine library (build_boot.py --engine-library): after an RPC reload the renderer is sent the frames in use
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
FRAME_0, FRAME_1, COPYRIGHT, SAVE_0, TITLE_MENU = 0, 1, 3, 4, 8  # frame ids (frames.h): the buffers, the title's copyright line, the save
# screen's buffer, the title menu's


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
                                 extra_env=base_env(work))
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

        # (and) A frame going out of use with a draw in it still batched (RPC gpu_draw then_reset: vs_main_setFrames's reset in the same
        # stream; before widescreen, which places 2D elsewhere): the draw is drawn with the frames it came before (no CHECK stop), and
        # what only the target held there is read back into the texture memory as its place leaves use.
        qx, qy = 200, 300  # (the title menu's frame at 512, 0: x 712, y 300, outside the buffers)
        game.call("gpu_draw", offset_x=0, offset_y=0, area_x=0, area_y=0, then_reset=True, frame=TITLE_MENU, area_w=512, area_h=480,
                  packet=word_hex(quad(qx, qy, 32, 32, RED)))
        words = bytes.fromhex(game.call("texmem", x=512 + qx + 4, y=qy + 4, w=24, h=24)["hex"])
        texels = {(words[i] | words[i + 1] << 8) & 0x7FFF for i in range(0, len(words), 2)}
        check(texels == {0x001F},
              f"a draw still batched when its frame leaves use is drawn, and the texture memory has it ({sorted(texels)[:4]})")
        # (and) A frame drawn in leaves no stale cell behind when it leaves use (RPC render_stats stale_outside: the stale cells meeting no
        # frame in use), though its place does not line up with the 64 x 16 cells: the title's copyright line, 678, 376 180 x 24.
        game.call("gpu_draw", offset_x=0, offset_y=0, area_x=0, area_y=0, then_reset=True, frame=COPYRIGHT, area_w=180, area_h=24,
                  packet=word_hex(quad(0, 0, 180, 24, RED)))
        outside = game.call("render_stats")["stale_outside"]
        check(outside == 0, f"a frame drawn in whose place does not line up with the cells leaves no stale cell when it leaves use ({outside})")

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

        # (and) The renderer files a recorded op under the frame the game named for its drawing area (RPC gpu_draw frame; RPC graphics
        # recorded_areas and recorded_sampled: the newest game frame's ops by frame, [none, frame 0, ...]), and what a batch samples
        # under the frame decided where it was drawn: the save screen's buffer shares buffer 0's place, and the title menu's frame
        # (x 512, 512 x 480) begins inside buffer 1, which does not hold it whole.
        def newest_ops(game, *draws):
            """Draws in frames, one RPC gpu_draw (frame) each, then the most ops by frame of the newest recordings over the vsyncs
            after (the frame drawn in closes at a vsync's end; the game's own frames close too). A reading the same as the one before
            the draws is the recording from before them (right after a rewind, until the renderer has taken the restored state)."""
            def reading():
                reply = game.call("graphics")
                return reply["recorded_areas"], reply["recorded_sampled"]
            before = reading()
            for draw in draws:
                game.call("gpu_draw", offset_x=0, offset_y=0, area_x=0, area_y=0, **draw)
            areas, sampled, readings = [0] * 10, [0] * 10, []
            for _ in range(4):
                game.run(1)
                now = reading()
                if now != before:
                    readings.append(now)
                    areas = [max(a, b) for a, b in zip(areas, now[0])]
                    sampled = [max(a, b) for a, b in zip(sampled, now[1])]
            return areas, sampled, readings

        def in_frame(frame, w, h, words):
            return dict(frame=frame, area_w=w, area_h=h, packet=word_hex(words))

        areas, _, _ = newest_ops(game, in_frame(SAVE_0, 320, 224, quad(8, 8, 16, 16, RED)))
        check(areas[1 + SAVE_0] > 0, f"a draw in the save screen's buffer is filed under it, not buffer 0 ({areas})")
        # (one draw: the save screen's buffer, then buffer 0's area at the same place, a quad in each)
        _, _, readings = newest_ops(game, dict(in_frame(SAVE_0, 320, 224, quad(8, 8, 16, 16, RED)), then_frame=FRAME_0, then_area_w=320,
                                               then_area_h=224, then_packet=word_hex(quad(8, 8, 16, 16, RED))))
        ours = [r[0] for r in readings if sum(r[0]) == 2]
        check(bool(ours) and ours[0][1 + SAVE_0] == 1 and ours[0][1 + FRAME_0] == 1,
              f"two areas at the same place in two frames are two ops, one under each ({ours[:1] or readings})")
        # (one draw, so one recording of its own: the sprite's batch is still open when buffer 1's area is named after it, and flushed by
        # the quad drawn there)
        _, _, readings = newest_ops(game, dict(in_frame(TITLE_MENU, 512, 480, quad(8, 8, 16, 16, RED) + sprite(8 | 2 << 7, 0, 0, 32, 32)),
                                               then_frame=FRAME_1, then_area_w=320, then_area_h=224,
                                               then_packet=word_hex(quad(8, 8, 16, 16, RED))))
        ours = [r for r in readings if r[0][1 + FRAME_1] == 1 and r[0][1 + TITLE_MENU] == sum(r[0]) - 1]  # (its own: nothing else in it)
        areas, sampled = ours[0] if ours else ([], [0] * 10)
        check(bool(ours) and areas[1 + TITLE_MENU] >= 2,
              f"draws in the title menu's frame are filed under it, though its corner lies in buffer 1 ({areas or readings})")
        check(sampled[1 + TITLE_MENU] > 0 and sampled[1 + FRAME_1] == 0,
              f"a sprite sampling the title menu's frame where buffer 1 lies too samples the frame it is drawn in, "
              f"not buffer 1 named before its batch was flushed ({sampled})")

        # (and) Texels across where buffer 1 ends (x 600..680) lie whole in the title menu's frame, which overlaps it: filed under that frame
        # (the frame holding them whole is looked for among all in use, not only the one at their corner).
        _, _, readings = newest_ops(game, in_frame(FRAME_0, 320, 224, sprite(9 | 2 << 7, 24, 0, 80, 32)))
        ours = [r[1] for r in readings if r[0][1 + FRAME_0] == sum(r[0]) <= 2]  # (its own: nothing else in it)
        check(bool(ours) and ours[0][1 + TITLE_MENU] > 0 and ours[0][0] == 0,
              f"a sprite sampling x 600..680 is filed under the title menu's frame, not texture space ({ours[:1] or readings})")

        # (and) The same state twice: rewound to in process after the title menu's frame was drawn into, and launched afresh from a save
        # state of it. A sprite in buffer 0 sampling where buffer 1 and the title menu's frame both lie is filed the same in both.
        probe = in_frame(FRAME_0, 320, 224, sprite(8 | 2 << 7, 0, 0, 32, 32))
        snap = work / "frame-space.state"
        game.mark()
        game.call("snapshot", action="save", path=str(snap))
        deadline = time.monotonic() + 60
        while not snap.exists() and time.monotonic() < deadline:
            time.sleep(0.1)
        game.call("gpu_draw", offset_x=0, offset_y=0, area_x=0, area_y=0, **in_frame(TITLE_MENU, 512, 480, quad(8, 8, 16, 16, RED)))
        game.rewind()  # (the title menu's frame named last of all before it)
        _, rewound, _ = newest_ops(game, probe)
    finally:
        game.close()
    fresh_game = rood_rpc.Game.launch(snapshot=snap, fast=True, log=work / "game-fresh.log", extra_env=base_env(work),
                                      socket_path=f"/tmp/rood-frame-space-fresh-{os.getpid()}.sock")
    try:
        _, fresh, _ = newest_ops(fresh_game, probe)
    finally:
        fresh_game.close()
    pick = [1 + FRAME_1, 1 + TITLE_MENU]
    check([rewound[i] for i in pick] == [fresh[i] for i in pick] and sum(fresh[i] for i in pick) > 0,
          f"after a rewind the sprite's texels are filed as in a fresh run from the same state (buffer 1, title menu: "
          f"rewound {[rewound[i] for i in pick]}, fresh {[fresh[i] for i in pick]})")


def base_env(work, **more):
    return {**checkpoints._base_env(work), "ROOD_SPACE_CHECK": "1", **more}


CELL = (384, 320, 64, 16)  # (one cell outside every frame's place)


def corner_case(work):
    """Reads over the target's corner: the target reaches only to the far corner of the frames in use, and a copy's source or a
    StoreImage may cross a frame's edge into texture space past it. The frame's part, drawn on the target alone (stale), is read
    from the target; the rest is the texture memory's."""
    game = checkpoints.launch_at("opening", fast=True, socket_path=f"/tmp/rood-frame-space-corner-{os.getpid()}.sock",
                                 log=work / "corner.log", extra_env=base_env(work))
    try:
        w, h = game.value("vs_main_frames[0].w"), game.value("vs_main_frames[0].h")
        # A StoreImage over buffer 0's bottom edge (the corner's y): its first 8 rows are the quad's.
        packet(game, quad(16, h - 8, 32, 8, RED), area=(0, 0, w, h))
        words = bytes.fromhex(game.call("texmem", x=16, y=h - 8, w=32, h=24, store=True)["hex"])
        texels = [(words[i] | words[i + 1] << 8) & 0x7FFF for i in range(0, len(words), 2)]
        check(set(texels[:32 * 8]) == {0x001F},
              f"a StoreImage over the target's corner (y {h - 8}..{h + 16}) has the quad drawn in the frame ({sorted(set(texels[:32 * 8]))[:4]})")
        # A copy out of buffer 1's right edge (the corner's x) into texture space: the destination has the quad.
        blue = (0, 0, 255)
        packet(game, quad(w - 16, 40, 16, 16, blue) + copy(2 * w - 16, 40, 400, 330, 32, 16), area=(w, 0, w, h))
        words = bytes.fromhex(game.call("texmem", x=400, y=330, w=16, h=16)["hex"])
        texels = {(words[i] | words[i + 1] << 8) & 0x7FFF for i in range(0, len(words), 2)}
        check(texels == {0x7C00}, f"a copy whose source crosses the target's corner (x {2 * w - 16}..{2 * w + 16}) carries the quad ({sorted(texels)[:4]})")
    finally:
        game.close()


def replay_case(work):
    game = checkpoints.launch_at("opening", fast=True, socket_path=f"/tmp/rood-frame-space-replay-{os.getpid()}.sock",
                                 log=work / "replay.log", extra_env=base_env(work))
    try:
        # A replay reads no texture space from its target: a fill (the game's ClearImage, RPC gpu_draw fill) in texture space over
        # part of texels the game put there long before (never in the replay target), then a sprite in the buffer sampling them (a
        # sample of what an earlier op drew: the replay's capture, op_feedback). Widescreen off: the sprite lies where it is drawn. The
        # redrawn frame (RPC ui_upscale redraw) equals the live one over the sprite, which changed the picture there. A game of its own:
        # nothing dumped the target before (a dump fills the target's unused texels from the texture memory, which the replay's opening
        # would then copy).
        game.call("graphics", widescreen=False)
        places = game.call("vram_stream")["frames"]
        best = None
        for by in range(256, 480, 32):
            for bx in range(320, 1024, 64):
                if any(bx < x + w and x < bx + 32 and by < y + h and y < by + 32 for x, y, w, h in places):
                    continue
                block = bytes.fromhex(game.call("texmem", x=bx, y=by, w=32, h=32)["hex"])
                distinct = len({block[i:i + 2] for i in range(0, len(block), 2)})
                if best is None or distinct > best[0]:
                    best = (distinct, bx, by)
        distinct, bx, by = best
        check(distinct > 16 and not any(bx < x + w and x < bx + 32 and by < y + h and y < by + 32 for x, y, w, h in places),
              f"the sampled texels ({bx},{by} 32x32, {distinct} values) lie outside every frame in use ({places})")
        game.call("ui_upscale", redraw=str(work / "before.ppm"))  # (not a dump: see above)
        before = np.asarray(Image.open(work / "before.ppm").convert("RGB")).astype(int)
        game.call("gpu_draw", area_x=0, area_y=0, area_w=320, area_h=224, offset_x=0, offset_y=0, fill=[bx, by, 16, 16, 255, 0, 0],
                  packet=word_hex(sprite((bx // 64) | 1 << 4 | 2 << 7, bx % 64, by - 256, 32, 32)))
        live, scale = target(game, work)
        game.call("ui_upscale", redraw=str(work / "redraw.ppm"))
        redrawn = np.asarray(Image.open(work / "redraw.ppm").convert("RGB")).astype(int)
        sprite_rect = (slice(0, 32 * scale), slice(0, 32 * scale))
        changed = int((np.abs(live[sprite_rect] - before[sprite_rect]).max(axis=2) > 8).sum())
        apart = int((np.abs(live[sprite_rect] - redrawn[sprite_rect]).max(axis=2) > 8).sum())
        check(changed > (32 * scale) ** 2 // 2 and area_is(live, scale, 0, 0, 16, 16, (248, 0, 0)),
              f"the sprite changed the live picture where it is drawn ({changed} of {(32 * scale) ** 2} pixels) and shows the fill")
        check(apart == 0, f"a sprite sampling texture space after a fill there is redrawn as drawn live ({apart} pixels apart)")
    finally:
        game.close()


def stale_case(work, renderer):
    socket = f"/tmp/rood-frame-space-stale-{os.getpid()}.sock"
    game = checkpoints.launch_at("opening", fast=True, socket_path=socket, log=work / f"stale-{renderer}.log",
                                 extra_env=base_env(work, ROOD_RENDERER=renderer, ROOD_SPACE_CHECK="0"))
    try:
        cell = CELL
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
    log = work / f"checked-{renderer}.log"
    game = checkpoints.launch_at("opening", fast=True, socket_path=socket, log=log,
                                 extra_env=base_env(work, ROOD_RENDERER=renderer))
    try:
        try:
            packet(game, quad(0, 0, 64, 16, RED), area=CELL)
            game.call("gpu_dump", path=str(work / "checked.ppm"))  # (the records applied)
            stopped = False
        except rood_rpc.RpcError:
            stopped = True
        text = log.read_text(errors="replace")
        check(stopped and "[hw] CHECK: a draw at 384,320 64x16 reaches texture space" in text,
              f"{renderer}: with ROOD_SPACE_CHECK=1 a draw outside every frame stops the game, naming it")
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
    env = base_env(work, ROOD_ENGINE_LIBRARY=str(library))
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
    corner_case(work)
    replay_case(work)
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
