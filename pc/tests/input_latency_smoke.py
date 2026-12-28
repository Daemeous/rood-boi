#!/usr/bin/env python3
"""Input latency: a key press from SDL's event queue to the screen (C5 T20-1, pc/docs/plans/2026-12-22-off-the-ps1-remaining.md;
RPC input_latency, pc/src/input_latency.h).

    python3 pc/tests/input_latency_smoke.py [--card CARD] [--out DIR] [--hz 60,144] [--probes 32] [--no-stall]

At the save room (the pinned test saves), the game running in real time (not fast) on a simulated display of each --hz, Up's key is
pressed --probes times at phases spread over a field. Each probe's steps, in ms after the press: the window thread puts it in the
game thread's queue (window), the game thread takes it (take), the first field's pad snapshot holds it (snapshot), and that field's
frame reaches the screen (screen: the first image after the snapshot, at its simulated vblank). The table gives min, mean and max of
each step and of the whole (total), and of the snapshot's lag: from the press reaching the game thread's queue to the start of the
field whose snapshot holds it.

Checks:
- every probe reached the screen
- the window thread's part is under WINDOW_MS for most probes (the pump wakes for the press)
- the frame of the snapshot's field is shown on the first vblank of the next field: shown - snapshot field start is one field plus
  less than one refresh
- READ_AFTER_WAIT (T20-2 flips it): False, input is read before the field's wait, so a press that reaches the queue during the
  wait waits for the next field's snapshot (some lags over a field); True, every lag is under a field
- the game's own part (paused, stepped from a mark, with and without Up held): the fields from the first snapshot holding Up to the
  first field whose step moves Ashley, at both phases of its 2-field frame (a full press-to-motion time is total + that many fields)
- the probe sees a known delay: with ROOD_TEST_PUMP_STALL=20:1 (the window thread's pump sleeps 20 ms each time it wakes) every
  probe's window part is at least 20 ms (--no-stall skips this run)

The numbers are written to OUT/input_latency.json. SKIP (77) without the pinned test card."""
import argparse
import json
import os
import pathlib
import sys
import time

os.environ.setdefault("ROOD_ARCH", "64")  # (before rood_rpc: it picks the binary at import)
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from test_saves import default_save  # noqa: E402

READ_AFTER_WAIT = True  # T20-2: the pad is read after the field's wait (snapshot.c)
WINDOW_MS = 2.0
STALL_MS = 20
STEPS = ("window", "take", "snapshot", "screen", "total", "lag")


def reaction(game, vsyncs=12):
    """The game's own part: from a mark, the fields from the first snapshot holding Up to the first field whose step moves Ashley
    (0: that field's own step), at both phases of the game's 2-field frame. Paused, stepped one field at a time, so exact."""
    def walk(held):
        game.rewind()
        if held:
            game.call("input", buttons="up", vsyncs=vsyncs)
        seen = []
        for _ in range(vsyncs):
            game.run(1)
            p = game.state()["player"]
            seen.append(json.dumps(p, sort_keys=True))
        return seen
    fields = []
    for phase in range(2):
        game.run(1 + phase)
        game.mark()
        still, moved = walk(False), walk(True)
        fields.append(next((k for k in range(vsyncs) if still[k] != moved[k]), None))
    return fields


def probes_at(card, out, hz, count, stall=None, react=False):
    env = {"ROOD_PRESENT_SIM_HZ": str(hz), "ROOD_WINDOW": "960x720"}
    if stall:
        env["ROOD_TEST_PUMP_STALL"] = stall
    name = f"{hz}hz" + ("-stall" if stall else "")
    game = launch_at("save_room", card=card, fast=False, log=out / f"game-{name}.log", extra_env=env)
    try:
        game.run(30)
        fields = reaction(game) if react else None
        game.pause(False)
        time.sleep(1.0)
        reply = game.call("input_latency", button="up", probes=count, hold_ms=40, timeout_ms=1000)
        game.pause(True)
    finally:
        game.close()
    reply["reaction_fields"] = fields
    return reply


def steps_of(p):
    """A probe's steps in ms (None when the probe did not reach the screen)."""
    if not p["seen"]:
        return None
    return {"window": p["queued"], "take": p["taken"] - p["queued"], "snapshot": p["snapshot"] - p["taken"],
            "screen": p["shown"] - p["snapshot"], "total": p["shown"], "lag": p["snapshot_field_start"] - p["queued"],
            "shown_after_start": p["shown"] - p["snapshot_field_start"]}


def table(rows):
    out = {}
    for s in STEPS:
        v = [r[s] for r in rows]
        out[s] = {"min": round(min(v), 3), "mean": round(sum(v) / len(v), 3), "max": round(max(v), 3)}
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="output directory")
    parser.add_argument("--hz", default="60,144")
    parser.add_argument("--probes", type=int, default=32)
    parser.add_argument("--no-stall", action="store_true")
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print(f"SKIP: no test card at {card}")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "input_latency_smoke"
    out.mkdir(parents=True, exist_ok=True)
    failures, report = [], {"read_after_wait": READ_AFTER_WAIT}

    def check(ok, text):
        print(("PASS " if ok else "FAIL ") + text)
        if not ok:
            failures.append(text)

    for n, hz in enumerate(float(h) for h in args.hz.split(",")):
        reply = probes_at(card, out, int(hz), args.probes, react=n == 0)
        if reply["reaction_fields"] is not None:
            fields = reply["reaction_fields"]
            check(all(f is not None for f in fields), f"the game's own part: Ashley moves {fields} fields after the first snapshot "
                  f"holding Up (at the frame's two phases; 0: that field's step), shown one field later")
            report["reaction_fields"] = fields
        field, refresh = reply["field_ms"], 1000.0 / hz
        rows = [steps_of(p) for p in reply["probes"]]
        seen = [r for r in rows if r]
        check(len(seen) == len(rows), f"{hz:g} Hz: {len(seen)} of {len(rows)} probes reached the screen")
        if not seen:
            continue
        t = table(seen)
        report[f"{hz:g}"] = {"field_ms": field, "steps": t, "probes": reply["probes"]}
        print(f"{hz:g} Hz (field {field:.3f} ms), ms after the press:")
        for s in STEPS:
            print(f"    {s:9} min {t[s]['min']:7.3f}  mean {t[s]['mean']:7.3f}  max {t[s]['max']:7.3f}")
        quick = sum(r["window"] < WINDOW_MS for r in seen)
        check(quick >= 0.9 * len(seen), f"{hz:g} Hz: the window thread's part under {WINDOW_MS} ms for {quick} of {len(seen)} probes")
        placed = [r["shown_after_start"] for r in seen]
        check(all(field - 0.05 <= v < field + refresh + 0.05 for v in placed),
              f"{hz:g} Hz: the snapshot field's frame is shown on the next field's first vblank "
              f"(shown - snapshot field start {min(placed):.3f} to {max(placed):.3f} ms; field {field:.3f}, refresh {refresh:.3f})")
        late = [r["lag"] for r in seen if r["lag"] > field + 0.5]
        if READ_AFTER_WAIT:
            check(not late, f"{hz:g} Hz: every press is in the first snapshot after it reaches the queue ({len(late)} a field late)")
        else:
            check(bool(late), f"{hz:g} Hz: read before the wait: {len(late)} of {len(seen)} presses that reached the queue during "
                  f"the wait are in the next field's snapshot (lag over a field)")
    if not args.no_stall:
        reply = probes_at(card, out, 60, 8, stall=f"{STALL_MS}:1")
        rows = [steps_of(p) for p in reply["probes"]]
        seen = [r for r in rows if r]
        windows = [r["window"] for r in seen]
        check(len(seen) == len(rows) and all(w >= STALL_MS for w in windows),
              f"pump stall {STALL_MS} ms: {len(seen)} of {len(rows)} probes seen, window part "
              f"{min(windows, default=0):.3f} to {max(windows, default=0):.3f} ms (at least {STALL_MS})")
        report["pump_stall"] = {"stall_ms": STALL_MS, "window_ms": windows}
    (out / "input_latency.json").write_text(json.dumps(report, indent=1))
    print(f"numbers: {out / 'input_latency.json'}")
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
