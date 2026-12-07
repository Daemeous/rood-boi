#!/usr/bin/env python3
"""Verify that SDL dummy output clocks ending XA while the game thread is paused."""
import argparse
import os
from pathlib import Path
import shutil
import time

from checkpoints import ROOT, launch_at
from rood_rpc import OUT, RpcError


def stall(game, phase):
    # RPC stepping leaves the game thread paused while SDL drains audio.
    field = game.status()["vsync"]
    before = game.call("spu")
    time.sleep(0.3)
    after = game.call("spu")
    if game.status()["vsync"] != field:
        raise RpcError("the game advanced during the 300 ms stall")
    print(f"SDL dummy audio thread, {phase}, 300 ms at vsync {field}: "
          f"XA sector {before['xa_sector']} -> {after['xa_sector']}, "
          f"underrun frames {before['xa_cd_underrun_frames']} -> {after['xa_cd_underrun_frames']}")
    if not (before["cd_enabled"] and after["cd_enabled"]):
        raise RpcError("the SPU CD input was disabled during the stall")
    if after["xa_cd_underrun_frames"] != 0:
        raise RpcError("the SPU ran out of CD input during ending XA")
    # About 22 sectors should pass in 300 ms. Allow for device batching
    # and scheduling, and catch a stopped audio thread or stream.
    if after["xa_sector"] - before["xa_sector"] < 15:
        raise RpcError("the ending XA clock did not keep up during the stall")


def check(card, out):
    out.mkdir(parents=True, exist_ok=True)
    play_card = out / "xa-clock-card.mcd"
    shutil.copyfile(card, play_card)
    log = out / "xa-clock.log"
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    env = {"SDL_AUDIODRIVER": "dummy", "ROOD_OUT": str(out),
           "ROOD_CARD2": str(out / "xa-clock-no-card2.mcd"),
           "ROOD_SETTINGS": str(out / "xa-clock-settings.cfg"),
           "ROOD_IMGUI_INI": str(out / "xa-clock-imgui.ini"),
           "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_PLUGINS": str(out / "plugins"), "ROOD_PLUGIN_DATA": str(out / "plugin-data")}
    game = launch_at("save_room", card=play_card, audio="device", headless="null",
                     log=log, extra_env=env)
    try:
        if "[audio] dummy output started (44.1 kHz stereo, audio thread," not in log.read_text():
            raise RpcError("SDL dummy did not start the device-clocked audio thread")
        if not game.call("ending")["requested"]:
            raise RpcError("the ending request was rejected")

        # Step to the first delivered sector. The audio thread delivers
        # sectors by the device's wall clock, so the stream's real start is
        # awaited in real time (bounded), not in a count of vsyncs: fast
        # stepping under load can pass many vsyncs before the thread runs.
        deadline = time.monotonic() + 20
        while game.call("spu")["xa_sector"] < 1:
            if time.monotonic() > deadline:
                raise RpcError("the ending XA did not start within 20 s")
            game.run(1)
            time.sleep(0.01)
        stall(game, "start of XA")

        game.run(300)
        stall(game, "during credits")
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path, default=ROOT / "pc/build/test-card1.mcd")
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    try:
        check(args.card.resolve(), args.out.resolve())
    except (OSError, RpcError) as exc:
        print(f"FAIL: {exc}")
        return 1
    print("PASS: ending XA followed the audio device through the stall")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
