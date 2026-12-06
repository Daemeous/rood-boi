#!/usr/bin/env python3
"""A save state taken while the intro movie plays resumes at the same frame, with the same sound.

    python3 pc/tests/movie_resume_smoke.py [--out DIR]

Boots with the movie (the host stream player, pc/src/movie.c), saves a state mid-movie (RPC snapshot save) and runs on; a second process
resumes the state and runs the same vsyncs. Every displayed picture (RPC screenshot, after each vsync) of the resumed run must equal the
first run's, the movie's picture must be showing (24-bit display mode, advancing), and the recorded sound of the resumed run must be the
tail of the first run's, sample for sample, and loud (the stream's XA sound, not silence).
Additional checkpoints exercise a partly filled ring, the wait for the next
frame, and the title menu during the movie's audio-only tail."""
import argparse
import hashlib
import os
import pathlib
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT, Game  # noqa: E402

AT, FRAMES = 1100, 90  # the movie shows from ~vsync 750; the state is taken mid-movie


def window_images(game, directory, count):
    """The md5 of the displayed picture (RPC screenshot) after each of the next `count` vsyncs."""
    path = directory / "shot.ppm"
    out = []
    for _ in range(count):
        game.run(1)
        game.call("screenshot", path=str(path))
        out.append(hashlib.md5(path.read_bytes()).hexdigest())
    path.unlink(missing_ok=True)
    return out


def samples(path):
    return path.read_bytes()[44:]


def recorded_bytes(game):
    return game.call("system")["audio_recorded"] * 4


def shown_hashes(game, at, count):
    hashes = [game.value("m.shown_hash")]
    for tick in range(at + 1, at + count + 1):
        actual = game.run(1)["vsync"]
        assert actual == tick, f"missed vsync {tick}, got {actual}"
        hashes.append(game.value("m.shown_hash"))
    return hashes


def ring_filling(game):
    head = game.value("m.head")
    count = game.value("m.count")
    for i in range(count):
        slot = (head + i) % 6
        if game.value(f"m.frames[{slot}].state") == 1:  # FILLING
            got = game.value(f"m.frames[{slot}].got")
            wanted = game.value(f"m.frames[{slot}].wanted")
            if 0 < got < wanted:
                return True
    return False


def checkpoint_cases(out, env, check):
    count = 60
    wav = out / "straight.wav"
    log = out / "straight.log"
    checkpoints = []
    game = Game.launch(movies=True, audio=f"wav:{wav}", log=log, fast=True, extra_env=env)
    try:
        game.pause()
        for label, first, find in (
            ("mid-movie", 1100, None),
            ("ring-filling", 1200, ring_filling),
            ("waiting", 1400, lambda g: g.value("m.phase") == 1),  # NEXT_FRAME
            ("title-audio", 3100, lambda _: "TITLE MENU READY" in log.read_text()),
        ):
            at = game.run(first - game.status()["vsync"])["vsync"]
            assert at == first
            if find:
                while not find(game):
                    at += 1
                    assert at <= first + 60, f"{label} checkpoint did not occur"
                    actual = game.run(1)["vsync"]
                    assert actual == at
            if label == "title-audio":
                assert game.value("pc_display_movie") == 0 and game.value("m.reading") == 1
            else:
                assert game.value("pc_display_movie") == 1
            snap = out / f"{label}-60.snap"
            game.call("snapshot", action="save", path=str(snap))
            if label == "ring-filling":
                game.call("snapshot", action="mark")
            start = recorded_bytes(game)
            hashes = shown_hashes(game, at, count)
            checkpoints.append((label, at, snap, hashes, start, recorded_bytes(game)))
            if label == "ring-filling":
                for attempt in (1, 2):
                    rewind = game.call("snapshot", action="rewind")
                    assert rewind["vsync"] == at
                    check(shown_hashes(game, at, count) == hashes,
                          f"{label} at {at}: rewind {attempt} matches through {count} vsyncs")
    finally:
        game.close()

    straight = samples(wav)
    for label, at, snap, hashes, start, end in checkpoints:
        wav = out / f"{label}-60.wav"
        log = out / f"{label}-60.log"
        game = Game.launch(movies=True, audio=f"wav:{wav}", log=log, fast=True, extra_env=env, snapshot=snap)
        try:
            assert game.status()["vsync"] == at
            resumed_hashes = shown_hashes(game, at, count)
        finally:
            game.close()
        resumed = samples(wav)
        check(resumed_hashes == hashes, f"{label} at {at}: shown_hash matches through {count} vsyncs")
        check(len(resumed) > 100000 and any(resumed) and resumed == straight[start:end],
              f"{label} at {at}: {len(resumed) // 4} audio frames match the straight run byte for byte")
        resume_log = log.read_text()
        check("UNIMPLEMENTED" not in resume_log and "[crash]" not in resume_log,
              f"{label} at {at}: no crash in the resumed log")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "movie_resume"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    env = {"ROOD_OUT": str(out)}
    snap = out / "mid-movie.snap"
    wavs = [out / "boot.wav", out / "resumed.wav"]
    game = Game.launch(movies=True, audio=f"wav:{wavs[0]}", log=out / "boot.log", fast=True, extra_env=env)
    try:
        game.pause()
        game.run(AT - game.status()["vsync"])
        game.call("snapshot", action="save", path=str(snap))
        booted = window_images(game, out, FRAMES)
    finally:
        game.close()
    game = Game.launch(movies=True, audio=f"wav:{wavs[1]}", log=out / "resumed.log", fast=True, extra_env=env, snapshot=snap)
    failures = []
    try:
        resumed = window_images(game, out, FRAMES)
        rgb24 = int.from_bytes(game.data("pc_display_movie", 4), "little")
    finally:
        game.close()

    def check(ok, what):
        print(("ok:   " if ok else "FAIL: ") + what, flush=True)
        if not ok:
            failures.append(what)

    check(rgb24 == 1, "the resumed game shows the movie picture")
    check(len(set(booted)) > 8, f"the pictures advance ({len(set(booted))} different in {FRAMES} vsyncs)")
    check(booted == resumed, "every displayed picture after the resume equals the first run's")
    first, second = samples(wavs[0]), samples(wavs[1])
    second = second[: len(second) // 4 * 4]
    tail = first[len(first) - len(second):]
    check(len(second) > 100000 and tail == second, f"the resumed run's sound is the first run's, sample for sample ({len(second) // 4} frames)")
    loud = sum(abs(int.from_bytes(second[i:i + 2], "little", signed=True)) for i in range(0, len(second), 400)) / max(1, len(second) // 400)
    check(loud > 200, f"the resumed sound is not silence (mean level {loud:.0f})")
    log = (out / "resumed.log").read_text()
    check("UNIMPLEMENTED" not in log and "[crash]" not in log, "no crash in the resumed log")
    checkpoint_cases(out, env, check)
    if failures:
        print(f"FAIL: {len(failures)} checks")
        return 1
    print("PASS: a state taken during the intro movie resumes at the same frame with the same sound")
    return 0


if __name__ == "__main__":
    sys.exit(main())
