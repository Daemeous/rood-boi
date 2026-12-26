#!/usr/bin/env python3
"""Flipping the anti-aliasing setting at real pace, and a lost graphics device (Vulkan only).

    python3 pc/tests/aa_flip_smoke.py [--card pc/build/test-saves] [--steps 100] [--seed 1] [--out DIR]

The bug it keeps out: flipping Options' MSAA row (2x/4x/8x, with supersampling) lost the NVIDIA device
("Xid 13, 3D HEIGHT ZT Violation") and froze the picture while the game went on. The cause: the
multisampled pipelines (vk_hw.c, vk_render.inc) were destroyed and re-made whenever the sample count
changed, also mid-frame; the commands already recorded in that frame (and the frames in flight) bound the
destroyed pipelines, and a command buffer that binds one is invalid when it is submitted.

1. Flips: a 3840 x 2160 window (the internal resolution follows it: up to 8x, supersampling above), the
   render thread (default), interpolation on, a simulated 140 Hz display, path-traced GI when the device
   traces, the save room; then at a real pace random flips of `aa` (msaa 2/4/8, ssaa 2-4, smaa, fxaa,
   off), photo mode held and resumed (F12), lighting presets, the menu opened. Under the Khronos validation
   layer with synchronization validation, and ROOD_VK_CHECKS: every vkCmdBeginRendering checks each
   attachment against the render area and the samples, every graphics bind the pipeline's samples against
   the pass's. Fails on any validation message (the teardown's leaked-object count aside), any `CHECK:`
   line, a device loss; the log must show the layer ("[vk] validation on"). The same MSAA setting reports
   the same msaa_active before and after a supersampled one (the fall-back to fewer samples is the budget's,
   not sticky).
2. A lost device (RPC device_lose, a driver fault's own path): the game must say so (the window title, the
   log), put aside the aa value that was not proven (settings `aa_device_lost`; `aa` goes back to the stable
   one), save the session to the auto-snapshot and run again resuming it; the new process says so once and
   the settings file no longer holds the note. A second loss in that run closes the game with the
   session saved (no restart loop).
Skipped (exit 77) on OpenGL, 32 bits and without the validation layer."""
import argparse
import os
import pathlib
import random
import shutil
import sys
import time

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

if os.environ.get("ROOD_RENDERER") != "vulkan" or os.environ.get("ROOD_ARCH") != "64":
    print("SKIP: needs the Vulkan renderer (64-bit)")
    sys.exit(77)

IGNORED = ("leaked objects that have not been destroyed", "VUID-vkDestroyDevice-device-05137", "VALIDATION-SETTINGS",
           "Deprecated:")
OPTIONS = ["msaa2", "msaa4", "msaa8", "msaa2+ssaa2", "msaa4+ssaa2", "msaa8+ssaa2", "msaa8+ssaa4+smaa", "msaa4+smaa",
           "msaa4+ssaa4", "msaa8+ssaa3", "fxaa", "smaa", "off"]
PRESETS = ["original", "low", "medium", "high", "ultra"]
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def prepare(out, card_src, name):
    work = out / name
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    card = work / "card1.mcd"
    save_copy(card_src, card)
    for d in ("prefabs", "lighting", "lights", "plugin_data", "photos"):
        (work / d).mkdir()
    return work, card


def base_env(work):
    return {"ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"),
            "ROOD_LIGHTING": str(work / "lighting"), "ROOD_OUT": str(work), "ROOD_PHOTOS": str(work / "photos"),
            "ROOD_PLUGIN_DATA": str(work / "plugin_data"), "ROOD_SETTINGS": str(work / "settings.cfg")}


def bad_lines(log):
    return [line for line in log.splitlines()
            if ("validation:" in line and not any(i in line for i in IGNORED)) or "CHECK:" in line
            or "device lost" in line or "[crash]" in line]


def flips(out, card_src, steps, seed):
    work, card = prepare(out, card_src, "flips")
    (work / "settings.cfg").write_text(
        "aspect 16:9\ninterpolate 1\nrender_thread 2\ninternal_resolution auto\naa_downsample lanczos\naa msaa4+smaa\n")
    env = dict(base_env(work), ROOD_WINDOW="3840x2160", ROOD_GI="1", ROOD_VK_VALIDATE="1", ROOD_VK_CHECKS="1",
               VK_LAYER_ENABLES="VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT",
               VK_LAYER_VALIDATE_SYNC="1", ROOD_PRESENT_SIM_HZ="140:0.02")
    log = work / "game.log"
    g = launch_at("save_room", card=card, fast=False, log=log, extra_env=env)
    rng = random.Random(seed)
    lost = False
    try:
        if "[vk] validation on" not in log.read_text(errors="replace"):
            print("SKIP: no Vulkan validation layer here (VK_LAYER_KHRONOS_validation)")
            return 77
        g.pause(False)
        g.call("graphics", widescreen=True)
        for k in range(steps):
            a = rng.random()
            if a < 0.08:
                g.call("system", key="f12", down=True)
                time.sleep(0.1)
                g.call("system", key="f12", down=False)
            elif a < 0.14:
                g.call("graphics", lighting_preset=rng.choice(PRESETS))
            elif a < 0.2:
                g.call("input", buttons=["triangle"], vsyncs=2)
            else:
                g.call("settings", apply=f"aa {rng.choice(OPTIONS)}")
            time.sleep(rng.choice([0.02, 0.05, 0.1, 0.2, 0.5]))
            if "device lost" in log.read_text(errors="replace"):
                lost = True
                break
        # the same MSAA value, before and after a supersampled one: the same samples
        seen = []
        for aa in ("msaa8", "msaa8+ssaa4+smaa", "msaa8"):
            g.call("settings", apply=f"aa {aa}")
            time.sleep(1.5)
            g.wait_presents(10)
            seen.append(g.call("graphics").get("msaa_active"))
        check(seen[0] == seen[2] and seen[0] in (2, 4, 8),
              f"msaa8 reports the same samples before and after a supersampled one ({seen})")
    except rood_rpc.RpcError as e:
        check("device lost" in log.read_text(errors="replace"), f"the game answered to the end ({str(e)[:100]})")
        lost = True
    finally:
        try:
            g.close()
        except Exception:
            pass
    text = log.read_text(errors="replace")
    check(not lost, f"no device loss in {steps} flips")
    bad = bad_lines(text)
    check(not bad, "no validation message, attachment check or crash" + (f": {bad[:3]}" if bad else ""))
    return 0


def wait_listening(path, process, old, timeout=120):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        try:
            gone = os.stat(path).st_ino != old
        except OSError:
            gone = True
        if gone and rood_rpc.listening(path):
            return True
        if process.poll() is not None:
            return False
        time.sleep(0.05)
    return False


def lost_device(out, card_src):
    work, card = prepare(out, card_src, "lost")
    settings = work / "settings.cfg"
    settings.write_text("aa smaa\n")
    sock = f"/tmp/rood-aaflip-{os.getpid()}.sock"
    env = dict(base_env(work), ROOD_WINDOW="960x720", ROOD_AUTOSNAP=str(work / "last.snap"))
    env.pop("ROOD_DEVICE_RESTARTS", None)
    os.environ.pop("ROOD_DEVICE_RESTARTS", None)
    log = work / "game.log"
    g = launch_at("save_room", card=card, fast=True, log=log, socket_path=sock, extra_env=env)
    process = g.processes[0]
    try:
        g.pause(False)
        g.run(500)  # smaa is the proven value now
        g.call("settings", apply="aa msaa4+smaa")
        g.run(20)
        old = os.stat(sock).st_ino
        g.call("device_lose")
        g.file.close()
        g.sock.close()
        check(wait_listening(sock, process, old), "the game restarted after the loss (a new process, the same command line)")
        g = Game(sock, g.processes)
        text = log.read_text(errors="replace")
        check("the graphics device was lost (the anti-aliasing setting goes back" in text, "the loss is said in the log")
        check("[snapshot] restarting" in text and (work / "last.snap").exists(), "the session was saved to the auto-snapshot and resumed")
        time.sleep(1)
        g.pause(False)
        g.run(10)
        text = log.read_text(errors="replace")
        check("[aa] The graphics device was lost last time with aa 'msaa4+smaa'" in text, "the next start says so, once")
        check(text.count("[aa] The graphics device was lost last time") == 1, "...once")
        check(g.call("settings", get="aa").get("line", "").strip().endswith("smaa")
              and "msaa" not in g.call("settings", get="aa").get("line", ""), "the previous working aa is in use")
        g.call("settings", action="save")
        body = settings.read_text()
        check("aa smaa" in body.splitlines() and "aa_device_lost" not in body, "the settings file has the working aa and no note")
        # a second loss: no restart loop, the session saved, the game closes
        old = os.stat(sock).st_ino
        process = g.processes[0]
        g.call("device_lose")
        g.file.close()
        g.sock.close()
        try:
            process.wait(timeout=60)
            closed = True
        except Exception:
            closed = False
        check(closed, "a second loss closes the game (no restart loop)")
        check("closing" in log.read_text(errors="replace"), "...and says so")
    finally:
        for p in g.processes:
            try:
                p.terminate()
            except Exception:
                pass
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--steps", type=int, default=100)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--out")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out).resolve() if args.out else OUT / "aa_flip"
    out.mkdir(parents=True, exist_ok=True)
    skipped = flips(out, args.card, args.steps, args.seed)
    if skipped == 77:
        return 77
    lost_device(out, args.card)
    print(f"aa_flip_smoke: {'FAIL (%d failure(s))' % len(failures) if failures else 'ok'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
