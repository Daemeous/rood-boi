#!/usr/bin/env python3
"""The disc's two streams, TITLE.STR (the intro movie) and ENDING.XA (the ending's music and voices), through the asset catalog.

Both play from the catalog's stream sectors (movie.c, xa_audio.c; asset_catalog.c serves them): the extracted tree's data/MOV/TITLE.STR and
data/ENDING/ENDING.XA under ROOD_ASSETS=files|check, the disc image otherwise. Run it any of the three ways, and with ROOD_DISC
naming a file that is not there for a run with no image at all; each prints a digest of what it presented and what it played, which is
the same whatever the source:
- the intro: 24-bit movie frames that advance, XA audio in the recorded output (digest of the pictures at fixed vsyncs and of the
  recorded wav up to the last of them);
- the ending, from the card's first save (RPC `ending`): the credits scroll, the XA music is in the recorded output (digest of
  the credits' pictures and of the wav).
ROOD_ASSETS=check also compares every sector the drive serves with the image's and stops on a difference.

    python3 pc/tests/stream_smoke.py [--card pc/build/test-saves] [--out DIR] [--digest FILE]
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
from rood_rpc import OUT, Game, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

RATE = 44100
VSYNC = 59.94
INTRO_SHOTS = (900, 1000, 1100, 1200, 1300)  # the movie starts after the logos (vsync ~750)
ENDING_SHOTS = (300, 600, 900, 1200)


def frame_digest(game, path):
    game.call("screenshot", path=str(path))
    data = path.read_bytes()
    path.unlink()
    return hashlib.md5(data).hexdigest()[:12], data.split(b"\n", 3)[3]


def audio(path, first, last):
    """The wav's 16-bit stereo samples between two vsyncs: (rms, md5 of those bytes)."""
    data = path.read_bytes()[44:]
    start, end = int(first / VSYNC * RATE) * 4, int(last / VSYNC * RATE) * 4
    segment = data[start:end]
    samples = struct.unpack(f"<{len(segment) // 2}h", segment[: len(segment) // 2 * 2])
    rms = (sum(s * s for s in samples) / max(1, len(samples))) ** 0.5
    return rms, hashlib.md5(segment).hexdigest()[:12]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--full", action="store_true", help="play both streams to their ends (with ROOD_ASSETS=check: every sector of both files compared with the image's)")
    ap.add_argument("--ending-shift", type=int, default=0, help="the ending's pictures are taken this many vsyncs earlier (the game's own waits around the music were removed: its credits run that much sooner)")
    ap.add_argument("--digest", help="write the digest lines here")
    args = ap.parse_args()
    intro_shots, ending_shots = (INTRO_SHOTS, ENDING_SHOTS) if not args.full else (INTRO_SHOTS + (5300,), ENDING_SHOTS + (14000,))
    out = pathlib.Path(args.out) if args.out else OUT / "stream"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    failures, digest = [], []
    mode = os.environ.get("ROOD_ASSETS")
    source = "extracted files" if mode == "files" else "image, checked against the files" if mode == "check" else "image"

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    def crashed(game):
        text = pathlib.Path(game.log).read_text(errors="replace")
        return "[UNIMPLEMENTED]" in text or "[crash]" in text or "cannot open the disc image" in text

    # ---- the intro movie ----
    wav = out / "intro.wav"
    game = Game.launch(movies=True, audio=f"wav:{wav}", log=out / "intro.log", fast=True)
    try:
        game.pause()
        shots, last = [], None
        for at in intro_shots:
            game.run(at - game.status()["vsync"])
            shots.append(frame_digest(game, out / "shot.ppm")[0])
            if last is None:
                check(int.from_bytes(game.data("pc_display_movie", 4), "little") == 1, "the movie shows in 24-bit mode")
            last = at
        check(len(set(shots[:5])) == 5, f"the movie's pictures advance ({len(set(shots))} of {len(shots)} differ)")
        check(not crashed(game), "no crash and no missing image in the intro's log")
        check(f"[disc] stream MOV/TITLE.STR sector 257000 ({source})" in pathlib.Path(game.log).read_text(),
              f"TITLE.STR was read from the {source}")
    finally:
        game.close()
    rms, md5 = audio(wav, INTRO_SHOTS[0] - 100, intro_shots[-1])
    check(rms > 500, f"the movie's XA audio is in the recording (RMS {rms:.0f})")
    digest += [f"intro frames {' '.join(shots)}", f"intro audio {md5}"]

    # ---- the ending ----
    card = out / "saves"
    save_copy(args.card, card)
    wav = out / "ending.wav"
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # boot to the save: a game resumed from a save state records no audio
    game = launch_at("save_room", card=card, fast=True, log=out / "ending.log", audio=f"wav:{wav}", extra_env={"ROOD_GI": "0"})
    try:
        state = game.state()
        check(state.get("player") is not None, "continued the save with Ashley in the field")
        start = game.status()["vsync"]
        check(game.call("ending")["requested"], "the ending is requested from the field")
        shots = []
        for at in ending_shots:
            game.run(start + at - args.ending_shift - game.status()["vsync"])
            shots.append(frame_digest(game, out / "shot.ppm")[0])
        check(len(set(shots[:4])) == 4, f"the credits' pictures advance ({len(set(shots))} of {len(shots)} differ)")
        check(not crashed(game), "no crash and no missing image in the ending's log")
        lines = pathlib.Path(game.log).read_text().splitlines()
        check(any(l.startswith("[disc] stream ENDING/ENDING.XA sector ") and l.endswith(f"({source})") for l in lines),
              f"ENDING.XA was read from the {source}")
        end = game.status()["vsync"]
    finally:
        game.close()
    rms, md5 = audio(wav, start + 60, end)
    check(rms > 500, f"the ending's XA audio is in the recording (RMS {rms:.0f})")
    digest += [f"ending frames {' '.join(shots)}", f"ending audio {md5}"]

    print("\n".join(digest))
    if args.digest:
        pathlib.Path(args.digest).write_text("\n".join(digest) + "\n")
    print("FAIL" if failures else f"PASS: intro movie and ending audio, {os.environ.get('ROOD_ASSETS') or 'image'} source")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
