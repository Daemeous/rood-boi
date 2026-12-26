#!/usr/bin/env python3
"""The talk bubbles as the renderer's own (T24; pc/src/bubble_native.inc; pc/docs/plans/2026-12-05-t24-effects.md): the game hands over each
bubble's outline edges and face cells, the renderer builds the outline, the textured faces, the shadows and their outlines at the draw.

    python3 pc/tests/bubbles_native_smoke.py [--card CARD] [--out DIR]
    python3 pc/tests/bubbles_native_smoke.py --record DIR      write the pictures for a later --against (run on the build before a change)
    python3 pc/tests/bubbles_native_smoke.py --against DIR     compare the pictures with a recording, pixel for pixel

Scene: the opening's first talk bubble (the checkpoint `first_bubble`: it zooms in just after), in 4:3 and widescreen at several ticks (the
bubble zooming in, open and steady). Checks:
- the RPC `bubbles` names the boxes drawn, with their cells (the faces and shadows are built at the draw);
- the game builds a bubble as two draw items (face with the frame's outline, shadow), the draw mode items, and no polygon or line (the item census: not 136 a frame);
- the runs of the scene give the same pictures;
- tuning (4:3): sessions started with bubble_shadow_dx / dy, bubble_shadow_color, bubble_outline_color and bubble_outline_width each make
  other pictures, and the game's values (the defaults) make the first ones: the look is data;
- --against: every picture is the recording's, pixel for pixel (the proof that moving the bubble's faces and shadows into the renderer
  changed nothing).

The pictures are game imagery: they stay in --out and the recording directory, not in git."""
import argparse
import pathlib
import shutil
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402
import sky_native_smoke as base  # noqa: E402

CHECKPOINT = "first_bubble"
TICKS = (22, 26, 30, 36, 90, 400)  # vsyncs after the checkpoint: the bubble zooming in, opening and steady
RUNS = 2
TUNING = {"shadow_dx": "bubble_shadow_dx 6\n", "shadow_dy": "bubble_shadow_dy -5\n", "shadow_color": "bubble_shadow_color 16711680\n",
          "outline_color": "bubble_outline_color 255\n", "outline_width": "bubble_outline_width 3\n",
          "defaults": "bubble_shadow_dx 2\nbubble_shadow_dy 2\nbubble_shadow_color 0\nbubble_outline_color 0\nbubble_outline_width 1\n"}


def pictures(s, census=False):
    g = s.game
    out, seen, found, done = {}, [], None, 0
    for k, tick in enumerate(TICKS):
        if tick > done:
            g.run(tick - done)
        done = tick
        out[k] = s.picture(f"tick{k}")
        seen.append(g.call("bubbles") if census else None)
    if census:
        found = base.sky_census(g, True)
    return out, seen, found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))  # (the run.py suites' argument: the opening's checkpoint needs no card)
    parser.add_argument("--out")
    parser.add_argument("--record")
    parser.add_argument("--against")
    args = parser.parse_args()
    record = pathlib.Path(args.record or args.against) if (args.record or args.against) else None
    out = (pathlib.Path(args.out) if args.out else OUT / "bubbles_native").resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    if record:
        record.mkdir(parents=True, exist_ok=True)
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    for wide in (False, True):
        tag = "16:9" if wide else "4:3"
        suffix = "wide" if wide else "43"
        runs = []
        for run in range(RUNS):
            s = base.Session(out, f"bubble{run}", wide, checkpoint=CHECKPOINT)
            try:
                pics, seen, census = pictures(s, census=run == 0 and not args.record)
                runs.append(pics)
                if census is not None:
                    shown = [i for i in seen if i["faces"] > 0]
                    check(len(shown) >= 3 and all(i["cells"] >= i["faces"] and i["shadows"] == i["faces"] for i in shown),
                          f"{tag}: the renderer draws {[i['cells'] for i in seen]} cells at the ticks ({len(shown)} with a bubble)")
                    mine = [x for x in census["sites"] if x["kinds"][13]]
                    frames = max(census["frames"], 1)
                    made = sum(x["kinds"][13] for x in mine)
                    check(bool(mine) and made >= frames and all(x["kinds"][3] == 0 and x["kinds"][4] == 0 for x in mine),
                          f"{tag}: a bubble's producer makes bubble items and no polygons or lines ({made} items over {frames} frames, {made / frames:.1f} a frame)")
                    other = sum(x["items"] - x["kinds"][13] for x in mine) / frames
                    check(made / frames + other < 12, f"{tag}: the producer's items a frame fell from about 136 to {made / frames + other:.1f}")
            finally:
                s.close()
        for k in range(len(TICKS)):
            check(base.digest(runs[0][k]) == base.digest(runs[1][k]), f"{tag} tick {TICKS[k]}: the runs give the same picture")
        check(len({base.digest(runs[0][k]) for k in runs[0]}) >= 4, f"{tag}: the bubble moves between the ticks (the pictures differ)")
        if args.record:
            np.savez(record / f"bubbles-{suffix}.npz", **{str(k): p for k, p in runs[0].items()})
            print(f"recorded {suffix}")
        elif args.against:
            was = np.load(record / f"bubbles-{suffix}.npz")
            for k in range(len(TICKS)):
                diff = int((np.abs(was[str(k)].astype(int) - runs[0][k].astype(int)).max(axis=2) > 0).sum())
                check(diff == 0, f"{tag} tick {TICKS[k]}: the picture is the recording's, pixel for pixel ({diff} pixels differ)")
        if not args.record and not wide:
            first = {k: base.digest(p) for k, p in runs[0].items()}
            for label, text in TUNING.items():
                t = base.Session(out, f"bubble-{label}", wide, checkpoint=CHECKPOINT, settings=text)
                try:
                    pics, _, _ = pictures(t)
                finally:
                    t.close()
                changed = [k for k in pics if base.digest(pics[k]) != first[k]]
                if label == "defaults":
                    check(not changed, f"{tag}: the game's values as settings draw the same pictures")
                else:
                    check(len(changed) >= 3, f"{tag}: {text.strip()} changes the picture at {len(changed)} of {len(TICKS)} ticks")
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the bubbles are the renderer's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
