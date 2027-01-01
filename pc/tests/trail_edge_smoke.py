#!/usr/bin/env python3
"""A weapon's trail goes with the blade that is drawn (pc/src/trail_native.c).

A Break Art of two weapons, from the game's view and with the right stick's view turned, and once at the display's own instants: in every picture that
shows a trail, its newest edge (the first and the third corner of its first segment, as the renderer draws them: RPC anim_trace) runs from the origin of
a bone of the drawn weapon along that bone. The trail stands in the world from its fourth sample on, always the same number of segments. With vertex_snap
the game's own quads are drawn. After a rewind into the trail, and in a process that loads a state saved there, the places of the older samples are not
known: they stand at the game's points (a few units beside the blade), the edge is on the blade at once, and when all are new the trail is the one of the
first run. Its blending (setting trail_blend): classic adds to the picture's own values whatever the world's style, world is as the other effects, so under
a classic world the two are one picture. A weapon whose model goes while its trail lives ends the trail as one not drawn does: it closes up where it was."""
import argparse
import pathlib
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
import anim_trace  # noqa: E402
import camera_stick_action_smoke as action  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402
from aa_smoke import capture  # noqa: E402
from rood_rpc import OUT, Game, unique_socket  # noqa: E402
from test_saves import default_save  # noqa: E402

SEGMENTS = 11  # of a trail (game/battle/vs_effects_updateBoneTrail.zig max_segments), four corners each
BASE, TIP = 0.05, 0.05  # units: the edge's ends off the drawn bone (one is about 0.9 pixels at 960 wide here)
BESIDE = 16.0  # ... a sample at the game's point off the one drawn, at most (about 9 in this art)
WEAPONS = {"sword": None, "polearm": (72, 8)}  # the save's own; a weapon file and its category
ART = {"sword": (202, 5), "polearm": (smoke.FIRST_ART + 7 * 4, 8)}
failures = []


def check(ok, message):
    print(("ok:   " if ok else "FAIL: ") + message, flush=True)
    if not ok:
        failures.append(message)


def trails(frame):
    """The batches whose cells are one strip: each segment starts where the one before it ends, on both sides."""
    def strip(i):
        at = i["cur"][:, 9:].reshape(SEGMENTS, 4, 3)
        return np.allclose(at[:-1, 1], at[1:, 0], atol=1e-3) and np.allclose(at[:-1, 3], at[1:, 2], atol=1e-3)
    return [i for i in frame["instances"] if i["bones"] == SEGMENTS * 4 and strip(i)]


def edge_gap(near, far, weapons):
    """(the near end's, the far end's) distance from the nearest drawn weapon bone and the line along it."""
    best = (float("inf"), float("inf"))
    for bone in (b for w in weapons for b in w["drawn"]):
        base = float(np.linalg.norm(near - bone[9:]))
        if base < best[0]:
            along = bone[[0, 3, 6]] / max(float(np.linalg.norm(bone[[0, 3, 6]])), 1e-9)
            reach = float(np.linalg.norm(far - near))
            best = base, min(float(np.linalg.norm(far - bone[9:] - side * reach * along)) for side in (1, -1))
    return best


def gaps_of(frames):
    """[(t, near end's gap, far end's gap)] for every trail of every picture. The trace lists with a picture the newest effects recorded, which a later
    picture shows: a picture's trails are those drawn at its own instant (t) of the game frame its weapons are of."""
    swept = {}
    for f in frames:
        for i in trails(f):
            swept.setdefault((i["serial"], round(f["t"], 3)), {})[i["index"]] = i["drawn"]
    out = []
    for f in frames:
        if not f["instances"]:
            continue
        serial = min(i["serial"] for i in f["instances"])  # the actors' (the effects listed beside them are newer)
        weapons = [i for i in f["instances"] if 2 <= i["bones"] <= 4 and i["serial"] == serial]  # (one bone: a room's things)
        if weapons:
            out += [(f["t"], *edge_gap(at[0, 9:], at[2, 9:], weapons)) for at in swept.get((serial, round(f["t"], 3)), {}).values()]
    return out


def strips_of(frames):
    """{(game frame, which trail of it): the corners' places} of the whole game frames."""
    out = {}
    for f in frames:
        for k, i in enumerate(trails(f)):
            out[i["serial"], k] = i["cur"][:, 9:]
    return out


def play(g, confirm, out, turned=False, steps=600, name="trace"):
    """The pictures of the action from where the game is (`steps`: for that many vsyncs at most)."""
    trace = out / f"{name}.bin"
    trace.unlink(missing_ok=True)
    g.call("anim_trace", path=str(trace), count=100000, effects=True)
    confirm()
    stick = False
    for v in range(steps):
        g.run(1)
        g.wait_presents(1)
        mode, camera = g.data("vs_battle_execMode", 1)[0], g.data("_cameraMode", 1)[0]
        if turned and not stick and mode == 2 and camera >= 4:
            g.call("input", right_stick=[1.0, 0.0], vsyncs=40)
            stick = True
        if mode == 1 and v > 30:
            break
    g.call("anim_trace", count=0)
    return anim_trace.read(trace)


def judge(name, frames, between, least=20):
    gaps = gaps_of(frames)
    check(len(gaps) >= least, f"{name}: the trail is drawn in the world ({len(gaps)} times in {len(frames)} pictures)")
    if not gaps:
        return
    base, tip = max(g[1] for g in gaps), max(g[2] for g in gaps)
    check(base <= BASE and tip <= TIP, f"{name}: its newest edge is the drawn blade's (near end {base:.3f} units off at most, far end {tip:.3f}; {BASE}, {TIP})")
    if between:
        check(len([g for g in gaps if g[0] < 1.0]) >= 10, f"{name}: between game frames too ({len([g for g in gaps if g[0] < 1.0])} pictures)")


def into_the_trail(g, confirm, out, middle, resume):
    """The action to the middle of its trail, and from there: on, once more after a rewind, and in another process from a state saved there."""
    play(g, confirm, out, steps=middle)
    state = out / "middle.snap"
    g.call("snapshot", action="save", path=str(state))
    g.mark()
    first = play(g, lambda: None, out, name="on")
    g.rewind()
    again = play(g, lambda: None, out, name="rewound")
    judge("sword, rewound into the trail", again, False, least=8)
    older_beside("rewound into the trail", first, again)
    other = resume(state)
    try:
        other.pause()
        loaded = play(other, lambda: None, out, name="loaded")
    finally:
        other.close()
    judge("sword, a state loaded into the trail", loaded, False, least=8)
    older_beside("a state loaded into the trail", first, loaded)


def older_beside(name, first, frames):
    a, c = list(strips_of(first).values()), list(strips_of(frames).values())
    n = min(len(a), len(c))
    off = [float(np.abs(x - y).max()) for x, y in zip(a[len(a) - n:], c[len(c) - n:])]
    print("       off the first run, two trails each game frame: " + " ".join(f"{d:.2f}" for d in off), flush=True)
    check(n >= 20 and 0.5 < max(off) <= BESIDE and max(off[-4:]) <= TIP,
        f"{name}: older samples beside the blade ({max(off):.2f} units at most, {BESIDE}), then the first run's trail ({max(off[-4:]):.3f})")


def weapon_gone(g, confirm, out, middle):
    """The weapon's model taken away in the middle of the trail (by force; no way there is known in play)."""
    play(g, confirm, out, steps=middle)
    g.store("vs_battle_wepModels[0]", 0)
    strips = list(strips_of(play(g, lambda: None, out, name="gone")).values())
    extent = [float(np.ptp(s.reshape(SEGMENTS, 4, 3)[:, 0], axis=0).max()) for s in strips]  # (two trails each game frame, of eight samples)
    print("       the near edge's extent: " + " ".join(f"{e:.1f}" for e in extent), flush=True)
    check(len(extent) > 16 and max(extent[16:]) < 0.01, "a weapon gone in the middle of its trail: the trail closes up and the action goes on")


def blending(g, confirm, out, middle):
    """One picture of the trail, under two world styles and each trail_blend."""
    def picture(world, trail):
        g.call("settings", apply=f"blend_style {world}")
        g.call("settings", apply=f"trail_blend {trail}")
        g.rewind()
        play(g, confirm, out, steps=middle)
        return capture(g, out / "blend")
    own, as_world = picture("modern", "classic"), picture("modern", "world")
    plain, plain_world = picture("classic", "classic"), picture("classic", "world")
    g.call("settings", apply="blend_style modern")
    g.call("settings", apply="trail_blend classic")
    light = [int(own.sum()), int(as_world.sum())]
    check(light[0] > light[1], f"trail_blend classic adds more light than the modern world's style ({light[0]} against {light[1]})")
    check(np.array_equal(plain, plain_world), "under a classic world the two are one picture")
    check(not np.array_equal(own, plain), "the world's style does change the rest of the picture")


def lane(out, weapon, interpolate):
    """Runs the checks on the action's mark."""
    wanted = WEAPONS[weapon]
    plain_env, plain_room = action.env_of, action.room_runner

    def env_of(folder):
        env = plain_env(folder)
        cfg = folder / "settings.cfg"
        cfg.write_text(cfg.read_text().replace("interpolate 0", f"interpolate {interpolate}"))
        return env

    def room(folder, cls=None, where=None):
        r = plain_room(folder, cls, where)
        if wanted:
            r.g.store("vs_main_inventory.blades[0].wepId", wanted[0])
            r.g.store("vs_main_inventory.blades[0].category", wanted[1])
            r.g.call("ui_menu", reequip=True)
            r.g.run(240)
        return r

    def marked(g, confirm, hashes=False, binary=None):
        g.pause()
        g.mark()
        frames = play(g, confirm, out)
        judge(f"{weapon}{', at the display rate' if interpolate else ''}", frames, interpolate)
        with_trail = [k for k, f in enumerate(frames) if trails(f)]
        if interpolate:
            return
        g.rewind()
        judge(f"{weapon}, the view turned", play(g, confirm, out, turned=True), False)
        if weapon != "sword":
            return
        g.rewind()
        g.call("graphics", vertex_snap=True)
        frames = play(g, confirm, out)
        g.call("graphics", vertex_snap=False)
        check(not any(trails(f) for f in frames), "vertex_snap: no trail in the world (the game's own quads)")
        g.rewind()
        if with_trail:
            blending(g, confirm, out, with_trail[len(with_trail) // 4])
            g.rewind()
            weapon_gone(g, confirm, out, with_trail[len(with_trail) // 4])
            g.rewind()
            into_the_trail(g, confirm, out, with_trail[len(with_trail) // 4],
                lambda state: Game.launch(card=action.CARD, fast=True, log=out / "loaded.log", extra_env=env_of(out), snapshot=state,
                    socket_path=unique_socket()))

    action.env_of, action.room_runner, action.marked = env_of, room, marked
    action.ART, action.ART_CATEGORY = ART[weapon]
    try:
        action.art(out)
    finally:
        action.env_of, action.room_runner = plain_env, plain_room


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(OUT / "trail_edge_smoke"))
    args = parser.parse_args()
    if not pathlib.Path(args.card).exists():
        print("SKIP: no save")
        return 77
    action.CARD = args.card
    out = pathlib.Path(args.out)
    for weapon, interpolate in (("sword", 0), ("polearm", 0), ("sword", 1)):
        folder = out / f"{weapon}-{interpolate}"
        folder.mkdir(parents=True, exist_ok=True)
        lane(folder, weapon, interpolate)
    print("FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
