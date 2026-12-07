#!/usr/bin/env python3
"""Text without a box fading out (BATTLE 5BF94.c _renderTextImmediate; ROOD_PC:
pc/src/gpu_hw.c pc_hw_opacity_packets).

A text box of type 0 (text with no bubble: narration) closes by fading its
text out, and one of type 6 draws its text that way all the time: the game
reads the box's rectangle of the frame buffer back, blends the glyphs into it
on the CPU and uploads it again. With the hardware renderer that frame buffer
is the PS1-resolution mirror, so the upload used to put a pixelated
rectangle of an older picture over the scene, the old text faintly inside in
the original font. Now the text is drawn as glyph sprites at the fading
opacity.

The opening's first talk bubble (checkpoint first_bubble), made type 0 by an
RPC write once it has settled, then closed (Circle until it does), with the
settings of the report (ui_upscale mmpx, ui_text font, ui_text_overlay auto,
widescreen, aa msaa2+fxaa) in a 1280 x 720 window. In the internal-resolution
composed target (RPC gpu_dump) inside the box's rectangle (the displayed frame buffer), the
share of scale x scale blocks of one exact colour (an upload of PS1 pixels:
every block):
  - while it closes stays near the open frame's (BLOCK_SLACK), with the text
    fading: the first closing frame differs from the frame after it closed
    nearly as much as the open frame does (its text is drawn whole), the last
    much less;
  - the same with ui_text original (the PS1's glyphs: opacity without
    distance texels, drawn into the target), and at internal resolution 2
    (font text held for the window's resolution: ui_text_overlay; the dump
    bakes it);
  - a box of type 6 (that path every frame): no rectangle, its text drawn;
  - ROOD_OPACITY_2D=0 (the game's read-back and upload, a session of its
    own): the check sees the rectangle (BLOCK_BUG and more).

  - a field message box (CAUTION: "No target in range!", a band box: its text fades out as it closes and its band shrinks back down the
    screen) closing, on a simulated 144 Hz display (ROOD_PRESENT_SIM_HZ), render thread 2, in 1440x1080, 1920x1080, 2520x1080 and 1760x1216 windows: the bottom of the picture (text and band) changes on
    at least 0.9 of the adjacent image pairs of the close with interp_ui_text 1, and not with it 0 (the game's own steps), the game's memory
    the same in both runs.

    python3 pc/tests/text_fade_smoke.py [--out DIR] [--card CARD] [--skip-caution]
"""
import argparse
import os
import pathlib
import shutil
import struct
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, RpcError  # noqa: E402
from checkpoints import launch_at  # noqa: E402

BLOCK_SLACK = 0.15    # closing: at most this much more of the rectangle in uniform blocks than when open
BLOCK_BUG = 0.8       # the upload: (nearly) every block uniform
SETTINGS = "ui_upscale mmpx\nui_text font\nui_text_overlay auto\nwidescreen 1\naa msaa2+fxaa\n"

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


class Session:
    def __init__(self, out, name, env):
        self.out = out / name
        self.out.mkdir(parents=True, exist_ok=True)
        settings = self.out / "settings.cfg"
        settings.write_text(SETTINGS)
        self.game = launch_at("first_bubble", log=self.out / "game.log",
                              socket_path=f"/tmp/rood-text-fade-{name}-{os.getpid()}.sock",
                              extra_env={"ROOD_SETTINGS": str(settings), "ROOD_WINDOW": "1280x720", **env})
        self.base = "vs_battle_textBoxes[0]"  # (box 0)

    def box(self):
        g, b = self.game, self.base  # (the members by name: the box holds a host pointer)
        return {"flags": g.value(b + ".flags"), "x": g.value(b + ".x"), "y": g.value(b + ".y"),
                "state": g.value(b + ".state"), "duration": g.value(b + ".unk22"),
                "w": g.value(b + ".charsPerLine") * 12 + 10, "h": g.value(b + ".lineCount") * 13 + 4}

    def settle(self):
        """Until box 0 is open and settled (its text printing)."""
        for _ in range(400):
            b = self.box()
            if b["state"] > 0 and b["state"] == b["duration"] + 1:
                return b
            self.game.run(2)
        raise RpcError("the opening's first bubble did not open")

    def retype(self, kind):
        b = self.box()
        self.game.store(self.base + ".flags", (b["flags"] & ~0xF) | kind)

    def dump(self, name):
        """The selected composed image and the origin of its display rectangle."""
        path = self.out / f"{name}.ppm"
        image = self.game.call("gpu_dump", path=str(path), composed=True)
        im = np.asarray(Image.open(path)).astype(np.int32)
        path.unlink()
        return im, image["display"][:2]

    def redraw(self):
        """Back to the mark; both frame buffers drawn again (a rewind leaves the target VRAM's upload)."""
        self.game.rewind()
        self.game.run(8)

    def close(self):
        self.game.close()


def crop(frame, b, k):
    """The box's rectangle (PS1 pixels) in the frame buffer the dump displays, at scale k."""
    im, (display_x, display_y) = frame
    x, y = b["x"] + display_x, b["y"] + display_y
    return im[y * k:(y + b["h"]) * k, x * k:(x + b["w"]) * k]


def blocks(frame, b, k):
    """The share of k x k blocks (the PS1 pixels) inside the box of one exact colour."""
    c = crop(frame, b, k).reshape(b["h"], k, b["w"], k, 3)
    return float(((c.max(axis=(1, 3)) - c.min(axis=(1, 3))).max(axis=-1) == 0).mean())


def diff(a, c, b, k):
    return float(np.abs(crop(a, b, k) - crop(c, b, k)).mean())


def bright(frame, b, k):
    """Pixels of near-white ink (the text) inside the box."""
    return int((crop(frame, b, k).min(axis=-1) > 170).sum())


def close_box(s):
    """Circle until box 0 closes; the target at each closing vsync, and once it has closed."""
    frames = []
    for i in range(900):
        if i % 30 == 0 and not frames:
            s.game.call("input", buttons=["circle"], vsyncs=3)
        b = s.box()
        if b["state"] < 0:
            frames.append(s.dump(f"closing{len(frames):02d}"))
        elif frames:
            return frames, s.dump("closed")
        s.game.run(1)
    raise RpcError(f"box 0 did not close ({len(frames)} closing frames seen)")


def fade_case(s, b, k):
    """Box 0 (type 0) closing from the mark: the rectangle and the fade."""
    s.redraw()
    opened = s.dump("open")
    frames, closed = close_box(s)
    base = blocks(opened, b, k)
    worst = max(blocks(f, b, k) for f in frames)
    d_open = diff(opened, closed, b, k)
    d_first = diff(frames[0], closed, b, k)
    d_last = diff(frames[-1], closed, b, k)
    return base, worst, d_open, d_first, d_last, len(frames)


CAUTION_STEP = 0.1  # (the ramp's slope is a few tenths of a level an image over the picture's bottom)
CAUTION_AT_LEAST = 0.9  # the share of adjacent image pairs that change while the CAUTION box closes at 144 Hz
CAUTION_OFF_AT_MOST = 0.6  # the control: the game's own steps change 0.2 to 0.5 of them


def caution_run(out, card, switch, window, wide):
    """The attack with no target in reach (a CAUTION box over the field), then its close at 144 Hz: the images of the close, cropped to the
    bottom of the picture (the text and the band), and the game's memory hashes."""
    import present_steps as PS
    os.environ["ROOD_WINDOW"] = window
    r = PS.Run(out, card, 144.0, True, checkpoint="save_room", tag=f"caution_{window}_{switch}",
               settings=f"interp_ui_text {switch}\nwidescreen {wide}\naspect {'0' if wide else '4:3'}\n")
    try:
        g = r.g
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(30)
        g.press("circle", vsyncs=3, settle=40)  # the weapon drawn
        g.run(100)
        g.press("circle", vsyncs=3, settle=10)  # attack: no target in reach
        g.run(50)

        def band_box():
            for i in range(8):  # (the band box: type 4, open)
                if g.value(f"vs_battle_textBoxes[{i}].state") > 0 and g.value(f"vs_battle_textBoxes[{i}].flags") & 7 == 4:
                    return i
            return None

        box = band_box()
        if box is None:
            raise RpcError("no message box (type 4) opened for the attack with no target")
        action = lambda: (g.press("circle", vsyncs=2, settle=0), g.run(60))
        frames = PS.burst(g, "caution", int(PS.COUNT * 1.5), action, r.dir)
        frames = [f[int(0.70 * f.shape[0]):] for f in frames]
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


CAUTION_WINDOWS = [("1440x1080", 0), ("1920x1080", 1), ("2520x1080", 1), ("1760x1216", 1)]  # (window, widescreen)


def caution_closing(out, card):
    for window, wide in CAUTION_WINDOWS:
        caution_closing_at(out, card, window, wide)


def caution_closing_at(out, card, window, wide):
    import present_steps as PS
    on, on_state = caution_run(out, card, 1, window, wide)
    off, off_state = caution_run(out, card, 0, window, wide)
    # The box's own close is the ramp from the dark band (its low) to the picture: until the first image that repeats the one before. The
    # field's lighting returning after it steps at the game's frames (slice 2 of the fade sweep makes it a ramp too), so both runs are cut there.
    mean = [float(f.astype("float32").mean()) for f in on]
    low = mean.index(min(mean))
    end = next((i for i in range(low, len(mean) - 1) if abs(mean[i + 1] - mean[i]) < 0.02), len(mean) - 1)
    on, off = on[:end + 1], off[:end + 1]
    r_on, mean_on = PS.luma_series(on, 144.0, CAUTION_STEP)
    r_off, mean_off = PS.luma_series(off, 144.0, CAUTION_STEP)
    (out / f"caution_series_{window}.txt").write_text("on  " + " ".join(f"{x:.2f}" for x in mean_on) + "\noff " + " ".join(f"{x:.2f}" for x in mean_off) + "\n")
    print(f"  CAUTION box closing {window}: the bottom of the picture changes on {r_on.get('changing')} of the image pairs with interp_ui_text 1, "
          f"{r_off.get('changing')} with 0 ({len(on)}, {len(off)} images)", flush=True)
    check(len(on) >= 20 and len(off) >= 20, f"CAUTION closing {window}: both runs gave their images of the close ({len(on)}, {len(off)})")
    check(on_state == off_state, f"CAUTION closing {window}: the game's memory is the same with and without the in-between images")
    check(r_on.get("changing") is not None and r_on["changing"] >= CAUTION_AT_LEAST,
          f"CAUTION closing {window}: its text and band change on every image ({r_on.get('changing')}, at least {CAUTION_AT_LEAST})")
    check(r_off.get("changing") is not None and r_off["changing"] <= CAUTION_OFF_AT_MOST,
          f"CAUTION closing {window}, interp_ui_text 0: the game's own steps ({r_off.get('changing')}, at most {CAUTION_OFF_AT_MOST})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    ap.add_argument("--skip-caution", action="store_true")
    ap.add_argument("--only-caution", action="store_true")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "text_fade"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)

    if args.only_caution:
        caution_closing(out, args.card)
        print(f"{len(failures)} failure(s)" if failures else "text_fade_smoke: all checks passed")
        return 1 if failures else 0
    s = Session(out, "fix", {})
    try:
        if not s.game.call("graphics").get("hardware"):
            print("skip: the software renderer draws this as the game does (no hardware renderer)")
            return 0
        s.settle()
        s.retype(0)
        s.game.run(40)
        s.game.mark()
        b = s.box()
        print(f"box 0: type 0 at {b['x']},{b['y']} {b['w']} x {b['h']}, closing over {b['duration']} frames")
        cases = [("font", {}), ("original", {"ui_text": "original"}), ("overlay", {"ui_text": "font", "scale": 2})]
        for name, graphics in cases:
            if graphics:
                s.game.call("graphics", **graphics)
            k = s.game.call("graphics")["scale"]
            before = s.game.call("ui_text")["overlay"]["presented"]
            base, worst, d_open, d_first, d_last, n = fade_case(s, b, k)
            check(worst <= base + BLOCK_SLACK,
                  f"{name} ({k}x): no PS1-resolution rectangle while the text fades ({n} frames): at most "
                  f"{worst:.2f} of the box in uniform blocks (open {base:.2f})")
            check(d_first >= 0.6 * d_open and 0 < d_last <= 0.6 * d_first,
                  f"{name}: the text fades out (difference from the closed frame: open {d_open:.2f}, "
                  f"first closing {d_first:.2f}, last {d_last:.2f})")
            if name == "overlay":
                after = s.game.call("ui_text")["overlay"]["presented"]
                check(after > before, f"overlay: text was held for the window's resolution ({after - before} "
                                      f"triangles presented)")
        s.game.call("graphics", ui_text="font", scale=4)
        k = s.game.call("graphics")["scale"]
        # Type 6: the text drawn through that path every frame.
        s.redraw()
        opened = s.dump("open6")
        s.retype(6)
        s.game.run(6)
        six = s.dump("type6")
        base, worst = blocks(opened, b, k), blocks(six, b, k)
        ink, ink6 = bright(opened, b, k), bright(six, b, k)
        check(worst <= base + BLOCK_SLACK and ink > 0 and ink6 >= 0.5 * ink,
              f"type 6: its text drawn without a rectangle ({worst:.2f} uniform, open {base:.2f}; ink {ink6} "
              f"pixels, open {ink})")
    finally:
        s.close()

    s = Session(out, "off", {"ROOD_OPACITY_2D": "0"})
    try:
        s.settle()
        s.retype(0)
        s.game.run(40)
        s.game.mark()
        k = s.game.call("graphics")["scale"]
        base, worst, *_ = fade_case(s, s.box(), k)
        check(worst >= BLOCK_BUG and worst > base + 2 * BLOCK_SLACK,
              f"ROOD_OPACITY_2D=0 (the game's upload): the check sees the rectangle ({worst:.2f} of the box in "
              f"uniform blocks, open {base:.2f})")
    finally:
        s.close()

    if not args.skip_caution and pathlib.Path(args.card).exists():
        os.environ.setdefault("ROOD_ARCH", "64")
        caution_closing(out, args.card)

    print(f"{len(failures)} failure(s)" if failures else "text_fade_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
