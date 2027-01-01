#!/usr/bin/env python3
"""Measurement only (T2 plan, pc/docs/plans/2026-12-01-t2-display-rate.md): which parts of the presented picture change
at the display's rate and which step at the game's. Touches no game code.

A game on a simulated display (ROOD_PRESENT_SIM_HZ, no waiting; display pacing, interpolation on, present_rate 0) presents
several images per game field (2.4 at 144 Hz); an RPC present_dump burst records them as the window shows them. A region
that moves smoothly differs from the image before on (nearly) every image; one the game steps differs once per game frame
(30 a second, one image pair in 4.8 at 144 Hz); one the host steps per field (the overlay: modern menus, HUD claims) one
pair in 2.4. So per region the "duty" is the share of image pairs, between its first and last change, in which at least 3
pixels changed (1.0 display rate, 0.42 at 144 Hz = 60 a second, 0.21 = 30 a second), and "per_second" is duty times the
display rate. Per pixel (heat maps, blue 30/s, yellow 60/s, green display rate, magenta slower or one-off) the mean gap
between a pixel's changes classes it; slow smooth motion (under a pixel an image) reads as 60/s there, so the duty of a
region is the number to trust, and the pop-up scene tracks one digit's place directly.

    pc/tools/present_steps.py --list
    ROOD_ARCH=64 pc/tools/present_steps.py menu_modern battle_mode popups --out DIR [--hz 144] [--card CARD] [--control]

--control also plays every scene with interpolation off (the reference: one image per field, changes only on game frames).
Needs the 64-bit build (pc/build/boot64) and the pinned test saves (pc/build/test-saves). --out gets heat maps (PNG) and
present_steps.json: game imagery, keep it out of git. Scenes: field_walk, menu_classic, menu_modern, battle_mode, fight, combat, hit (attacks that land),
popups, hud_elements, map_screen, title (its fade out: the luma series), fades (the Items screen's and a door's fades, the luma series), dialogue (combat and hud_elements found nothing a hit or a held element could show:
the first never lands an attack, the second's synthetic elements are not drawn outside a fight; kept as the starting points).
"""
import argparse
import glob
import json
import os
import pathlib
import shutil
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from test_saves import default_save  # noqa: E402
FIELD_HZ = 59.94
LUMA_STEP = 0.02  # a change of the picture's mean luminance (0..255) that counts as a new level of a fade
LUMA_BLACK = 1.0  # a picture this dark (mean, 0..255) steps by less than a level: not counted
LUMA_REST = 6  # image pairs without a change that end a fade's stretch
THRESHOLD = 4  # a channel's difference that counts as a changed pixel


def load(path):
    with open(path, "rb") as f:
        assert f.readline().strip() == b"P6"
        w, h = map(int, f.readline().split())
        f.readline()
        return np.frombuffer(f.read(), np.uint8).reshape(h, w, 3)


def burst(game, tag, count, action, out):
    """`count` presented images while `action()` runs (it advances the game); returns the images (uint8 arrays)."""
    base = pathlib.Path(out) / f"burst-{tag}"
    for old in glob.glob(f"{base}.*.ppm"):
        os.unlink(old)
    game.call("present_dump", path=str(base), count=count)
    action()
    paths = [pathlib.Path(f"{base}.{i:04d}.ppm") for i in range(count)]
    for _ in range(60):
        if all(p.exists() for p in paths):
            break
        game.run(1)
    frames = [load(p) for p in paths if p.exists()]
    for p in paths:
        p.unlink(missing_ok=True)
    return frames


def memory_at_game_rate(g, replay, masks=None, ticks=2400):
    """Whether presenting at the display's rate leaves the game's memory alone (pc/docs/Oracle.md): from the mark (g.mark(), taken before
    the scene), `replay()` is played once with frame interpolation and its state pages recorded every vsync, then again from the mark with
    interpolation off (every image a game frame's own picture) and compared. Returns (ok, the digest's result). Leaves interpolation on."""
    g.rewind()
    g.call("graphics", interpolate=True)
    g.digest("record", ticks=ticks, **({"masks": masks} if masks is not None else {}))
    replay()
    end = g.status()["vsync"]
    g.digest("stop")
    g.rewind()
    g.call("graphics", interpolate=False)
    g.digest("compare")
    replay()
    if g.status()["vsync"] < end:
        g.run(end - g.status()["vsync"])
    state = g.digest("stop")
    g.call("graphics", interpolate=True)
    ok = state.get("error") == 0 and state.get("first_tick") == -1 and state.get("ticks") == state.get("recorded", 0) > 0
    return ok, state


LEAD = 4  # vsyncs each lane runs from the mark before `act()`: a rewind leaves the renderer no game frame before (gpu_hw.c rewind_presented), so the
# first frame after it is shown as drawn; two game frames on, the images between frames are drawn again. lead() runs LEAD and, while the restore
# hold lasts (the presenters keep the image of before the rewind until they draw from two game frames begun after it), whole LEADs more
HOLD_GUARD = 60  # vsyncs past LEAD a lane may wait for the restore hold before it fails
SCENE_AT = 24  # vsyncs from the mark the scenes that start their burst at a vsync of their own act at (both_rates at=): room for lead()


def hold_step(g):
    """After a restore, one vsync run: (restore_held, restore_frames, restore_partial) from RPC render_stats (the renderer's, PC_RQ_STATS)."""
    g.run(1)
    st = g.call("render_stats")
    return st.get("restore_held"), st.get("restore_frames"), st.get("restore_partial")


def hold_check(steps, in_flight):
    """Whether the restore hold (gpu_hw.c pc_hw_restore_held) was exact over `steps` (hold_step's, a vsync each, from the restore on): the
    frames finished since the restore that were begun before it are `in_flight` (render_stats restore_partial), and the presenters kept the
    image of before exactly while fewer than those and the 2 frames begun after the restore were finished (render_stats restore_frames: an
    image is drawn between the newest frame and the one before), ending within the steps. Returns (ok, the vsyncs held, a description)."""
    partial = steps[-1][2] if steps else None
    whole = in_flight + 2
    got = [int(bool(held)) for held, _, _ in steps]
    want = [int(frames is not None and frames < whole) for _, frames, _ in steps]
    ok = partial == in_flight and got == want and 0 in got
    return ok, sum(got), (f"held {got}, frames finished {[f for _, f, _ in steps]}: held while under {whole} ({partial} in flight, "
                          f"{in_flight} expected, and the 2 begun after the restore)")


def lead(g):
    """After a rewind: LEAD vsyncs, and LEAD more at a time until the presenters show the game's frames again (a restore keeps the image
    presented before it until they draw from two game frames begun after it: gpu_hw.c pc_hw_restore_held, RPC render_stats restore_held). Whole LEADs
    keep `act()` where the scenes were found, LEAD vsyncs on from the mark at the same place in the game's frames (a list's scroll, two game
    frames a step, depends on it). Returns the vsyncs run."""
    led = 0
    while True:
        g.run(LEAD)
        led += LEAD
        if not g.call("render_stats").get("restore_held", 0):
            return led
        if led - LEAD >= HOLD_GUARD:
            raise RuntimeError(f"the restore hold did not end {led} vsyncs after the rewind")


def both_rates(g, label, count, act, out, masks=None, ticks=2400, per_vsync=True, rest=False, memory=True, at=None):
    """A scene at the display's rate against the game's own frames, from one mark (g.mark() here: the game idle and paused). `act()` is
    played three times from the mark, the same inputs:
      - under a burst of `count` images at the display's rate, its state pages recorded every vsync (pc/docs/Oracle.md);
      - under a burst of as many images with every image pinned to its game frame's tick (RPC graphics pin_tick: the game frame's own
        picture, drawn by the same renderer as at the tick), image for image beside the first: the game-frame pictures;
      - with interpolation off (nothing drawn between the game's frames: no phase lists, no in-between images), compared: whether drawing
        at the display's rate leaves the game's memory alone.
    per_vsync False: the game's memory (RPC snapshot hash) compared once each is done instead (a scene whose overlays load or go, which
    ends a digest's ranges); memory False: no memory lane (and no digest). rest: a fourth burst at the display's rate over as many vsyncs
    with no input (what moves without `act()`).
    at: `act()` starts `at` vsyncs from the mark in every lane, whatever lead() took (a scene whose burst must start at a vsync of its own;
    a lead longer than `at` fails). Returns (the display-rate images, the game-frame images, whether the game's memory was the same, the digest's result or the hashes,
    the picture each of the first two shows once its burst is done: a pair[, the images at rest]). Leaves interpolation on, nothing pinned."""
    def hashes():
        h = g.call("snapshot", action="hash")
        return h["state"], h["heap"], h["overlays"]

    def lane(name, interp, pin, digest, images=True):
        g.rewind()
        g.call("graphics", interpolate=interp, pin_tick=pin)
        led = lead_to(at)
        if lane.lead is None:
            lane.lead = led
            print(f"  {label}: each lane starts {led} vsyncs after the mark (LEAD {LEAD}, the restore hold and at= {led - LEAD} more): "
                  f"act at vsync {g.status()['vsync']}", flush=True)
        elif led != lane.lead:
            raise RuntimeError(f"{label}: the {name} lane's lead is {led} vsyncs, the first lane's {lane.lead}: its act would start elsewhere")
        if interp:
            aligned(name)
        if per_vsync and digest:
            g.digest(digest, **({"ticks": ticks, **({"masks": masks} if masks is not None else {})} if digest == "record" else {}))
        frames = burst(g, f"{label}-{name}", count, act, out) if images else (act(), [])[1]
        if lane.end is None:
            lane.end = g.status()["vsync"]
        elif g.status()["vsync"] < lane.end:
            g.run(lane.end - g.status()["vsync"])
        result = g.digest("stop") if per_vsync and digest else None
        memory = None if per_vsync or not digest else hashes()  # (at lane.end in every lane: before the image below, whose burst runs on)
        last = burst(g, f"{label}-{name}-end", 1, lambda: None, out) if images else []
        return frames, (last[0] if last else None), result, memory

    def aligned(name):
        """The simulated display's place as the act starts (present_stats sim_place: the fields presented, the next vblank, the vblank
        generator): the same in every lane that draws between frames, or its images are not paired with the first lane's (the place goes
        back with the rewind, boot_window.c)."""
        place = g.call("present_stats").get("sim_place")
        if aligned.place is None:
            aligned.place = place
        elif place != aligned.place:
            raise RuntimeError(f"{label}: the {name} lane meets the simulated display at {place} as its act starts, the first lane at "
                               f"{aligned.place}: its images would not pair with the first lane's")

    def lead_to(at):
        led = lead(g)
        if at is None:
            return led
        if led > at:
            raise RuntimeError(f"{label}: the lead after the rewind is {led} vsyncs, more than the {at} the scene starts its act at")
        g.run(at - led)
        return at

    lane.end = lane.lead = aligned.place = None
    g.mark()
    start = g.status()["vsync"]
    smooth, smooth_end, _, smooth_memory = lane("display", True, False, "record" if memory else None)
    tick, tick_end, _, _ = lane("tick", True, True, None)
    if memory:
        _, _, state, game_memory = lane("memory", False, False, "compare", images=False)
    g.call("graphics", interpolate=True, pin_tick=False)
    if not memory:
        same, state = True, {}
    elif per_vsync:
        same = state.get("error") == 0 and state.get("first_tick") == -1 and state.get("ticks") == state.get("recorded", 0) > 0
    else:
        same = smooth_memory == game_memory
        state = {"ticks": f"hashes at vsync {lane.end}", "display": smooth_memory, "game": game_memory}
    if not same:
        print(f"  {label}: the game's memory differs: {state}", flush=True)
    result = (smooth, tick, same, state, (smooth_end, tick_end))
    if not rest:
        return result
    g.rewind()
    led = lead_to(at)
    if led != lane.lead:
        raise RuntimeError(f"{label}: the rest lane's lead is {led} vsyncs, the first lane's {lane.lead}: its images would start elsewhere")
    aligned("rest")
    still = burst(g, f"{label}-rest", count, lambda: g.run(lane.end - start - led), out)
    return result + (still,)


def scene_rates(out, card, hz, tag, setup, act, count, rest=False, per_vsync=True, masks=None, **run_args):
    """A scene in a game of its own from the checkpoint: `setup(g)`, then present_steps.both_rates over `act(g)` (the display's rate, the
    game-frame pictures image for image, the memory lane). per_vsync True: the digest's masks default to classic_parity.state_masks."""
    r = Run(out, card, hz, True, tag=tag, **run_args)
    try:
        g = r.g
        setup(g)
        if per_vsync and masks is None:
            from classic_parity import state_masks
            masks = state_masks(g)
        return both_rates(g, tag, count, lambda: act(g), r.dir, masks=masks, per_vsync=per_vsync, rest=rest)
    finally:
        r.close()


TICK_HZ = 2 * FIELD_HZ  # a display at a multiple of the field rate: an image at the start of each field, so one on each game frame's tick


def tick_check(out, card, tag, setup, act, count, **run_args):
    """The scene on a TICK_HZ display (present_steps.both_rates without the memory lane): its images and the game-frame pictures image for
    image. Returns (the game-frame pictures no image shows (the index each starts at; the burst's first, whose frame began before it, left out),
    whether the last game frame's first image is its own picture (settled), the number of distinct game-frame pictures)."""
    r = Run(out, card, TICK_HZ, True, tag=tag + "_tick", **run_args)
    try:
        g = r.g
        setup(g)
        smooth, tick, _, _, _ = both_rates(g, tag, count, lambda: act(g), r.dir, memory=False)
    finally:
        r.close()
    n = min(len(smooth), len(tick))
    last = n - 1
    while last > 0 and np.array_equal(tick[last - 1], tick[n - 1]):
        last -= 1
    settled = last > 0 and np.array_equal(smooth[last], tick[last])
    return tick_pictures_shown(smooth[:n], tick[:n]), settled, len({f.tobytes() for f in tick[:n]})


def check_ticks(check, label, out, card, tag, setup, act, count, **run_args):
    """present_steps.tick_check's verdicts through `check(ok, what)`: every game-frame picture is among the images of a TICK_HZ display, and
    the settled image is the game frame's own picture."""
    missing, settled, distinct = tick_check(out, card, tag, setup, act, count, **run_args)
    check(not missing, f"{label}: on a {TICK_HZ:.2f} Hz display every game-frame picture ({distinct} distinct) is one of the images "
                       f"(missing: the ones at {missing[:8]})")
    check(settled, f"{label}: on a {TICK_HZ:.2f} Hz display the settled image (the last game frame's first) is the game frame's own picture")


def tick_pictures_shown(smooth, tick):
    """The game-frame pictures (`tick`, image for image beside `smooth`) that no display-rate image shows: at a game frame the picture is
    the game's. A list of their indices (the first image of each; the burst's first picture, its frame begun before the burst, left out)."""
    shown = {f.tobytes() for f in smooth}
    missing, seen = [], {tick[0].tobytes()} if tick else set()
    for i, f in enumerate(tick):
        key = f.tobytes()
        if key in seen:
            continue
        seen.add(key)
        if key not in shown:
            missing.append(i)
    return missing


def analyse(frames, hz, regions=None, skip=2):
    """Per pixel, how often it changes: a pixel's changes are the image pairs whose difference passes THRESHOLD, and the mean gap
    between its changes (>= 3 of them) says how it moves. Under 10 ms: every image (the display's rate); 10 to 25 ms: every
    field (60 a second, the host's own); 25 to 50 ms: every game frame (30 a second); over 50 ms: slower (events, blinking)."""
    stack = np.stack(frames).astype(np.int16)
    changed = (np.abs(np.diff(stack, axis=0)).max(axis=3) > THRESHOLD)[skip:]  # pairs x h x w
    pairs = changed.shape[0]
    count = changed.sum(axis=0)
    idx = np.arange(pairs, dtype=np.float32)[:, None, None]
    first = np.where(changed, idx, pairs).min(axis=0)
    last = np.where(changed, idx, -1).max(axis=0)
    moving = count >= 3
    gap_ms = np.where(moving, (last - first) / np.maximum(count - 1, 1) / hz * 1000.0, 0.0)
    cls = np.zeros(count.shape, np.uint8)  # 0 static or rare, 1 display rate, 2 ~60/s, 3 ~30/s, 4 slower
    cls[moving & (gap_ms < 10.0)] = 1
    cls[moving & (gap_ms >= 10.0) & (gap_ms < 25.0)] = 2
    cls[moving & (gap_ms >= 25.0) & (gap_ms < 50.0)] = 3
    cls[moving & (gap_ms >= 50.0)] = 4
    result = {"hz": hz, "pairs": pairs, "seconds": round(pairs / hz, 3), "images": len(frames)}

    def summary(mask):
        n = int(mask.sum())
        c = cls[mask]
        m = max(int((c > 0).sum()), 1)
        return {"pixels": n, "moving": int((c > 0).sum()), "display": round(100.0 * (c == 1).sum() / m, 1),
                "field_60": round(100.0 * (c == 2).sum() / m, 1), "game_30": round(100.0 * (c == 3).sum() / m, 1),
                "slower": round(100.0 * (c == 4).sum() / m, 1)}

    def duty(mask):
        """The region's own cadence: the image pairs in which at least 3 of its pixels changed, as a fraction of the pairs between
        its first and last (its active stretch): 1.0 every image, ~60/hz every field, ~30/hz every game frame; and per second."""
        active = changed[:, mask].sum(axis=1) >= 3
        if active.sum() < 2:
            return {"active_pairs": int(active.sum())}
        at = np.nonzero(active)[0]
        span = int(at[-1] - at[0] + 1)
        return {"active_pairs": int(active.sum()), "span_pairs": span, "duty": round(float(active.sum()) / span, 2),
                "per_second": round(float(active.sum()) / span * hz, 1)}

    h, w = count.shape
    result["all"] = summary(np.ones(count.shape, bool))
    result["all"].update(duty(np.ones(count.shape, bool)))
    for name, (x0, y0, x1, y1) in (regions or {}).items():
        mask = np.zeros(count.shape, bool)
        mask[int(y0 * h):int(y1 * h), int(x0 * w):int(x1 * w)] = True
        result[name] = summary(mask)
        result[name].update(duty(mask))
    return result, cls, count


def luma_series(frames, hz, step=LUMA_STEP, spatial=False, span=None):
    """Mean luminance of each image, and how often it changes: `changing` is the share of the image pairs of the fade's stretch (from the first
    change to a rest of LUMA_REST pairs; only pairs where the picture is not near black, mean over LUMA_BLACK, where a step is under one level)
    whose mean moved by more than LUMA_STEP (1.0: every image, a continuous ramp), `per_second` that share times the display's rate (a fade
    stepped at the game's frames: 30 a second, at the field's 60)."""
    mean = np.array([f.astype(np.float32).mean() for f in frames])
    if spatial:
        # When artwork translates inside a fixed region, equal changes at
        # its leading and trailing edges can cancel in the region's mean.
        luma = [f.astype(np.float32).mean(axis=-1) for f in frames]
        moved = np.array([np.abs(b - a).mean() > step for a, b in zip(luma, luma[1:])])
    else:
        moved = np.abs(np.diff(mean)) > step
    lit = np.maximum(mean[:-1], mean[1:]) > LUMA_BLACK
    at = np.nonzero(moved)[0]
    result = {"images": len(frames), "min": round(float(mean.min()), 2), "max": round(float(mean.max()), 2)}
    if span is None and len(at) >= 2:
        stop = np.nonzero(np.diff(at) > LUMA_REST)[0]
        at = at[:stop[0] + 1] if len(stop) else at
        span = int(at[0]), int(at[-1]) + 1
    if span is not None:
        pairs = np.arange(*span)
        pairs = pairs[lit[pairs]]
        if len(pairs) >= 2:
            changes = np.flatnonzero(moved[pairs])
            changing = len(changes) / len(pairs)
            longest_plateau = int(np.diff(np.r_[-1, changes, len(pairs)]).max()) - 1
            result.update(span=span, span_pairs=int(len(pairs)), changing=round(changing, 3),
                          per_second=round(changing * hz, 1), plateau_pairs=longest_plateau)
    return result, mean


def heatmap(frame, cls, path):
    """The last image dimmed, each moving pixel coloured by its class: green display rate, yellow 60/s, blue 30/s, magenta slower."""
    from PIL import Image
    base = (frame.astype(np.float32) * 0.4).astype(np.uint8)
    for k, colour in ((1, (40, 255, 80)), (2, (255, 230, 40)), (3, (60, 120, 255)), (4, (255, 60, 220))):
        base[cls == k] = colour
    Image.fromarray(base).save(path)
    return path


SCENES = {}
COUNT = 120  # images per burst (a second at 120 Hz; the actions run 60 fields = 143 images at 144 Hz, so the burst always completes)
# Picture regions (x0, y0, x1, y1), fractions of the window at 4:3: the whole picture is the 3D plus everything drawn over it.
TOP, BOTTOM, LEFT, RIGHT = (0, 0, 1, 0.2), (0, 0.8, 1, 1), (0, 0, 0.25, 1), (0.75, 0, 1, 1)
CENTRE = (0.25, 0.2, 0.75, 0.8)
HAND = (0.555, 0.04, 0.605, 0.9)  # the field's command list: the column the pointing hand moves in (its rows start right of it)
REGIONS = {"top": TOP, "bottom": BOTTOM, "left": LEFT, "right": RIGHT, "centre": CENTRE}
# The battle HUD (4:3 picture): gauges, BATTLE MODE, the figure, the lower-right panel, the targeting sphere's left edge and the 3D.
BATTLE = {"gauges": (0.02, 0.03, 0.47, 0.15), "battle_mode": (0.73, 0.03, 0.97, 0.10), "figure": (0.02, 0.82, 0.15, 1.0),
          "panel": (0.67, 0.69, 0.98, 0.98), "sphere_left": (0.08, 0.2, 0.3, 0.7), "centre": CENTRE}
# The modern menu's Ashley screen (layout units 1280 x 720 as fractions): list, model, info box, tabs, footer.
MODERN = {"list": (0.05, 0.28, 0.55, 0.72), "model": (0.57, 0.15, 0.88, 0.6), "info": (0.55, 0.62, 0.95, 0.9),
          "tabs": (0.05, 0.05, 0.95, 0.12), "footer": (0.05, 0.9, 0.95, 1.0)}


def scene(fn):
    SCENES[fn.__name__] = fn
    return fn


class Run:
    """One game on a simulated display, bursts measured while the scene plays."""

    def __init__(self, out, card, hz, interp, checkpoint="save_room", settings="", ui_menus=0, tag="x", window=None, snapshot=None):
        from checkpoints import launch_at
        self.out, self.hz, self.results = pathlib.Path(out), hz, {}
        d = self.out / tag
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
        self.dir = d
        # PRESENT_STEPS_SETTINGS: more settings lines (";" for a newline) for every run, e.g. the owner's setup (ROOD_WINDOW and ROOD_SCALE
        # in the environment make the window and the internal resolution): "aa msaa2 fxaa;ui_text font;..."; they come last and win.
        extra = os.environ.get("PRESENT_STEPS_SETTINGS", "").replace(";", "\n")
        (d / "settings.cfg").write_text("render_thread 2\npresent_pacing 1\naa off\n"
                                        f"ui_menus {ui_menus}\n" + settings + extra + "\n")
        copy = d / "card1.mcd"
        if card is None:  # no card: the title's cursor rests on New Game (the opening's checkpoints)
            copy.write_bytes(b"")
        else:
            from rood_rpc import save_copy  # noqa: E402
            save_copy(card, copy)
        env = {"ROOD_SETTINGS": str(d / "settings.cfg"), "ROOD_TEST_INTERPOLATE": str(int(interp)), "ROOD_AUDIO": "none", "ROOD_GI": "0", "ROOD_PRESENT_SIM_HZ": str(hz),
               "ROOD_OUT": str(d),
               # nothing of this machine's: the lights, prefabs, plugins and baked maps change the picture (run.py isolates them the same way)
               "ROOD_LIGHTS": str(d / "lights"), "ROOD_PREFABS": str(d / "prefabs"), "ROOD_PLUGINS": str(d / "plugins"),
               "ROOD_PLUGIN_DATA": str(d / "plugin_data"), "ROOD_MATERIALS_BAKED": str(d / "baked"), "ROOD_IMGUI_INI": str(d / "imgui.ini"),
               "ROOD_BUTTON_PROMPTS": "original"}
        if window is not None:
            env["ROOD_WINDOW"] = window
        if snapshot:  # (a save state resumed in place of the checkpoint: the game starts paused where it was saved)
            from rood_rpc import Game
            self.game = Game.launch(card=str(copy), fast=True, log=d / "game.log", extra_env=env, snapshot=snapshot)
        else:
            self.game = launch_at(checkpoint, card=copy, fast=True, log=d / "game.log", extra_env=env)
        self.game.call("graphics", interpolate=bool(interp), present_rate=0, present_pacing=1)
        self.interp = interp
        self.g = self.game
        self.regions = None

    def measure(self, label, action, regions=None, count=COUNT, before=None, keep=False):
        if not self.interp:
            count = count // 2  # one image a field without in-betweens (59.94 a second whatever the display)
        if before:
            before()
        frames = burst(self.g, label.replace(" ", "_"), count, action, self.dir)
        res, cls, rate = analyse(frames, self.hz if self.interp else FIELD_HZ, regions or self.regions or REGIONS)
        res["luma"] = luma_series(frames, self.hz if self.interp else FIELD_HZ)[0]
        heatmap(frames[-1], cls, self.dir / f"heat-{label.replace(' ', '_')}.png")
        self.results[label] = res
        return frames if keep else res

    def close(self):
        self.g.close()
        return self.results


def standard(g):
    """Leave the title and any prompt: the save room, field, nothing open."""
    g.run(60)


@scene
def field_walk(out, card, hz, interp):
    r = Run(out, card, hz, interp, tag="field_walk" + ("" if interp else "_c"))
    try:
        g = r.g
        g.run(60)
        r.measure("idle", lambda: g.run(60))
        r.measure("walk", lambda: (g.call("input", buttons=["up"], vsyncs=50), g.run(60)))
        r.measure("run turn", lambda: (g.call("input", buttons=["left"], vsyncs=40), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


def open_menu(g):
    from menu_nav import top_command  # noqa: F401
    for _ in range(8):
        if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
            break
        g.press("triangle", vsyncs=3, settle=40)


@scene
def menu_classic(out, card, hz, interp):
    return menu(out, card, hz, interp, 0, "menu_classic")


@scene
def menu_modern(out, card, hz, interp):
    return menu(out, card, hz, interp, 1, "menu_modern")


def menu(out, card, hz, interp, modern, tag):
    r = Run(out, card, hz, interp, ui_menus=modern, tag=tag + ("" if interp else "_c"))
    r.regions = MODERN if modern else {**REGIONS, "hand": HAND}  # (classic: the command list's pointing hand, slice 2's glide)
    try:
        g = r.g
        g.run(120)
        r.measure("menu open", lambda: (g.call("input", buttons=["triangle"], vsyncs=3), g.run(60)))
        g.run(40)
        r.measure("menu rest", lambda: g.run(60))
        r.measure("cursor down", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        r.measure("cursor held down", lambda: (g.call("input", buttons=["down"], vsyncs=30), g.run(60)))
        r.measure("enter submenu", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
        if not modern:
            # DATA in the save room, a save point: the room's picture is taken first, the menu's fade held over the field meanwhile
            # (7e1e54b60), so the chooser's rows slide in after the burst above and the cursor waits for them (ui_data_smoke's open_data)
            for _ in range(150):
                if g.data("vs_battle_submenuStates[7]", 1)[0] == 6:
                    break
                g.run(2)
            g.run(90)
        r.measure("submenu cursor", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        r.measure("back out", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
        r.measure("menu close", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def battle_mode(out, card, hz, interp):
    """The save room: battle mode and an attack (the card's room, an enemy near): gauges, the targeting sphere, timing word."""
    r = Run(out, card, hz, interp, tag="battle_mode" + ("" if interp else "_c"))
    r.regions = BATTLE
    try:
        g = r.g
        g.run(60)
        r.measure("draw weapon", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
        g.run(40)
        r.measure("battle idle", lambda: g.run(60))
        r.measure("target move", lambda: (g.call("input", buttons=["right"], vsyncs=3), g.run(60)))
        r.measure("attack", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(120)), count=2 * COUNT)
        r.measure("attack second press", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(120)), count=2 * COUNT)
        r.measure("leave battle mode", lambda: (g.call("input", buttons=["cross"], vsyncs=3), g.run(60)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


GRID = {f"r{j}c{i}": (i / 4, j / 3, (i + 1) / 4, (j + 1) / 3) for j in range(3) for i in range(4)}


@scene
def hud_elements(out, card, hz, interp):
    """HUD elements summoned in the save room (RPC hud show, not held: they play out their own animation), with the look
    classic (the game's packets) and modern (the Lua claims' drawing): a 4 x 3 grid of regions, the cell(s) with the element."""
    results = {}
    for look in (0, 1):
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"hud_elements_{look}" + ("" if interp else "_c"))
        r.regions = GRID
        try:
            g = r.g
            g.run(60)
            for kind, extra in (("damage", dict(value=123, pool="hp")), ("damage heal", dict(value=45, sign=1, pool="mp")),
                                ("status", dict(timing="success")), ("chain", dict(value=3)), ("buff", dict(value=1, stat="fire", slot="weapon"))):
                k = kind.split()[0]
                r.measure(f"{'modern' if look else 'classic'} {kind}",
                          lambda: (g.call("hud", action="show", kind=k, hold=False, **extra), g.run(60)))
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


@scene
def combat(out, card, hz, interp):
    """Zone 9 room 18 (occlusion_smoke.py's fight: a Zombie comes): weapon drawn, attacks until hits land (damage numbers, MISS,
    the risk gauge, hit effects, the targeting sphere, the timing word)."""
    r = Run(out, card, hz, interp, tag="combat" + ("" if interp else "_c"))
    r.regions = dict(BATTLE, **{k: v for k, v in GRID.items() if k.startswith("r")})
    try:
        g = r.g
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.press("circle", 3, 30)
        g.run(560)
        for k in range(8):
            r.measure(f"combat target {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(40)), count=COUNT)
            r.measure(f"combat attack {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(150)), count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


def track_digit(frames, box, hz, colour, whole=False):
    """Where a pop-up digit is in each image: the centroid of the pixels of its colour inside `box` (picture fractions). Returns
    (the images that show it moved from the image before, images with it, seconds they span). `whole`: the box must hold the whole
    number in every image that shows it (as many of its pixels as in most images, within 15 %): a number cut by the box's edge, or
    gone out of it, is a measurement of the box, not of the number, and raises."""
    seq, counts = [], []
    for f in frames:
        h, w, _ = f.shape
        c = f[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)].astype(int)
        m = colour(c)
        ys, xs = np.nonzero(m)
        seq.append((round(float(ys.mean()), 1), round(float(xs.mean()), 1)) if len(ys) >= 20 else None)
        counts.append(len(ys))
    if whole:
        shown = [n for n in counts if n >= 20]
        typical = float(np.median(shown)) if shown else 0.0
        cut = [i for i, n in enumerate(counts) if 0 < n < 0.85 * typical]
        first = next((i for i, n in enumerate(counts) if n >= 20), None)
        last = max((i for i, n in enumerate(counts) if n >= 20), default=None)
        gone = [i for i in range(first, last + 1) if counts[i] < 20] if first is not None else []
        if cut or gone:
            raise ValueError(f"the number is not whole inside its box {box}: {len(cut)} images cut, {len(gone)} without it between its first"
                             f" and last (of {typical:.0f} pixels in most)")
    seen = [x for x in seq if x]
    moved = sum(1 for a, b in zip(seq, seq[1:]) if a and b and a != b)
    return moved, len(seen), len(seen) / hz


def track_mask(frames, box, hz, colour, min_pixels=6):
    """How often a colour's pixels (the red sparks of a hit) differ from the image before, inside `box`: (image pairs where they changed,
    image pairs where the colour was present in both, changes per second over those)."""
    masks = []
    for f in frames:
        h, w, _ = f.shape
        c = f[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)].astype(int)
        m = colour(c)
        masks.append(m if m.sum() >= min_pixels else None)
    pairs = [(a, b) for a, b in zip(masks, masks[1:]) if a is not None and b is not None]
    changed = sum(1 for a, b in pairs if (a != b).sum() >= 3)
    return changed, len(pairs), round(changed / max(len(pairs), 1) * hz, 1)


def track_bbox(frames, box, hz, colour, min_pixels=200):
    """How a shape's outline (the top-left corner of the bounding box of the pixels of `colour` inside `box`: a talk bubble's paper; its
    other sides run into the picture's other greys) moves: the images where it differs from the image before, over the pairs between its
    first and last change, as a rate. Returns the result dict."""
    seq = []
    for f in frames:
        h, w, _ = f.shape
        c = f[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)].astype(int)
        ys, xs = np.nonzero(colour(c))
        seq.append((int(xs.min()), int(ys.min())) if len(ys) >= min_pixels else None)
    pairs = [(i, a != b) for i, (a, b) in enumerate(zip(seq, seq[1:])) if a and b]
    changes = [i for i, c in pairs if c]
    if len(changes) < 2:
        return {"images_with_shape": sum(1 for x in seq if x), "moves": len(changes)}
    span = changes[-1] - changes[0] + 1
    inside = [c for i, c in pairs if changes[0] <= i <= changes[-1]]
    return {"images_with_shape": sum(1 for x in seq if x), "moves": len(changes), "span_pairs": span,
            "moves_per_second": round(sum(inside) / span * hz, 1)}


def paper(c):
    """A talk bubble's paper: light grey (the room's stone and the windows are warm and dark)."""
    return ((c.max(axis=2) - c.min(axis=2)) < 14) & (c.min(axis=2) > 150)


def track_ink(frames, box, hz):
    """How often a talk bubble's text changes (ink: the dark pixels of `box`, a part of the settled bubble where its first line is
    typed): the image pairs where the ink differs (at least 3 pixels), over the pairs between its first and last change, as a rate."""
    masks = []
    for f in frames:
        h, w, _ = f.shape
        masks.append(f[int(box[1] * h):int(box[3] * h), int(box[0] * w):int(box[2] * w)].astype(int).max(axis=2) < 100)
    changed = [int((a != b).sum() >= 3) for a, b in zip(masks, masks[1:])]
    at = [i for i, c in enumerate(changed) if c]
    if len(at) < 2:
        return {"changes": len(at)}
    span = at[-1] - at[0] + 1
    return {"changes": len(at), "span_pairs": span, "per_second": round(len(at) / span * hz, 1)}


POPUP_LOOKS = (0, 1)  # the looks the pop-up scene plays (classic, modern); display_rate_smoke plays the classic one


@scene
def popups(out, card, hz, interp):
    """Battle number pop-ups over Ashley in the save room, made by the game's own status ticks (damage_numbers_smoke.py's route):
    a damage number (poison: white) and a heal number (regen: green), classic and modern look. The digit's place is tracked per
    image (its colour inside a box over Ashley's right shoulder): how many images show it somewhere new, per second."""
    import damage_numbers_smoke as D
    results = {}
    for look in POPUP_LOOKS:
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"popups_{look}" + ("" if interp else "_c"))
        try:
            g = r.g
            s = D.Session.__new__(D.Session)
            s.out, s.g = r.dir, g
            g.run(60)

            def start(bit):
                st = g.value(D.ACTOR2 + ".statuses")
                g.store(D.ACTOR2 + ".statuses", st | bit)
                g.store(D.ACTOR2 + ".statusTimers[5]", 2)
                for _ in range(400):
                    g.run(1)
                    if s.count() and s.label()["kind"] == 1:
                        break
                g.store(D.ACTOR2 + ".statuses", st & ~bit)
            for name, bit, hp, colour in (("damage", D.POISON, 100, lambda c: c.min(axis=2) > 180),
                                          ("heal", D.REGEN, 40, lambda c: (c[..., 1] > 150) & (c[..., 0] < 100) & (c[..., 2] < 100))):
                g.store(D.ACTOR2 + ".currentHP", hp)
                start(bit)
                frames = burst(g, f"{name}", 60, lambda: g.run(34), r.dir)
                moved, seen, seconds = track_digit(frames, (0.485, 0.25, 0.525, 0.62), hz if interp else FIELD_HZ, colour)
                label = f"{'modern' if look else 'classic'} {name} digit"
                r.results[label] = {"images_with_digit": seen, "images_that_moved_it": moved, "moves_per_second": round(moved / max(seconds, 1e-9), 1)}
                g.run(60)
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


MAP_LOOKS = (0, 1)  # (the classic look and the modern Map frame; display_rate_smoke: the classic)


@scene
def map_screen(out, card, hz, interp):
    """The Map command of the field menu: the game's own (classic) and the modern Map frame; scrolling the map, rotating it, zooming it and the next room
    (the classic rooms are a record of their shapes, drawn at each image's moment: pc/src/ui_shapes.c)."""
    from menu_nav import top_command, MAP_COMMAND
    results = {}
    for look in MAP_LOOKS:
        r = Run(out, card, hz, interp, ui_menus=look, tag=f"map_{look}" + ("" if interp else "_c"))
        r.regions = {"left": LEFT, "centre": CENTRE, "right": RIGHT, "top": TOP, "bottom": BOTTOM}
        name = "modern" if look else "classic"
        try:
            g = r.g
            g.run(120)
            for _ in range(8):
                if g.value("vs_battle_menuState.currentMenu") & 0x3F != 0x3F:
                    break
                g.press("triangle", vsyncs=3, settle=40)
            g.run(40)
            top_command(g, MAP_COMMAND)
            r.measure(f"{name} map open", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(60)))
            g.run(40)
            r.measure(f"{name} map rest", lambda: g.run(60))
            r.measure(f"{name} map scroll", lambda: (g.call("input", buttons=["right"], vsyncs=40), g.run(60)))
            g.call("input", buttons=["left"], vsyncs=40)
            g.run(60)
            r.measure(f"{name} map rotate", lambda: (g.call("input", buttons=["l2", "right"], vsyncs=30), g.run(60)))
            r.measure(f"{name} map zoom", lambda: (g.call("input", buttons=["r2", "up"], vsyncs=12), g.run(60)))
            r.measure(f"{name} map room", lambda: (g.call("input", buttons=["r1"], vsyncs=3), g.run(60)))
        except Exception:
            import traceback
            traceback.print_exc()
        finally:
            results.update(r.close())
    return results


@scene
def title(out, card, hz, interp):
    r = Run(out, card, hz, interp, checkpoint="title", tag="title" + ("" if interp else "_c"))
    try:
        g = r.g
        r.measure("title rest", lambda: g.run(60))
        r.measure("title cursor", lambda: (g.call("input", buttons=["down"], vsyncs=3), g.run(60)))
        # leaving the title: Start on the cursor's item (title_fade_smoke's route): the picture fades to black (64 game frames)
        r.measure("title fade", before=lambda: (g.call("input", buttons=["up"], vsyncs=3), g.run(30)), action=lambda: (g.call("input", buttons=["start"], vsyncs=4), g.run(100)), count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def fades(out, card, hz, interp):
    """The screen and menu fades: the Items screen's background fading in and out (the menu's fade, circle and cross on the command list's
    Items) and a door in the save room's zone (the game's own warp, as transition_fade_smoke.py: the screen fade out and in over the field)."""
    r = Run(out, card, hz, interp, tag="fades" + ("" if interp else "_c"))
    try:
        import classic_parity as cp
        from menu_nav import top_command
        g = r.g
        g.run(120)
        state = g.state()
        rooms = [x for x in g.call("rooms")["rooms"] if x["zone"] == state["zone"] and x["room"] != state["room"] and x.get("entries")]
        r.measure("door fade", lambda: (g.call("room_goto", zone=state["zone"], room=rooms[0]["room"]), g.run(200)), count=3 * COUNT)
        g.run(120)
        open_menu(g)
        g.run(40)
        top_command(g, cp.ITEMS_COMMAND)
        r.measure("items fade in", lambda: (g.press("circle", vsyncs=2, settle=0), g.run(40)))
        cp.items_ready(g)
        g.run(40)
        r.measure("items fade out", lambda: (g.press("cross", vsyncs=2, settle=0), g.run(40)))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


RESTORE_HASH_AT = 200  # vsyncs from before the room palette restore's burst to its hash: past the close's 70 and burst's 60 at most


@scene
def field_palette_restore(out, card, hz, interp):
    """The room brightens when the field command menu closes after Items."""
    from fade_present_smoke import items_out

    results, states = {}, []
    for lane in (True, False):  # (at the display's rate, then the game-frame pictures: the same inputs, the game's memory compared)
        if lane and not interp:
            continue
        r = Run(out, card, hz, lane, window="640x480", tag=f"field_palette_restore_{int(lane)}")
        try:
            g = r.g
            close_items, _ = items_out(g)
            close_items()
            g.run(40)
            at = g.status()["vsync"]
            first = g.call("present_stats")["presents"]
            start = end = None

            def close_command():
                nonlocal start, end
                g.call("input", buttons=["cross"], vsyncs=2)
                for _ in range(70):
                    g.run(1)
                    if end is not None or g.value("_clutState.slots[0].animState.transitionMode") != 8:
                        continue
                    shown = g.call("present_stats")["presents"] - first
                    if start is None:
                        start = shown
                    if not g.value("_clutState.slots[0].animState.active"):
                        end = shown

            pictures = burst(g, "room_restore", min(160, round(1.05 * hz)) if lane else 60, close_command, r.dir)
            if start is None or end is None or end + 1 >= len(pictures):
                raise RuntimeError("the room palette restore is outside the capture")
            # A room wall clear of the command rows, gauges, and Ashley.
            crop = [f[f.shape[0]//4:3*f.shape[0]//4, f.shape[1]//8:f.shape[1]//2] for f in pictures]
            rate = hz if lane else FIELD_HZ
            results["on" if lane else "off"] = luma_series(crop, rate, span=(max(0, start - 3), end + 1))[0]
            # The memory compared at one vsync in both lanes: burst runs game frames until its images are written, as many as the
            # presents take to arrive (a busy machine, one more), so each lane is run on to the same vsync first.
            now = g.status()["vsync"]
            if now > at + RESTORE_HASH_AT:
                raise RuntimeError(f"the room palette restore ran past its hash's vsync ({now - at} > {RESTORE_HASH_AT})")
            g.run(at + RESTORE_HASH_AT - now)
            state = g.call("snapshot", action="hash")
            states.append(tuple(state[k] for k in ("vsync", "encoded", "state", "heap", "overlays", "images")))
        finally:
            r.close()
    results["state_equal"] = len(states) == 2 and states[0] == states[1] and states[0][1] is True
    results["states"] = states
    return {"room palette restore": results}


@scene
def dialogue(out, card, hz, interp):
    """The opening's first talk bubble zooming in and its text."""
    r = Run(out, None, hz, interp, checkpoint="first_bubble", tag="dialogue" + ("" if interp else "_c"))
    try:
        g = r.g
        for label in ("bubble zoom in", "bubble text", "bubble text 2"):
            frames = r.measure(label, lambda: g.run(60), count=COUNT, keep=True)
            rate = hz if interp else FIELD_HZ
            r.results[label]["bubble"] = track_bbox(frames, (0.1, 0.05, 0.9, 0.7), rate, paper)
            r.results[label]["ink"] = track_ink(frames, (0.22, 0.18, 0.62, 0.26), rate)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def fight(out, card, hz, interp):
    """New Game to the prologue fight (vsync ~12000, glow_stability_smoke.py's route), then attacks."""
    r = Run(out, card, hz, interp, checkpoint="title", tag="fight" + ("" if interp else "_c"))
    r.regions = BATTLE
    try:
        g = r.g
        g.press("start")
        while g.status()["vsync"] < 12000:
            g.press("circle", 2, 100)
        r.measure("fight idle", lambda: g.run(60))
        for k in range(6):
            r.measure(f"fight attack {k}", lambda: (g.call("input", buttons=["circle"], vsyncs=2), g.run(150)), count=2 * COUNT)
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


def enemy_near(g, slot=3, ahead=90):
    """The prologue-less route to a landed hit: zone 9 room 18's Zombie (slot 3, scripts off, so it stands where it spawned, 380 units
    off) put `ahead` units in front of Ashley, inside the weapon's reach; its tile stays (the hit tests the position). The attacks then land
    (HP 133 -> 97 -> 60 -> 25 on the Zombie; it hits back)."""
    rec = f"vs_actors_actorRecords[{slot}]->instance"
    g.store(rec + ".position.vx", g.value("vs_actors_actorRecords[0]->instance.position.vx"))
    g.store(rec + ".position.vz", g.value("vs_actors_actorRecords[0]->instance.position.vz") + ahead)
    g.run(30)


def hp_of(g, slot):
    for a in g.call("battle_state")["actors"]:
        if (a.get("actor") or {}).get("id") == slot:
            return a["actor"].get("currentHP")
    return None


def digit_mask(c):
    """The damage number's own white, exactly (230, 230, 222) at the pixels the game draws it with: bright armour, the hit's flash and
    sparks are other whites (a threshold took them for the digit when the room's lights differed)."""
    return (c[..., 0] == 230) & (c[..., 1] == 230) & (c[..., 2] == 222)


# Where a landed hit shows (Ashley's strike on the Zombie in front of him, 4:3 picture): the damage number, the sparks beside it.
# (No gauges: nothing on them moves in this strike, so their box measures only the room behind; battle_mode's attack measures them.)
HIT = {"number": (0.55, 0.38, 0.63, 0.56), "sparks": (0.62, 0.40, 0.72, 0.60), "battle_mode": BATTLE["battle_mode"],
       "figure": BATTLE["figure"], "centre": CENTRE}
# Where the hit's number is looked for: the middle of the picture, so that the whole bounce is inside whatever view the strike keeps (its
# exact white is the number's alone there; track_digit whole checks it stays whole).
HIT_DIGIT = (0.35, 0.20, 0.85, 0.80)


@scene
def hit(out, card, hz, interp):
    """A landed attack: zone 9 room 18, the Zombie brought in front of Ashley (enemy_near), weapon drawn, Circle into the targeting
    sphere, Circle to strike. The burst starts when the game makes the damage number (RPC: vs_battle_floatingLabelCount): per region
    the duties of the number, the sparks and the badge, the number's bounce tracked (its own white, in the middle of the
    picture: where the number shows depends on the view the action keeps, the player's or the original's framing), and the Zombie's HP
    before and after (the proof the hit landed)."""
    r = Run(out, card, hz, interp, tag="hit" + ("" if interp else "_c"))
    r.regions = HIT
    try:
        g = r.g
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.press("circle", 3, 30)
        g.run(560)
        enemy_near(g)
        g.store("randIndex", 0)  # the strike's rolls (damage, the flash, the sparks) must not depend on how many frames the route spent
        before = hp_of(g, 3)
        r.measure("sphere opens", lambda: (g.call("input", buttons=["circle"], vsyncs=3), g.run(30)), count=COUNT // 2)
        g.call("input", buttons=["circle"], vsyncs=3)
        for _ in range(400):
            g.run(1)
            if g.value("vs_battle_floatingLabelCount"):
                break
        rate = hz if interp else FIELD_HZ
        frames = burst(g, "hit", 90 if interp else 45, lambda: g.run(36), r.dir)
        res, cls, _ = analyse(frames, rate, HIT)
        heatmap(frames[-1], cls, r.dir / "heat-hit.png")
        if os.environ.get("PRESENT_STEPS_KEEP"):  # (the strike's images, for looking at a number the tracker misread)
            from PIL import Image
            for i, f in enumerate(frames):
                Image.fromarray(f).save(r.dir / f"hit-{i:03d}.png")
        moved, seen, seconds = track_digit(frames, HIT_DIGIT, rate, digit_mask, whole=True)
        res["digit"] = {"images_with_digit": seen, "images_that_moved_it": moved, "moves_per_second": round(moved / max(seconds, 1e-9), 1)}
        changed, pairs, per_second = track_mask(frames, HIT["sparks"], rate, lambda c: (c[..., 0] > 190) & (c[..., 1] < 120) & (c[..., 2] < 120))
        res["red_sparks"] = {"image_pairs_with_sparks": pairs, "pairs_changed": changed, "per_second": per_second}
        res["enemy_hp"] = [before, hp_of(g, 3)]
        r.results["hit strike"] = res
        r.measure("hit aftermath", lambda: g.run(60))
    except Exception:
        import traceback
        traceback.print_exc()
    finally:
        results = r.close()
    return results


@scene
def fixed_particles(out, card, hz, interp):
    """Blasphemous Howl's fixed-layer ring. Give its live particle lateral
    velocity so the ring's centre moves as well as its texture sequence."""
    import struct
    import skip_charging_smoke as battle

    r = Run(out, card, hz, interp, ui_menus=1, tag="fixed_particles" + ("" if interp else "_c"), window="640x480")
    try:
        g = r.g
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(battle.APPROACH)
        enemy_near(g)
        g.call("ui_menu", modern=True)
        g.call("skip_charging", mode="skip", who="all", name=battle.NAME_SECONDS)
        g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
        # Use the same resource setup as the cast lane.
        for slot in range(16):
            if g.value(f"vs_battle_actors[{slot}]"):
                actor = f"vs_battle_actors[{slot}]->stats"
                g.store(actor + ".currentHP", g.value(actor + ".maxHP"))
                g.store(actor + ".currentMP", g.value(actor + ".maxMP"))
        g.store_data("vs_battle_actors[0]->stats.currentMP", struct.pack("<hh", 999, 999))
        before = g.call("action")["started"]
        if not g.call("action", id=144, actor=3)["accepted"]:
            raise RuntimeError("Blasphemous Howl did not start")
        for _ in range(60):
            g.run(2)
            if g.call("action")["started"] > before:
                break
        else:
            raise RuntimeError("Blasphemous Howl never reached battle")
        node = "vs_effects_primaryInstances->unk18"
        for _ in range(180):
            if g.value("vs_effects_primaryInstances") and g.value(node) and g.value(node + "->unk60_8") == 6:
                g.store(node + "->unk18[0]", 12 * 4096)
                break
            g.run(1)
        else:
            raise RuntimeError("Blasphemous Howl did not emit a mode 6 particle")
        frames = r.measure("howl", lambda: g.run(48), count=96, keep=True)
        if interp and len(frames) >= 68:
            # Blue-violet chroma weights the left arc of the ring. The
            # crop excludes the characters while the ring passes through it.
            red, green, blue = np.moveaxis(np.asarray(frames[39:68])[:, 190:315, :180].astype(np.int32), -1, 0)
            mass = np.sum(np.where(blue > red + 2, np.maximum(0, blue - green - 3), 0) ** 2, axis=1)
            total = mass.sum(axis=1)
            if np.all(total > 0):
                centre = mass @ np.arange(mass.shape[1]) / total
                moved = np.count_nonzero(np.abs(np.diff(centre)) > 0.01)
                r.results["howl"]["fixed_ring"] = {"pairs_changed": int(moved),
                    "pairs": len(centre) - 1, "per_second": round(hz * moved / (len(centre) - 1), 1)}
    finally:
        r.close()
    return r.results


EYE_LIGHT_OPEN = 150  # eye light (vertex_morph) at which the eyes count as opening: the faint flashes before the opening stay under 60
EYE_STEP = 50         # ... and the least change of it that is a step of the ramp
EYE_PAIRS = 4         # image pairs read from the ramp's start, which has 4 steps or more


@scene
def vertex_morph(out, card, hz, interp):
    """Zone 49 room 1's introduction opens the creature's eyes with SEQ 39."""
    r = Run(out, card, hz, interp, window="640x480", tag="vertex_morph" + ("" if interp else "_c"))
    try:
        g = r.g
        g.call("room_goto", zone=49, room=1, enemies=True, scripts=True)
        g.run(2105 - g.status()["vsync"])
        frames = burst(g, "morph", 188 if interp else 80, lambda: g.run(82), r.dir)
        if interp:
            # The room is blue and the face dark, leaving bright red and green in the eyes as they open. The opening is found by its light, not
            # at a fixed image: the room's introduction starts when the room is loaded (immediate disc loads moved it about 4 vsyncs earlier).
            eyes = np.asarray(frames, dtype=np.int32)[:, 305:358, 270:386, :2]
            light = np.maximum(0, eyes.min(axis=-1) - 80).sum(axis=(1, 2))
            opening = np.nonzero(light >= EYE_LIGHT_OPEN)[0]
            if len(opening) == 0 or opening[0] < 1 or opening[0] + EYE_PAIRS > len(light):
                raise RuntimeError(f"vertex_morph: the eyes never opened in the burst's {len(light)} images (eye light at most {int(light.max())})")
            first = int(opening[0]) - 1  # (from the last image before the light passes the mark, and back to where the ramp starts:
            while first > 0 and light[first] - light[first - 1] >= EYE_STEP:  # the game frame after it opens the eyes far slower)
                first -= 1
            light = light[first:first + EYE_PAIRS + 1]
            steps = np.count_nonzero(np.abs(np.diff(light)) >= EYE_STEP)
            r.results["eyes open"] = {"eye_light": {"pairs_changed": int(steps), "first_image": first,
                "pairs": len(light) - 1, "per_second": round(hz * steps / (len(light) - 1), 1)}}
    finally:
        r.close()
    return r.results


def effect_change_rate(frames, crop, intervals, hz, threshold):
    """Cadence of the picture's change inside `crop` over each measured interval of images: the pairs whose mean difference passes `threshold`."""
    stack = np.asarray(frames, dtype=np.int16)[:, crop[0], crop[1]]
    steps = np.abs(np.diff(stack, axis=0)).mean(axis=(1, 2, 3))
    changes = [steps[first:last - 1] for first, last in intervals]
    pairs = sum(len(interval) for interval in changes)
    moved = sum(np.count_nonzero(interval >= threshold) for interval in changes)
    return {"pairs_changed": int(moved), "pairs": pairs, "per_second": round(hz * moved / pairs, 1)}


@scene
def actor_texture(out, card, hz, interp):
    """Zone 48 room 18, the orb's three moving atlas windows: at the display's rate and its game-frame pictures, image for image (both_rates)."""
    r = Run(out, card, hz, interp, window="640x480", tag=f"actor_texture_{int(interp)}")
    try:
        g = r.g
        g.call("room_goto", zone=48, room=18, enemies=True, scripts=False, cell=[7, 0, 5, 1])
        for _ in range(80):
            g.run(10)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        print(f"  atlas: the room ready at vsync {g.status()['vsync']}; its burst 50 on", flush=True)
        g.run(50 - SCENE_AT)  # (both_rates' lanes act SCENE_AT vsyncs after the mark: the burst at vsync 50 on, as the copies below were found)
        if not interp:
            return {}
        frames, ticks, _, _, _ = both_rates(g, "atlas", 120, lambda: g.run(52), r.dir, memory=False, at=SCENE_AT)
    finally:
        r.close()
    if len(frames) < 74 or len(ticks) < 74:
        return {}
    # The screen area around the orb, across its first eight atlas copies as one span. A window per copy (4 pairs, under the 4.8 images of a
    # game frame at 144 Hz) caught the tick lane's one change only when it fell on the window's first pair: with the lanes meeting the
    # display alike after a rewind, every change fell on the pair before and the lane read 0. Over 71 pairs the count is off by one at most.
    crop = (slice(170, 328), slice(132, 325))
    copies = [(2, 74)]
    return {"atlas": {"orb": effect_change_rate(frames, crop, copies, hz, 0.05),
                      "orb_tick": effect_change_rate(ticks, crop, copies, hz, 0.05)}}


@scene
def room_texture(out, card, hz, interp):
    """Rue Vermillion's circular VRAM copy, viewed from a fixed camera above the water."""
    results = {}
    for lane in (True, False):  # (at the display's rate, then the game-frame pictures: one a field)
        if lane and not interp:
            continue
        r = Run(out, card, hz, lane, window="640x480", tag=f"room_texture_{int(lane)}")
        try:
            g = r.g
            g.call("room_goto", zone=32, room=3, enemies=False, scripts=False)
            for _ in range(80):
                g.run(10)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            state = g.state()
            if (state["zone"], state["room"]) != (32, 3):
                raise RuntimeError("Rue Vermillion did not load")
            g.call("editor_camera", x=1400, y=-1150, z=400, yaw=0, pitch=-45)
            g.run(70)
            frames = burst(g, "water", 140 if lane else 60, lambda: g.run(60), r.dir)
            # Open water to the left of the minimap. The locked camera
            # and still room geometry isolate texture motion here.
            water = np.asarray(frames, dtype=np.int16)[:, 320:435, 240:415]
            steps = np.abs(np.diff(water, axis=0)).mean(axis=(1, 2, 3))
            results["on" if lane else "off"] = {
                "per_second": round((hz if lane else FIELD_HZ) * np.count_nonzero(steps >= 0.05) / len(steps), 1)}
        finally:
            r.close()
    return {"water": results}


@scene
def projected_ribbons(out, card, hz, interp):
    """Thunderburst's projected ribbons after the action connects: at the display's rate and its game-frame pictures, image for image (both_rates,
    from a mark in the action's wait; the game goes on from the display-rate lane's end)."""
    import skip_charging_smoke as battle
    from charge_skip_soak import Soak, SCHOOLS

    class Cast(Soak):
        def __init__(self, capture):
            self.g = capture.g
            self.capture = capture
            self.mode = "projected ribbons"
            self.frames = self.ticks = []

        def wait(self, pred, limit, what, step=2):
            if limit == 2000:
                print(f"  thunderburst: the action's wait at vsync {self.g.status()['vsync']}; its burst 174 on", flush=True)
                self.g.run(174 - SCENE_AT)
                self.frames, self.ticks, _, _, _ = both_rates(self.g, "thunderburst", 188, lambda: self.g.run(120), self.capture.dir,
                                                              memory=False, at=SCENE_AT)
            return super().wait(pred, limit, what, step)

    if not interp:
        return {}
    images = []
    for _ in (1,):
        r = Run(out, card, hz, interp, ui_menus=1, window="960x720", tag=f"projected_ribbons_{int(interp)}")
        try:
            g = r.g
            g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
            for _ in range(80):
                g.run(20)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            g.run(battle.APPROACH)
            enemy_near(g)
            g.call("ui_menu", modern=True)
            g.call("skip_charging", mode="skip", who="all", name=battle.NAME_SECONDS)
            g.store("vs_main_settings.menuFlags", g.value("vs_main_settings.menuFlags") | 1)
            action = 110
            school, size = next((name, size) for name, size in SCHOOLS
                                if action in g.data(f"vs_battle_{name}SpellIds", size))
            for spell in g.data(f"vs_battle_{school}SpellIds", size):
                g.store(f"vs_main_actions[{spell}].unlocked", 1)
            g.run(4)
            cast = Cast(r)
            cast.refill()
            cast.shell("magick")
            for _ in range(6):
                if cast.ui()["magick"].get("sub") == school:
                    break
                g.press("r2", vsyncs=3, settle=4)
            spells = next(s["spells"] for s in cast.ui()["magick"]["schools"] if s.get("id") == school)
            wanted = next(i for i, s in enumerate(spells) if s["id"] == action)
            row = cast.ui()["magick"]["cursor"]
            while row != wanted:
                g.press("down" if row < wanted else "up", vsyncs=3, settle=4)
                new_row = cast.ui()["magick"]["cursor"]
                if new_row == row:
                    raise RuntimeError("Thunderburst is outside the selectable list")
                row = new_row
            result = cast.run_action(f"spell {action}")
            if not result or result.get("refused") or not cast.frames:
                raise RuntimeError("Thunderburst did not cast")
            images.append((cast.frames, cast.ticks))
        finally:
            r.close()
    frames, ticks = images[0]
    if len(frames) < 188 or len(ticks) < 188:
        return {}
    # A projected ribbon at the right edge, across its flight: ten four-field game ticks from the ribbons' arrival (image 33). One tick's
    # images (9 pairs, under its 9.6) caught the tick lane's change only when it fell inside them, which the lanes' shared phase no longer
    # gives; over 96 pairs the count is off by one at most.
    crop = (slice(300, 422), slice(800, 960))
    flight = [(33, 130)]
    return {"thunderburst": {"ribbon": effect_change_rate(frames, crop, flight, hz, 0.05),
                             "ribbon_tick": effect_change_rate(ticks, crop, flight, hz, 0.05)}}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("scenes", nargs="*")
    parser.add_argument("--hz", type=float, default=144.0)
    parser.add_argument("--out", default=None)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--control", action="store_true")
    parser.add_argument("--list", action="store_true")
    args = parser.parse_args()
    if args.list:
        print("\n".join(SCENES))
        return 0
    os.environ.setdefault("ROOD_ARCH", "64")
    out = pathlib.Path(args.out or os.environ.get("ROOD_OUT") or ROOT / "pc/build/present-steps")
    out.mkdir(parents=True, exist_ok=True)
    os.environ["ROOD_OUT"] = str(out)
    results = {}
    for name in args.scenes or list(SCENES):
        for interp in ((True, False) if args.control else (True,)):
            tag = name + ("" if interp else "-control")
            results[tag] = SCENES[name](out, args.card, args.hz, interp)
            print(json.dumps({tag: results[tag]}, indent=1), flush=True)
    (out / "present_steps.json").write_text(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
