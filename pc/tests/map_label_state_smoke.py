#!/usr/bin/env python3
"""A save state made on the open Map loads with its labels as they were (snapshot.c's text chunk, ui_text.c pc_ui_text_calls_*).

The layout sets a string's glyphs from the printers' calls (pc_text_glyph). The Map prints its room label and area name once, when it
opens, and draws the same packets every frame after that. A state file that left the calls out loaded those packets with no call, so
their glyphs were set one by one in their cells, wide apart, until the Map printed them again. Kept by the packets' addresses the calls
could not come back either: the process that loads the state has the packets elsewhere. They are kept by what each sprite draws.

From the save room: open the Map, let it settle, and save a state. Then, in the same process and with interpolation off, log the laid-out
glyphs (RPC text_glyphs: each glyph's layout, image and place) of the next FRAMES vsyncs. Resume the state in a second process and log the
same vsyncs. The checks:
  - the loaded run draws laid-out text within a few vsyncs of the resume (its first game frame);
  - from that vsync on, every vsync's glyphs are the saved run's: the same layout, the same glyph images, at the same places.

Only the words are compared, not the pictures. The picture a state file restores (CHUNK_PICTURE) is the target at the 1x grid in 8 bits a
channel, without the text held for the window: until the game's first frame reaches the display the loaded run shows it (each string's
first glyph only), and the Map's afterimage blends those low-resolution edges into the next twenty or so vsyncs. That is the restored
picture's fidelity, an issue of its own (issue #89); this test is the printers' calls.

    python3 pc/tests/map_label_state_smoke.py [--card pc/build/test-card1.mcd] [--out DIR]

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import present_steps as PS  # noqa: E402
from map_present_smoke import open_map  # noqa: E402

FRAMES = 24
FIRST = 6  # vsyncs: the loaded run's first game frame comes within this many of the resume
failures = []


def check(ok, what):
    print(f"{'PASS' if ok else 'FAIL'}: {what}", flush=True)
    if not ok:
        failures.append(what)


def record(g):
    """{game vsync: the set of (layout, glyph image, x, y, path)} of the laid-out glyphs drawn over the next FRAMES vsyncs."""
    g.call("text_glyphs", start=True)
    g.run(FRAMES)
    g.call("text_glyphs", start=False)
    records, offset = [], 0
    while True:
        page = g.call("text_glyphs", offset=offset, limit=2000)
        records += page["glyphs"]
        if page["done"]:
            break
        offset = page["next_offset"]
    vsyncs = {}
    for call, vsync, layout, phase, piece, image, x, y, path, ident in records:  # (call and ident: the process's own numbering)
        vsyncs.setdefault(int(vsync), set()).add((int(layout), int(image), round(x, 2), round(y, 2), int(path)))
    return vsyncs


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(ROOT / "pc/build/test-card1.mcd"))
    parser.add_argument("--out", default=str(ROOT / "pc/build/map_label_state"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no pinned test card", flush=True)
        return 77
    out = pathlib.Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    state = out / "map.snap"
    state.unlink(missing_ok=True)
    r = PS.Run(out, args.card, PS.FIELD_HZ, False, tag="saved")
    try:
        g = r.g
        open_map(g)
        g.run(40)
        g.call("snapshot", action="save", path=str(state))
        start = g.status()["vsync"]
        saved = record(g)
    finally:
        r.close()
    r = PS.Run(out, args.card, PS.FIELD_HZ, False, tag="loaded", snapshot=str(state))
    try:
        loaded = record(r.g)
    finally:
        r.close()
    first = min(loaded, default=None)
    check(saved and first is not None and first - start <= FIRST,
          f"the loaded run draws its text from its first game frame (vsync {first}, the state's {start}; saved run's glyphs on {len(saved)} vsyncs)")
    differ = {v: len(saved.get(v, set()) ^ loaded[v]) for v in sorted(loaded)}
    check(first is not None and not any(differ.values()),
          f"from then on the loaded state's glyphs are the saved run's, vsync by vsync (glyphs that differ: {list(differ.values())})")
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
