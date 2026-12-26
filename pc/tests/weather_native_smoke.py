#!/usr/bin/env python3
"""The room's weather as the renderer's own (T24; pc/src/weather_native.inc; pc/docs/plans/2026-12-05-t24-effects.md): the game moves the
particles and says where each sparkle is; the renderer makes the tiles.

    python3 pc/tests/weather_native_smoke.py [--card CARD] [--out DIR]
    python3 pc/tests/weather_native_smoke.py --record DIR      write the pictures for a later --against (run on the build before a change)
    python3 pc/tests/weather_native_smoke.py --against DIR     compare the pictures with a recording, pixel for pixel

Scenes: Snowfly Forest (zone 40 room 0), whose sparkles (the game's weather kind 3) fill the view, and the opening's burning town (the\ncheckpoint `opening`, rain: kind 1), each in 4:3 and widescreen at three ticks. Checks:
- the RPC `weather_native` names the sparkles, with a count and the tiles the last frame made of them (the falling particles: streaks on
  at least half of 300 frames, counted one at a time);
- the game builds the weather as one draw item a frame (the item census: not 70 tiles);
- the runs of the scene give the same pictures;
- tuning (4:3): sessions started with weather_density 0.4, weather_size 2 and weather_brightness 0.5 each make other pictures, and
  density 1, size 1, brightness 1 (the defaults) make the first ones: the look is data;
- --against: every picture is the recording's, pixel for pixel (the proof that moving the tiles into the renderer changed nothing).

Needs the pinned test saves (pc/build/test-saves); SKIP (77) without it. The pictures are game imagery: they stay in --out and the
recording directory, not in git."""
import argparse
import hashlib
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

# Scenes: Snowfly Forest (the sparkles, weather kind 3) in a room warp, and the opening's burning town (rain, kind 1) at its checkpoint.
# `force` starts a weather kind in a room by the RPC `weather` (what a room's script does), for the kinds no sampled room uses.
SCENES = {"snowfly": {"room": (40, 0), "kind": "sparkles"}, "rain": {"checkpoint": "opening", "kind": "rain"},
          "rain_forced": {"room": (40, 0), "force": 1, "kind": "rain", "ticks": (0, 17, 30, 162, 170, 346)},
          "snow_forced": {"room": (40, 0), "force": 2, "kind": "snow", "ticks": (0, 37, 90, 170, 300)},
          "streaks_forced": {"room": (40, 0), "force": 4, "kind": "streaks", "ticks": (0, 37, 90, 170, 300)}}
TICKS = (0, 37, 90)  # game frames after the room is reached: the pictures
STREAK_FRAMES = 300  # frames the streaks are counted over, one at a time
RUNS = 2


def pictures(s, scene, census=False):
    g = s.game
    if "room" in scene:
        base.go_room(g, *scene["room"])
    if "force" in scene:
        g.call("weather", kind=scene["force"])
        g.run(150)  # (the drops take a while to reach the screen and the floor)
    out, found = {}, None
    done = 0
    s.seen = []
    for k, tick in enumerate(scene.get("ticks", TICKS)):
        if tick > done:
            g.run(tick - done)
        done = tick
        out[k] = s.picture(f"tick{k}")
        s.seen.append(g.call("weather_native") if census else None)
    if census:
        found = base.sky_census(g, True)
    return out, found


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out")
    parser.add_argument("--record")
    parser.add_argument("--against")
    parser.add_argument("--scenes", default=",".join(SCENES))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    record = pathlib.Path(args.record or args.against) if (args.record or args.against) else None
    out = (pathlib.Path(args.out) if args.out else OUT / "weather_native").resolve()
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
        scene = SCENES[name]
        card = args.card if "room" in scene else None
        for wide in (False, True):
            tag = f"{name} {'16:9' if wide else '4:3'}"
            suffix = f"{name}-{'wide' if wide else '43'}"
            runs = []
            ticks = scene.get("ticks", TICKS)
            for run in range(RUNS):
                s = base.Session(out, f"{name}{run}", wide, card=card, checkpoint=scene.get("checkpoint", "save_room"))
                try:
                    pics, census = pictures(s, scene, census=run == 0 and not args.record)
                    runs.append(pics)
                    if census is not None:
                        info = s.game.call("weather_native")
                        if scene["kind"] == "sparkles":
                            check(info["kind"] == "sparkles" and info["sparkles"] > 0 and info["tiles"] >= info["sparkles"] // 2,
                                  f"{tag}: the renderer's weather is {info['sparkles']} sparkles, {info['tiles']} tiles ({info['kind']})")
                        elif scene["kind"] == "streaks":
                            # (the room's 32 rising particles leave the view empty on about a quarter of the frames: one frame's count says
                            # nothing; over STREAK_FRAMES frames, each frame's count from the renderer, most must have streaks)
                            counts = []
                            for _ in range(STREAK_FRAMES):
                                s.game.run(1)
                                counts.append(s.game.call("weather_native")["streaks"])
                            shown = sum(1 for n in counts if n)
                            check(shown * 2 >= STREAK_FRAMES,
                                  f"{tag}: the renderer's weather has streaks on {shown} of {STREAK_FRAMES} frames (most {max(counts)})")
                        elif scene["kind"] == "snow":
                            check(info["flakes"] > 0, f"{tag}: the renderer's weather is {info['flakes']} flakes")
                        else:
                            check(info["drops"] + info["splashes"] > 0, f"{tag}: the renderer's weather is {info['drops']} drops and {info['splashes']} splashes")
                        if scene["kind"] == "rain":  # (the splash strip is exercised in 4:3: widescreen's culling lets the drops fall elsewhere)
                            check(sum(i["drops"] for i in s.seen) > 0 and (name != "rain_forced" or wide or sum(i["splashes"] for i in s.seen) > 0),
                                  f"{tag}: drops seen {[i['drops'] for i in s.seen]} and splashes {[i['splashes'] for i in s.seen]} at the ticks")
                        mine = [x for x in census["sites"] if x["kinds"][12]]
                        frames = max(census["frames"], 1)
                        if scene["kind"] == "sparkles":
                            made = sum(x["kinds"][12] for x in mine)
                            check(len(mine) == 1 and frames - 1 <= made <= frames, f"{tag}: the game's weather is one draw item a frame ({made} over {frames} frames)")
                        elif scene["kind"] == "streaks":  # (a streak is an item each: the game builds no quad of it)
                            check(bool(mine) and all(x["kinds"][3] == 0 for x in mine),
                                  f"{tag}: the streaks' producers make weather items and no polygons ({sum(x['kinds'][12] for x in mine)} items over {frames} frames)")
                        elif scene["kind"] == "snow":  # (a flake is an item each: the game builds no tile of the snow, only the mode that follows)
                            check(bool(mine) and all(x["kinds"][1] == 0 for x in mine),
                                  f"{tag}: the snow's producers make weather items and no tiles ({sum(x['kinds'][12] for x in mine)} items over {frames} frames)")
                        else:  # (a drop is an item each: the game builds no line and no quad of the rain, only the mode that follows)
                            check(bool(mine) and all(x["kinds"][4] == 0 and x["kinds"][3] == 0 for x in mine),
                                  f"{tag}: the rain's producers make weather items and no lines or quads ({sum(x['kinds'][12] for x in mine)} items over {frames} frames)")
                finally:
                    s.close()
            for k in range(len(ticks)):
                check(base.digest(runs[0][k]) == base.digest(runs[1][k]), f"{tag} tick {ticks[k]}: the runs give the same picture")
            check(len({base.digest(runs[0][k]) for k in runs[0]}) == len(ticks), f"{tag}: the weather moves between the ticks (the pictures differ)")
            if args.record:
                np.savez(record / f"{suffix}.npz", **{str(k): p for k, p in runs[0].items()})
                print(f"recorded {suffix}")
            elif args.against:
                was = np.load(record / f"{suffix}.npz")
                for k in range(len(ticks)):
                    diff = int((np.abs(was[str(k)].astype(int) - runs[0][k].astype(int)).max(axis=2) > 0).sum())
                    check(diff == 0, f"{tag} tick {ticks[k]}: the picture is the recording's, pixel for pixel ({diff} pixels differ)")
            if not args.record and not wide and scene["kind"] == "sparkles":
                first = {k: base.digest(p) for k, p in runs[0].items()}
                for label, text in {"density": "weather_density 0.4\n", "size": "weather_size 2\n", "brightness": "weather_brightness 0.5\n",
                                    "defaults": "weather_density 1\nweather_size 1\nweather_brightness 1\n"}.items():
                    t = base.Session(out, f"{name}-{label}", wide, card=card, settings=text)
                    try:
                        pics, _ = pictures(t, scene)
                    finally:
                        t.close()
                    changed = [k for k in pics if base.digest(pics[k]) != first[k]]
                    if label == "defaults":
                        check(not changed, f"{tag}: the default settings draw the same pictures")
                    else:
                        check(len(changed) == len(ticks), f"{tag}: {text.strip()} changes the picture at {len(changed)} of {len(ticks)} ticks")
    if failures:
        print(f"{len(failures)} failure(s)")
        return 1
    print("PASS: the weather is the renderer's")
    return 0


if __name__ == "__main__":
    sys.exit(main())
