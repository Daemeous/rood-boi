#!/usr/bin/env python3
"""The sky as the renderer's own (T24; pc/src/draw_items.c "The sky", sky_native.inc; pc/docs/plans/2026-12-05-t24-effects.md): the game hands
over which sky it shows and its colours and scroll, and the renderer builds and draws the polygons.

    python3 pc/tests/sky_native_smoke.py [--card CARD] [--out DIR] [--scenes a,b]
    python3 pc/tests/sky_native_smoke.py --record DIR      write the scenes' pictures for a later --against (run on the build before a change)
    python3 pc/tests/sky_native_smoke.py --against DIR     compare the scenes' pictures with a recording, pixel for pixel

Scenes, each in 4:3 and widescreen, at a fixed tick:
  vermillion        the gradient sphere (Rue Vermillion, zone 32 room 0) seen by the photo mode's free camera from Ashley's
                    head at three poses (up, and two over the roofs): the game's own camera never shows the sphere in these rooms (the
                    walls cover the view), the free camera does;
  forest            the flat backdrop (Snowfly Forest, zone 40 room 0), the game's camera;
  opening           the scrolling panorama (the opening's manor exterior), the game's camera.
Checks, per scene:
- the game builds the sky as one draw item a frame (the item census: the sky's site makes 1 item, not 8 to 970 polygons);
- the RPC `sky` names the kind the room has and, for the sphere, its five ring colours;
- the runs of the scene give the same picture (the opening has a 12-pixel glint that flips between runs, in the old build too: it may
  make two pictures);
- tuning (sphere and flat, 4:3): sessions started with sky_dome_scale, sky_dome_lift, and the dome moved off the view each make another
  picture where the sphere is in view, so the sky is in the pictures; the flat backdrop's does not change with the dome's tuning;
- --against: every picture is one the recording has, pixel for pixel (the proof that moving the sky's polygons into the renderer changed
  nothing, at the tick, on the game's camera and the free camera).

Needs the pinned test card (pc/build/test-card1.mcd); SKIP (77) without it. The pictures are game imagery: they stay in --out and the
recording directory, not in git."""
import argparse
import hashlib
import os
import pathlib
import shutil
import sys
import time

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402

OPENING_LIMIT = 12000
CAPABILITIES = ["game.pause", "camera", "post", "ui.hide", "capture", "input.capture"]
POSES = [(0, 88), (100, 35), (215, 55)]  # the free camera's yaw and pitch (degrees) from Ashley's head
SCENES = {"vermillion": ("sphere", (32, 0)), "forest": ("flat", (40, 0)), "opening": ("panorama", (2, 0))}
RUNS = 3


def card_default():
    env = os.environ.get("ROOD_TEST_CARD")
    return pathlib.Path(env) if env else ROOT / "pc/build/test-card1.mcd"


def image(path):
    w, h, data = ppm(path)
    return np.frombuffer(data, np.uint8).reshape(h, w, 3).copy()


def digest(pic):
    return hashlib.sha256(np.ascontiguousarray(pic).tobytes()).hexdigest()


class Session:
    def __init__(self, out, name, wide, card=None, checkpoint="save_room", settings=""):
        self.out = out / f"{name}-{'wide' if wide else '43'}"
        shutil.rmtree(self.out, ignore_errors=True)
        self.out.mkdir(parents=True)
        (self.out / "settings.cfg").write_text("render_thread 2\naa off\nscreen_copy native\ninterpolate 0\naspect 4:3\nui_menus 0\n" + settings)
        shutil.copytree(ROOT / "pc/tests/lua/plugins/test.photo", self.out / "plugins" / "test.photo")
        env = {"ROOD_WINDOW": "960x540" if wide else "960x720", "ROOD_SCALE": "1", "ROOD_GI": "0", "ROOD_LIGHTS": str(self.out / "lights"),
               "ROOD_PREFABS": str(self.out / "prefabs"), "ROOD_PLUGINS": str(self.out / "plugins"), "ROOD_PLUGIN_DATA": str(self.out / "plugin_data"),
               "ROOD_PHOTOS": str(self.out / "photos"), "ROOD_PAUSED_REDRAW_HZ": "60", "ROOD_OUT": str(self.out),
               "ROOD_SETTINGS": str(self.out / "settings.cfg"), "ROOD_WIDESCREEN": "1" if wide else "0"}
        if card:
            shutil.copyfile(card, self.out / "card1.mcd")
            self.game = launch_at(checkpoint, card=self.out / "card1.mcd", fast=True, log=self.out / "game.log", extra_env=env)
        elif checkpoint != "save_room":  # (a checkpoint that needs no card: the opening's)
            env["ROOD_CARD1"] = str(self.out / "absent-card1.mcd")
            self.game = launch_at(checkpoint, fast=True, log=self.out / "game.log", extra_env=env)
        else:
            env["ROOD_CARD1"] = str(self.out / "absent-card1.mcd")
            self.game = Game.launch(fast=True, log=self.out / "game.log", extra_env=env)
        self.game.call("graphics", widescreen=wide, interpolate=False, aa=False, gi=False)

    def picture(self, name):
        path = self.out / f"{name}.ppm"
        path.unlink(missing_ok=True)
        self.game.call("present_dump", path=str(path))
        deadline = time.time() + 30
        while not path.exists() or path.stat().st_size == 0:
            if time.time() > deadline:
                raise RuntimeError("no frame presented")
            time.sleep(0.05)
        time.sleep(0.1)
        return image(path)

    def close(self):
        self.game.close()


def go_room(g, zone, room):
    g.call("room_goto", zone=zone, room=room, enemies=False, scripts=False)
    for _ in range(90):
        g.run(20)
        if g.call("room_goto", action="status")["phase"] in (0, 4):
            break
    g.run(60)


def go_opening(g):
    """New Game to the manor's exterior, where the script turns the panorama on (widescreen_scene_smoke.py's route): the vsync it was reached at."""
    g.wait_title()
    g.press("start", vsyncs=4, settle=60)
    start = g.status()["vsync"]
    steps = 0
    while g.status()["vsync"] - start < OPENING_LIMIT:
        g.run(50)
        steps += 1
        st = g.state()
        sky = g.value("vs_field_isTiledBackgroundEnabled") and int.from_bytes(g.data("vs_field_loadedBackgroundLayout", 4), "little")
        if (st["zone"], st["room"]) == (2, 0) and sky:
            g.run(30)
            return g.status()["vsync"] - start
        if steps % 4 == 0:
            g.press("circle", vsyncs=2, settle=4)
    return 0


def free_camera_pictures(s):
    """The picture at each pose of the photo mode's free camera, from Ashley's head: {pose index: picture}."""
    g = s.game
    plugin = "test.photo"

    def value(code):
        r = g.repl("eval", session="sky-native", plugin=plugin, code=code)
        if not r.get("ok"):
            raise RuntimeError(f"{code}: {r.get('error')}")
        return r["results"][0] if r.get("results") else None

    def rendered(code):
        before = g.call("photo")["renders"]
        result = value(code)
        deadline = time.time() + 30
        while g.call("photo")["renders"] <= before:
            if time.time() > deadline:
                raise RuntimeError(f"no render for {code}")
            time.sleep(0.01)
        g.wait_presents(2)
        return result

    for capability in CAPABILITIES:
        g.call("lua", action="grant", plugin=plugin, capability=capability)
    g.run(4)
    value("rood.game.pause()")
    rendered("rood.ui.hide()")
    rendered("assert(rood.camera.begin()) return true")
    t = value("return rood.camera.get()")["target"]
    pictures = {}
    for k, (yaw, pitch) in enumerate(POSES):
        rendered(f"return rood.camera.set {{ position = {{ {t['x']}, {t['y'] - 100}, {t['z']} }}, yaw = {yaw}, pitch = {pitch} }}")
        pictures[k] = s.picture(f"pose{k}")
    return pictures


def scene_pictures(s, name, kind, room, census=True):
    """{key: picture} of the scene in this session, and the vsync the opening was reached at."""
    g = s.game
    if name == "opening":
        arrival = go_opening(g)
        s.census = sky_census(g, census)
        return ({0: s.picture("scene")} if arrival else {}), arrival
    go_room(g, *room)
    s.census = sky_census(g, census)
    if kind == "sphere":
        return free_camera_pictures(s), 0
    return {0: s.picture("scene")}, 0


def sky_census(g, census=True, frames=20):
    """The game runs the same frames with or without the census (a recording from a build without it is at the same tick)."""
    if not census:
        g.run(frames)
        return None
    g.call("item_census", on=True, reset=True)
    g.run(frames)
    return g.call("item_census", on=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(card_default()))
    parser.add_argument("--out")
    parser.add_argument("--record")
    parser.add_argument("--against")
    parser.add_argument("--scenes", default=",".join(SCENES))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    record = pathlib.Path(args.record or args.against) if (args.record or args.against) else None
    out = (pathlib.Path(args.out) if args.out else OUT / "sky_native").resolve()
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

    for name in args.scenes.split(","):
        kind, room = SCENES[name]
        for wide in (False, True):
            tag = f"{name} {'16:9' if wide else '4:3'}"
            suffix = f"{name}-{'wide' if wide else '43'}"
            runs, arrivals = [], []
            for run in range(RUNS):
                s = Session(out, f"{name}{run}", wide, card=None if name == "opening" else args.card)
                try:
                    pictures, arrival = scene_pictures(s, name, kind, room, census=not args.record)
                    if not check(bool(pictures), f"{tag}: the scene is reached" + (f" (the opening at vsync {arrival})" if arrival else "")):
                        break
                    runs.append(pictures)
                    arrivals.append(arrival)
                    if run == 0 and not args.record:
                        g = s.game
                        info = g.call("sky")
                        check(info.get("kind") == kind, f"{tag}: the renderer's sky is a {kind} ({info.get('kind')})")
                        if kind == "sphere":
                            check(len(info["colours"]) == 5 and any(info["colours"]), f"{tag}: the sphere's five ring colours are the game's ({info['colours']})")
                        census = s.census
                        made = sum(x["kinds"][11] for x in census["sites"])  # (PC_ITEM_SKY)
                        frames = max(census["frames"], 1)
                        sites = [x for x in census["sites"] if x["kinds"][11]]
                        check(len(sites) == 1 and frames - 1 <= made <= frames,
                              f"{tag}: the game's sky is one draw item a frame ({made} over {frames} frames; the polygons were 8 to 970)")
                finally:
                    s.close()
            if len(runs) != RUNS:
                continue
            if len(set(arrivals)) > 1:
                print(f"note: {tag}: the runs reached the scene at vsyncs {arrivals}: their pictures are not compared")
                continue
            made = {}
            for pictures in runs:
                for key, pic in pictures.items():
                    made.setdefault(key, {}).setdefault(digest(pic), pic)
            for key, uniques in sorted(made.items()):
                label = tag + (f" pose {key}" if kind == "sphere" else "")
                check(len(uniques) <= (2 if name == "opening" else 1), f"{label}: the runs of the scene give the same picture ({len(uniques)} different)")
            if args.record:
                np.savez(record / f"{suffix}.npz", **{f"{key}_{d[:12]}": pic for key, u in made.items() for d, pic in u.items()})
                print(f"recorded {suffix}: {sum(len(u) for u in made.values())} pictures")
            elif args.against:
                path = record / f"{suffix}.npz"
                if check(path.exists(), f"{tag}: a recording"):
                    was = np.load(path)
                    for key, uniques in sorted(made.items()):
                        old = [was[f] for f in was.files if f.split("_")[0] == str(key)]
                        for d, pic in uniques.items():
                            check(any(np.array_equal(pic, o) for o in old), tag + (f" pose {key}" if kind == "sphere" else "") +
                                  ": the picture is one the recording has, pixel for pixel")
            if not args.record and not wide and kind in ("sphere", "flat"):
                if kind == "sphere":
                    tunings = {"scale": "sky_dome_scale 1.6\n", "lift": "sky_dome_lift 24\n", "away": "sky_dome_lift 400\n"}
                else:
                    tunings = {"both": "sky_dome_scale 1.6\nsky_dome_lift 24\n"}
                seen = {}
                for label, text in tunings.items():
                    t = Session(out, f"{name}-{label}", wide, card=args.card, settings=text)
                    try:
                        pictures, _ = scene_pictures(t, name, kind, room)
                        seen[label] = {k: digest(p) for k, p in pictures.items()}
                    finally:
                        t.close()
                base = {k: next(iter(u)) for k, u in made.items()}
                if kind == "sphere":
                    for label, text in tunings.items():
                        changed = [k for k in base if seen[label].get(k) != base[k]]
                        check(bool(changed), f"{tag}: {text.strip()} changes the picture at {len(changed)} of {len(base)} poses (the sky is in them)")
                    check(any(seen["scale"][k] != seen["lift"][k] and seen["scale"][k] != base[k] for k in base), f"{tag}: scale and lift change it differently")
                else:
                    check(seen["both"] == base, f"{tag}: the dome's tuning leaves the flat backdrop alone")
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the sky is the renderer's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
