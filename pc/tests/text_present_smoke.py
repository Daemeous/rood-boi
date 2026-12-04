#!/usr/bin/env python3
"""Text boxes, the targeting sphere and the map at the display's rate (T2 slice 3: pc/docs/plans/2026-12-01-t2-display-rate.md): a talk bubble's
zoom (and a window's growth) is drawn by the claim's own draw function from the box's record at the image's moment between two game frames (phase
lists, rood.classic's M.at.text_frame and M.at.text_band), and at the game's own frames the picture is the game's.

    python3 pc/tests/text_present_smoke.py [--card pc/build/test-card1.mcd] [--out DIR] [--hz 144] [--scenes bubble,...] [--pics DIR] [--extras]

Each scene is played twice on a simulated display (ROOD_PRESENT_SIM_HZ: the same images every run), with interp_ui_text 1 (the default) and 0 (the
game's picture held between its frames), the same inputs, the burst of images around the move compared image by image:

- the game's memory (RPC snapshot hash: statics, heap, overlays) is the same in both runs;
- before the piece starts to move and from its last game frame on every image of the two runs is the same, and so is each image at a game frame
  inside the move (the image at the tick is today's);
- the images between differ only inside the piece's box (the bubble's rectangle);
- the piece changes on most image pairs while it moves (the display's rate) and in the held run only at the game's frames (the tracked outline's
  changes a second);
- --extras: interpolation off (one image a field): every whole image is the same with interp_ui_text 1 and 0.

--pics DIR keeps the images of each scene: game imagery, keep it out of git. SKIP (77) without the pinned test card."""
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

failures = []
COUNT = 120


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def act_run(vsyncs):
    return lambda g: g.run(vsyncs)


def bubble_rate(frames, hz):
    """The talk bubble's top-left corner (its paper's outline) changes a second while it zooms (present_steps.track_bbox)."""
    return PS.track_bbox(frames, (0.1, 0.05, 0.9, 0.7), hz, PS.paper).get("moves_per_second")


# name: (checkpoint, needs the card, setup, act, rate of the piece in game pixels' box limit (w, h), the burst's images, what moves)
SCENES = {
    "bubble": dict(checkpoint="first_bubble", card=False, setup=lambda g: None, act=act_run(60), rate=bubble_rate, box=(200, 90),
                   count=COUNT, what="the opening's first talk bubble zooms in"),
}


def play(out, card, hz, text, scene, interp=True, tag=None):
    s = SCENES[scene]
    r = PS.Run(out, card if s["card"] else None, hz, interp, checkpoint=s["checkpoint"], settings=f"interp_ui_text {text}\n",
               tag=tag or f"text_{scene}_{text}{'' if interp else 'c'}")
    try:
        g = r.g
        s["setup"](g)
        frames = PS.burst(g, "text", s["count"] if interp else s["count"] // 2, lambda: s["act"](g), r.dir)
        h = g.call("snapshot", action="hash")
        return frames, (h["state"], h["heap"], h["overlays"])
    finally:
        r.close()


def span(on, off):
    """The images where the two runs differ: (first, last), the bounding box (x0, y0, x1, y1) of every differing pixel, the list of them."""
    box = [10 ** 9, 10 ** 9, -1, -1]
    which = []
    for i, (a, b) in enumerate(zip(on, off)):
        d = (a != b).any(axis=2)
        if not d.any():
            continue
        ys, xs = np.nonzero(d)
        box = [min(box[0], xs.min()), min(box[1], ys.min()), max(box[2], xs.max()), max(box[3], ys.max())]
        which.append(i)
    return (which[0], which[-1], box, which) if which else (None, None, box, which)


def save_pics(pics, scene, tag, frames, lo, hi):
    from PIL import Image
    d = pathlib.Path(pics) / scene / tag
    shutil.rmtree(d, ignore_errors=True)
    d.mkdir(parents=True)
    for i, f in enumerate(frames):
        if lo is None or lo - 2 <= i <= hi + 2:
            Image.fromarray(f).save(d / f"{i:03d}.png")


def run_scene(scene, out, card, hz, pics, extras=False):
    s = SCENES[scene]
    held, held_state = play(out, card, hz, 0, scene)
    moving, moving_state = play(out, card, hz, 1, scene)
    n = min(len(held), len(moving))
    check(n >= 40, f"{scene}: both runs gave their images ({len(held)}, {len(moving)})")
    check(held_state == moving_state, f"{scene}: the game's memory (statics, heap, overlays) is the same with and without the presenter")
    lo, hi, box, which = span(moving[:n], held[:n])
    check(len(which) >= 10, f"{scene}: the runs differ between the game's frames ({len(which)} images)")
    if len(which) < 10:
        return
    before = sum(1 for i in range(0, lo) if (moving[i] != held[i]).any())
    after = sum(1 for i in range(hi + 1, n) if (moving[i] != held[i]).any())
    check(before == 0 and after == 0, f"{scene}: before the move and from its last game frame on every image is the game's ({before} and {after} differ)")
    same = sum(1 for i in range(lo, hi + 1) if not (moving[i] != held[i]).any())
    check(same >= 1, f"{scene}: an image at a game frame inside the move is the game's ({same} of the {hi - lo + 1} are the same in both runs)")
    h, w, _ = held[0].shape
    gp = 240.0 / h  # game pixels per view pixel
    bw, bh = (box[2] - box[0] + 1) * gp, (box[3] - box[1] + 1) * gp
    print(f"  the images that differ ({len(which)}, {lo}..{hi}) lie in a box of {bw:.0f} x {bh:.0f} game pixels", flush=True)
    check(bw <= s["box"][0] and bh <= s["box"][1], f"{scene}: they differ only inside the piece ({bw:.0f} x {bh:.0f} game pixels, at most {s['box'][0]} x {s['box'][1]})")
    moves, held_moves = s["rate"](moving[:n], hz), s["rate"](held[:n], hz)
    print(f"  the piece changes {moves} a second with the presenter, {held_moves} without", flush=True)
    check(moves is not None and moves >= 100.0, f"{scene}: with the presenter the piece changes on most images while it moves ({moves} a second)")
    check(held_moves is not None and held_moves <= 45.0, f"{scene}: without it only at the game's frames ({held_moves} a second)")
    if pics:
        save_pics(pics, scene, "moving", moving[:n], lo, hi)
        save_pics(pics, scene, "held", held[:n], lo, hi)
    if extras:
        off, off_state = play(out, card, hz, 0, scene, interp=False)
        on, on_state = play(out, card, hz, 1, scene, interp=False)
        m = min(len(off), len(on))
        whole = sum(1 for a, b in zip(off[:m], on[:m]) if (a != b).any())
        check(m >= 20 and whole == 0, f"{scene}: interpolation off: every whole image is the same with interp_ui_text 1 and 0 ({whole} of {m} differ)")
        check(off_state == on_state, f"{scene}: interpolation off: the game's memory is the same too")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(D.default_card()))
    parser.add_argument("--out", help="a directory for the runs")
    parser.add_argument("--pics", help="keep the images here")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--scenes", default=",".join(SCENES))
    parser.add_argument("--extras", action="store_true", help="the interpolation-off runs of each scene")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = (pathlib.Path(args.out) if args.out else pathlib.Path("pc/build/text_present")).resolve() / "text_present"
    out.mkdir(parents=True, exist_ok=True)
    for scene in args.scenes.split(","):
        run_scene(scene, out, args.card, args.hz, args.pics, extras=args.extras)
    print("FAIL" if failures else "PASS", flush=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
