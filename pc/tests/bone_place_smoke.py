#!/usr/bin/env python3
"""What hangs on a bone is where the bone is, whatever way the camera looks: the crate Ashley carries, between his hands, from eight sides;
the effects of a spell and an attack, at the bones they are attached to; and the number over a struck limb, at the limb.

    ROOD_ARCH=64 python3 pc/tests/bone_place_smoke.py [--card CARD] [--out DIR]

The game takes a bone out of its view by a matrix that is not quite its inverse (vs_actors_resolveBoneMatrix) and was 3 to 7 units beside it.
bone_in_world.zig places these things now. Here each bone is taken out of the view by the exact inverse, down its chain of links, and compared.
An effect's place is the game's own state, so no view drawn and no renderer may be in it: the spell is cast twice from one state, with the
camera staying put and with Original's, and the attack made from one state in a game that draws nothing too; the places are the same in every vsync."""
import argparse
import math
import os
import pathlib
import struct
import sys

import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "pc/tools"), str(ROOT / "pc/tests")]
import camera_stick_action_smoke as action  # noqa: E402
import save_safe_smoke as rooms  # noqa: E402
from analog_common import Checks, field_game, prepare  # noqa: E402
from rood_rpc import OUT, Game  # noqa: E402
from test_saves import default_save  # noqa: E402

NEAR = 1.0  # units: the middle of two whole-unit places, each rounded
PLACED = 0.9  # units: one whole-unit place (half a unit on each axis)
VSYNCS = 400
ASHLEY = "vs_actors_actorRecords[0]->"


def matrix(raw, at=0):
    return np.array(struct.unpack_from("<9h", raw, at)).reshape(3, 3) / 4096, np.array(struct.unpack_from("<3i", raw, at + 20), float)


class Skeleton:
    """An actor's bones in the world, by the exact inverse of the view they were built in."""

    def __init__(self, g, slot):
        self.g, self.record = g, f"vs_actors_actorRecords[{slot}]->"
        self.links = g.table(self.record + "instance.model->armatures[0]", g.value(self.record + "instance.nBones"), "length", "parentIndex", "tag")

    def built(self):
        return self.g.data("vs_render_actorCameraMatrix", 32), self.g.data(self.record + "bones", 32 * len(self.links))

    def point(self, bone, along=0, built=None):
        view, bones = built or self.built()
        view, at = matrix(view)
        place = along * matrix(bones, 32 * bone)[0][:, 0]
        while bone > 0 and self.links[bone]["parentIndex"] < bone:
            bone = self.links[bone]["parentIndex"]
            place = place - self.links[bone]["length"] * matrix(bones, 32 * bone)[0][:, 0]
        return np.linalg.inv(view) @ (place + matrix(bones, 32 * bone)[1] - at)


def crate(check, card, out):
    g = field_game(out, card)
    try:
        room = rooms.Room(g)
        g.mark()
        worst, seen = 0, 0
        for yaw in range(0, 4096, 512):
            g.rewind()
            g.run(4)
            room.goto(rooms.CRATES, cell=[4, 0, 3, 3])
            g.store("vs_battle_cameraCurrentSpherical.values.yaw", yaw)
            g.run(20)
            g.call("input", vsyncs=8, buttons=["cross"])
            g.run(150)
            held = [i for i in range(16) if g.value(f"vs_field_gimmickInstances[{i}]") and g.value(f"vs_field_gimmickInstances[{i}]->parent") == 0]
            if not held:
                continue
            body = Skeleton(g, 0)
            hands = [i for i, x in enumerate(body.links) if x["tag"] & 0xFF in (0xF0, 0xF1)]
            middle = sum(body.point(h, -body.links[h]["length"]) for h in hands) / 2
            view, at = matrix(g.data("vs_render_actorCameraMatrix", 32))
            placed = np.linalg.inv(view) @ (matrix(g.data(f"vs_field_gimmickInstances[{held[0]}]->modelData.transform.bones[0]", 32))[1] - at)
            seen += 1
            worst = max(worst, float(np.linalg.norm(placed - middle)))
        check(seen >= 6, f"the crate is carried, seen from {seen} of 8 sides")
        # (its matrix is in the view's whole units once more)
        check(worst <= NEAR + PLACED, f"it stands between the hands (at most {worst:.2f} units from their middle)")
    finally:
        g.close()


def effects(g):
    """(instance, transform, effect, actor, bone, place) of every attached effect transform, as it stands."""
    for root in ("vs_effects_primaryInstances", "vs_effects_secondaryInstances"):
        path, n = root, 0
        while g.value(path) and n < 12:
            fields = g.info(path + "->transforms[0]")
            size, at = fields["size"], {f["name"]: f["offset"] for f in fields["fields"]}
            raw = g.data(path + "->transforms", size * 16)
            for i in range(16):
                t = raw[i * size:(i + 1) * size]
                if t[at["actor"]] < 0x10:
                    place = struct.unpack_from("<3i", t, at["attachmentFacingAndSavedXYZ"] + 20)
                    yield (root, n, i), g.value(path + "->context.effectId"), t[at["actor"]], t[at["bone"]], place
            path, n = path + "->next", n + 1


def number(g, built):
    """How far the newest number over a limb stands from the limb's middle, by the bones it was queued from (None: no such number)."""
    label = f"vs_battle_floatingLabels[0][{g.value('vs_battle_floatingLabelCount') - 1}]."
    kind, actor = g.data(label + "key", 2)
    limb = g.value(label + "limb")
    if kind != 1 or limb == 255 or actor not in built:
        return None
    body, bones = built[actor]
    middle = body.point(limb, -body.links[limb]["length"] / 2, bones)
    place = [g.value(body.record + f"instance.position.v{a}") + g.value(label + f"position{a.upper()}") for a in "xyz"]
    place[1] -= g.value(body.record + "targetPointHeight")
    return float(np.linalg.norm(middle - place))


NUMBERS = []  # number() of each that cast() saw appear
STATE = None  # where cast() leaves the state it starts from


def cast(g, confirm, _hashes, _binary):
    """The cast from the targeting: each vsync's attached places, and the worst distance of a new one from its bone."""
    g.pause()
    if STATE:
        g.call("snapshot", action="save", path=str(STATE))
    g.mark()
    lanes = []
    for lane in ("stays", "original"):
        g.rewind()
        g.call("settings", apply=[f"action_camera {int(lane == 'original')}"])
        confirm()
        rows, last, worst, count, bodies = [], {}, 0.0, 0, {}
        for _ in range(VSYNCS):
            # (a blow's number is queued before the frame's bones are built: from the last ones)
            built = {actor: (body, body.built()) for actor, body in bodies.items()} if lane == "stays" else {}
            labels = g.value("vs_battle_floatingLabelCount")
            g.run(1)
            if built and g.value("vs_battle_floatingLabelCount") > labels:
                NUMBERS.append(number(g, built))
            now = list(effects(g))
            rows.append(now)
            for key, effect, actor, bone, place in now:
                if place == (0, 0, 0) or last.get(key) == (effect, place) or lane != "stays":
                    continue
                last[key] = (effect, place)
                if not g.value(f"vs_actors_actorRecords[{actor}]"):
                    continue
                body = bodies.setdefault(actor, Skeleton(g, actor))
                if bone < len(body.links):
                    count += 1
                    worst = max(worst, float(np.linalg.norm(body.point(bone) - place)))
        lanes.append((rows, count, worst))
    return lanes


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--card", default=str(default_save()))
    parser.add_argument("--out", default=str(OUT / "bone_place"))
    args = parser.parse_args()
    check = Checks()
    made = prepare(args.card, args.out, "bone_place")
    if not made:
        return 0
    out, card = made
    os.environ.setdefault("ROOD_PLUGIN_DATA", str(out / "plugin_data"))
    crate(check, card, out)

    action.CARD, action.CAMERA, action.marked = args.card, "stays", cast
    (stays, count, worst), (original, _, _) = action.spell(pathlib.Path(out) / "spell")
    check(count >= 20, f"the spell's effects are placed on bones {count} times")
    check(worst <= PLACED, f"each where its bone is (at most {worst:.2f} units off)")
    differs = next((i for i, (a, b) in enumerate(zip(stays, original)) if a != b), None)
    check(differs is None, "the places are the same with Original's action camera"
          + ("" if differs is None else f" (first differs at {differs}: {stays[differs]} and {original[differs]})"))
    global STATE
    NUMBERS.clear()
    folder = pathlib.Path(out) / "attack"
    STATE = folder / "targeting.snap"
    (drawn, count, worst), _ = action.attack(folder)
    check(count >= 20 and worst <= PLACED, f"an attack's are placed {count} times, each where its bone is (at most {worst:.2f} units off)")
    numbers = [n for n in NUMBERS if n is not None]
    check(numbers and max(numbers) <= NEAR, f"the blow's number is at the middle of the limb it struck ({', '.join(f'{n:.2f}' for n in numbers)} units off)")
    g = Game.launch(card=str(folder / "card1.mcd"), fast=True, log=folder / "unseen.log", extra_env=action.env_of(folder), snapshot=STATE, headless="null")
    STATE = None
    try:
        (unseen, _, _), _ = cast(g, lambda: g.call("input", buttons=["circle"], vsyncs=3), False, None)
    finally:
        g.close()
    differs = next((i for i, (a, b) in enumerate(zip(drawn, unseen)) if a != b), None)
    check(differs is None, "the same with no renderer" + ("" if differs is None else f" (first differs at {differs}: {drawn[differs]} and {unseen[differs]})"))
    return check.finish("bone_place_smoke")


if __name__ == "__main__":
    sys.exit(main())
