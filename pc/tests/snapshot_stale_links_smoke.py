#!/usr/bin/env python3
"""After a heap starts over, the codec knows no link into the old one (pc/src/snapshot.c scrub_old_heap).

RPC snapshot {action: "stale"} walks the whole catalog as a save does and changes nothing: `stale`, the links that
name a place in the heap's reservation and would not encode; `heap_links`, every link holding a place in the
reservation (what a restart would clear); `complete`, whether the walk went through every owner (a reading counts
only then). A restart logs how many links it cleared and how many a walk right after it still finds.

    python3 pc/tests/snapshot_stale_links_smoke.py [--card pc/build/test-saves]

  - the save room: 0 stale, and links into the heap to clear (heap_links > 0); a soft reset with the heap as it was
    (not grown): the restart clears links and leaves 0, and the codec finds 0 stale at the title;
  - the heap filled and 15-7 loaded into its grown part, an idle event thread's cursor left in the grown part (as
    one keeps it after its script is freed): 0 stale in the room; after a soft reset (the heap back at its original size) the restart's walk goes
    through every owner, clears links and leaves 0, and the codec finds 0 at the title and 0 after Continue.
Before the codec's own walk cleared them, the soft reset left the room props' roster, the navigation and the actors
naming the old heap (snapshot_heap_restart_smoke: every save at the title refused); before the walk went on past a
refusal, a thread's cursor past the original capacity stopped it and left every owner after it stale.
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from checkpoints import launch_at  # noqa: E402
from rood_rpc import OUT, RpcError  # noqa: E402
from test_saves import default_save  # noqa: E402
from heap_growth_smoke import ORIGINAL  # noqa: E402
from ui_ashley_smoke import continue_game  # noqa: E402

failures = []
RESET = ["l1", "l2", "r1", "r2", "start", "select"]


def check(ok, message):
    print(("ok   " if ok else "FAIL ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def stale(g):
    """The stale links the codec finds over the whole catalog: a count only when its walk went through every owner."""
    try:
        r = g.call("snapshot", action="stale")
        return r["stale"] if r["complete"] else f"{r['stale']} (its walk stopped short)"
    except (RpcError, KeyError) as e:
        return f"no reading ({e})"


def soft_reset(g):
    g.call("input", buttons=RESET, vsyncs=6)
    g.run(120)


def restarts(log):
    """(cleared, left) of each restart the log names."""
    return [(int(a), int(b)) for a, b in
            re.findall(r"heap started over: (\d+) links into the old heap cleared, (\d+) left", log.read_text(errors="replace"))]


def heap_links(g):
    try:
        r = g.call("snapshot", action="stale")
        return r["heap_links"] if r["complete"] else -1
    except (RpcError, KeyError):
        return -1


def reset_checks(g, log, what):
    before = len(restarts(log))
    soft_reset(g)
    new = restarts(log)[before:]
    check(g.call("heap")["capacity"] == ORIGINAL and len(new) >= 1 and new[0][0] > 0 and all(b == 0 for _, b in new),
          f"{what}: the heap started over, its restart cleared links into the old heap and left none ({new})")
    check(stale(g) == 0, f"{what}: {stale(g)} stale links at the title")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    card = pathlib.Path(args.card)
    if not card.exists():
        print(f"skip: no saves {card}: the save room is needed")
        return 0
    out = OUT / "snapshot_stale_links"
    out.mkdir(parents=True, exist_ok=True)

    log = out / "plain.log"
    g = launch_at("save_room", card=str(card), fast=True, log=log)
    try:
        g.run(10)
        n = heap_links(g)
        check(stale(g) == 0 and n > 0, f"save room: {stale(g)} stale links, {n} links into the heap")
        reset_checks(g, log, "soft reset, heap not grown")
    finally:
        g.close()

    log = out / "grown.log"
    g = launch_at("save_room", card=str(card), fast=True, log=log)
    try:
        g.run(10)
        g.call("heap", action="hold", fill=True)
        g.call("room_goto", hold=True, zone=15, room=7, enemies=False, scripts=False)
        for _ in range(80):
            g.run(10)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(60)
        st = g.state()
        # an inactive event thread keeps its cursor in a script the grown part held (the codec saves it as a place
        # in the heap; the room's own script buffer is an early block, so the last thread stands in for one)
        h = g.call("heap")
        idle = 3
        kept = g.value(f"vs_event_threadCursors[{idle}]")
        g.store(f"vs_event_threadCursors[{idle}]", h["base"] + ORIGINAL + 0x100)
        cursor = g.value(f"vs_event_threadCursors[{idle}]")
        check((st["zone"], st["room"]) == (15, 7) and h["capacity"] > ORIGINAL and kept == 0
              and h["base"] + ORIGINAL <= cursor < h["base"] + h["capacity"] and stale(g) == 0,
              f"15-7 in the grown heap ({h['capacity']:#x}), an idle thread's cursor in its grown part ({cursor:#x}): "
              f"{stale(g)} stale links")
        g.call("heap", action="release")
        reset_checks(g, log, "soft reset, heap grown")
        continue_game(g)
        st = g.state()
        check(st.get("zone", 0) != 0 and stale(g) == 0, f"after Continue, in {st.get('zone')}-{st.get('room')}: "
              f"{stale(g)} stale links")
    finally:
        g.close()
    bad = [line for p in (out / "plain.log", out / "grown.log") for line in p.read_text(errors="replace").splitlines()
           if "[crash]" in line or "validation:" in line or "walk stopped short" in line]
    check(not bad, "no crash, validation message or short restart walk" + (f": {bad[:3]}" if bad else ""))
    if failures:
        print(f"FAIL: {len(failures)} checks failed")
        return 1
    print("PASS: after a heap starts over the codec knows no link into the old one")
    return 0


if __name__ == "__main__":
    sys.exit(main())
