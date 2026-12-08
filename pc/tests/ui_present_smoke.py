#!/usr/bin/env python3
"""The classic UI's presenters (T2 slice 1: pc/docs/plans/2026-12-01-t2-display-rate.md): a battle number over an actor floats at the
display's rate, and at the game's own frames its picture is the game's.

    python3 pc/tests/ui_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144]

The game's own status tick makes a damage number over Ashley (damage_numbers_smoke.py's route) and, as miss_stroke_smoke.py does, the
same label as MISS. Each is played twice on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), with interp_ui 1
(the default: the presenter) and interp_ui 0 (the game's picture held between its frames), and the burst of images over the number is
compared image by image:

- outside the number's box every image is the same in both runs (the presenter touches nothing else);
- the game's memory (RPC snapshot hash) is the same in both runs: a presenter reads the game's state and writes none;
- at the game's frames the picture is the game's: the images that show a game frame as it was drawn (the first image of each frame,
  one in five at 144 Hz: the renderer shows the frame buffer itself, t = 0; the others are in-betweens) are the same in both runs inside
  the box too, and the presenter's run differs from the game's on the images in between (the number is somewhere else there).

The cadence itself (the number's picture changing on every image) is display_rate_smoke.py's row.

SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import numpy as np  # noqa: E402
import present_steps as PS  # noqa: E402
import damage_numbers_smoke as D  # noqa: E402

GAUGES = (0.0, 0.0, 0.5, 0.2)  # picture fractions: the status display's gauges (HP, MP, risk)
BOX = {"damage": (0.46, 0.22, 0.56, 0.64), "miss": (0.36, 0.22, 0.60, 0.64)}  # picture fractions around the number
failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def crop(frame, box):
    h, w, _ = frame.shape
    return frame[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)]


def play(out, card, hz, interp_ui, kind):
    """The images of a burst over a number (a damage number or MISS), with interp_ui 0 or 1."""
    r = PS.Run(out, card, hz, True, settings=f"interp_ui {interp_ui}\n", tag=f"{kind}_{interp_ui}")
    try:
        g = r.g
        s = D.Session.__new__(D.Session)
        s.out, s.g = r.dir, g
        g.run(60)
        g.store(D.ACTOR2 + ".currentHP", 100)
        st = g.value(D.ACTOR2 + ".statuses")
        g.store(D.ACTOR2 + ".statuses", st | D.POISON)
        g.store(D.ACTOR2 + ".statusTimers[5]", 2)
        for _ in range(400):
            g.run(1)
            if s.count() and s.label()["kind"] == 1:
                break
        g.store(D.ACTOR2 + ".statuses", st & ~D.POISON)
        if kind == "miss":
            raw = bytearray(s.label()["raw"])
            raw[14], raw[11] = 2, 20  # MISS (vs_battle_updateAndDrawFloatingLabels: unkE == 2), aged to its last frames
            g.store_data(D.POOL + "[0]", bytes(raw))
        frames = PS.burst(g, kind, 60, lambda: g.run(34), r.dir)
        h = g.call("snapshot", action="hash")  # (the game's memory: statics, heap, overlays)
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(D.default_card()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--hz", type=float, default=144.0)
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else PS.OUT if hasattr(PS, "OUT") else pathlib.Path("pc/build/ui_present")
    out = (out / "ui_present").resolve()
    out.mkdir(parents=True, exist_ok=True)
    for kind in ("damage", "miss"):
        held, held_state = play(out, args.card, args.hz, 0, kind)
        moving, moving_state = play(out, args.card, args.hz, 1, kind)
        check(held_state == moving_state, f"{kind}: the game's memory (statics, heap, overlays) is the same with and without the presenter")
        n = min(len(held), len(moving))
        check(n >= 40, f"{kind}: both runs gave their images ({len(held)}, {len(moving)})")
        h, w, _ = held[0].shape
        k = (4.0 / 3.0) / (w / h)  # (16:9: the numbers over the actors are anchored at the centre, the gauges at the left edge)
        box = tuple(0.5 + (v - 0.5) * k if i % 2 == 0 else v for i, v in enumerate(BOX[kind]))
        gauges = (0.0, GAUGES[1], GAUGES[2] * k, GAUGES[3])
        mask = np.ones((h, w), bool)
        mask[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)] = False
        mask[int(gauges[1] * h):int(gauges[3] * h), int(gauges[0] * w):int(gauges[2] * w)] = False
        # (the rest of the picture is the same image by image: the presenter touches only the number, and the gauges, whose bars follow the HP
        # the hit or the poison takes: gauge_present_smoke.py is theirs)
        outside = sum(1 for a, b in zip(held[:n], moving[:n]) if (a[mask] != b[mask]).any())
        check(outside == 0, f"{kind}: outside the number's box every image is the same in both runs ({outside} of {n} differ)")
        differ = [i for i in range(n) if (crop(held[i], box) != crop(moving[i], box)).any()]
        same = n - len(differ)
        print(f"  {kind}: {len(differ)} of {n} images show the number elsewhere, {same} as the game drew it", flush=True)
        check(same >= 0.1 * n, f"{kind}: the images at the game's frames (one in five or so) are the game's own picture also inside the box ({same} of {n})")
        check(len(differ) >= 0.05 * n, f"{kind}: the presenter shows the number elsewhere on the images in between ({len(differ)} of {n})")
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
