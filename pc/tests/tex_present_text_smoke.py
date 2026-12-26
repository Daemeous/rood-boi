#!/usr/bin/env python3
"""Held text presented at the display's rate (pc/src/gpu_hw.c held_text_prepare, pc_hw_text_overlay_prepare): the palettes the presenter's text
reads are made current before its rendering opens, so the text is drawn with no upload or flush inside it.

    python3 pc/tests/tex_present_text_smoke.py [--card pc/build/test-saves]

Game Over (its words crossfade their CLUT a game frame at a time, and the held text is presented between the game's frames) on a simulated
144 Hz display, under the Khronos validation layer and ROOD_VK_CHECKS (every rendering's attachments checked):
- no validation message, attachment check or crash;
- the held text was presented (RPC ui_text overlay presented > 0);
- RPC render_stats tex_unresolved text stays 0: no held glyph was drawn without its palette current.
Skipped (exit 77) on OpenGL, 32 bits and without the validation layer."""
import argparse
import os
import pathlib
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402

IGNORED = ("leaked objects that have not been destroyed", "VUID-vkDestroyDevice-device-05137", "VALIDATION-SETTINGS", "Deprecated:")


def bad_lines(text):
    return [line for line in text.splitlines()
            if ("validation:" in line and not any(i in line for i in IGNORED)) or "CHECK:" in line
            or "device lost" in line or "[crash]" in line]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    if os.environ.get("ROOD_RENDERER", "vulkan") != "vulkan" or os.environ.get("ROOD_ARCH", "64") != "64":
        print("SKIP: needs the Vulkan renderer (64-bit)")
        return 77
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(tempfile.mkdtemp(prefix="tex-present-text-"))
    save_copy(args.card, out / "card1.mcd")
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    log = out / "game.log"
    env = {"ROOD_GI": "0", "ROOD_VK_VALIDATE": "1", "ROOD_VK_CHECKS": "1", "ROOD_PRESENT_SIM_HZ": "144",
           "ROOD_SETTINGS": str(out / "settings.cfg")}
    game = launch_at("save_room", card=out / "card1.mcd", fast=True, log=log, extra_env=env)
    try:
        if "[vk] validation on" not in log.read_text(errors="replace"):
            print("SKIP: no Vulkan validation layer here (VK_LAYER_KHRONOS_validation)")
            return 77
        game.call("graphics", interpolate=True, present_rate=0, present_pacing=1)
        game.run(30)
        game.store("vs_battle_actors[0]->stats->currentHP", 0)
        game.until(lambda: game.state()["game_over"], step=10, guard=200, what="Game Over")
        game.run(360)  # (the words fade in, their palettes crossfading, presented at 144 Hz)
        overlay = game.call("ui_text").get("overlay", {})
        reads = game.call("render_stats").get("tex_unresolved", {})
    finally:
        game.close()
    text = log.read_text(errors="replace")
    bad = bad_lines(text)
    check(not bad, "no validation message, attachment check or crash" + (f": {bad[:3]}" if bad else ""))
    check(overlay.get("presented", 0) > 0, f"held text presented ({overlay})")
    check(reads.get("text", -1) == 0, f"no held glyph drawn without its palette current (tex_unresolved text {reads.get('text')})")
    print(f"{len(failures)} failure(s)" if failures else "tex_present_text_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
