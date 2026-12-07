#!/usr/bin/env python3
"""Check exact PCM after restoring an active Cure Root stream."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import tempfile

from audio_golden_smoke import heal_input, prepare_heal, recorded
from checkpoints import ROOT, launch_at
from heal_audio_smoke import stream_voices, wait_for
from rood_rpc import OUT, Game

TAIL_FIELDS = 240


def read_pcm(wav, first, last):
    with wav.open("rb") as recording:
        recording.seek(44 + first * 4)
        pcm = recording.read((last - first) * 4)
    assert len(pcm) == (last - first) * 4
    return pcm


def feeder(game):
    return game.call("spu")["stream"]


def record_tail(game, fields, saved):
    start = game.status()["vsync"]
    first = recorded(game)
    wait_for(game, lambda: 0 < feeder(game)["bytes_left"] < saved["bytes_left"],
             60, "a refill after the saved stream position")
    assert feeder(game)["next_block"] != saved["next_block"], "half did not alternate"
    assert game.run(start + fields - game.status()["vsync"])["vsync"] == start + fields
    assert stream_voices(game) == 0 and feeder(game) == {"next_block": 0, "bytes_left": 0}
    last = recorded(game)
    assert abs(last - first - fields * 44100 * 1001 / 60000) < 1
    return first, last


def check(card, out):
    play_card = out / "card.mcd"
    shutil.copyfile(card, play_card)
    env = {"ROOD_OUT": str(out), "ROOD_SETTINGS": str(out / "settings.cfg"),
           "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_PLUGINS": str(out / "plugins"), "ROOD_PLUGIN_DATA": str(out / "plugin-data"),
           "ROOD_CARD2": str(out / "card2-absent.mcd")}
    snapshot = out / "mid-stream.snap"
    wav = out / "stream.wav"
    options = dict(card=play_card, headless="null", fast=True, extra_env=env)
    game = launch_at("save_room", **options, audio=f"wav:{wav}", log=out / "stream.log")
    try:
        prepare_heal(game)
        heal_input(game)
        voices = stream_voices(game)
        initial = feeder(game)["bytes_left"]
        wait_for(game, lambda: 0 < feeder(game)["bytes_left"] < initial, 60, "the first refill")
        saved = feeder(game)
        assert saved["bytes_left"] > 0x800 and stream_voices(game) == voices
        saved_at = game.status()["vsync"]
        game.call("snapshot", action="save", path=str(snapshot))
        game.mark()
        reference = record_tail(game, TAIL_FIELDS, saved)

        assert game.rewind()["vsync"] == saved_at
        assert feeder(game) == saved and stream_voices(game) == voices
        rewound = record_tail(game, TAIL_FIELDS, saved)

        assert game.rewind()["vsync"] == saved_at
        assert feeder(game) == saved and stream_voices(game) == voices
        assert game.call("spu")["keyed"] & voices == voices
        stopped = game.call("spu", stop_stream=True)
        assert not stopped["keyed"] & voices and stream_voices(game) == 0
        assert stopped["stream"] == {"next_block": 0, "bytes_left": 0}
        game.run(120)
        stopped = game.call("spu")
        assert not (stopped["keyed"] | stopped["sounding"]) & voices
        assert stopped["stream"] == {"next_block": 0, "bytes_left": 0}
        print(f"ok: E2 keyed off active voices {voices:06x} between driver ticks and cancelled refills")
    finally:
        game.close()

    tail = read_pcm(wav, *reference)
    assert any(tail) and read_pcm(wav, *rewound) == tail, "rewind changed the stream PCM"

    resumed_wav = out / "resumed.wav"
    resumed = Game.launch(**options, snapshot=snapshot, audio=f"wav:{resumed_wav}", log=out / "resumed.log")
    try:
        assert resumed.status()["vsync"] == saved_at
        assert feeder(resumed) == saved and stream_voices(resumed) == voices
        restored = record_tail(resumed, TAIL_FIELDS, saved)
    finally:
        resumed.close()

    assert read_pcm(resumed_wav, *restored) == tail, "new-process resume changed the stream PCM"
    for log in out.glob("*.log"):
        text = log.read_text(errors="replace")
        assert "[crash]" not in text and "[UNIMPLEMENTED]" not in text, log
    print(f"ok: saved at field {saved_at}, {saved['bytes_left']:#x} bytes per channel still to upload")
    print(f"ok: rewind and new-process resume match {len(tail) // 4} stereo PCM frames "
          f"(md5 {hashlib.md5(tail).hexdigest()})")
    print("PASS")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path,
                        default=Path(os.environ.get("ROOD_TEST_CARD", ROOT / "pc/build/test-card1.mcd")))
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sound-stream-", dir=out) as scratch:
        check(args.card, Path(scratch))


if __name__ == "__main__":
    main()
