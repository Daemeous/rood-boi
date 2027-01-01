#!/usr/bin/env python3
"""The title's fade-out after Continue / New Game matches the original frame
by frame (no black box over the menu panel, no backdrop left unfaded).

    python3 pc/tests/title_fade_smoke.py [--card pc/build/test-saves] [--out DIR]

TITLE vs_title_exec leaves the title by drawing a full-screen subtractive
tile (8, 8, 8) 64 times over a picture it no longer redraws, so everything
on screen darkens together. The hardware renderer recognises that tile as
a screen fade (gpu_hw.c BLEND_FADE: it subtracts from the 2D under it, and
the presenter fades the lit 3D after lighting). The title's backdrop is no
2D draw but an uploaded image (LoadImage over a ClearImage: far depth), so
in 4:3 the fade skipped it: the backdrop kept its full brightness while the
menu panel, redrawn as 2D sprites every menu frame, went black (a black
rectangle under the fading CONTINUE).

The soft reset (the chord, in a room) is checked the same way at its own steps, and for the game's saved state (RPC snapshot hash, encoded: the same wherever a run placed its heap) at the display's rate and at the game's.

Frame-exact check, from the title checkpoint (Start on the default item:
Continue with a card, New Game without), every few vsyncs through the fade:
the presented image against the game's own display
(RPC screenshot: the game's VRAM, as the original shows it), in blocks of 1/16 of
the picture height. No block may be black where the original is lit (the
box), nor lit where the original has faded (the unfaded backdrop).
  - 4:3 with the user's anti-aliasing (MSAA 8 + FXAA): the case that broke;
  - 16:9: the picture is laid out differently from the 4:3 original, so its
    overall brightness must fall as the original's does (mean luminance
    relative to the title frame, within 0.1).
--out keeps frames (game imagery: keep it out of git)."""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402

STEPS = (1, 2, 4, 6, 9, 12, 16, 20, 25, 30, 36, 44)  # vsyncs after the press (the fade: 64)
RESET_STEPS = (3, 5, 7, 9, 11)  # vsyncs after the soft reset chord (main.c _drawResetFade: 12 draws of a step of 24)
RESET_CHORD = ["start", "select", "l1", "l2", "r1", "r2"]
BLOCKS = 16  # blocks per picture height


def load(path):
    return np.asarray(Image.open(path).convert("L"), dtype=np.float32)


def compare_43(hw, ref):
    """(blocks black where the original is lit, blocks lit where it is not)."""
    h, w = hw.shape
    r = np.asarray(Image.fromarray(ref).resize((w, h), Image.BILINEAR), dtype=np.float32)
    bs = h // BLOCKS
    dark = bright = 0
    for y in range(0, h - bs + 1, bs):
        for x in range(0, w - bs + 1, bs):
            rb, hb = r[y:y + bs, x:x + bs].mean(), hw[y:y + bs, x:x + bs].mean()
            dark += rb > 20 and hb < rb * 0.25
            bright += hb > rb * 2 + 10
    return dark, bright


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", default=str(OUT / "test-card1.mcd"))
    ap.add_argument("--out")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "title_fade"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = pathlib.Path(args.card)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def run_case(name, widescreen, window, settings):
        work = out / name
        work.mkdir()
        (work / "settings.cfg").write_text("".join(f"{k} {v}\n" for k, v in settings.items()))
        cards = []
        if card.exists():
            cards = [work / "card.mcd"]
            save_copy(card, cards[0])
        env = {"ROOD_WINDOW": window, "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
               "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_OUT": str(work)}
        game = launch_at("title", card=cards[0] if cards else None, log=work / "game.log", extra_env=env,
                         fast=True, socket_path=f"/tmp/rood-titlefade-{os.getpid()}.sock")
        frames = []
        try:
            game.call("graphics", widescreen=widescreen, interpolate=False)
            game.run(8)

            def capture(label):
                ppm = work / f"{label}.ppm"
                ppm.unlink(missing_ok=True)
                game.call("present_dump", path=str(ppm))
                if not rood_rpc.wait_for_file(ppm, 20):
                    raise rood_rpc.RpcError("no frame presented")
                hw = load(ppm)
                ppm.unlink()
                ref_ppm = work / f"{label}-ref.ppm"
                game.call("screenshot", path=str(ref_ppm.resolve()))
                ref = np.asarray(Image.open(ref_ppm).convert("L"))
                ref_ppm.unlink()
                if args.out:
                    Image.fromarray(hw.astype(np.uint8)).save(work / f"{label}.png")
                    Image.fromarray(ref).save(work / f"{label}-ref.png")
                frames.append((label, hw, ref))

            capture("title")
            game.call("input", buttons=["start"], vsyncs=4)
            start = game.status()["vsync"]
            for step in STEPS:
                game.run(start + step - game.status()["vsync"])
                capture(f"v{step:02d}")
        finally:
            game.close()
        log = pathlib.Path(game.log).read_text(errors="replace")
        check("[crash]" not in log, f"{name}: no crash")
        return frames

    # 4:3, the user's settings that showed the black box.
    frames = run_case("4x3", False, "960x720",
                      {"widescreen": 0, "internal_resolution": 2, "aa": "msaa8+fxaa", "post_stack": 1})
    worst = []
    for label, hw, ref in frames:
        dark, bright = compare_43(hw, ref)
        worst.append((dark, bright, label))
        print(f"  4:3 {label}: {dark} blocks black where the original is lit, {bright} lit where it has faded")
    check(max(w[0] for w in worst) <= 2,
          f"4:3: no black box over the menu (worst {max(worst)[2]}: {max(w[0] for w in worst)} blocks)")
    check(max(w[1] for w in worst) <= 2,
          f"4:3: the backdrop fades with the rest (worst {max(worst, key=lambda w: w[1])[2]}: "
          f"{max(w[1] for w in worst)} blocks lit where the original has faded)")
    # The fade's level is the game's own: the mean brightness relative to the title frame, against the game's own display (the game's VRAM), within
    # 2 percent at each game frame (the published step is a fraction of a step over the game's picture, which is 0 at the frame).
    hw0, ref0 = frames[0][1].mean(), frames[0][2].mean()
    level = max((abs(hw.mean() / hw0 - ref.mean() / ref0), label) for label, hw, ref in frames[1:])
    check(level[0] <= 0.02, f"4:3: the fade's level is the game's own display's (worst {level[1]}: {level[0]:.3f} apart)")
    # The fade is live: the last frames are much darker than the title.
    check(frames[-1][1].mean() < frames[0][1].mean() * 0.25,
          f"4:3: the picture fades (mean {frames[0][1].mean():.1f} -> {frames[-1][1].mean():.1f})")

    # 16:9: the overall brightness follows the original's.
    frames = run_case("16x9", True, "1280x720", {"widescreen": 1, "internal_resolution": 2})
    hw0, ref0 = frames[0][1].mean(), frames[0][2].mean()
    gaps = []
    for label, hw, ref in frames[1:]:
        gap = abs(hw.mean() / hw0 - ref.mean() / ref0)
        gaps.append((gap, label))
        print(f"  16:9 {label}: brightness {hw.mean() / hw0:.3f} of the title (original {ref.mean() / ref0:.3f})")
    check(max(gaps)[0] <= 0.1, f"16:9: the picture fades as the original does (worst {max(gaps)[1]}: "
          f"{max(gaps)[0]:.3f} apart)")

    # The soft reset fades the last picture out the same way (a step of 24 a game frame over the picture it keeps): its level is the game's
    # own too, and the game's memory is the same at the display's rate as at the game's (interpolation off: the game frames' own levels).
    def run_reset(interp):
        work = out / f"reset{interp}"
        work.mkdir()
        (work / "settings.cfg").write_text("widescreen 0\ninternal_resolution 2\n")
        cards = []
        if card.exists():
            cards = [work / "card.mcd"]
            save_copy(card, cards[0])
        env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_TEST_INTERPOLATE": str(interp), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_OUT": str(work)}
        game = launch_at("save_room", card=cards[0] if cards else None, log=work / "game.log", extra_env=env,
                         fast=True, socket_path=f"/tmp/rood-resetfade-{os.getpid()}-{interp}.sock")
        frames = []
        try:
            game.call("graphics", widescreen=False, interpolate=bool(interp))
            game.run(30)

            def capture(label):
                ppm = work / f"{label}.ppm"
                ppm.unlink(missing_ok=True)
                game.call("present_dump", path=str(ppm))
                if not rood_rpc.wait_for_file(ppm, 20):
                    raise rood_rpc.RpcError("no frame presented")
                hw = load(ppm)
                ppm.unlink()
                ref_ppm = work / f"{label}-ref.ppm"
                game.call("screenshot", path=str(ref_ppm.resolve()))
                ref = np.asarray(Image.open(ref_ppm).convert("L"))
                ref_ppm.unlink()
                frames.append((label, hw, ref))

            capture("room")
            game.call("input", buttons=RESET_CHORD, vsyncs=2)
            start = game.status()["vsync"]
            for step in RESET_STEPS:
                game.run(start + step - game.status()["vsync"])
                capture(f"r{step:02d}")
            game.run(start + 16 - game.status()["vsync"])
            h = game.state_hash()
            return frames, (h["state"], h["heap"], h["overlays"])
        finally:
            game.close()

    on, on_state = run_reset(0)  # (the game frames' own pictures: their levels against the CPU display's)
    off, off_state = run_reset(1)  # (at the display's rate: the game's memory compared)
    hw0, ref0 = on[0][1].mean(), on[0][2].mean()
    gaps = []
    for label, hw, ref in on[1:]:
        gaps.append((abs(hw.mean() / hw0 - ref.mean() / ref0), label))
        print(f"  reset {label}: brightness {hw.mean() / hw0:.3f} of the room (original {ref.mean() / ref0:.3f})")
    check(ref0 > 0 and on[-1][2].mean() < ref0 * 0.95, "reset: the game's own display fades")
    check(max(gaps)[0] <= 0.02, f"reset: the fade's level is the game's own display's (worst {max(gaps)[1]}: {max(gaps)[0]:.3f} apart)")
    check(on_state == off_state, "reset: the game's memory is the same at the display's rate and at the game's (interpolation off)")

    # Game Over's exit (a level over a picture it redraws each frame, its choices drawn above the tile): a layer at its place among the draws.
    # At 60 Hz with two vsyncs a game frame, the first image of each is the game's own level (the control's: interpolation off, every image a
    # game frame's own picture), the second is between it and the next one's, and the choices are not darkened by it.
    def run_game_over(interp):
        work = out / f"over{interp}"
        work.mkdir()
        (work / "settings.cfg").write_text("widescreen 0\ninternal_resolution 2\n")
        cards = []
        if card.exists():
            cards = [work / "card.mcd"]
            save_copy(card, cards[0])
        env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_TEST_INTERPOLATE": str(interp), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_OUT": str(work)}
        game = launch_at("save_room", card=cards[0] if cards else None, log=work / "game.log", extra_env=env,
                         fast=True, socket_path=f"/tmp/rood-gameover-{os.getpid()}-{interp}.sock")
        means = []
        try:
            import classic_parity as cp
            game.call("graphics", widescreen=False, interpolate=bool(interp))
            game.run(30)
            game.store("vs_battle_actors[0]->stats->currentHP", 0)
            game.until(lambda: cp.data_state(game) == 2 and cp.ovl(game, "menu7", "color1") == 128, step=1, what="Game Over choices")
            game.run(27)
            game.call("input", buttons=["circle"], vsyncs=3)
            game.until(lambda: cp.ovl(game, "menu7", "color1") < 0, step=1, what="Game Over's exit")
            for _ in range(34):
                ppm = work / "f.ppm"
                ppm.unlink(missing_ok=True)
                game.call("present_dump", path=str(ppm))
                if not rood_rpc.wait_for_file(ppm, 20):
                    raise rood_rpc.RpcError("no frame presented")
                means.append(float(load(ppm).mean()))
                game.run(1)
            h = game.state_hash()
            return means, (h["state"], h["heap"], h["overlays"])
        finally:
            game.close()

    def levels_between(name, lay, ctl, lay_state, ctl_state):
        bad = [i for i in range(len(lay) - 2) if not ctl[i + 2] * 0.98 - 0.02 <= lay[i] <= ctl[i] * 1.02 + 0.02]
        between = sum(1 for i in range(len(lay) - 2) if abs(lay[i] - ctl[i]) > 0.03 * ctl[i] + 0.02)
        check(not bad, f"{name}: every image is between the game's own level and the next one's (out of range at {bad[:6]}; layer {[round(x, 2) for x in lay[:24]]}, control {[round(x, 2) for x in ctl[:24]]})")
        check(between >= 8, f"{name}: the images between game frames are between levels, not the game's own (differ from it in {between} of {len(lay)})")
        check(lay_state == ctl_state, f"{name}: the game's memory is the same at the display's rate and at the game's")

    lay, lay_state = run_game_over(1)
    ctl, ctl_state = run_game_over(0)
    levels_between("game over", lay, ctl, lay_state, ctl_state)

    # The file menu's fade-out after a slot is chosen (a level over a picture it redraws, drawn last at once: rood.classic publishes its tile).
    def run_file_menu(interp):
        work = out / f"file{interp}"
        work.mkdir()
        (work / "settings.cfg").write_text("widescreen 0\ninternal_resolution 2\n")
        cards = [work / "card.mcd"]
        save_copy(card, cards[0])
        env = {"ROOD_WINDOW": "960x720", "ROOD_GI": "0", "ROOD_TEST_INTERPOLATE": str(interp), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_OUT": str(work)}
        game = launch_at("title", card=cards[0], log=work / "game.log", extra_env=env, fast=True,
                         socket_path=f"/tmp/rood-filefade-{os.getpid()}-{interp}.sock")
        means = []
        try:
            game.call("graphics", widescreen=False, interpolate=bool(interp))
            game.run(8)
            game.call("input", buttons=["start"], vsyncs=4)
            game.run(160)  # (the title's fade, then LOAD's list)
            game.call("input", buttons=["circle"], vsyncs=3)
            game.run(70)  # (Game loaded.)
            game.call("input", buttons=["circle"], vsyncs=3)
            for _ in range(40):
                ppm = work / "f.ppm"
                ppm.unlink(missing_ok=True)
                game.call("present_dump", path=str(ppm))
                if not rood_rpc.wait_for_file(ppm, 20):
                    raise rood_rpc.RpcError("no frame presented")
                means.append(float(load(ppm).mean()))
                game.run(1)
            h = game.state_hash()
            return means, (h["state"], h["heap"], h["overlays"])
        finally:
            game.close()

    if card.exists():
        lay, lay_state = run_file_menu(1)
        ctl, ctl_state = run_file_menu(0)
        levels_between("file menu", lay, ctl, lay_state, ctl_state)

    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS: the title and the soft reset fade out as the original (4:3 frame-exact, 16:9 brightness)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
