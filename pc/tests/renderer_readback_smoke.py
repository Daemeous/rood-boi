#!/usr/bin/env python3
"""Read-backs asked from the game thread run on the renderer thread (pc/src/vk_core.c vk_read_image).

A read-back records a copy into the frame's command buffer and submits it, which only the renderer may do. The RPC
readers (gi_dump, gi_probe, probe_dump, particles) run on the game thread; while the renderer thread drew the frame
before, their copy went into the buffer it was recording or had just submitted, and the driver crashed (rt_camera_smoke's
gi_dump under load: SIGSEGV in vkCmdPipelineBarrier2). Now they run on the renderer thread, after everything posted before.

Continues from a copy of the card into the save room with ray-traced GI (Vulkan) and the renderer thread on (its
default, async), then asks for a gi_dump and a gi_probe after every vsync, 200 times: the game thread posts the frame and
asks at once, while the renderer is still drawing it. Before the change the game died within 9 to 91 dumps (5 runs).
Checks: every dump and probe is answered, the game is alive at the end, and no crash is logged."""
import argparse
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402

ROUNDS = 200


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="keep the log here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "renderer_readback"
    out.mkdir(parents=True, exist_ok=True)
    card = out / "saves"
    save_copy(args.card, card)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    game = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env={
        "ROOD_GI": "1", "ROOD_AUDIO": "none", "ROOD_WINDOW": "960x720", "ROOD_SCALE": "1"})
    dumps = probes = 0
    error = ""
    try:
        mode = game.call("render_thread")
        check(mode.get("mode") == 2 and mode.get("active"), f"the renderer thread is on, async ({mode.get('mode')}, "
                                                            f"active {mode.get('active')})")
        game.run(30)
        dump = out / "gi.bin"
        for _ in range(ROUNDS):
            game.run(1)
            game.call("gi_dump", path=str(dump))
            dumps += 1
            game.call("gi_probe", u=0.5, v=0.5)
            probes += 1
        alive = game.status()["vsync"] > 0
    except Exception as e:  # the game gone: the RPC connection closed
        alive, error = False, str(e)
    finally:
        game.close()
    check(dumps == ROUNDS and probes == ROUNDS, f"every gi_dump and gi_probe was answered ({dumps} and {probes} of {ROUNDS}"
                                                f"{'; ' + error if error else ''})")
    check(alive, "the game is alive after them")
    log = (out / "game.log").read_text(errors="replace")
    check("[crash]" not in log, "no crash")
    print(("FAIL" if failures else "PASS") + ": read-backs asked from the game thread run on the renderer thread")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
