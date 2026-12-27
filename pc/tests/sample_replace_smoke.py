#!/usr/bin/env python3
"""Round-trip a one-shot battle effect's live ADPCM through a plugin WAV."""
import argparse
import hashlib
import math
import os
from pathlib import Path
import struct
import tempfile

from audio_golden_smoke import fight, recorded
from checkpoints import ROOT, launch_at
from rood_rpc import OUT, Game, save_copy
from test_saves import default_save  # noqa: E402

BANK = "SOUND/WAVE0200.DAT"
BANK_ID = 200
TAIL_FIELDS = 12
SPAN = 600
RATE = 44100           # the SPU's sample rate
FIELD_RATE = 60        # fields a second (NTSC)
RELEASE_MARGIN = 1     # fields past the replacement's end and its release that the voice may still read as sounding
# The one-shot under test: the battle's first dry key of a bank-200 instrument after the warp, found by the first capture
# (which the enemies do follows from everything before the fight, so it is found, not assumed): its voice and instrument
TARGET = {}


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


def bank_starts(game):
    """{SPU start address: instrument number} for the bank's instruments (g_InstrumentInfo by name; the number as the
    overrides and spu_sample_dump name it)."""
    bank = next(bank for bank in game.call("spu_banks")["banks"] if bank["asset"] == BANK)
    first, count = bank["first_instrument"], bank["instrument_count"]
    starts = {}
    for k in range(count):
        address = game.value(f"g_InstrumentInfo[{first + k}].StartAddr")
        if bank["address"] <= address < bank["end"]:
            starts.setdefault(address, bank["declared_first"] + k)
    return starts


def voice_starts(game):
    """Each voice's start address (the instrument it last keyed)."""
    raw = game.data("pc_spu_regs", length=24 * 16)
    return [struct.unpack_from("<8H", raw, voice * 16)[3] * 8 for voice in range(24)]


def release_samples(adsr2):
    """SPU samples the release phase of ADSR word 2 takes from full level to silence: the envelope's documented step (psx-spx
    "Envelope Operation", as PsyX_SPUCore's StepGenericEnvelope runs it): -8 << max(0, 11 - shift) every 1 << max(0, shift - 11)
    samples, exponential scaled by the level (and never stalling short of 0)."""
    shift, exponential = adsr2 & 0x1F, bool(adsr2 & 0x20)
    step, period = -8 << max(0, 11 - shift), 1 << max(0, shift - 11)
    if not exponential:
        return -(-0x7FFF // -step) * period
    level, steps = 0x7FFF, 0
    while level > 0:
        scaled = int(step * level / 0x8000)
        level += scaled if scaled else -1
        steps += 1
    return steps * period


def silent_within_release(game, voice, short_samples):
    """A replacement played once is followed by the instrument's release: the voice falls silent within the sample's own length,
    then the release (the ADSR word 2 the voice keyed with, which is the instrument's: g_InstrumentInfo AdsrUpper), plus
    RELEASE_MARGIN fields: silent by field `bound` after the key frame (field 0); and stays silent for as long as the voice keeps
    that sound (until another sound keys it). The same replacement looped sounds until the game's own key-off (164: silent at
    field 3, the bound 2). Returns the field it fell silent on and the bound. Steps TAIL_FIELDS fields."""
    regs = struct.unpack_from("<8H", game.data("pc_spu_regs", length=24 * 16), voice * 16)
    bank = next(bank for bank in game.call("spu_banks")["banks"] if bank["asset"] == BANK)
    info = f"g_InstrumentInfo[{TARGET['instrument'] - bank['declared_first'] + bank['first_instrument']}]"
    assert game.value(f"{info}.StartAddr") == regs[3] * 8
    adsr2 = game.value(f"{info}.AdsrUpper")
    assert regs[5] == adsr2, f"voice {voice} keyed with ADSR2 {regs[5]:#x}, the instrument's is {adsr2:#x}"
    played = short_samples * 0x1000 / regs[2] + release_samples(adsr2)  # (the voice's pitch: 0x1000 a sample a sample)
    bound = math.ceil(played * FIELD_RATE / RATE) + RELEASE_MARGIN
    silent, field = None, 0
    while field < TAIL_FIELDS:
        spu = game.call("spu")
        sounding = spu["sounding"] >> voice & 1
        if voice_starts(game)[voice] != regs[3] * 8 or (silent is not None and spu["keyed"] >> voice & 1):
            break  # another sound (or the same one keyed again) has the voice
        if silent is None:
            if not sounding:
                silent = field
            else:
                assert field < bound, f"voice {voice} still sounds {field} fields after the short replacement keyed (bound {bound})"
        else:
            assert not sounding, f"voice {voice} sounded again at field {field} after falling silent at {silent}"
        game.run(1)
        field += 1
    assert silent is not None, f"voice {voice} never fell silent after the short replacement (bound {bound}, {field} fields kept)"
    game.run(TAIL_FIELDS - field)
    return silent, bound


def capture(out, options, label, *, dump=None, replaced=False, snapshot=None, disabled=False, short=0):
    wav = out / f"{label}.wav"
    log = wav.with_suffix(".log")
    game = launch_at("save_room", **options, audio=f"wav:{wav}", log=log)
    try:
        game.call("ui_menu", modern=False)
        setting = "sample_replace " + ("0" if disabled else "1")
        assert game.call("settings", get="sample_replace")["line"] == setting
        if disabled:
            assert game.call("settings", apply=setting, get="sample_replace")["line"] == setting
        assert bool(listed(game)) == replaced
        if TARGET:
            assert (TARGET["instrument"] in listed(game)) == replaced

        fight(game)
        game.call("skip_charging", mode="off", reset=True)
        start = game.status()["vsync"]
        first = recorded(game)
        starts = bank_starts(game)
        before = voice_starts(game)
        # The vsync the one-shot keys on: `left` is the frame just before it, the voice's start address then the instrument's
        # (the first capture takes the first dry one-shot of the bank; the others wait for that voice and instrument)
        found = None
        for _ in range(SPAN - TAIL_FIELDS - 1):
            left = recorded(game)
            saved_at = game.run(1)["vsync"]
            now = voice_starts(game)
            changed = [voice for voice in range(24) if now[voice] != before[voice]]
            before = now
            if TARGET:
                if TARGET["voice"] in changed and starts.get(now[TARGET["voice"]]) == TARGET["instrument"]:
                    found = TARGET["voice"], TARGET["instrument"]
                    break
                continue
            reverb = game.call("spu")["reverb_voices"]
            dry = [voice for voice in changed if now[voice] in starts and not reverb & (1 << voice)]
            if dry:
                found = dry[0], starts[now[dry[0]]]
                break
        assert found, "the battle keyed no dry instrument of the bank" if not TARGET else \
            f"the battle did not key instrument {TARGET['instrument']} on voice {TARGET['voice']}"
        voice, instrument = found
        saved_frame = recorded(game)
        spu = game.call("spu")
        assert spu["sounding"] & (1 << voice)
        assert not spu["reverb_voices"] & (1 << voice)
        if not TARGET:
            TARGET.update(voice=voice, instrument=instrument, vsync=saved_at - start)
        if dump:
            frames = game.call("spu_sample_dump", bank=BANK_ID, instrument=instrument, path=str(dump))["frames"]
            assert frames > 0 and dump.stat().st_size == frames * 2
        if snapshot:
            game.call("snapshot", action="save", path=str(snapshot))
        if short:
            TARGET["release"] = silent_within_release(game, voice, short)
            right = None
        else:
            # The original dry voice has reached End+Mute by the fifth field.
            game.run(4)
            right = recorded(game)
            game.run(TAIL_FIELDS - 4)
        saved_end = recorded(game)
        game.run(start + SPAN - game.status()["vsync"])
        last = recorded(game)
    finally:
        game.close()
    text = assert_clean(log)
    return read_pcm(wav, first, last), (left - first, right and right - first), text, (saved_at, saved_frame - first, saved_end - first)


def resume(out, options, snapshot, at, label, replaced):
    wav = out / f"resumed-{label}.wav"
    log = wav.with_suffix(".log")
    game = Game.launch(**options, snapshot=snapshot, audio=f"wav:{wav}", log=log)
    try:
        assert game.status()["vsync"] == at
        assert (TARGET["instrument"] in listed(game)) == replaced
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
    dump = out / "original.pcm"
    original, window, _, _ = capture(out, options, "original", dump=dump)
    print(f"ok: the one-shot is instrument {TARGET['instrument']} on voice {TARGET['voice']}, {TARGET['vsync']} vsyncs into the fight")
    wav = out / "plugins" / "sample-test" / "audio" / "samples" / Path(BANK).name / f"{TARGET['instrument']}.wav"
    wav.parent.mkdir(parents=True)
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
    short_once, _, _, _ = capture(out, options, "short-once", replaced=True, short=end)
    assert looped == expanded and looped != short_once
    print(f"ok: smpl [{start}, {end}) repeats match expanded PCM and resume bit-identically")
    silent, bound = TARGET["release"]
    print(f"ok: played once, the short replacement's voice is silent {silent} field(s) after its key (within its release: {bound})")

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
