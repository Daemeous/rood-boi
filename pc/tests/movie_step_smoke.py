#!/usr/bin/env python3
"""Compare the intro movie's per-vsync picture hashes and skip timing across builds.

Capture with the old ROOD_BINARY and ROOD_SYMBOLS (with its .layout file
beside it), then run against the new build with --expect pointing to the old
trace. Keep the .skip file beside the trace for the skip timing comparison.
"""
import argparse
import os
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1] / "tools"))
os.environ.setdefault("ROOD_ARCH", "64")
from rood_rpc import OUT, Game  # noqa: E402

SKIP_AT = 1100
STOP_AFTER = 4401


def advance_to(game, tick):
    game.pause()
    status = game.run(tick - game.status()["vsync"])
    if status["vsync"] != tick:
        raise RuntimeError(f"expected vsync {tick}, got {status['vsync']}")


def trace():
    game = Game.launch(movies=True, fast=True, headless="null", log=OUT / "movie-step.log")
    try:
        # Start before the first assembled picture. Step individually once the
        # movie can change the hash, including the audio-only tail.
        advance_to(game, 700)
        tick = 700
        rows = []
        while True:
            shown_at = game.value("_introMovieDisplayedAt")
            rows.append(f"{tick} {game.value('m.shown_hash'):016x}\n")
            if shown_at and tick == shown_at + STOP_AFTER:
                break
            if tick >= 1000 and not shown_at:
                raise RuntimeError("intro movie never started")
            tick += 1
            if game.run(1)["vsync"] != tick:
                raise RuntimeError(f"missed vsync {tick}")
        if len({row.split()[1] for row in rows}) < 500:
            raise RuntimeError("intro movie pictures did not advance")
        return "".join(rows)
    finally:
        game.close()


def skip(button):
    log = OUT / f"movie-skip-{button}.log"
    game = Game.launch(movies=True, fast=True, headless="null", log=log)
    try:
        advance_to(game, SKIP_AT)
        if game.value("pc_display_movie") != 1 or "TITLE MENU READY" in log.read_text():
            raise RuntimeError("skip input must start during the movie")
        game.call("input", buttons=[button], vsyncs=4)
        for tick in range(SKIP_AT + 1, SKIP_AT + 200):
            if game.run(1)["vsync"] != tick:
                raise RuntimeError(f"missed vsync {tick}")
            if "TITLE MENU READY" in log.read_text():
                return tick
        raise RuntimeError(f"{button} did not skip the movie")
    finally:
        game.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trace", type=pathlib.Path, required=True)
    parser.add_argument("--expect", type=pathlib.Path)
    args = parser.parse_args()
    skip_path = args.trace.with_suffix(".skip")
    output_paths = {args.trace.resolve(), skip_path.resolve()}
    if len(output_paths) != 2:
        parser.error("--trace must name a different file from its .skip sidecar")
    if args.expect:
        expected_paths = {args.expect.resolve(), args.expect.with_suffix(".skip").resolve()}
        if output_paths & expected_paths:
            parser.error("--trace and --expect must have separate trace and skip files")
    rows = trace()
    args.trace.write_text(rows, encoding="ascii", newline="\n")
    lines = rows.splitlines()
    print(f"Recorded {len(lines)} vsyncs ({lines[0].split()[0]} through {lines[-1].split()[0]})")
    if args.expect and args.trace.read_bytes() != args.expect.read_bytes():
        raise SystemExit("movie trace differs from baseline")
    timings = "".join(f"{button} {skip(button)}\n" for button in ("start", "circle"))
    skip_path.write_text(timings, encoding="ascii", newline="\n")
    print(f"Title ready after input at vsync {SKIP_AT}\n{timings}", end="")
    if args.expect and skip_path.read_bytes() != args.expect.with_suffix(".skip").read_bytes():
        raise SystemExit("movie skip timing differs from baseline")
    if args.expect:
        print(f"PASS: all {len(lines)} vsync hashes and both skip timings equal the baseline")


if __name__ == "__main__":
    main()
