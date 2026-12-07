#!/usr/bin/env python3
"""Compare PCM from fixed, field-clocked game spans with the reference build.

    python3 pc/tests/audio_golden_smoke.py [--card CARD] [--out DIR] [--print]

Use --print to get replacement rows for a reviewed audio change. Recordings
are temporary. The card's first save must be in the save room.
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import tempfile

from checkpoints import ROOT, launch_at
from heal_audio_smoke import CLOSED, confirm_cure_root, heal_mode, roots, stream_voices, wait_for
from rood_rpc import OUT, Game, RpcError


def recorded(game):
    return game.call("system")["audio_recorded"]


def intro(game):
    game.pause()
    game.run(1000 - game.status()["vsync"])
    if game.value("pc_display_movie") != 1:
        raise RpcError("the intro movie is not playing at vsync 1000")


def fight(game):
    game.call("room_goto", hold=True, zone=48, room=10, enemies=True, scripts=False)
    for _ in range(80):
        game.run(20)
        if game.call("room_goto", action="status")["phase"] in (0, 4):
            state = game.state()
            if (state["zone"], state["room"]) == (48, 10):
                return
            break
    raise RpcError("the warp to fight 48,10 did not arrive")


def title_input(game):
    for button in ("down", "up", "down", "up"):
        old = game.value("pc_title_cursor")
        game.press(button, vsyncs=4, settle=56)
        if game.value("pc_title_cursor") == old:
            raise RpcError("the title cursor did not move")


def opening_input(game):
    state = game.state()
    if (state["zone"], state["room"]) != (1, 0):
        raise RpcError("New Game did not reach the first room")
    # Advance the prologue dialogue while its scripted sounds and music play.
    for _ in range(5):
        game.press("circle", vsyncs=4, settle=56)


def menu_input(game):
    game.press("triangle", vsyncs=4, settle=56)
    if game.value("vs_battle_menuState.currentMenu") != 0:
        raise RpcError("the field menu did not open")
    for button in ("down", "down", "up"):
        old = game.value("vs_battle_submenuStates[0]")
        game.press(button, vsyncs=4, settle=56)
        if game.value("vs_battle_submenuStates[0]") == old:
            raise RpcError("the field menu cursor did not move")


def ending_input(game):
    if not game.call("ending")["requested"]:
        raise RpcError("the ending request was rejected")
    game.run(60)  # let the XA stream start, as in stream_smoke


def prepare_heal(game):
    game.call("ui_menu", modern=False)
    game.call("skip_charging", mode="off")
    game.run(360)
    # L2 + Up opens the classic quick misc list, even with the null renderer.
    game.call("input", buttons=["l2"], vsyncs=80)
    game.run(30)
    game.press("up", vsyncs=3, settle=70)
    if heal_mode(game)[1] != 4 or game.value("vs_battle_shortcutInvoked") != 5:
        raise RpcError("the quick misc list did not open")
    game.press("circle", vsyncs=3, settle=1)
    wait_for(game, lambda: heal_mode(game) == (2, CLOSED), 300, "the target")
    game.run(20)
    if stream_voices(game) or not roots(game):
        raise RpcError("expected a Cure Root and no active stream before confirming the target")


def heal_input(game):
    confirm_cure_root(game)
    wait_for(game, lambda: stream_voices(game), 360, "the Cure Root ADPCM stream")


# name, checkpoint (None for the intro), vsyncs, MD5 of interleaved s16le PCM
SPANS = (
    ("title", "title", 600, "26f7ad21f8c6ea982182446832ff21d6"),
    ("opening", "opening", 600, "2fbfe36683f324a719da73d43125f376"),
    ("fight", "save_room", 600, "9756390ae61cec8fd4e23c783afd872f"),
    ("menu", "save_room", 300, "d8a6059ee340631582ac0e9f44bb9acc"),
    ("heal", "save_room", 480, "406c15e933d46ce67f6f60cb26d27efb"),
    ("intro", None, 900, "aebe0c008f552858bfcbaac764488c9c"),
    ("ending", "save_room", 900, "e109690d3247125077a378faf8dda80e"),
)
INPUT = {"title": title_input, "opening": opening_input, "menu": menu_input, "heal": heal_input}


def capture(name, checkpoint, fields, card, out):
    wav = out / f"{name}.wav"
    log = out / f"{name}.log"
    env = {"ROOD_OUT": str(out), "ROOD_SETTINGS": str(out / "settings.cfg"),
           "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_PLUGINS": str(out / "plugins"), "ROOD_PLUGIN_DATA": str(out / "plugin-data"),
           "ROOD_CARD2": str(out / "card2-absent.mcd")}
    play_card = out / f"{name}.mcd"
    if checkpoint in ("title", "save_room"):
        shutil.copyfile(card, play_card)
    options = dict(card=str(play_card), fast=True, headless="null", audio=f"wav:{wav}",
                   log=log, extra_env=env)
    game = launch_at(checkpoint, **options) if checkpoint else Game.launch(movies=True, **options)
    try:
        game.call("ui_menu", modern=False)
        if name == "intro":
            intro(game)
        elif name == "fight":
            fight(game)
            game.call("skip_charging", mode="off", reset=True)
        elif name == "ending":
            ending_input(game)
        elif name == "heal":
            prepare_heal(game)
            roots_before = roots(game)
        start = game.status()["vsync"]
        first = recorded(game)
        if name in INPUT:
            INPUT[name](game)
        game.run(start + fields - game.status()["vsync"])
        if game.status()["vsync"] != start + fields:
            raise RpcError(f"missed the end of the {fields}-vsync span")
        last = recorded(game)
        if name == "intro" and game.value("pc_display_movie") != 1:
            raise RpcError("the intro movie ended before the span did")
        if name == "heal" and (roots(game) != roots_before - 1 or stream_voices(game)):
            raise RpcError("the Cure Root was not used or its stream did not finish")
        if name == "fight":
            actions = game.call("skip_charging")["ended"].split()
            # Each entry is actor:action:wound_up:window_seen:window_at.
            if not any(action.split(":")[2] == "1" for action in actions):
                raise RpcError("no spell completed in fight 48,10")
    finally:
        game.close()

    log_text = log.read_text(errors="replace")
    if "[crash]" in log_text or "[UNIMPLEMENTED]" in log_text:
        raise RpcError("the game logged a crash or unimplemented call")
    if name == "ending" and "[disc] stream ENDING/ENDING.XA sector " not in log_text:
        raise RpcError("the ending XA stream was not read")

    # The writer updates the header periodically. Use the RPC sample offsets
    # and read through the actual end of the file, as the other WAV tests do.
    with wav.open("rb") as recording:
        recording.seek(44 + first * 4)
        pcm = recording.read((last - first) * 4)
    wav.unlink()
    digest = hashlib.md5(pcm).hexdigest()
    expected_frames = fields * 44100 * 1001 / 60000
    if abs(last - first - expected_frames) >= 1 or len(pcm) != (last - first) * 4 or not any(pcm):
        raise RpcError(f"invalid or silent PCM ({len(pcm)} bytes, md5 {digest})")
    return digest, start


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", type=pathlib.Path,
                        default=pathlib.Path(os.environ.get("ROOD_TEST_CARD", ROOT / "pc/build/test-card1.mcd")))
    parser.add_argument("--out", type=pathlib.Path, default=OUT, help="directory for logs and temporary recordings")
    parser.add_argument("--print", action="store_true", help="print the observed SPANS table for manual updates")
    args = parser.parse_args()
    if not args.card.is_file():
        parser.error(f"memory card not found: {args.card}")

    # Boot every span. The reference includes the sound driver's uninterrupted
    # field/sample clock and must be independent of the runner's snapshot cache.
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    failed = False
    rows = []
    with tempfile.TemporaryDirectory(prefix="audio-golden-", dir=out) as scratch:
        for name, checkpoint, fields, expected in SPANS:
            try:
                actual, start = capture(name, checkpoint, fields, args.card, pathlib.Path(scratch))
            except (OSError, RpcError) as exc:
                print(f"FAIL: {name}: {exc}", flush=True)
                failed = True
                continue
            matches = actual == expected
            failed |= not matches and not args.print
            print(f"{'ok' if matches or args.print else 'FAIL'}: {name} [{start}, {start + fields}) "
                  f"md5 {actual}" + (f" (expected {expected})" if not matches and not args.print else ""), flush=True)
            rows.append((name, checkpoint, fields, actual))
        for log in pathlib.Path(scratch).glob("*.log"):
            shutil.copyfile(log, out / log.name)
    if args.print:
        print("SPANS = (")
        for row in rows:
            print(f"    {row!r},")
        print(")")
    if failed:
        print("To update after reviewing an intentional change, rerun with --print and paste the SPANS table.")
        return 1
    print("PASS" if not args.print else "Printed reference rows for manual review.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
