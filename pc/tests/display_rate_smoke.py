#!/usr/bin/env python3
"""Which parts of the presented picture change at the display's rate and which step at the game's (T2 plan, section 1;
pc/docs/plans/2026-12-01-t2-display-rate.md). The baseline of "today": every later slice of the plan flips the expectations it
fixes in EXPECT below (one line each) and leaves the rest.

    python3 pc/tests/display_rate_smoke.py [--card CARD] [--out DIR] [--scenes a,b] [--table]

Built on pc/tools/present_steps.py: the game on a simulated 144 Hz display (ROOD_PRESENT_SIM_HZ, no waiting, so the cadence of what is
measured does not depend on the machine's load), an RPC present_dump burst records the images, and each region's "per_second" is the
share of image pairs in which it changed times the display's rate. The classes:

    GAME     20 to 45 a second: the game's frame (30), a stepped 2D element
    FIELD    48 to 75: once per game field (60), the host's own per-field work (no row uses it today: the modern UI was dropped from the
             plan; kept for a native presenter that steps per field)
    DISPLAY  120 and up: every image (smooth: the 3D at R5, and whatever slices 1 to 5 make smooth)
    ABOVE    60 and up: not stepped at the game's rate, mixed with other motion (the sparks of a hit)
    SMOOTH   90 and up: a thing's place changes on most images but rests at the ends of its path (a bouncing number: it holds still at the
             top and bottom of its bounce and when it has settled, so its rate stays under the display's)

Edit the class of an expectation when its slice lands (the comment on each names the slice that flips it); --table prints every
measured region of the scenes it ran (what to read when choosing a new expectation). A region with no value (the thing did not
move in the burst) fails: the route is the proof. Scenes run (the classic look only): menu_classic, battle_mode, popups, title, map_screen, dialogue, hit
(a landed attack, pc/tools/present_steps.py hit). SKIP (77) without the pinned test card."""
import argparse
import os
import pathlib
import shutil
import sys

os.environ.setdefault("ROOD_ARCH", "64")  # (before rood_rpc: it picks the binary at import)
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
from rood_rpc import OUT  # noqa: E402
from test_saves import default_save  # noqa: E402

HZ = 144.0
CLASSES = {"GAME": (20.0, 45.0), "FIELD": (48.0, 75.0), "DISPLAY": (120.0, 1e9), "ABOVE": (60.0, 1e9), "SMOOTH": (90.0, 1e9),
           # a spell's cast: the game frame is 4 vsyncs (game/battle/vs_battle_startActionAnimation.zig:45 sets vs_gametime_tickspeed to 4 as
           # the cast starts; battle_exec.zig:671 waits that many fields a frame): 59.94 / 4 = 15 game frames a second
           "CAST": (10.0, 20.0)}

# (scene, burst label, region, class[, key]): the region's per_second (key "per_second" by default) must lie in the class's range.
# Slice flips (plan section 4, the classic UI as native presenters): 1 = battle HUD (gauges, the pop-up digits and MISS, the badge, the limb
# figure, risk): the battle_mode HUD rows, the popups rows and the hit's digit and badge become DISPLAY. 2 = classic menus (glide cursor,
# panels, lists): the menu_classic rows. 3 = text boxes, talk bubbles, the targeting sphere, the map: the dialogue rows, the sphere row, and the
# title cursor. 4 = fades. 5 = effects: the hit's sparks and the strike's flash.
EXPECT = [
    # Classic menus: the whole picture steps at the game's frame with the 3D behind them frozen (slice 2)
    ("menu_classic", "cursor down", "all", "GAME"),
    ("menu_classic", "cursor held down", "hand", "FIELD"),  # slice 2: the hand glides while it repeats and pulses at the game's rate between (a mix: 51; was GAME 30); menu_present_smoke measures the glide itself
    ("menu_classic", "submenu cursor", "all", "GAME"),
    # The battle HUD of the classic look (slice 1; the targeting sphere is slice 3)
    ("battle_mode", "battle idle", "battle_mode", "SMOOTH"),  # the battle-mode word is a HUD text record since e11e80261: its pulse is drawn at the display's rate (measured 100-111 a second, a smooth colour ramp with holds only at the pulse's flat top; at the game's frames it was 28)
    ("battle_mode", "battle idle", "centre", "DISPLAY"),  # the 3D picture (R5)
    ("battle_mode", "attack", "gauges", "GAME"),
    ("battle_mode", "attack", "battle_mode", "SMOOTH"),  # (the battle-mode word, as above)
    ("battle_mode", "attack", "figure", "SMOOTH"),  # the lower-left corner shows a text presenter element while the attack aims (slice 3): it fades in and out smoothly and rests between (measured 114 a second, 92 % of its moving pixels at the display's rate; stepped at the game's frames it was 33)
    ("battle_mode", "attack", "sphere_left", "GAME"),  # the targeting sphere's own lines (native_sphere 0, the game's packets: this scene runs with it off, so the smooth wire does not cross the gauges and the badge; the sphere drawn from its records is the next scene)
    ("battle_mode", "attack", "centre", "DISPLAY"),
    ("battle_mode+sphere", "attack", "sphere_left", "ABOVE"),  # the targeting sphere drawn from its records (native_sphere 1, slice 3): the wire changes on most images while the sphere opens (30 a second above)
    # Pop-up digits' bounce (slice 1)
    ("popups", "classic damage digit", "", "SMOOTH", "moves_per_second"),  # slice 1 (the presenter): was GAME
    ("popups", "classic heal digit", "", "SMOOTH", "moves_per_second"),
    # Title and a talk bubble (slice 3; the title's fade is slice 4)
    ("title", "title cursor", "all", "ABOVE"),  # The published outlines and strips move between the game’s two-field updates.
    # The map screen's rooms (their shapes' record, ui_shapes.c): scrolling and turning the map change the picture on most images; the game steps
    # its zoom every other frame, so between two frames with a change the picture has nothing to move to
    ("map_screen", "classic map scroll", "all", "SMOOTH"),
    ("map_screen", "classic map rotate", "all", "SMOOTH"),
    ("map_screen", "classic map zoom", "all", "ABOVE"),
    ("map_screen", "classic map room", "all", "ABOVE"),  # (the centring to the next room: a stepped path between two rooms)
    ("dialogue", "bubble zoom in", "bubble", "SMOOTH", "moves_per_second"),  # slice 3 (text boxes): the bubble's outline moves on every image while it zooms (was GAME, 32)
    ("dialogue", "bubble text", "ink", "GAME"),  # the typewriter stays the game's: the text comes at the game's frames
    # A landed attack on the Zombie in zone 9 room 18. The spark mask
    # follows native sprites as their centres and colour curves change.
    ("hit", "hit strike", "digit", "SMOOTH", "moves_per_second"),  # slice 1: was GAME
    ("hit", "hit strike", "battle_mode", "SMOOTH"),  # (the battle-mode word, as above)
    ("hit", "hit strike", "centre", "DISPLAY"),
    ("hit", "hit strike", "red_sparks", "DISPLAY"),
    ("fixed_particles", "howl", "fixed_ring", "DISPLAY"),
    ("vertex_morph", "eyes open", "eye_light", "DISPLAY"),
    ("actor_texture", "atlas", "orb", "DISPLAY"),
    ("actor_texture", "atlas", "orb_tick", "GAME"),  # (the same images pinned to their game frames' ticks: the reference)
    ("room_texture", "water", "on", "DISPLAY"),
    ("room_texture", "water", "off", "GAME"),
    ("field_palette_restore", "room palette restore", "on", "SMOOTH"),
    ("field_palette_restore", "room palette restore", "off", "GAME"),
    ("projected_ribbons", "thunderburst", "ribbon", "DISPLAY"),
    ("projected_ribbons", "thunderburst", "ribbon_tick", "CAST"),  # (the game frames of a cast: once each)
]
SCENES = ["menu_classic", "battle_mode", "popups", "title", "map_screen", "dialogue", "hit", "fixed_particles",
          "vertex_morph", "actor_texture", "room_texture", "projected_ribbons", "field_palette_restore"]
failures = []


def check(ok, what):
    print(("PASS: " if ok else "FAIL: ") + what, flush=True)
    if not ok:
        failures.append(what)
    return ok


def value(results, label, region, key):
    res = results.get(label)
    if res is None:
        return None
    if region:
        res = res.get(region)
        if not isinstance(res, dict):
            return None
    return res.get(key)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", help="where the runs' logs and heat maps go (game imagery: keep it out of git)")
    parser.add_argument("--scenes", help="comma-separated subset of: " + ", ".join(SCENES))
    parser.add_argument("--table", action="store_true", help="print every measured region too")
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no memory card", args.card)
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "display_rate"
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    os.environ["ROOD_OUT"] = str(out)
    os.environ.pop("ROOD_SETTINGS", None)
    import present_steps as P
    P.POPUP_LOOKS = (0,)  # the classic look only
    P.MAP_LOOKS = (0,)
    wanted = args.scenes.split(",") if args.scenes else SCENES
    # The battle HUD rows are read with the sphere's own lines (native_sphere 0): the smooth wire crosses the gauges and the badge. The sphere's row is read in a second run with it on.
    runs = [(name, "native_sphere 0" if name == "battle_mode" else "") for name in wanted]
    if "battle_mode" in wanted:
        runs.append(("battle_mode+sphere", "native_sphere 1"))
    for name, settings in runs:
        scene = name.split("+")[0]
        if scene not in P.SCENES:
            print(f"FAIL: unknown scene {name}")
            return 1
        os.environ["PRESENT_STEPS_SETTINGS"] = settings
        results = P.SCENES[scene](out, args.card, HZ, True)
        if name == "hit":
            hp = results.get("hit strike", {}).get("enemy_hp") or [None, None]
            check(hp[0] is not None and hp[1] is not None and hp[1] < hp[0], f"hit: the attack landed (the Zombie's HP {hp[0]} -> {hp[1]})")
        if name == "field_palette_restore":
            restore = results["room palette restore"]
            check(restore["state_equal"], "room palette restore: game state and VRAM equal at the display's rate and at the game's, at one vsync "
                  f"(vsync, encoded, state, heap, overlays, vram: {restore['states']})")
        if args.table:
            for label, res in results.items():
                row = {r: v.get("per_second", v.get("moves_per_second")) for r, v in res.items() if isinstance(v, dict)}
                print(f"      {name} | {label} | {row or res}")
        for row_scene, label, region, klass, *key in EXPECT:
            if row_scene != name:
                continue
            k = key[0] if key else "per_second"
            v = value(results, label, region, k)
            lo, hi = CLASSES[klass]
            what = f"{row_scene} / {label} / {region or 'digit'}: {klass} ({lo:g} to {hi:g} a second)"
            if v is None:
                check(False, f"{what}: not measured (nothing moved there)")
            else:
                check(lo <= v <= hi, f"{what}: measured {v}")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
