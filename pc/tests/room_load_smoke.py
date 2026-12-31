#!/usr/bin/env python3
"""Room-to-room loads are not waited out (settings load_screen auto | always, load_screen_delay).

    python3 pc/tests/room_load_smoke.py --card pc/build/test-saves [--out DIR] [--report]

A door's change of room (after its screen transition has covered the screen) unloads the room, loads the zone and room files and the
sound slots, and drains the object-data queue, each wait a vblank on the PS1 (about 22 per room entry). From the save room the game is
warped (RPC room_goto: the door's own path) through rooms of the same zone and of other zones, reading the game's load trace
(ROOD_LOAD_TRACE: "room load begin" ... "room load ended" with the vblank count and the wall time):
  - auto (default): every room entry takes at most MAX_TICKS vblanks and MAX_MS of wall time (the waits are not slept; the loops
    around them iterate as often as before);
  - always: the original's waits (one entry takes MIN_TICKS vblanks or more, SUM_TICKS in all), so the check above measures something;
  - auto with load_screen_delay 0: the delay has passed at once, as in a load slower than the delay: the window presents at the waits, the
    vblanks are auto's (the load's length on this machine never changes the game) and no NOW LOADING picture is drawn over a room change.
  - the same sound: the mix recorded across a room change that changes the music and one that continues it is the same bytes under
    always and auto (a skipped wait runs the field's sound as its vblank would have: the fades and the sound slots' loads play out);
  - the same state: from one checkpoint (RPC snapshot mark / rewind) a room entered under always and under auto reaches the same
    game state (every field of RPC battle_state: the rng, every actor, object and AI field) at the first frame and at 2, 8, 60 and 120
    vsyncs after it, which proves the loops iterate as often and nothing the game reads depends on the waits (the AI's work budget did);
  - the same memory however slow the load: the room entered with the delay passed at once and with it never passed takes the same
    vblanks and leaves the game's whole memory (RPC snapshot hash) the same at each of those vsyncs;
Each entry ends in the new room (the game's zone and room), and the run ends alive with no crash logged."""
import argparse
import os
import pathlib
import re
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, RpcError  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

MARK = re.compile(r"\[load\] (.+?)\s+tick=(\d+) ms=(\d+)")
ROOMS = ((15, 0), (15, 1), (48, 3), (40, 20), (40, 21))  # (across zones, inside one zone, back to where the card is)
MAX_TICKS = 4
MAX_MS = 150
MIN_TICKS = 10  # (a room of the zone already loaded takes 1, a new zone 5 to 13: files are read when asked for, so what is left is the
SUM_TICKS = 30  # game's own waits, the sound slots' fades and the object-data queue's drain)


def entries(log):
    """[(vblanks, ms)] of each room load in the trace, in order."""
    marks = [(m.group(1), int(m.group(2)), int(m.group(3)))
             for m in map(MARK.match, log.read_text(errors="replace").splitlines()) if m]
    out, begin = [], None
    for label, tick, ms in marks:
        if label == "room load begin":
            begin = (tick, ms)
        elif label == "room load ended" and begin:
            out.append((tick - begin[0], ms - begin[1]))
            begin = None
    first = next((i for i, (l, _, _) in enumerate(marks) if l == "room load begin"), len(marks))
    return out, [l for l, _, _ in marks[first:]]  # (the labels from the first room change on: a boot's own loads may show the picture)


def run_case(card, out, name, settings, fast=True, device=False):
    work = out / name
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    (work / "settings.cfg").write_text("".join(f"{k} {v}\n" for k, v in settings.items()))
    log = work / "game.log"
    env = {"ROOD_LOAD_TRACE": "1", "ROOD_OUT": str(work), "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_SCALE": "1",
           "ROOD_GI": "0"}
    if device:  # an audio device (SDL's dummy driver, clocked by the wall time): the sound runs on its own thread
        env["SDL_AUDIODRIVER"] = "dummy"
    game = launch_at("save_room", card=card, fast=fast, log=log, extra_env=env, **({"audio": "device"} if device else {}),
                     socket_path=f"/tmp/rood-roomload-{os.getpid()}.sock")
    arrived = []
    try:
        for where in ROOMS:
            game.call("room_goto", zone=where[0], room=where[1], scripts=False, enemies=False)
            at = None
            for _ in range(60):  # the transition, the load, the first frames
                game.run(10)
                st = game.state()
                at = (st["zone"], st["room"])
                if at == where and len(entries(log)[0]) > len(arrived):
                    break
            for _ in range(60):  # the warp's own steps end (the next request waits for the field)
                game.run(10)
                if game.call("room_goto", action="status")["phase"] == 0:
                    break
            arrived.append(at == where)
        alive = game.state() is not None
    except (OSError, RpcError):
        alive = False
    finally:
        try:
            game.close()
        except (OSError, RpcError):
            pass
    return arrived, alive, log


STATE_ROOMS = ((40, 20), (15, 0), (48, 3))
STATE_OFFSETS = (2, 3, 8, 60, 120)  # vsyncs after the load's end (the first frame's present)


def same_state(card, out):
    """[(room, [fields that differ at each offset])]: each room entered twice from one checkpoint, under always and under auto."""
    from build_compare import fields  # noqa: E402
    log = out / "same_state.log"
    game = launch_at("save_room", card=card, fast=True, log=log, extra_env={"ROOD_LOAD_TRACE": "1", "ROOD_GI": "0"},
                     socket_path=f"/tmp/rood-roomload-{os.getpid()}.sock")

    def ended():
        return sum(1 for l in log.read_text(errors="replace").splitlines() if "room load ended" in l)

    def enter(mode, room, delay=0.5, memory=False):
        game.rewind()
        game.call("settings", apply=f"load_screen {mode}")
        game.call("settings", apply=f"load_screen_delay {delay}")
        start = game.status()["vsync"]
        done = ended()
        game.call("room_goto", hold=True, zone=room[0], room=room[1], scripts=False, enemies=True)
        for _ in range(600):
            game.run(1)
            if ended() > done:
                break
        marks = [(m.group(1), int(m.group(2))) for m in map(MARK.match, log.read_text(errors="replace").splitlines()) if m]
        end = [t for l, t in marks if l == "room load ended"][-1]
        at = game.status()["vsync"] - end
        states = []
        for off in STATE_OFFSETS:
            game.run(off - at)
            at = off
            if memory:
                h = game.call("snapshot", action="hash")
                states.append((h["encoded"], h["state"], h["heap"], h["overlays"]))
            else:
                states.append(fields(game.call("battle_state")))
        return (end - start, states) if memory else states

    result, slow = [], []
    try:
        game.mark()
        for room in STATE_ROOMS:
            a, b = enter("always", room), enter("auto", room)
            result.append((room, [[f for f in x if x.get(f) != y.get(f)] for x, y in zip(a, b)]))
            slow.append((room, enter("auto", room, 0, True), enter("auto", room, 30, True)))
    finally:
        try:
            game.close()
        except (OSError, RpcError):
            pass
    return result, slow, log


def recorded(card, out, mode, hops):
    """The recorded mix (16-bit stereo bytes) from the checkpoint to 120 vsyncs after the last hop's load, the game booted in auto and
    switched to `mode` at the checkpoint (so every run's boot is the same and the recordings are equal up to it)."""
    out.mkdir(parents=True, exist_ok=True)
    wav = out / f"audio_{mode}_{len(hops)}.wav"
    log = out / f"audio_{mode}_{len(hops)}.log"
    saved = os.environ.get("ROOD_TEST_SNAPSHOTS")
    os.environ["ROOD_TEST_SNAPSHOTS"] = "0"  # (a game resumed from a save state records no audio)
    try:
        game = launch_at("save_room", card=card, fast=True, log=log, audio=f"wav:{wav}",
                         extra_env={"ROOD_LOAD_TRACE": "1", "ROOD_GI": "0"}, socket_path=f"/tmp/rood-roomload-{os.getpid()}.sock")
    finally:
        if saved is None:
            os.environ.pop("ROOD_TEST_SNAPSHOTS", None)
        else:
            os.environ["ROOD_TEST_SNAPSHOTS"] = saved

    def ended():
        return sum(1 for l in log.read_text(errors="replace").splitlines() if "room load ended" in l)

    try:
        game.call("settings", apply=f"load_screen {mode}")
        for room in hops:
            done = ended()
            game.call("room_goto", zone=room[0], room=room[1], scripts=False, enemies=True)
            for _ in range(600):
                game.run(1)
                if ended() > done:
                    break
            for _ in range(60):  # the warp's steps end
                game.run(10)
                if game.call("room_goto", action="status")["phase"] == 0:
                    break
        game.run(120)
    finally:
        game.close()
    return wav.read_bytes()[44:]


def audio_equal(card, out):
    """[(hops, equal, rms of the load's span)]: the recording of auto against always, byte for byte over the shorter."""
    import struct
    result = []
    for hops in ((15, 0), (15, 1)), ((48, 3), (15, 0)):
        a, b = recorded(card, out, "always", hops), recorded(card, out, "auto", hops)
        n = min(len(a), len(b))
        a, b = a[:n - n % 4], b[:n - n % 4]
        first = next((i for i in range(0, len(a), 4096) if a[i:i + 4096] != b[i:i + 4096]), None)
        samples = struct.unpack(f"<{len(a) // 2}h", a)
        rms = (sum(s * s for s in samples[-441000:]) / max(1, len(samples[-441000:]))) ** 0.5
        result.append((hops, first is None, first, rms, len(a)))
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    ap.add_argument("--report", action="store_true", help="only print the numbers")
    ap.add_argument("--paced", action="store_true", help="the game's own 59.94 Hz pacing (real wall times; the checks run unpaced)")
    args = ap.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "room_load"
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    for name, settings in (("auto", {"load_screen": "auto"}), ("always", {"load_screen": "always"}),
                           ("delay0", {"load_screen": "auto", "load_screen_delay": 0})):
        arrived, alive, log = run_case(args.card, out, name, settings, fast=not args.paced)
        got, labels = entries(log)
        print(f"  {name}: " + ", ".join(f"{z}/{r}: {t} vblanks {ms} ms" for (z, r), (t, ms) in zip(ROOMS, got)), flush=True)
        if args.report:
            continue
        check(all(arrived) and len(arrived) == len(ROOMS) and len(got) == len(ROOMS) and alive and "[crash]" not in log.read_text(errors="replace"),
              f"{name}: every room entry reaches its room ({len(got)} loads traced), the game alive, no crash")
        if name == "auto":
            fast = [t for t, _ in got]
            check(all(t <= MAX_TICKS for t, _ in got), f"auto: every room entry takes at most {MAX_TICKS} vblanks")
            check(all(ms <= MAX_MS for _, ms in got), f"auto: every room entry takes at most {MAX_MS} ms")
            check("loading screen shown (delay)" not in labels, "auto: no NOW LOADING picture over a room change")
        elif name == "always":
            check(max((t for t, _ in got), default=0) >= MIN_TICKS and sum(t for t, _ in got) >= SUM_TICKS,
                  f"always: the room entries wait the original's vblanks (one of at least {MIN_TICKS}, {SUM_TICKS} in all)")
        else:
            check([t for t, _ in got] == fast, f"delay 0: every room entry takes auto's vblanks ({[t for t, _ in got]}, {fast})")
            check(labels.count("room load held (delay)") >= 3, "delay 0: the window presents at the loads' waits")
            check("loading screen shown (delay)" not in labels, "delay 0: no NOW LOADING picture over a room change")
    arrived, alive, log = run_case(args.card, out, "device", {"load_screen": "auto"}, device=True)
    got, _ = entries(log)
    print("  device: " + ", ".join(f"{z}/{r}: {t} vblanks {ms} ms" for (z, r), (t, ms) in zip(ROOMS, got)), flush=True)
    if not args.report:
        # with a device the sound runs by the wall clock (its own thread): the room entries still skip their waits, the zone file being in when
        # it is queued (no wait under the old music's fade-out is left to be heard).
        check(all(arrived) and len(got) == len(ROOMS) and alive, "device: every room entry reaches its room")
        check(all(t == 0 for t, _ in got), "device: a room entry keeps no real vblank")
    if not args.report:
        states, slow, log = same_state(args.card, out)
        for room, (ticks_0, held), (ticks_30, never) in slow:
            check(ticks_0 == ticks_30 and held == never and all(h[0] for h in held),
                  f"zone {room[0]} room {room[1]}: a load past the delay takes the vblanks of one that never passes it ({ticks_0}, {ticks_30}) and leaves"
                  f" the same memory at {STATE_OFFSETS} vsyncs" + ("" if held == never else f" (differs at {[o for o, a, b in zip(STATE_OFFSETS, held, never) if a != b]})"))
        check(log.read_text(errors="replace").count("room load held (delay)") == len(STATE_ROOMS), "each of the loads past the delay presented at its waits")
        for room, diffs in states:
            check(not any(diffs), f"auto: zone {room[0]} room {room[1]} reaches the state always does at {STATE_OFFSETS} vsyncs after the load"
                  + ("" if not any(diffs) else f" (differ: {[d[:4] for d in diffs if d][:1]})"))
    if not args.report:
        for hops, equal, first, rms, size in audio_equal(args.card, out):
            check(equal and rms > 100, f"auto: the recorded mix across {' then '.join('%d/%d' % h for h in hops)} equals always's byte for byte"
                  f" ({size // 4} frames, RMS {rms:.0f} over the last 10 s)" + ("" if equal else f", first difference at byte {first}"))
    if failures:
        print(f"FAIL: {len(failures)} check(s)")
        return 1
    print("PASS: room entries load straight through, always is the original, a slow load is the same game")
    return 0


if __name__ == "__main__":
    sys.exit(main())
