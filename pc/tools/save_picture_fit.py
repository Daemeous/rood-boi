#!/usr/bin/env python3
"""Fits the camera each save location's picture is taken from (pc/assets/save_pictures/cameras.json).

The original game shows a stored 64 x 32 picture of each save location (MENU/SPMCIMG.BIN, palettes in MENU/MCDATA.BIN;
location = the save point's id - 1). This tool reads those pictures from the user's own game data at run time (nothing of
them is written to the repo; --keep DIR writes them for looking, keep that out of git), warps a running game to each
location's room, holds a camera through RPC save_picture_view {preview}, and searches for the camera whose render (cropped
and scaled as the stored save picture is) best matches the original's picture: close enough, not exact. The coordinates
are written to the table (RPC write).

    ROOD_ARCH=64 python3 pc/tools/save_picture_fit.py [--locations 1,2,5] [--card CARD] [--keep DIR] [--budget N]

The score is the mean of the correlation of the two pictures' brightness (a few pixels of blur) and of their edges
(gradient magnitude), both at 64 x 32; the original is lit by the save point's glow and ours is not, so colour is left out.
"""
import argparse
import json
import math
import os
import pathlib
import random
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402

W, H = 64, 32


def originals(data=ROOT / "data/MENU"):
    """The 35 location pictures as 32 x 64 x 3 uint8 arrays, by location id (1-based), from the user's game files."""
    sheet = np.fromfile(data / "SPMCIMG.BIN", np.uint8).reshape(256, 448)
    pal = np.fromfile(data / "MCDATA.BIN", "<u2")[:512].reshape(2, 256)
    out = {}
    for point in range(35):
        x0 = 64 + 128 * (point >> 4) + 64 * ((point >> 3) & 1)
        y0 = 32 * (point & 7)
        c = pal[1 if point >= 32 else 0][sheet[y0:y0 + H, x0:x0 + W]].astype(np.int32)
        out[point + 1] = np.stack([(c & 31) << 3, ((c >> 5) & 31) << 3, ((c >> 10) & 31) << 3], -1).astype(np.uint8)
    return out


def luma(a):
    a = a.astype(np.float32)
    y = a[..., 0] * 0.299 + a[..., 1] * 0.587 + a[..., 2] * 0.114
    return np.sqrt(y * 255.0)  # (a lift: the dark parts of a room count as much as the lit ones)


def blur(a):
    k = np.array([1, 2, 1], np.float32) / 4
    a = np.apply_along_axis(lambda r: np.convolve(np.pad(r, 1, mode="edge"), k, "valid"), 1, a)
    return np.apply_along_axis(lambda r: np.convolve(np.pad(r, 1, mode="edge"), k, "valid"), 0, a)


def ncc(a, b, w):
    """Correlation of a and b over the pixels weighted by w."""
    t = float(w.sum())
    a = a - float((a * w).sum() / t)
    b = b - float((b * w).sum() / t)
    d = math.sqrt(float((a * a * w).sum() * (b * b * w).sum()))
    return float((a * b * w).sum() / d) if d > 1e-6 else 0.0


def edges(a):
    gy, gx = np.gradient(a)
    return np.hypot(gx, gy)


def glow_mask(img):
    """Weights for the scoring: 0 where the original's save point glow is (blue well above red), spread a little."""
    a = img.astype(np.float32)
    glow = (a[..., 2] - (a[..., 0] + a[..., 1]) / 2) > 28
    grown = blur(blur(glow.astype(np.float32))) > 0.05
    return np.where(grown, 0.0, 1.0).astype(np.float32)


def equalise(y):
    """Contrast-normalised: each pixel replaced by its rank (0..1; equal pixels share theirs), so a dark render and a lit
    original compare by structure."""
    flat = y.ravel()
    values, inverse, counts = np.unique(flat, return_inverse=True, return_counts=True)
    below = np.cumsum(counts) - counts
    ranks = (below + (counts - 1) / 2.0) / max(1, flat.size - 1)
    return ranks[inverse].reshape(y.shape).astype(np.float32)


def blocks(a, f):
    h, w = a.shape
    return a[: h // f * f, : w // f * f].reshape(h // f, f, w // f, f).mean(axis=(1, 3))


def structure(img):
    """(coarse 16 x 8 brightness structure, 64 x 32 edge strength, orientation fields in 8 x 8 cells), all on the equalised luma."""
    e = blur(equalise(blur(luma(img))))
    gy, gx = np.gradient(e)
    return (blocks(e, 4), blur(np.hypot(gx, gy)), blocks(gx * gx - gy * gy, 8), blocks(2 * gx * gy, 8))


def features(img):
    return structure(img) + (glow_mask(img),)


def score(render, target):
    """Contrast-normalised structure at 16 x 8, edge strength and edge orientation; the original's glow is left out."""
    r = structure(render)
    t, w = target[:4], target[4]
    wc = (blocks(w, 4) > 0.5).astype(np.float32)
    w8 = (blocks(w, 8) > 0.5).astype(np.float32)
    wc = wc if wc.sum() >= 12 else np.ones_like(wc)
    w8 = w8 if w8.sum() >= 6 else np.ones_like(w8)
    wf = w if w.sum() >= 200 else np.ones_like(w)
    raw = (0.4 * ncc(r[0], t[0], wc) + 0.3 * ncc(r[1], t[1], wf)
           + 0.15 * ncc(r[2], t[2], w8) + 0.15 * ncc(r[3], t[3], w8))
    black = float((luma(render) < 14).mean())  # a view of nothing (the dark void, a wall's back) is not a match
    return raw * (1.0 - max(0.0, min(1.0, (black - 0.25) / 0.5)))


def crop_like_save(image, size=(W, H), zoom=1.0):
    """The stored picture's framing (save_picture.cpp on_frame): the view's full width over the lens zoom, the middle band."""
    w, h = image.size
    aspect = size[0] / size[1]
    cw = min(w, h * aspect) / zoom
    ch = cw / aspect
    box = ((w - cw) / 2, (h - ch) / 2, (w + cw) / 2, (h + ch) / 2)
    return image.resize(size, Image.BOX, box=box)


def forward(yaw, pitch):
    return np.array([math.cos(pitch) * math.sin(yaw), -math.sin(pitch), math.cos(pitch) * math.cos(yaw)])


def camera(p):
    """Parameters (target x, y, z, yaw, pitch, distance; the lens zoom rides along) -> position and target (world units, y down)."""
    t = np.array(p[:3], np.float64)
    f = forward(p[3], p[4])
    return [float(v) for v in t - f * p[5]], [float(v) for v in t]


class Fitter:
    def __init__(self, game, out):
        self.g = game
        self.out = pathlib.Path(out)
        self.n = 0

    def shot(self, location, zone, room, params):
        pos, tgt = camera(params)
        self.g.call("save_picture_view", room=[zone, room], position=pos, target=tgt, zoom=float(params[6]), preview=True)
        self.g.run(3)
        path = self.out / "shot.png"
        self.g.present_screenshot(path)
        self.n += 1
        return Image.open(path).convert("RGB")

    def evaluate(self, location, zone, room, params, target):
        return score(np.asarray(crop_like_save(self.shot(location, zone, room, params), zoom=params[6])), target)


def follow_prior(game):
    """The game's own follow camera (RPC save_picture_view reports it): its target, distance, yaw and pitch."""
    r = game.call("save_picture_view")
    pos, tgt = np.array(r["game_position"], np.float64), np.array(r["game_target"], np.float64)
    d = tgt - pos
    dist = float(np.linalg.norm(d))
    f = d / dist
    return {"target": tgt, "dist": dist, "yaw": math.atan2(f[0], f[2]), "pitch": math.asin(max(-1, min(1, -f[1])))}


def orbit(prior, yaw, dist_scale=1.0, pitch_deg=None, zoom=1.0, offset=(0, 0, 0)):
    pitch = prior["pitch"] if pitch_deg is None else math.radians(pitch_deg)
    return [float(prior["target"][0] + offset[0]), float(prior["target"][1] + offset[1]),
            float(prior["target"][2] + offset[2]), yaw, pitch, prior["dist"] * dist_scale, zoom]


def search(fit, location, zone, room, prior, target, budget, rng):
    """The follow camera's target orbited (yaw every 20 degrees; looking down 5 to 45 degrees in 10 degree steps; distance
    x0.4, 0.6, 0.8, 1; lens 1, 1.5, 2), then a shrinking random local search (target offsets included) on the best, from a
    step of a few degrees down to a degree."""
    best, best_p = -2.0, None
    fit.shot(location, zone, room, orbit(prior, prior["yaw"]))  # (the first present after the hide still has Ashley)
    for pitch in (-5, -15, -25, -35, -45):
        for dist in (1.0, 0.8, 0.6, 0.4):
            for zoom in (1.0, 1.5, 2.0):
                for k in range(18):
                    p = orbit(prior, prior["yaw"] + math.radians(20 * k), dist, pitch, zoom)
                    sc = fit.evaluate(location, zone, room, p, target)
                    if sc > best:
                        best, best_p = sc, p
    scale = np.array([50, 35, 50, 0.1, 0.07, prior["dist"] * 0.08, 0.15], np.float64)
    for spent in range(budget):
        cand = [float(v) for v in np.array(best_p) + np.array([rng.gauss(0, 1) for _ in range(7)]) * scale]
        cand[4] = max(math.radians(-60), min(math.radians(15), cand[4]))
        cand[5] = max(120, min(4000, cand[5]))
        cand[6] = max(1.0, min(3.0, cand[6]))
        sc = fit.evaluate(location, zone, room, cand, target)
        if sc > best:
            best, best_p = sc, cand
        if spent % 15 == 14:
            scale *= 0.88
    return best, best_p


def sweep(fit, location, zone, room, prior, original, work):
    """A contact sheet of the follow camera orbited about the save point (yaw every 10 degrees, its own distance, pitch and
    lens) beside the original: is the original's framing in the candidate set?"""
    cols, tw, th = 9, 170, 85
    fit.shot(location, zone, room, orbit(prior, 0.0))  # (the first present after the hide still has Ashley)
    shots = []
    for yaw in range(0, 360, 10):
        shots.append(crop_like_save(fit.shot(location, zone, room, orbit(prior, math.radians(yaw))), (tw, th), 1.0))
    rows = (len(shots) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * tw, (rows + 2) * th), (40, 0, 40))
    sheet.paste(Image.fromarray(original).resize((tw * 2, th * 2), Image.NEAREST), (0, 0))
    for i, image in enumerate(shots):
        sheet.paste(image, ((i % cols) * tw, (i // cols + 2) * th))
    sheet.save(work / f"sweep{location:02d}.png")
    print(f"location {location}: sweep sheet {work / f'sweep{location:02d}.png'} (the follow camera: distance "
          f"{prior['dist']:.0f}, pitch {math.degrees(prior['pitch']):.0f} degrees; yaw 0..350 by 10)", flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--locations", help="comma separated location ids (default: all 35)")
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--keep", help="a directory for the originals and the fitted renders, side by side (game imagery)")
    ap.add_argument("--budget", type=int, default=200, help="local-search renders per location, after the 1080 of the coarse grid")
    ap.add_argument("--settings", help="a settings file for the game (the render's look)")
    ap.add_argument("--min-score", type=float, default=0.25, help="below this a location is listed as not fitted")
    ap.add_argument("--no-write", action="store_true")
    ap.add_argument("--seed-cameras", action="store_true", help="no search: each location's camera is the game's own follow camera "
                    "standing on its save point (a sensible fixed view to nudge by hand in the developer panel); written to the table")
    ap.add_argument("--seed-pitch", type=float, default=-15.0, help="--seed-cameras: the view's pitch in degrees (negative: looking down)")
    ap.add_argument("--seed-distance", type=float, default=0.6, help="--seed-cameras: its distance, in the follow camera's")
    ap.add_argument("--seed-zoom", type=float, default=1.3, help="--seed-cameras: its lens")
    ap.add_argument("--sweep-and-fit", action="store_true", help="the sheet, then the fit")
    ap.add_argument("--sweep", action="store_true", help="no search: a contact sheet of cameras around each save point "
                    "(yaw every 15 degrees, pitch 0 and -15, distance 400) beside the original, in --keep")
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    import checkpoints
    work = pathlib.Path(args.keep or "/tmp/save-picture-fit")
    work.mkdir(parents=True, exist_ok=True)
    pics = originals()
    wanted = [int(x) for x in args.locations.split(",")] if args.locations else sorted(pics)
    env = {"ROOD_WINDOW": "1280x720", "ROOD_SAVE_DIR": str(work / "saves"), "ROOD_CARD1": "", "ROOD_CARD2": "",
           "ROOD_SAVE_IMPORT1": args.card, "ROOD_SAVE_IMPORT2": ""}
    if args.settings:
        env["ROOD_SETTINGS"] = args.settings
    game = checkpoints.launch_at("save_room", card=args.card, fast=True, log=work / "game.log", extra_env=env)
    rng = random.Random(args.seed)
    results = {}
    try:
        game.call("graphics", interpolate=False)
        audit = game.call("fast_travel", audit=True)["audit"]
        fit = Fitter(game, work)
        for location in wanted:
            a = audit[location - 1]
            if not a["circle"]:
                results[location] = ("no room has this save point's Circle", None)
                continue
            game.call("room_goto", zone=a["zone"], room=a["room"], enemies=False, scripts=False,
                      cell=[a["cell"][0], a["cell"][2], a["cell"][1], 0])
            for _ in range(300):
                game.run(10)
                if game.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            game.run(40)
            player = game.state()["player"]
            if not player:
                results[location] = ("no player after the warp", None)
                continue
            prior = follow_prior(game)
            if args.seed_cameras:
                # the follow camera's target and yaw, flatter and closer (the originals' framing); where a room's walls would be
                # in the way (a view of mostly nothing) the next steeper and farther one
                fit.shot(location, zone := a["zone"], a["room"], orbit(prior, prior["yaw"]))  # (the first present still has Ashley)
                tries = [(args.seed_pitch, args.seed_distance), (-20, 0.7), (-25, 0.8), (-30, 0.9), (-34, 1.0)]
                best_open, p = -1.0, None
                for pitch, dist in tries:
                    cand = orbit(prior, prior["yaw"], dist, pitch, args.seed_zoom)
                    frame = np.asarray(crop_like_save(fit.shot(location, zone, a["room"], cand), zoom=cand[6]))
                    shown = 1.0 - float((luma(frame) < 14).mean())
                    if shown > best_open + 0.02:
                        best_open, p = shown, cand
                    if shown >= 0.85:
                        break
                pos, tgt = camera(p)
                game.call("save_picture_view", location=location, room=[a["zone"], a["room"]], position=pos, target=tgt,
                          zoom=float(p[6]), preview=True)
                game.run(3)
                results[location] = (best_open, (a["zone"], a["room"], pos, tgt))
                game.call("save_picture_view", location=location, room=[a["zone"], a["room"]], position=pos, target=tgt,
                          zoom=float(p[6]))
                print(f"location {location:2d} room {a['zone']}/{a['room']}: seeded, pitch {math.degrees(p[4]):.0f} distance x{p[5] / prior['dist']:.1f}, {best_open:.0%} of the view shows", flush=True)
                if args.keep:
                    ours = crop_like_save(Image.open(game.present_screenshot(work / "shot.png")).convert("RGB"), (256, 128), p[6])
                    both = Image.new("RGB", (512, 128))
                    both.paste(Image.fromarray(pics[location]).resize((256, 128), Image.NEAREST), (0, 0))
                    both.paste(ours, (256, 0))
                    both.save(work / f"loc{location:02d}.png")
                continue
            if args.sweep or args.sweep_and_fit:
                sweep(fit, location, a["zone"], a["room"], prior, pics[location], work)
                if not args.sweep_and_fit:
                    continue
            target = features(pics[location])
            t0 = time.time()
            s, p = search(fit, location, a["zone"], a["room"], prior, target, args.budget, rng)
            pos, tgt = camera(p)
            game.call("save_picture_view", room=[a["zone"], a["room"]], position=pos, target=tgt, zoom=float(p[6]), preview=True)
            game.run(3)
            print(f"location {location:2d} room {a['zone']}/{a['room']}: score {s:.3f} in {fit.n} renders, "
                  f"{time.time() - t0:.0f} s", flush=True)
            if args.keep:
                ours = crop_like_save(Image.open(game.present_screenshot(work / "shot.png")).convert("RGB"), (256, 128), p[6])
                both = Image.new("RGB", (512, 128))
                both.paste(Image.fromarray(pics[location]).resize((256, 128), Image.NEAREST), (0, 0))
                both.paste(ours, (256, 0))
                both.save(work / f"loc{location:02d}.png")
            if s >= args.min_score:
                results[location] = (s, (a["zone"], a["room"], pos, tgt))
                game.call("save_picture_view", location=location, room=[a["zone"], a["room"]], position=pos, target=tgt, zoom=float(p[6]))
            else:
                results[location] = (f"best score {s:.3f} is under {args.min_score}", None)
            fit.n = 0
        game.call("save_picture_view", preview=False)
        if not args.no_write:
            game.call("save_picture_view", write=True)
    finally:
        game.close()
    fitted = [k for k, v in results.items() if v[1]]
    print(f"fitted {len(fitted)} of {len(results)}")
    for k, v in sorted(results.items()):
        if not v[1]:
            print(f"not fitted: location {k}: {v[0]}")
    (work / "fit.json").write_text(json.dumps({str(k): v[0] for k, v in results.items()}, indent=1, default=str))


if __name__ == "__main__":
    main()
