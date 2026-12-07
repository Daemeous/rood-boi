#!/usr/bin/env python3
"""A ROOD_AUDIO=wav: recording holds every frame the RPC reports as recorded, even when the game is killed.

    python3 pc/tests/wav_flush_smoke.py [--out DIR]

Tests read a recording after Game.close(), which kills a game that does not quit within 5 s (a loaded machine); frames still in the
stdio buffer were lost then and a length assertion failed intermittently. The recorder now flushes each push: the game is run, killed
with SIGKILL at once and the file on disk must hold at least `audio_recorded` frames."""
import argparse
import os
import pathlib
import signal
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT, Game  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", type=pathlib.Path, default=OUT / "wav_flush")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    short = 0
    for n in range(3):
        wav = args.out / f"k{n}.wav"
        game = Game.launch(movies=True, fast=True, headless="null", audio=f"wav:{wav}", log=args.out / f"k{n}.log")
        try:
            game.pause()
            game.run(300 + n * 7)
            recorded = game.call("system")["audio_recorded"]
            game.processes[0].send_signal(signal.SIGKILL)
            time.sleep(0.3)
            have = (wav.stat().st_size - 44) // 4
            print(f"run {n}: recorded {recorded} frames, on disk {have}")
            short += have < recorded
        finally:
            game.close()
    if short:
        print(f"FAIL: {short} recordings lost frames when the game was killed")
        return 1
    print("PASS: every recorded frame was on disk when the game was killed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
