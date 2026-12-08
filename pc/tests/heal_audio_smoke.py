#!/usr/bin/env python3
"""The sound after a Cure Root decays: no endless echo.

    python3 pc/tests/heal_audio_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

The Cure Root effect streams ADPCM through alternating halves of SPU RAM.
The host feeder refills those buffers on voice reads and the driver keys
the voices off when they reach the stream's silent end block.

Needs a card whose first save is in the save room (skipped otherwise).
Continues it (save state, fast), records the audio (ROOD_AUDIO=wav), uses a
Cure Root through the modern menus (Items > Misc, the first row) with the
battle charging option off, and runs 12 s more in the field. Checks:
  - the Cure Root was used (the stack one less) and its sound was streamed
    (g_Sound_Cutscene_StreamState.VoicesInUseFlags set during the action);
  - the stream was fed: its bytes still to load seen at three or more values;
  - the driver ended the stream: VoicesInUseFlags back to 0 before the
    field is back;
  - 2 s after the field is back (RPC spu) the stream's voices are keyed
    off and silent, the feeder is idle, and the reverb (master enable,
    the stream voices' sends) is as before the heal;
  - the audio from 2 s to 10 s after the field is back is the room's again:
    its level at most 1.3x the 5 s before the menu opened, and no repeating
    phrase (normalised autocorrelation of the samples over 50 ms..1 s lags
    below 0.4; the loop measured 0.64 at 7168 samples, the room ~0.1).
--out keeps the logs and the recording."""
import argparse
import os
import pathlib
import shutil
import struct
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, RpcError  # noqa: E402
from checkpoints import launch_at  # noqa: E402

CURE_ROOT = 323
CLOSED = 0x3F
RATE = 44100
LEVEL_RATIO, REPEAT_LIMIT = 1.3, 0.4


def card_default():
    env = os.environ.get("ROOD_TEST_CARD")
    return pathlib.Path(env) if env else ROOT / "pc/build/test-card1.mcd"


def samples(wav):
    """The recording as mono floats (the header's length is only updated once a second: read to the end)."""
    import numpy as np

    raw = np.fromfile(wav, dtype=np.int16, offset=44)
    return raw[: len(raw) // 2 * 2].reshape(-1, 2).astype(np.float64).mean(axis=1)


def rms(x):
    return float((x ** 2).mean() ** 0.5)


def repeat_peak(x):
    """Largest normalised autocorrelation over lags 50 ms..1 s, and its lag in samples."""
    import numpy as np

    n = len(x)
    x = x - x.mean()
    f = np.fft.rfft(x, 2 * n)
    r = np.fft.irfft(f * np.conj(f))[:n]
    r /= r[0]
    lo, hi = int(0.05 * RATE), int(1.0 * RATE)
    k = lo + int(np.argmax(r[lo:hi]))
    return float(r[k]), k


def heal_mode(game):
    return game.data("vs_battle_execMode", 1)[0], game.value("vs_battle_menuState.currentMenu")


def wait_for(game, pred, limit, what, step=2):
    for elapsed in range(0, limit + 1, step):
        if pred():
            return
        if elapsed + step <= limit:
            game.run(step)
    raise RpcError(f"{what}: not after {limit} vsyncs (mode {heal_mode(game)})")


def stream_voices(game):
    return game.value("g_Sound_Cutscene_StreamState.VoicesInUseFlags")


def roots(game):
    raw = game.data("vs_main_inventory.misc[0].id", 64 * 4)
    return sum(raw[k * 4 + 2] for k in range(64) if struct.unpack_from("<H", raw, k * 4)[0] == CURE_ROOT)


def prepare_cure_root(game):
    """Use the modern item menu up to the target confirmation."""
    def ui():
        return game.call("ui_menu")

    for _ in range(6):
        if ui().get("visible") and heal_mode(game)[1] == 0:
            break
        game.press("triangle", vsyncs=3, settle=4)
        try:
            wait_for(game, lambda: ui().get("visible") and heal_mode(game)[1] == 0, 120, "the menu")
        except RpcError:
            game.run(8)
    for _ in range(8):
        if ui().get("tab") == "items":
            break
        game.press("r1", vsyncs=3, settle=4)
    for _ in range(8):
        if ui().get("items", {}).get("category") == "misc":
            break
        game.press("r2", vsyncs=3, settle=4)
    game.press("circle", vsyncs=3, settle=4)
    for _ in range(10):
        menu = ui()["items"]
        if menu.get("mode") == "actions" and menu["actions"][menu["action"]]["id"] == "use":
            break
        game.press("down", vsyncs=3, settle=4)
    game.press("circle", vsyncs=3, settle=1)
    wait_for(game, lambda: heal_mode(game) == (2, CLOSED), 300, "the target")
    game.run(20)


def confirm_cure_root(game):
    for _ in range(6):  # the target cursor takes presses once it is up
        game.call("input", buttons=["circle"], vsyncs=3)
        game.run(4)
        if game.data("_cameraMode", 1)[0] not in (1, 3):
            return
        game.run(36)
    raise RpcError("the Cure Root target was not confirmed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(card_default()))
    parser.add_argument("--out", help="keep the logs here")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else OUT / "heal_audio").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True, exist_ok=True)
    card = out / "card1.mcd"
    shutil.copyfile(args.card, card)
    lights = pathlib.Path(tempfile.mkdtemp(prefix="lights-", dir=out))
    env = {"ROOD_LIGHTS": str(lights), "ROOD_PREFABS": str(out / "prefabs"),
           "ROOD_LIGHTING": str(out / "lighting"), "ROOD_GI": "0"}
    (out / "prefabs").mkdir()
    (out / "lighting").mkdir()
    if not os.environ.get("ROOD_OUT"):  # Continue reads the card only with ROOD_OUT set (run.py sets it)
        env["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    socket = os.environ.get("ROOD_RPC") or f"/tmp/rood-heal-{os.getpid()}.sock"
    wav = out / "audio.wav"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env=env, socket_path=socket,
                  audio=f"wav:{wav}")
    try:
        def recorded():
            return g.call("system")["audio_recorded"]

        g.call("ui_menu", modern=True)
        g.call("skip_charging", mode="off")
        g.run(60)
        base_from = recorded()
        g.run(300)
        base_to = recorded()
        before = roots(g)
        spu_before = g.call("spu")
        check(stream_voices(g) == 0, "no stream before the heal")
        prepare_cure_root(g)
        confirm_cure_root(g)
        # The action, polled for the stream; then back in the field.
        streamed, ended_at, lefts = 0, None, []
        for n in range(0, 1200, 4):
            s = stream_voices(g)
            streamed |= s
            if s:
                lefts.append(g.call("spu")["stream"]["bytes_left"])
            if streamed and not s and ended_at is None:
                ended_at = n
            if n >= 400 and heal_mode(g)[0] == 1:
                break
            g.run(4)
        wait_for(g, lambda: heal_mode(g)[0] == 1, 600, "back in the field", step=10)
        field = recorded()
        check(roots(g) == before - 1, f"the Cure Root was used ({before} -> {roots(g)})")
        check(streamed != 0, f"its sound was streamed (voices {streamed:06x})")
        loads = sorted(set(lefts), reverse=True)
        check(len(loads) >= 3, f"the host feeder loaded {len(loads)} parts "
              f"(bytes left {', '.join(hex(v) for v in loads[:8])}{', ...' if len(loads) > 8 else ''})")
        check(ended_at is not None and stream_voices(g) == 0,
              f"the driver ended the stream (VoicesInUseFlags 0"
              + (f", {ended_at} vsyncs after the action started)" if ended_at is not None
                 else f"; still {stream_voices(g):06x} in use)"))
        g.run(120)
        spu = g.call("spu")
        check(not (spu["keyed"] | spu["sounding"]) & streamed,
              f"the stream's voices are keyed off and silent 2 s after the field is back "
              f"(keyed {spu['keyed']:06x}, sounding {spu['sounding']:06x}, stream {streamed:06x})")
        check(spu["stream"]["next_block"] == 0 and not spu["reverb_voices"] & streamed
              and spu["reverb"] == spu_before["reverb"],
              f"the feeder is idle and the reverb is as before the heal (stream {spu['stream']}, "
              f"master {spu_before['reverb']} -> {spu['reverb']}, sends {spu_before['reverb_voices']:06x} -> "
              f"{spu['reverb_voices']:06x})")
        g.run(600)
        log = pathlib.Path(g.log).read_text(errors="replace")
        check("[UNIMPLEMENTED]" not in log and "[crash]" not in log, "no crash")
    finally:
        g.close()

    x = samples(wav)
    base = x[base_from:base_to]
    after = x[field + 2 * RATE: field + 10 * RATE]
    if not check(len(after) == 8 * RATE, f"recorded 10 s after the field is back ({len(x) - field} frames)"):
        return 1
    level, room = rms(after), rms(base)
    check(level <= LEVEL_RATIO * room,
          f"the level 2-10 s after the heal is the room's: RMS {level:.0f} vs {room:.0f} before "
          f"({level / room:.2f}x, <= {LEVEL_RATIO}x)")
    peak, lag = repeat_peak(after)
    base_peak, _ = repeat_peak(base)
    check(peak < REPEAT_LIMIT,
          f"nothing repeats after the heal: autocorrelation {peak:.2f} at {lag} samples (< {REPEAT_LIMIT}; "
          f"the room before: {base_peak:.2f})")
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
