#!/usr/bin/env python3
"""Closing the targeting sphere ("No target in range!") does not move the camera (pc/src/camera_stick.c pc_camera_stick_place).

    python3 pc/tests/camera_stick_sphere_smoke.py [--card pc/build/test-saves] [--out DIR]

The report: after opening the sphere in a fight and closing it, the whole 3D picture jumped (shifted, scaled) and eased back over
10 to 15 frames. With the right stick's zoom away from 1 the game's own closing steps (field mode 2 / camera mode 11 locked the
camera input, then mode 12, no ticks, then the follow camera again) counted as a scripted camera: the stick's zoom eased toward 1
(0.60 -> 0.82 in 4 frames, the placed distance 922 -> 1263) and back as soon as the camera was the stick's again (the same family as
camera_stick_close_smoke).

In the save room (fight mode: the weapon drawn, Circle twice for the sphere), the stick held down for 70 vsyncs (zoom 0.6), the sphere
opened (Circle: no target), closed (Cross), per vsync the applied zoom and the placed distance across the close:
  - the zoom was moved (below 0.97): the test is live; the sphere was seen (the camera mode changed during it);
  - the applied zoom never leaves 0.005 of the stick's, the placed distance stays within 1% of what it was.
--out keeps the log."""
import argparse
import json
import os
import pathlib
import shutil
import sys

os.environ["ROOD_TEST_SNAPSHOTS"] = "0"
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT, save_copy  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402

failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--card", default=str(default_save()))
    ap.add_argument("--out")
    args = ap.parse_args()
    out = pathlib.Path(args.out) if args.out else OUT / "camera_stick_sphere"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    (out / "prefabs").mkdir()
    (out / "settings.cfg").write_text("aspect 16:9\nui_menus 0\ninterpolate 1\ncamera_stick 1\nrender_thread 2\nui_text font\n")
    card = out / "saves"
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    save_copy(args.card, card)
    g = launch_at("save_room", card=card, fast=True, log=out / "game.log", extra_env={
        "ROOD_SETTINGS": str(out / "settings.cfg"), "ROOD_WINDOW": "1280x720", "ROOD_WIDESCREEN": "1", "ROOD_GI": "0", "ROOD_SCALE": "1",
        "ROOD_LIGHTS": str(out / "lights"), "ROOD_PREFABS": str(out / "prefabs"), "ROOD_OUT": str(out)})
    rows = []

    def sample(tag, n):
        for _ in range(n):
            g.run(1)
            c = g.call("camera_stick")
            rows.append({"tag": tag, "distance": c["distance"], "zoom": c["zoom_applied"], "target": c["zoom_target"],
                         "mode": g.value("_cameraMode"), "field": g.value("vs_battle_execMode")})

    try:
        g.call("room_goto", zone=9, room=18, enemies=True, scripts=False)
        for _ in range(80):
            g.run(20)
            if g.call("room_goto", action="status")["phase"] in (0, 4):
                break
        g.run(30)
        g.press("circle", vsyncs=3, settle=40)  # the weapon drawn
        g.call("input", right_stick=[0, -1], vsyncs=70)
        g.run(150)
        c0 = g.call("camera_stick")
        d0, z0 = c0["distance"], c0["zoom_applied"]
        check(z0 < 0.97 and abs(z0 - c0["zoom_target"]) < 0.005, f"the stick zoomed the follow camera in (zoom {z0:.3f}, distance {d0})")
        g.press("circle", vsyncs=3, settle=0)  # attack: no target in reach
        sample("open", 60)
        g.press("cross", vsyncs=3, settle=0)
        sample("close", 60)
    finally:
        g.close()
    (out / "rows.json").write_text(json.dumps(rows))
    modes = {(r["field"], r["mode"]) for r in rows}
    check(len(modes) >= 3, f"the sphere opened and closed (field mode / camera mode pairs seen: {sorted(modes)})")
    worst = max(abs(r["distance"] - d0) / d0 for r in rows)
    worst_zoom = max(abs(r["zoom"] - z0) for r in rows)
    check(worst <= 0.01, f"the placed distance stays within 1% of {d0} through the sphere (worst {worst * 100:.2f}%)")
    check(worst_zoom <= 0.005, f"the applied zoom stays at the stick's {z0:.3f} (worst {worst_zoom:.3f} away)")
    print(f"{len(failures)} failure(s)" if failures else "camera_stick_sphere_smoke: all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
