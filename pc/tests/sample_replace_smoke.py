#!/usr/bin/env python3
"""Round-trip a one-shot battle effect's live ADPCM through a plugin WAV."""
import argparse
import hashlib
import os
from pathlib import Path
import struct
import tempfile

from audio_golden_smoke import fight, recorded
from checkpoints import ROOT, launch_at
from rood_rpc import OUT, Game, save_copy
from test_saves import default_save  # noqa: E402

BANK = "SOUND/WAVE0200.DAT"
INSTRUMENT = 162
VOICE = 22
TAIL_FIELDS = 12


def chunk(name, data):
    return name + struct.pack("<I", len(data)) + data + bytes(len(data) % 2)


def write_wav(path, pcm, *, stereo=False, loop=None):
    channels = 2 if stereo else 1
    # Deliberately unrelated to the game's playback rate.
    rate = 32000
    fmt = struct.pack("<HHIIHH", 1, channels, rate, rate * channels * 2, channels * 2, 16)
    if stereo:
        pcm = b"".join(pcm[i:i + 2] + b"\xEA\x63" for i in range(0, len(pcm), 2))
    body = b"WAVE" + chunk(b"fmt ", fmt) + chunk(b"JUNK", b"x") + chunk(b"data", pcm)
    if loop:
        start, end = loop
        smpl = struct.pack("<15I", 0, 0, 0, 60, 0, 0, 0, 1, 0, 0, 0, start, end - 1, 0, 0)
        body += chunk(b"smpl", smpl)
    path.write_bytes(chunk(b"RIFF", body))


def samples(values):
    return b"".join(struct.pack("<h", value) for value in values)


def read_pcm(path, first, last):
    with path.open("rb") as wav:
        wav.seek(44 + first * 4)
        pcm = wav.read((last - first) * 4)
    assert len(pcm) == (last - first) * 4
    return pcm


def listed(game):
    bank = next(bank for bank in game.call("spu_banks")["banks"] if bank["asset"] == BANK)
    return bank.get("overrides", [])


def assert_clean(log):
    text = log.read_text(errors="replace")
    assert "[crash]" not in text and "[UNIMPLEMENTED]" not in text, log
    return text


def capture(out, options, label, *, dump=None, replaced=False, snapshot=None, disabled=False, ended=False):
    wav = out / f"{label}.wav"
    log = wav.with_suffix(".log")
    game = launch_at("save_room", **options, audio=f"wav:{wav}", log=log)
    try:
        game.call("ui_menu", modern=False)
        setting = "sample_replace " + ("0" if disabled else "1")
        assert game.call("settings", get="sample_replace")["line"] == setting
        if disabled:
            assert game.call("settings", apply=setting, get="sample_replace")["line"] == setting
        assert (INSTRUMENT in listed(game)) == replaced
        if dump:
            frames = game.call("spu_sample_dump", bank=200, instrument=INSTRUMENT, path=str(dump))["frames"]
            assert frames == 2632 and dump.stat().st_size == frames * 2

        fight(game)
        game.call("skip_charging", mode="off", reset=True)
        start = game.status()["vsync"]
        first = recorded(game)
        # The vsync the one-shot keys on (it follows from the room the save's list puts the battle in, so it is found, not
        # assumed): `left` is the frame just before it, the voice's start address then the instrument's.
        for _ in range(600):
            left = recorded(game)
            saved_at = game.run(1)["vsync"]
            regs = struct.unpack("<8H", game.data("pc_spu_regs", length=16, offset=VOICE * 16))
            if regs[3] * 8 == 0x1C5A0:
                break
        saved_frame = recorded(game)
        spu = game.call("spu")
        assert regs[3] * 8 == 0x1C5A0, "the battle did not key on the expected instrument"
        assert bool(spu["sounding"] & (1 << VOICE)) != ended
        assert not spu["reverb_voices"] & (1 << VOICE)
        if snapshot:
            game.call("snapshot", action="save", path=str(snapshot))
        # The original dry voice has reached End+Mute by the fifth field.
        game.run(4)
        right = recorded(game)
        game.run(TAIL_FIELDS - 4)
        saved_end = recorded(game)
        game.run(start + 600 - game.status()["vsync"])
        last = recorded(game)
    finally:
        game.close()
    text = assert_clean(log)
    return read_pcm(wav, first, last), (left - first, right - first), text, (saved_at, saved_frame - first, saved_end - first)


def resume(out, options, snapshot, at, label, replaced):
    wav = out / f"resumed-{label}.wav"
    log = wav.with_suffix(".log")
    game = Game.launch(**options, snapshot=snapshot, audio=f"wav:{wav}", log=log)
    try:
        assert game.status()["vsync"] == at
        assert (INSTRUMENT in listed(game)) == replaced
        assert recorded(game) == 0
        assert game.run(TAIL_FIELDS)["vsync"] == at + TAIL_FIELDS
        frames = recorded(game)
    finally:
        game.close()
    assert_clean(log)
    assert frames > 0
    return read_pcm(wav, 0, frames)


def check_changed(original, changed, window):
    assert len(changed) == len(original)
    left, right = (frame * 4 for frame in window)
    assert changed[:left] == original[:left], "PCM changed before the one-shot"
    assert changed[right:] == original[right:], "PCM changed after the one-shot"
    count = sum(original[i:i+4] != changed[i:i+4] for i in range(left, right, 4))
    assert count, "the one-shot kept the original PCM"
    return count


def check(card, out):
    play_card = out / "card.mcd"
    save_copy(card, play_card)
    env = {f"ROOD_{key}": str(out / path) for key, path in {
        "OUT": ".", "CARD2": "absent.mcd", "SETTINGS": "settings.cfg", "IMGUI_INI": "imgui.ini",
        "LIGHTS": "lights", "PREFABS": "prefabs", "PLUGINS": "plugins", "PLUGIN_DATA": "plugin-data",
    }.items()}
    env["ROOD_TEST_SAMPLE_DUMP"] = "1"
    options = dict(card=play_card, headless="null", fast=True, extra_env=env)
    wav = out / "plugins" / "sample-test" / "audio" / "samples" / Path(BANK).name / f"{INSTRUMENT}.wav"
    wav.parent.mkdir(parents=True)
    dump = out / "original.pcm"
    original, window, _, _ = capture(out, options, "original", dump=dump)
    pcm = dump.read_bytes()
    write_wav(wav, pcm, stereo=True)
    round_trip, _, _, _ = capture(out, options, "round-trip", replaced=True)
    assert round_trip == original, "round-trip WAV changed the game recording"
    print(f"ok: {len(pcm) // 2} live ADPCM samples, {len(original) // 4} bit-identical stereo frames "
          f"(md5 {hashlib.md5(original).hexdigest()})")

    wave_pattern = samples(12500 if i % 43 < 21 else -11000 for i in range(len(pcm) // 2))
    write_wav(wav, wave_pattern)
    state = out / "replacement.snap"
    changed, _, _, (at, saved_start, saved_end) = capture(
        out, options, "pattern", replaced=True, snapshot=state)
    changed_frames = check_changed(original, changed, window)
    print(f"ok: {changed_frames} changed frames confined to the battle one-shot")

    resumed = resume(out, options, state, at, "same", True)
    frames = len(resumed) // 4
    assert resumed == changed[saved_start * 4:saved_end * 4]
    wav.unlink()
    missing = resume(out, options, state, at, "missing", False)
    write_wav(wav, samples([1, 2, 3]))
    different = resume(out, options, state, at, "different", True)
    assert different == missing and missing != resumed
    assert missing == original[saved_start * 4:saved_end * 4], "fallback did not resume the original one-shot"
    print(f"ok: {frames} identical resumed frames with the same WAV, original playback with missing or changed WAV")

    start, end = 23, 76
    short = samples((i % 17) * 1100 - 8900 for i in range(end))
    write_wav(wav, short, loop=(start, end))
    loop_state = out / "loop.snap"
    looped, _, _, (at, saved_start, saved_end) = capture(
        out, options, "looped", replaced=True, snapshot=loop_state)
    loop_tail = resume(out, options, loop_state, at, "looped", True)
    assert loop_tail == looped[saved_start * 4:saved_end * 4]
    write_wav(wav, short + short[start * 2:] * 200)
    expanded, _, _, _ = capture(out, options, "expanded", replaced=True)
    write_wav(wav, short)
    short_once, _, _, _ = capture(out, options, "short-once", replaced=True, ended=True)
    assert looped == expanded and looped != short_once
    print(f"ok: smpl [{start}, {end}) repeats match expanded PCM and resume bit-identically")

    wav.write_bytes(b"not a WAV")
    invalid, _, log, _ = capture(out, options, "invalid")
    assert invalid == original and log.count("[sample] ignored ") == 1
    write_wav(wav, wave_pattern)
    Path(env["ROOD_SETTINGS"]).write_text("sample_replace 0\n")
    disabled, _, _, _ = capture(out, options, "disabled", disabled=True)
    assert disabled == original
    print("ok: invalid WAV logs once and sample_replace 0 restores the original")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--card", type=Path, default=default_save())
    parser.add_argument("--out", type=Path, default=OUT)
    args = parser.parse_args()
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="sample-replace-", dir=out) as scratch:
        check(args.card.resolve(), Path(scratch))
    print("PASS")


if __name__ == "__main__":
    main()
