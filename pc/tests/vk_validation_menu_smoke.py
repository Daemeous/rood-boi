#!/usr/bin/env python3
"""Menus and an action's effect load in battle run under the Vulkan validation layer
(issue #31: `device lost (vkQueuePresentKHR)` on an AMD RX 9070 XT right after closing a menu in
battle; a stricter driver than NVIDIA's turned something the layer reports into a device loss).

    python3 pc/tests/vk_validation_menu_smoke.py [--card pc/build/test-saves] [--out DIR]

The first room of skip_charging_smoke.py (zone 9 room 18, enemies, a save state), on a copy of
the test card (the game that goes there from the save room runs under the layer too: what a room's and its
enemies' first draws upload). A game with ROOD_VK_VALIDATE=1 plus the layer's synchronization validation
(VK_LAYER_ENABLES), path-traced GI and shadows on when the device traces rays, then:
  - the battle menu opened and closed three times (MAINMENU.PRG loaded and unloaded: disc LBA
    85000 with its size, then 0 bytes), interpolation on, then three times with it off,
  - Solid Shock cast (EFFECT/EFFPURGE.BIN, LBA 115000, and the effect's files load),
  - the in-memory save state taken before rewound (the render lists rebuilt from a restored
    game), the menu opened and closed once more.
Fails on any validation message of the layer (the teardown's leaked-object count aside: the game
exits without freeing its Vulkan objects) and on a crash or a device loss. The first finding
this test made: a descriptor set layout whose fifth binding (hw_frag.glsl's `capture`) was
VK_DESCRIPTOR_TYPE_SAMPLER (an array initialiser one short) while the shader and the push
writes meant a combined image sampler. Skipped (exit 77) on OpenGL, 32 bits, without the
validation layer installed, and without a memory card."""
import argparse
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import skip_charging_smoke as sm  # noqa: E402

if os.environ.get("ROOD_RENDERER") != "vulkan" or os.environ.get("ROOD_ARCH") != "64":
    print("SKIP: needs the Vulkan renderer (64-bit)")
    sys.exit(77)

IGNORED = ("leaked objects that have not been destroyed",)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "vk_validation_menu").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    for d in ("prefabs", "lighting", "lights"):
        (out / d).mkdir()
    env = {"ROOD_WINDOW": "960x720", "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_GI": "1", "ROOD_VK_VALIDATE": "1", "ROOD_OUT": str(out),
           "VK_LAYER_ENABLES": "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT"}
    os.environ.pop("ROOD_SETTINGS", None)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    snap = out / "room.snap"
    g = launch_at("save_room", card=card, fast=True, log=out / "boot.log", extra_env=env)
    try:
        g.call("room_goto", zone=sm.ROOM[0], room=sm.ROOM[1], enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(sm.APPROACH)
        g.call("snapshot", action="save", path=str(snap))
    finally:
        g.close()
    boot = (out / "boot.log").read_text(errors="replace")
    if "[vk] validation on" not in boot:
        print("SKIP: no Vulkan validation layer here (VK_LAYER_KHRONOS_validation)")
        return 77

    r = sm.Run("off", snap, card, env, out, f"/tmp/rood-vkvalid-{os.getpid()}.sock", fast=True)
    g = r.g
    try:
        caps = g.call("graphics").get("lighting_caps", {})
        if caps.get("ray_query"):
            g.call("graphics", gi=True, rt_shadows=True)
        print(f"ray query: {bool(caps.get('ray_query'))}")
        r.prepare()
        g.run(30)
        g.call("snapshot", action="mark")
        for interpolate in (True, False):
            g.call("graphics", interpolate=interpolate)
            for _ in range(3):
                r.shell("magick")
                g.run(30)
                r.shell_close()
                g.run(60)
            check(True, f"menu opened and closed three times, interpolation {'on' if interpolate else 'off'}")
        r.shell("magick")
        for _ in range(6):
            if r.ui()["magick"].get("sub") == "warlock":
                break
            g.press("r2", vsyncs=3, settle=4)
        spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == "warlock")
        row = next(i for i, x in enumerate(spells) if x["id"] == sm.SOLID_SHOCK)
        for _ in range(24):
            if r.ui()["magick"]["cursor"] == row:
                break
            g.press("down", vsyncs=3, settle=4)
        r.act("Solid Shock")
        g.run(60)
        check(True, "Solid Shock cast")
        g.call("snapshot", action="rewind")
        g.run(30)
        r.shell("magick")
        g.run(30)
        r.shell_close()
        g.run(60)
        check(True, "save state rewound, menu opened and closed")
    finally:
        g.close()
    for what, log in (("the save room left for the enemies' room", boot), ("menus and the effect", (out / "off.log").read_text(errors="replace"))):
        check("[crash]" not in log and "device lost" not in log, f"{what}: no crash, no device loss")
        bad = [line for line in log.splitlines() if line.startswith("[vk] validation:")
               and not any(i in line for i in IGNORED)]
        check(not bad, f"{what}: no Vulkan validation message" + (f": {bad[:3]}" if bad else ""))
    if failures:
        print(f"FAIL: {len(failures)} checks")
        return 1
    print("PASS: menus, an effect load and a rewound save state run clean under validation")
    return 0


if __name__ == "__main__":
    sys.exit(main())
