#!/usr/bin/env python3
"""Check replacement PCM against the XA clock, CD mixer, and a restored state."""
import argparse
import os
from pathlib import Path
import struct
import tempfile
import wave

from checkpoints import ROOT, launch_at
from rood_rpc import OUT, Game, save_copy
from test_saves import default_save  # noqa: E402

# Deliberately end within a 2352-frame XA block. Distinct signed ramps make
# channel swaps, skipping ahead by a raw movie sector, and restarts detectable.
WAV_FRAMES = 160123
LEAD_IN = 1470


def pattern(index):
    return 4096 + (index * 73) % 4096, -6144 - (index * 37) % 2048


def pcm(path):
    return path.read_bytes()[44:]


def recorded(game):
    return game.call("system")["audio_recorded"]


def clock(game, intro):
    return game.value("m.audio_index") if intro else game.call("spu")["xa_sector"]


def capture(out, env, name, label, *, snapshot=None, disabled=False):
    wav = out / f"{name}-{label}.wav"
    log = wav.with_suffix(".log")
    intro = name == "intro"
    # Save early enough to hear the PCM decoded after the save.
    save_fields, tail_fields = (100, 200) if intro else (20, 280)
    card = out / ("intro-card.mcd" if intro else "card.mcd")
    options = dict(card=card, headless="null", fast=True, extra_env=env,
                   log=log, audio=f"wav:{wav}")
    game = Game.launch(movies=True, **options) if intro else launch_at("save_room", **options)
    try:
        game.pause()
        assert game.call("settings", get="xa_replace")["line"] == "xa_replace 1"
        if disabled:
            setting = game.call("settings", apply="xa_replace 0", get="xa_replace")
            assert setting["line"] == "xa_replace 0"
        if intro:
            game.run(710 - game.status()["vsync"])
        else:
            assert game.call("ending")["requested"]

        # The intro's first audio sector is index 7, after seven picture
        # sectors, delivered by the movie's clock in a field's media step:
        # the lead-in starts with that field's sound. The ending's sectors
        # are decoded as the sound needs them: the stream starts (index 0)
        # in a field's game frame, and the lead-in with the next field's.
        first_sector = 8 if intro else 0
        assert clock(game, intro) < first_sector
        for _ in range(180):
            before = recorded(game)
            game.run(1)
            if clock(game, intro) >= first_sector:
                break
        else:
            raise AssertionError(f"{name} did not deliver its first audio sector")
        onset = (before if intro else recorded(game)) + LEAD_IN

        saved_at = game.run(save_fields)["vsync"]
        saved_sector = clock(game, intro)
        start = recorded(game)
        if snapshot:
            game.call("snapshot", action="save", path=str(snapshot))
            game.call("snapshot", action="mark")
        assert game.run(tail_fields)["vsync"] == saved_at + tail_fields
        end = recorded(game)
        picture = game.value("m.shown_hash") if intro else None
        if intro:
            assert picture and game.value("pc_display_movie") == 1

        if snapshot:
            rewind = game.call("snapshot", action="rewind")
            assert rewind["vsync"] == saved_at and clock(game, intro) == saved_sector
            rewind_start = recorded(game)
            assert game.run(tail_fields)["vsync"] == saved_at + tail_fields
            rewind_end = recorded(game)
    finally:
        game.close()

    data = pcm(wav)
    assert len(data) >= end * 4 and end > onset + WAV_FRAMES + 44100
    text = log.read_text(errors="replace")
    assert "[crash]" not in text and "[UNIMPLEMENTED]" not in text, log
    if snapshot:
        if not intro:
            # The ending has one 2352-frame stereo XA sector at each index,
            # decoded as needed: the saved CD queue ends within a sector of
            # the save. A resume has to fetch WAV samples beyond it.
            queued_until = onset + saved_sector * 2352
            assert start < queued_until < onset + WAV_FRAMES < end
        tail = data[start * 4:end * 4]
        assert rewind_end - rewind_start == end - start
        assert data[rewind_start * 4:rewind_end * 4] == tail, f"{name} rewind changed the PCM"
        resumed_wav = out / f"{name}-resumed.wav"
        resumed = Game.launch(movies=intro, **dict(options, snapshot=snapshot,
                              audio=f"wav:{resumed_wav}", log=resumed_wav.with_suffix(".log")))
        try:
            assert resumed.status()["vsync"] == saved_at and clock(resumed, intro) == saved_sector
            assert resumed.run(tail_fields)["vsync"] == saved_at + tail_fields
            assert recorded(resumed) == end - start
        finally:
            resumed.close()
        assert pcm(resumed_wav) == tail and any(tail), f"{name} resumed PCM differs"
        print(f"ok: {name} rewind and new-process resume match all {len(tail) // 4} tail frames")
    return data[:end * 4], onset, picture, text


def check(card, out):
    save_copy(card, out / "card.mcd")
    env = {f"ROOD_{key}": str(out / path) for key, path in {
        "OUT": ".", "CARD2": "absent.mcd", "SETTINGS": "settings.cfg", "IMGUI_INI": "imgui.ini",
        "LIGHTS": "lights", "PREFABS": "prefabs", "PLUGINS": "plugins", "PLUGIN_DATA": "plugin-data",
    }.items()}
    folder = out / "plugins" / "xa-test" / "audio"
    folder.mkdir(parents=True)
    (folder.parent / "plugin.json").write_text(
        '{"id":"test.xa","name":"XA test","version":"1.0.0","api_version":1,"default_enabled":false}\n')
    for name, asset in (("ending", "ENDING.XA"), ("intro", "TITLE.STR")):
        original, first, picture, _ = capture(out, env, name, "original")
        path = folder / f"{asset}.wav"
        # An empty PCM data chunk mutes XA for the whole run. For the
        # ending it also captures the room's decaying SPU reverb.
        with wave.open(str(path), "wb") as wav:
            wav.setparams((2, 2, 44100, 0, "NONE", ""))
        muted, _, _, _ = capture(out, env, name, "muted")
        with wave.open(str(path), "wb") as wav:
            wav.setparams((2, 2, 44100, 0, "NONE", ""))
            wav.writeframes(b"".join(struct.pack("<hh", *pattern(i)) for i in range(WAV_FRAMES)))
        replaced, onset, replaced_picture, _ = capture(
            out, env, name, "replaced", snapshot=out / f"{name}.snap")
        assert onset == first and replaced_picture == picture, f"{name} timeline changed"
        check_pcm(name, original, replaced, muted, onset)
        if name == "ending":
            off, _, _, _ = capture(out, env, name, "disabled", disabled=True)
            assert off == original, "xa_replace 0 did not restore the original ending audio"
        else:
            with wave.open(str(path), "wb") as wav:
                wav.setparams((2, 2, 22050, 0, "NONE", ""))
                wav.writeframes(struct.pack("<hh", *pattern(0)))
            invalid, _, _, log = capture(out, env, name, "invalid")
            assert invalid == original and log.count("[xa] ignored ") == 1
    print("ok: xa_replace 0 and invalid WAV both fall back to the original")


def check_pcm(name, original, replaced, muted, onset):
    start, end = onset * 4, (onset + WAV_FRAMES) * 4
    assert original[:start] == replaced[:start], f"{name} changed PCM before the first XA frame"
    assert original[start:end] != replaced[start:end], f"{name} still plays original XA"
    assert any(original[end:end + 44100 * 4]), f"{name} original is silent in the EOF comparison"
    assert replaced[end:] == muted[end:], f"{name} leaks XA after WAV EOF"
    assert max(abs(s) for (s,) in struct.iter_unpack("<h", replaced[end:])) <= (0 if name == "intro" else 1)
    # The diagonal CdMix is 0x7f, CD volume is 0x7fff, and the direct
    # master volume 0x3fff is doubled. Each stage shifts separately.
    # For ending XA, subtract the muted run to cancel room reverb. The
    # master stage rounds the sum, so subtraction can differ by one LSB.
    expected = ((sample * 127 >> 7) * 32767 >> 15 for pair in map(pattern, range(WAV_FRAMES)) for sample in pair)
    actual = struct.iter_unpack("<h", replaced[start:end])
    background = struct.iter_unpack("<h", muted[start:end])
    tolerance = 0 if name == "intro" else 1
    for index, ((sample,), (base,), cd) in enumerate(zip(actual, background, expected, strict=True)):
        want = cd * 32766 >> 15
        assert abs(sample - base - want) <= tolerance, (
            f"{name} PCM frame {index // 2}, channel {index % 2}: {sample - base} != {want}")
    print(f"ok: {name} matches all {WAV_FRAMES} WAV frames at recording frame {onset}, then plays silence")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path, default=default_save())
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="xa-replace-", dir=out) as scratch:
        check(args.card.resolve(), Path(scratch))
    print("PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
