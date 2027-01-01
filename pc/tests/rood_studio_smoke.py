#!/usr/bin/env python3
"""rood-studio, the standalone model studio (pc/docs/plans/2026-11-24-standalone-studio-design.md), against the in-game studio.

    python3 pc/tests/rood_studio_smoke.py [--out DIR]

The live game (ROOD_STUDIO_BOOT) loads models through its game loader, and RPC `studio live_dump` records their geometry and poses.
The in-game Studio supplies its retained pictures. rood-studio loads the same models from the disc and compares:
  - the polygons (positions, texture coordinates, vertex colours, bones, codes, flags), the page and CLUT words and the content key, for several
    characters (flat and coloured layouts), an enemy (a ZUD's SHP) and a weapon;
  - the skeleton's chain: the game's turns put through the studio's chain give the game's bone matrices back (except a hand a pose lock holds);
  - the picture, in the flat look with the game's own bone palette and camera: same pixels where the stage and the model are drawn the same;
  - an enemy's weapon (second mesh of the game's dump): polygons, page and CLUT words, content key, and its bones from the hand's matrix;
  - the app: started with no model its screen shows the panels (the catalog's list, the controls); summoning, orbiting, zooming, the turntable, the
    backdrops (solid black, grey and white are the colour to the level) and an enemy with its weapon and a weapon alone are all RPC `studio` actions on the
    running app, each changing the picture as it should;
  - the texture slots against the game's own slot records (rood-studio --check-slots);
  - every model the catalog names decodes (rood-studio --check-catalog);
  - Ashley (character 0) holding a weapon (data model.hold, the weapon of the test card's save): the game's own dump of him with it (rood-studio --hold: the weapon's polygons, page and CLUT
    words and key, its pose exactly the game's, its placement from the hand matrix, the picture), and the app drawing it in his hand;
  - a normal start (the rest pose from the model's own sequence block, path tracing on) draws a model on the stage.
Pictures are written to the output folder (PNG). Skips without the disc image."""
import argparse
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import time

import numpy as np
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game, RpcError  # noqa: E402
from photo_foundation_smoke import ppm  # noqa: E402
import miniws  # noqa: E402
import paint_live  # noqa: E402

# one of each layout: characters (flat records), one with coloured records (0xB3), an enemy with a weapon, a dagger
ITEMS = (("character", 3), ("character", 0), ("character", 16), ("character", 179), ("character", 58), ("enemy", 14), ("enemy", 4), ("enemy", 26), ("enemy", 40),
         ("enemy", 70), ("enemy", 95), ("weapon", 1))
# a character holding a weapon: (character, weapon, material): Ashley and the weapon of the test card's save
HOLD_ITEMS = ((0, 16, 3),)
WINDOW = (960, 720)
# a picture is the same where the stage and the model are drawn the same: the share of pixels that differ by more than 24 levels may not pass this
PICTURE_DIFFERENT = 0.002
# the Golem's bones (a model 4 times human size), those its animation's pose-lock events hold from its frame 17 included (22 and 23, and 24 to 29 on them), are within
# this of the game's: 2.02 units at most over 11 starts from vsync 1500 to 1607. (It was 15 and 20 while the game held a bone by an error that went with its camera,
# 5 to 22.5 units by the start: actor_prepare.c pc_actor_bone_in_world.) Every turn and scale key is exactly the game's
GOLEM_TOLERANCE = 4
# the vsyncs the animation is started at: the opening room's camera moves, so each start has another camera; the old errors there were 9.4, 15.4, 16, 22.5 and 12 units.
# (Not past 1680: the room has then begun something that draws a weapon beside the actor.)
GOLEM_STARTS = (1500, 1502, 1505, 1507, 1603)


def image(path):
    w, h, data = ppm(path)
    return np.frombuffer(data, np.uint8).reshape(h, w, 3)


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out")
    parser.add_argument("--golem-repeat", type=int, default=0, metavar="N", help="only the Golem's animation 164 against the game, N launches of the game (seconds each), for chasing flakes")
    args = parser.parse_args()
    if not disc_present():
        print("SKIP: no disc image")
        return 77
    if os.environ.get("ROOD_RENDERER") == "null":
        print("SKIP: pictures need a renderer")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "rood_studio"
    out.mkdir(parents=True, exist_ok=True)
    if args.golem_repeat:
        return golem_repeat(out, args.golem_repeat)
    return run(out)


def game_env(work):
    return {"ROOD_WINDOW": f"{WINDOW[0]}x{WINDOW[1]}", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "1", "ROOD_SCALE": "2",
            "ROOD_LIGHTS": str(work / "lights"), "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAUSED_REDRAW_HZ": "60",
            "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json")}


def studio_runner(binary, env):
    def studio(*argv, gi="0", timeout=180, extra=None):
        e = {**os.environ, **env, "ROOD_GI": gi, **(extra or {})}
        e.pop("DISPLAY", None), e.pop("WAYLAND_DISPLAY", None)
        e["SDL_VIDEO_DRIVER"] = "offscreen"
        e.setdefault("ROOD_ARCH", "64")
        r = subprocess.run([str(binary), "--window", "--skip-movies", "--fast", *argv], cwd=ROOT, env=e, capture_output=True, text=True, timeout=timeout)
        lines = [line for line in r.stderr.splitlines() if "[rood-studio]" in line]
        if r.returncode:
            lines += [f"exit status {r.returncode}; the last of its stderr:", *r.stderr.splitlines()[-6:]]
        return r.returncode, "\n".join(lines)
    return studio


def golem_checks(studio, live):
    """The Golem's animation 164 against the game's own, at each frame of `live`: the bones as the game drew them, then with the script run."""
    results = []
    for target, ref in live.items():
        code, log = studio("--enemy", "127", "--reference", ref, "--animation", "164", "--tolerance", str(GOLEM_TOLERANCE))
        results.append((code == 0, f"the Golem's animation 164, played by the game (game frame {target}): its bones, the held ones included, match to {GOLEM_TOLERANCE} units\n{log}"))
        # the same with the script run (the player updated as the game updates its actor: two game frames an update): the turns and scale keys exactly the game's, the held bones' matrices
        code, log = studio("--enemy", "127", "--reference", ref, "--animation", "164", "--tolerance", str(GOLEM_TOLERANCE), "--events", "--steps", str(target // 2), "--steps-window", "2", "--exact-pose")
        results.append((code == 0, f"the Golem's animation 164 with its script run, game frame {target}: exact turns and scale keys, held bones within {GOLEM_TOLERANCE} units\n{log}"))
    return results


def run_to(g, vsync):
    """Run to `vsync`, wherever the pause landed (vsync 2 to 77 in practice): the actors update every other vsync on the game's own counter, and the camera and the
    room go by it, so a capture is the same at every launch only from the same vsync."""
    now = g.status()["vsync"]
    if now > vsync:
        raise RpcError(f"paused at vsync {now}, past {vsync}")
    g.run(vsync - now)


def capture_golem(out, env, start=GOLEM_STARTS[0]):
    """The Golem's animation 164 played by the game (the studio's live mode) from vsync `start`, dumped at game frames 14, 40 and 47: {frame: reference path}."""
    live = {}
    g = Game.launch(fast=True, log=out / "game_live.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1"})
    try:
        g.pause()
        run_to(g, start)
        g.call("studio", action="look", set="model.animation", value=64)
        g.call("studio", action="live", kind="enemy", id=127)
        step = 0
        for target in (14, 40, 47):
            while step < target:
                g.run(1)
                step += 1
            path = out / f"live_golem_{start}_{target}.bin"
            for k in (".0", ".0.pose"):
                pathlib.Path(f"{path}{k}").unlink(missing_ok=True)
            g.call("studio", action="live_dump", path=str(path))
            live[target] = f"{path}.0"
    finally:
        g.close()
    return live


def golem_repeat(out, count):
    binary = rood_rpc.BUILD / "rood-studio"
    work = settings_file(out)
    studio = studio_runner(binary, game_env(work))
    failed = 0
    for n in range(count):
        start = GOLEM_STARTS[n % len(GOLEM_STARTS)]
        results = golem_checks(studio, capture_golem(out, game_env(work), start))
        bad = [m for ok, m in results if not ok]
        failed += bool(bad)
        print(f"{n + 1}/{count}, from vsync {start}: " + ("ok" if not bad else "FAIL\n" + "\n".join(bad)), flush=True)
    print(f"{count - failed} of {count} passed")
    return 1 if failed else 0


def settings_file(out):
    work = out / "work"
    work.mkdir(exist_ok=True)
    (work / "lights").mkdir(exist_ok=True)
    (work / "material_catalog_user.json").unlink(missing_ok=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    return work


def run(out):
    failures = []

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)
        return ok

    work = settings_file(out)
    env = game_env(work)

    # ---- the game's studio: the references and the pictures ----
    refs, others, slot_tables, held, hold_changes = {}, {}, b"", {}, []
    g = Game.launch(fast=True, log=out / "game.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1"})
    try:
        g.pause()
        g.run(1500)  # (the opening room is faded in: the stage shows its grey)
        g.call("studio", action="enter")
        g.call("studio", action="look", name="flat")
        g.wait_presents(2)
        slot_tables = g.data("vs_render_legacyActorTextureSlots") + g.data("vs_battle_wepTextures")
        def capture(kind, ident, tag):
            """The game's studio shows the model (a character may hold a weapon: model.hold) and dumps what the renderer was given and the picture."""
            g.call("studio", action="summon", kind=kind, id=ident)
            deadline = time.time() + 60
            while True:
                s = g.call("studio")
                if (s["entered"] and s["settled"] and s["framed"] and s.get("box") and s.get("item") and s["item"]["id"] == ident
                        and s["look"] == "flat" and g.call("photo")["phase"] == "held"):
                    break
                if time.time() > deadline:
                    raise SystemExit(f"{kind} {ident}: the game's studio did not settle")
                time.sleep(0.05)
            g.wait_presents(3)
            path = out / f"ref_{tag}.bin"
            for k in range(4):
                pathlib.Path(f"{path}.{k}").unlink(missing_ok=True)
            g.call("studio", action="dump_model", path=str(path))
            if not rood_rpc.wait_for_file(pathlib.Path(f"{path}.0"), 30):
                raise SystemExit(f"{kind} {ident}: no dump")
            time.sleep(0.3)
            shot = out / f"game_{tag}.ppm"
            shot.unlink(missing_ok=True)
            g.call("present_dump", path=str(shot))
            rood_rpc.wait_for_file(shot, 30)
            Image.fromarray(image(shot)).save(shot.with_suffix(".png"))
            shot.unlink()
            return (f"{path}.0", s["models"][0], s["animation"])

        for kind, ident in ITEMS:
            refs[(kind, ident)] = capture(kind, ident, f"{kind}_{ident}")
        # Ashley (character 0) holding a weapon: the weapon of his save (16, material 3) in the hand bone that carries 0xF0
        for ident, hold, material in HOLD_ITEMS:
            g.call("studio", action="look", set="model.hold", value=hold)
            g.call("studio", action="look", set="model.hold_material", value=material)
            held[(ident, hold, material)] = capture("character", ident, f"character_{ident}_holds_{hold}_{material}")
            # the hold is the panel's and the RPC's data: cleared and set again with no new summon, the weapon leaves his hand and comes back (the game's studio)
            def meshes_drawn(want):
                deadline = time.time() + 40
                while time.time() < deadline:
                    st = g.call("studio")
                    if st["entered"] and st["settled"] and st.get("item") and len(st["models"]) == want:
                        return True
                    time.sleep(0.05)
                return False
            g.call("studio", action="look", set="model.hold", value=-1)
            gone = meshes_drawn(1)
            g.call("studio", action="look", set="model.hold", value=hold)
            back = meshes_drawn(2)
            hold_changes.append((gone, back))
            g.call("studio", action="look", set="model.hold", value=-1)
        # other animations of the game's own, started some frames in (an enemy's attack: the sequence decoder's deltas)
        for kind, ident, number, frame in (("enemy", 14, 16, 0), ("enemy", 127, 64, 10)):
            g.call("studio", action="look", set="model.animation", value=number)
            g.call("studio", action="look", set="model.animation_frame", value=frame)
            g.call("studio", action="summon", kind=kind, id=ident)
            deadline = time.time() + 60
            while True:
                s = g.call("studio")
                if s["entered"] and s["settled"] and s["framed"] and s.get("box") and s.get("item") and s["item"]["id"] == ident and s["animation"] >= 100:
                    break
                if time.time() > deadline:
                    raise SystemExit(f"{kind} {ident} animation {number}: the game's studio did not settle")
                time.sleep(0.05)
            others[(kind, ident, number, frame)] = s["models"][0]
    finally:
        g.close()

    def live_references():
        """Independent references from the game's loader and animation player."""
        oracle = Game.launch(fast=True, log=out / "game_references.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1"})
        try:
            oracle.pause()
            run_to(oracle, 1500)
            oracle.mark()

            def reference(kind, ident, animation=1, start=0, hold=-1, material=0):
                oracle.rewind()
                for path, value in (("model.animation", animation), ("model.animation_frame", start),
                                    ("model.hold", hold), ("model.hold_material", material)):
                    oracle.call("studio", action="look", set=path, value=value)
                st = oracle.call("studio", action="live", kind=kind, id=ident)
                assert st["slot"] >= 1 and not st["message"], st
                oracle.run(16)
                base = out / f"oracle_{kind}_{ident}_{animation}_{hold}.bin"
                oracle.call("studio", action="live_dump", path=str(base))
                assert pathlib.Path(f"{base}.0").is_file(), base
                if kind != "weapon":
                    assert pathlib.Path(f"{base}.0.pose").is_file(), base
                return f"{base}.0", st["animation"]

            normal = {key: reference(*key) for key in refs}
            special = {key: reference(*key) for key in others}
            equipment = {key: reference("character", key[0], hold=key[1], material=key[2]) for key in held}
            return normal, special, equipment
        finally:
            oracle.close()

    live_models, live_animations, live_equipment = live_references()

    # the Golem's attack played by the game itself, frame after frame (not started at a frame: its events hold bones 22 and 23 from the animation's
    # frame 17, which the game saves between frames), the pose before the holds, during and after
    golems, idle = {start: capture_golem(out, env, start) for start in GOLEM_STARTS}, {}
    # an idle animation played on: enemy 4's (animation 101, 40 frames) ends with a command that starts it over, so the game's pose comes round again
    g = Game.launch(fast=True, log=out / "game_idle.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1"})
    try:
        g.pause()
        run_to(g, 1500)
        g.call("studio", action="look", set="model.animation", value=1)
        g.call("studio", action="live", kind="enemy", id=4)
        step = 0
        for target in (20, 50, 90, 130):
            while step < target:
                g.run(1)
                step += 1
            path = out / f"live_idle_{target}.bin"
            for k in (".0", ".0.pose"):
                pathlib.Path(f"{path}{k}").unlink(missing_ok=True)
            g.call("studio", action="live_dump", path=str(path))
            idle[target] = f"{path}.0"
    finally:
        g.close()

    # chained animations played by the game, frame after frame: enemy 4's 113 ends with a command that starts 114 (and 114 starts 113: no blend), and its 164 ends with one
    # that starts the idle animation with a blend of 8 frames (the game at its slow tick, an update every four vsyncs: the blend steps by two, its halfway frame in it)
    chains = {}

    def play_chain(animation, targets, tag, enemy=4, stores=(), kind="enemy", looks=()):
        game = Game.launch(fast=True, log=out / f"game_{tag}.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1"})
        try:
            game.pause()
            game.run(1500)
            game.call("studio", action="look", set="model.animation", value=animation)
            for path, value in looks:  # the studio's data (a character's held weapon, the weapon drawn or sheathed)
                game.call("studio", action="look", set=path, value=value)
            game.call("studio", action="live", kind=kind, id=enemy)
            slot = game.call("studio")["slot"]
            for path, value in stores:  # a part of the actor's state the studio's game does not give it (the rule being tested)
                game.store(path.replace("SLOT", str(slot)), value)
            # the world the game plays the actor in, read from it: the update spacing, the stance flags the numbers are mapped by, its collision radius, the event phase
            actor = f"vs_actors_actorRecords[{slot}]->"
            world = ["--tickspeed", str(game.value("vs_gametime_tickspeed")), "--radius", str(game.value(actor + "collisionRadius"))]
            for flag, path in (("--stance-a5", "unk0.unkA_5"), ("--stance-a6", "unk0.unkA_6")):
                if game.value(actor + path):
                    world.append(flag)
            if game.value(actor + "unk0.unkA_0") == 3:
                world.append("--stance-a0-3")
            if game.value("vs_event_playbackPhase") == 4:
                world.append("--event-playback")
            done = 0
            for target in targets:
                while done < target:
                    game.run(1)
                    done += 1
                path = out / f"live_{tag}_{target}.bin"
                for k in (".0", ".0.pose"):
                    pathlib.Path(f"{path}{k}").unlink(missing_ok=True)
                game.call("studio", action="live_dump", path=str(path))
                drawn = [v for k, v in looks if k == "animation.weapon_drawn"]
                started = animation + 100 if not drawn or drawn[0] else animation
                chains[(tag, target)] = (f"{path}.0", started, world, enemy, kind, [v for k, v in looks if k == "model.hold"], bool(drawn) and not drawn[0])
        finally:
            game.close()

    play_chain(13, (36, 44, 64, 100), "chain")
    play_chain(64, (80, 84, 88, 92, 96, 100), "blend")
    # a wait at the start of an animation (enemy 34's 179, 19 frames: command 55 for 28 frames, then it hands over): the game's pose stands still through the wait and moves on after it
    play_chain(79, (8, 40, 60, 80, 100), "wait", enemy=34)
    # the rules of the start (vs_actors_playActorAnimation) the studio's game would not show by itself, each by the game's own pose across the handover:
    #   the stance's mapping: enemy 92 has the stance flag unkA_6, so its 164 hands over to 131 (animation 1 + 30 + 100), not 101 (which it lacks)
    play_chain(64, (52, 60, 64, 72, 100), "stance", enemy=92)
    #   the animation 0 fallback: with the flag cleared the number is 101, the tables lack it, and the model's own animation 0 plays
    play_chain(64, (52, 60, 64, 72, 100), "fallback", enemy=92, stores=(("vs_actors_actorRecords[SLOT]->instance.unkA_6", 0),))
    #   a large actor's blends take twice the frames: the collision radius 0x90 on enemy 4 makes the blend of 8 frames one of 16
    play_chain(64, (84, 92, 100, 108, 116, 124), "large", stores=(("vs_actors_actorRecords[SLOT]->collisionRadius", 0x90),))
    #   one animation handing over to another of the same table and record (enemy 167's 119 and 120): in the event phase the studio's game is in, the game starts it anyway;
    #   with the phase cleared it starts nothing (the frame counter goes back to 0 and the pose stays where the tracks are)
    play_chain(19, (108, 112, 160, 216, 264), "record_event", enemy=167)
    play_chain(19, (108, 112, 160, 216, 264), "record_same", enemy=167, stores=(("vs_event_playbackPhase", 0),))

    # Ashley (character 0) holding his weapon (16: weapon category 2), his animation sets as the game loads them with his shape (the common one and the category's), across handovers,
    # the weapon drawn (the animation numbers gain 100: the category's set) and sheathed (the common set)
    ashley = (("model.hold", 16), ("model.hold_material", 3))
    play_chain(13, (36, 44, 64, 100), "ashley_chain", enemy=0, kind="character", looks=ashley)
    play_chain(64, (60, 72, 80, 84, 88, 92, 96, 100, 120), "ashley_blend", enemy=0, kind="character", looks=ashley)
    sheathed = (*ashley, ("animation.weapon_drawn", False))
    play_chain(13, (36, 44, 64, 100), "ashley_sheathed_chain", enemy=0, kind="character", looks=sheathed)
    play_chain(36, (24, 32, 36, 40, 44, 48, 52, 56, 100), "ashley_sheathed_blend", enemy=0, kind="character", looks=sheathed)

    # ---- rood-studio against them ----
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists() or binary.is_symlink():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")

    studio = studio_runner(binary, env)

    for (kind, ident), (_, key, _) in refs.items():
        ref, animation = live_models[kind, ident]
        code, log = studio(f"--{kind}", str(ident), "--reference", ref, "--expect-key", key, "--animation", str(max(animation, 0)), "--exact-pose", *(["--sets"] if kind == "character" else []))
        check(code == 0, f"{kind} {ident}: decode equal to the game's (polygons, page, CLUT, key {key}, the skeleton's chain)\n{log}")

    for key_tuple, key in others.items():
        kind, ident, _, _ = key_tuple
        ref, animation = live_animations[key_tuple]
        code, log = studio(f"--{kind}", str(ident), "--reference", ref, "--expect-key", key, "--animation", str(animation), "--exact-pose")
        check(code == 0, f"{kind} {ident}: animation {animation} decoded to the game's bone matrices\n{log}")

    for gone, back in hold_changes:
        check(gone and back, f"the game's studio: clearing the hold takes the weapon out of his hand and setting it brings it back, with no new summon (gone {gone}, back {back})")

    for (ident, hold, material), (_, key, _) in held.items():
        ref, animation = live_equipment[ident, hold, material]
        code, log = studio("--character", str(ident), "--hold", str(hold), "--hold-material", str(material), "--reference", ref, "--expect-key", key,
                           "--animation", str(max(animation, 0)), "--exact-pose", "--sets")
        check(code == 0, f"character {ident} holding weapon {hold} (material {material}): the weapon's polygons, page and CLUT words and key, its pose exactly the game's "
                         f"(read from its record), its placement from the hand matrix within the fixed-point chain's tolerance\n{log}")

    for start, live in golems.items():
        for ok, message in golem_checks(studio, live):
            check(ok, f"from vsync {start}: {message}")

    def pose_states(path):
        data = pathlib.Path(f"{path}.pose").read_bytes()
        bones = struct.unpack_from("<ii", data, 0)[1]
        return [struct.unpack_from("<3h", data, 8 + 6 * i) for i in range(bones)]

    held_at = pose_states(chains[("wait", 8)][0])
    check(pose_states(chains[("wait", 40)][0]) == held_at, "the wait: the game's pose at its frame 40 is the one at frame 8 (the animation stands still while the command waits)")
    check(sum(a != b for a, b in zip(pose_states(chains[("wait", 60)][0]), held_at)) > 5, "the wait: and it moves on by frame 60 (the wait is over)")
    for (tag, target), (ref, animation, world, enemy, kind, holds, sheathed) in chains.items():
        # (the world as the game has it, read from the game: the update spacing (what a frame took, 2 or 4 vsyncs: an update plays one frame of the animation or two), the stance, the radius, the phase)
        code, log = studio(f"--{kind}", str(enemy), "--reference", ref, "--animation", str(animation), "--tolerance", "15", "--handover", *world, "--steps", str(target // 2),
                           "--steps-window", "1", "--exact-pose", "--no-equipment",
                           *(["--sets"] if kind == "character" else []), *(["--hold", str(holds[0])] if holds else []), *(["--sheathed"] if sheathed else []))
        what = {"chain": "113 into 114 and back (no blend)", "blend": "164 into the idle animation (a blend of 8 frames)", "wait": "a wait of 28 frames at the start of 179 (command 55), then on",
                "stance": "enemy 92's 164 into 131 (the stance flag unkA_6 maps animation 1 to 31)", "fallback": "enemy 92's 164 into the model's own animation 0 (101 is absent)",
                "large": "164 into the idle animation with a collision radius of 0x90 (a blend of 16 frames)", "record_event": "119 into 120, one record, in the event phase (it starts)",
                "record_same": "119 into 120, one record, outside the event phase (it starts nothing)",
                "ashley_chain": "Ashley's 113 into 114 and back (weapon drawn, category 2's set; no blend)", "ashley_blend": "Ashley's 164 into his idle animation 101 (weapon drawn, a blend)",
                "ashley_sheathed_chain": "Ashley's common 13 into 14 and back (weapon sheathed; no blend)", "ashley_sheathed_blend": "Ashley's common 36 into his idle animation 1 (weapon sheathed, a blend)"}[tag]
        check(code == 0, f"animations handed over, {what}, game frame {target}: exact turns and scale keys across the handover\n{log}")

    for target, ref in idle.items():
        code, log = studio("--enemy", "4", "--reference", ref, "--animation", "101", "--tolerance", "15", "--events", "--steps", str(target // 2 + 1), "--steps-window", "1", "--exact-pose")
        check(code == 0, f"an idle animation played on past its end (enemy 4, 101: 40 frames; game frame {target}): its command that starts it over run: exact turns and scale keys\n{log}")

    # the picture: the game's palette and camera, the flat look, both drawn by the same renderer
    for kind, ident in (("character", 3), ("character", 0), ("character", 58), ("weapon", 1), ("enemy", 14)):
        ref, key, animation = refs[(kind, ident)]
        mine = out / f"studio_{kind}_{ident}.ppm"
        mine.unlink(missing_ok=True)
        code, log = studio(f"--{kind}", str(ident), "--reference", ref, "--look", "flat", "--frames", "300", "--dump", str(mine), "--animation", str(max(animation, 0)), gi="1",
                           *(["--sets"] if kind == "character" else []))
        if not check(code == 0 and mine.exists(), f"{kind} {ident}: rood-studio draws the picture\n{log if code else ''}"):
            continue
        a, b = image(mine), image(out / f"game_{kind}_{ident}.png".replace(".png", ".ppm")) if False else np.array(Image.open(out / f"game_{kind}_{ident}.png").convert("RGB"))
        Image.fromarray(a).save(mine.with_suffix(".png"))
        mine.unlink()
        diff = np.abs(a.astype(int) - b.astype(int))
        strong = float((diff.max(axis=2) > 24).mean())
        print(f"      {kind} {ident}: mean difference {diff.mean():.2f}, {strong * 100:.3f}% of pixels differ by more than 24 levels")
        limit = PICTURE_DIFFERENT
        check(a.std() > 4 and strong <= limit, f"{kind} {ident}: the picture is the game's studio's ({strong * 100:.3f}% differ, limit {limit * 100}%)")


    # the picture of Ashley holding the weapon: the game's palettes and camera for both meshes, the same renderer
    for (ident, hold, material), (ref, key, animation) in held.items():
        tag = f"character_{ident}_holds_{hold}_{material}"
        mine = out / f"studio_{tag}.ppm"
        mine.unlink(missing_ok=True)
        code, log = studio("--character", str(ident), "--hold", str(hold), "--hold-material", str(material), "--reference", ref, "--look", "flat", "--frames", "300",
                           "--dump", str(mine), "--animation", str(max(animation, 0)), "--sets", gi="1")
        if not check(code == 0 and mine.exists(), f"{tag}: rood-studio draws the picture\n{log if code else ''}"):
            continue
        a, b = image(mine), np.array(Image.open(out / f"game_{tag}.png").convert("RGB"))
        Image.fromarray(a).save(mine.with_suffix(".png"))
        mine.unlink()
        diff = np.abs(a.astype(int) - b.astype(int))
        strong = float((diff.max(axis=2) > 24).mean())
        print(f"      {tag}: mean difference {diff.mean():.2f}, {strong * 100:.3f}% of pixels differ by more than 24 levels")
        limit = PICTURE_DIFFERENT
        check(a.std() > 4 and strong <= limit, f"{tag}: the picture is the game's studio's ({strong * 100:.3f}% differ, limit {limit * 100}%)")

    # ---- the app: the studio's own screen and its actions ----
    def settle(g, kind, ident, tries=80):
        for _ in range(tries):
            st = g.call("studio")
            if st.get("item") and st["item"]["kind"] == kind and st["item"]["id"] == ident and st["framed"]:
                break
            time.sleep(0.1)
        g.wait_presents(6)

    def shot(g, name):
        p = out / f"app_{name}.ppm"
        p.unlink(missing_ok=True)
        g.call("present_dump", path=str(p))
        rood_rpc.wait_for_file(p, 30)
        a = image(p)
        Image.fromarray(a).save(p.with_suffix(".png"))
        p.unlink()
        return a

    def centre(a):  # (between the panels)
        h, w = a.shape[:2]
        return a[:, int(w * 0.23):int(w * 0.64)].astype(int)  # (the side columns are data: 16 and 26 font units of a 960 wide window)

    def model_height(a, backdrop_value):
        d = np.abs(centre(a) - backdrop_value).max(axis=2) > 12
        ys = np.nonzero(d.any(axis=1))[0]
        return int(ys.max() - ys.min()) if len(ys) else 0

    app_env = {**env, "ROOD_GI": "1"}
    e = dict(app_env)
    old_binary = rood_rpc.BINARY
    rood_rpc.BINARY = binary
    g = Game.launch(fast=True, log=out / "app.log", extra_env=e)
    try:
        g.wait_presents(10)
        a = shot(g, "home")
        h, w = a.shape[:2]
        panel = a[:, : int(w * 0.18)].astype(int)
        check(panel.mean() < 70 and panel.std() > 20, f"the home screen: the models panel is drawn on the left (mean {panel.mean():.0f}, spread {panel.std():.0f})")
        right = a[:, int(w * 0.76):].astype(int)
        check(right.mean() < 70 and right.std() > 15, f"the home screen: the controls panel is drawn on the right (mean {right.mean():.0f}, spread {right.std():.0f})")
        g.call("studio", action="look", set="render.dither", value=0)  # (the pictures are compared to the level: no dither)
        g.call("studio", action="animation", play=False)  # (the characters now play their sequence sets: the pictures that are compared stand at the animation's first frame)
        g.call("studio", action="summon", kind="character", id=3)
        settle(g, "character", 3)
        a = shot(g, "summon")
        check(centre(a).std() > 12, f"summoning a character through the studio's RPC shows it ({centre(a).std():.1f})")
        # the model stands on the stage: its lowest point is on the floor (y 0, down is positive), as the game stands an actor at its floor (the root's offset is
        # scaled by the actor's scale, 1820 of 4096; unscaled it was 170 units up)
        box = g.call("studio").get("box")
        check(box is not None and -12 < box["hi"][1] < 6, f"a character's feet are on the stage ({box['hi'][1] if box else None:.1f} units from the floor)")

        # ---- live paint: the Aseprite bridge into the running studio (and a second target, as a game beside it) ----
        pkg = out / "paint_pkg"
        shutil.rmtree(pkg, ignore_errors=True)
        r = subprocess.run([sys.executable, str(ROOT / "pc/tools/paint_roundtrip.py"), "export", "model", "--model", "studio", "--game", str(g.path), "--out", str(pkg),
                            "--painter", "aseprite"], capture_output=True, text=True, env={**os.environ, "ROOD_ARCH": "64"})
        if not check(r.returncode == 0 and (pkg / "seed.json").exists(), f"a model's paint package is exported from rood-studio's socket ({r.stderr[-200:]})"):
            raise SystemExit(1)
        label = next(iter(json.loads((pkg / "seed.json").read_text())["labels"]))
        scratch = out / "paint_scratch"
        shutil.rmtree(scratch, ignore_errors=True)

        class Beside:
            """A second target (a game running beside the studio): records what it is sent."""
            def __init__(self):
                self.calls = []

            def call(self, method, **kw):
                self.calls.append((method, kw.get("action"), kw.get("channel")))
                return {}
        bridge = paint_live.Bridge(pkg, rpc=[g.path, "/nonexistent/beside.sock"], layer=str(scratch / "layer"), catalog=str(work / "material_catalog_user.json"))
        beside = Beside()
        bridge.conns[1] = beside
        bridge.connect()
        check(bridge.game is not None and [t["up"] for t in bridge.targets()] == [True, True], f"the bridge reaches the studio and the second target ({bridge.targets()})")

        def stroke(layer, value):
            cel = np.full((256, 256, 4), value, np.uint8)
            header = json.dumps({"material": label, "layer": layer, "x": 0, "y": 0, "w": 256, "h": 256, "canvas": [256, 256]}).encode()
            return bridge.message(None, miniws.BINARY, struct.pack(">I", len(header)) + header + cel.tobytes())
        before = shot(g, "paint_before")
        reply = stroke("Metal", 255)
        g.wait_presents(10)
        painted = shot(g, "paint_metal")
        check(reply["ok"] and reply["game"], f"a Metal stroke over the whole page is taken ({reply})")
        check(float(np.abs(centre(before) - centre(painted)).mean()) > 1.0, "...and the model in the studio shows it (the picture changed)")
        check(any(c[1] == "map_set" and c[2] == "metal" for c in beside.calls), f"...and the second target got the same map ({len(beside.calls)} calls)")
        empty = json.dumps({"material": label, "layer": "Metal", "x": 0, "y": 0, "w": 0, "h": 0, "canvas": [256, 256]}).encode()
        bridge.message(None, miniws.BINARY, struct.pack(">I", len(empty)) + empty)
        g.wait_presents(10)
        back = shot(g, "paint_back")
        check(float(np.abs(centre(before) - centre(back)).mean()) < 0.5, "an emptied layer puts the model's own look back")
        # the texel locator both ways
        columns = g.call("studio")["app"]  # (the model stands in the middle of the picture the side columns leave)
        pick = g.call("studio", action="pick", x=(columns["left"]["px"] + 960 - columns["right"]["px"]) / 2, y=300)["pick"]
        where = bridge.pixel_of(pick["key"], int(pick["lx"]), int(pick["ly"]), pick.get("model", ""))
        check(pick["hit"] and where is not None, f"the pointer on the model picks a texel the package has a pixel for ({pick.get('key')}, {where})")
        located = bridge.message(None, miniws.TEXT, json.dumps({"locate": {"material": where[0], "x": where[1], "y": where[2]}}).encode())
        check(located["ok"] and located.get("triangles", 0) >= 1, f"Aseprite's cursor on that pixel is found on the model ({located})")
        bridge.pick_serial = None
        bridge.picked()
        for x, y in ((425, 330), (405, 250), (435, 380), (400, 300)):  # (the model is in the middle of the picture between the columns)
            if g.call("studio", action="pick", x=x, y=y).get("pick", {}).get("hit"):
                break
        selected = bridge.picked()
        check(selected is not None and selected["select"]["material"] == label, f"a click on the model selects its texel in Aseprite ({selected})")
        g.call("studio", action="camera", yaw=100)
        g.wait_presents(8)
        b = shot(g, "orbit")
        check(float(np.abs(centre(a) - centre(b)).mean()) > 3, "orbiting changes the picture")
        # (the model's height is measured on a solid black backdrop: against the stage it depends on how the lit stage looks that frame)
        g.call("studio", action="backdrop", mode="solid", preset="black")
        heights = []
        for zoom in (1, 2):
            g.call("studio", action="camera", yaw=20, zoom=zoom)
            g.wait_presents(8)
            c = shot(g, "zoom")
            for _ in range(6):  # (taken once the model's height stops changing)
                g.wait_presents(8)
                again = shot(g, "zoom")
                settled = abs(model_height(again, 0) - model_height(c, 0)) <= 2
                c = again
                if settled:
                    break
            heights.append(model_height(c, 0))
        g.call("studio", action="backdrop", mode="stage")
        check(heights[1] < heights[0] * 0.9, f"zooming out shrinks the model ({heights[0]} -> {heights[1]} px)")
        g.call("studio", action="camera", frame=True, yaw=20, elevation=12, zoom=1)
        settle(g, "character", 3)
        for preset, value in (("black", 0), ("white", 255), ("grey", None)):
            g.call("studio", action="backdrop", mode="solid", preset=preset)
            g.wait_presents(8)
            d = shot(g, f"backdrop_{preset}")
            corner = d[8:40, int(w * 0.3):int(w * 0.55)].astype(int)
            expect = value if value is not None else float(g.call("studio", action="get", path="backdrop.presets.grey")["value"][0])
            check(abs(float(corner.mean()) - expect) < 3 and corner.std() < 2, f"solid {preset} backdrop: the colour {expect:.0f} to the level (mean {corner.mean():.1f}, spread {corner.std():.1f})")
        g.call("studio", action="backdrop", mode="stage")
        g.call("studio", action="turntable", model=True, model_speed=25, fixed_dt=0.25)  # (6.25 degrees a render: ten presents never come to a whole turn)
        g.wait_presents(10)
        t1 = shot(g, "turntable_1")
        g.wait_presents(10)
        t2 = shot(g, "turntable_2")
        g.call("studio", action="turntable", model=False, paused=True)
        turned = float(np.abs(centre(t1) - centre(t2)).mean())
        check(turned > 1.5, f"the turntable turns the model ({turned:.2f})")
        g.call("studio", action="turntable", model_angle=0, light_angle=0)
        g.call("studio", action="summon", kind="enemy", id=14)
        settle(g, "enemy", 14)
        enemy = shot(g, "enemy")
        wide = model_height(enemy, 95)
        cols = np.nonzero((np.abs(centre(enemy) - 95).max(axis=2) > 12).any(axis=0))[0]
        check(wide > 100 and len(cols) > 0, f"an enemy with its weapon on its hand ({wide} px high, {cols.max() - cols.min() if len(cols) else 0} px across)")
        g.call("studio", action="summon", kind="weapon", id=1)
        settle(g, "weapon", 1)
        weapon = shot(g, "weapon")
        bright = int((centre(weapon).max(axis=2) > 140).sum())
        check(bright > 200, f"a weapon alone: its blade is in the picture ({bright} bright pixels)")
        # smooth animation (data animation.smooth): at a whole frame the picture is the stepped one; between two frames it is not (a pose between them), and the stepped look is one switch away
        g.call("studio", action="look", name="flat")  # (the neutral look's sun is ray traced with a few random rays: two pictures of one pose differ by noise; flat has no sun; the checks after compare pictures too)
        g.call("studio", action="summon", kind="enemy", id=14)
        settle(g, "enemy", 14)
        g.call("studio", action="animation", id=101, time=10.0, play=False)
        g.wait_presents(8)
        g.call("studio", action="look", set="animation.smooth", value=True)
        g.wait_presents(4)
        whole_on = shot(g, "smooth_whole_on")
        g.call("studio", action="look", set="animation.smooth", value=False)
        g.wait_presents(4)
        whole_off = shot(g, "smooth_whole_off")
        check(float(np.abs(centre(whole_on) - centre(whole_off)).mean()) < 0.05, "smooth animation: at a whole frame the picture is the stepped one")
        g.call("studio", action="animation", time=10.5, play=False)
        g.wait_presents(8)
        half_off = shot(g, "smooth_half_off")
        g.call("studio", action="look", set="animation.smooth", value=True)
        g.wait_presents(8)
        half_on = shot(g, "smooth_half_on")
        check(int((np.abs(centre(half_on) - centre(half_off)).max(axis=2) > 6).sum()) > 200, "smooth animation: at half a frame the picture differs from the stepped one (a pose between two steps)")
        check(float(np.abs(centre(half_off) - centre(whole_off)).mean()) < 0.05, "and stepped (smooth off), half a frame is still the pose of frame 10")
        check(abs(g.call("studio")["sequence"]["time"] - 10.5) < 1e-3, "the sequence reports a fractional time")
        # Ashley's weapon chosen in the panel's data (model.hold, model.hold_material: what its pickers and the RPC set): it appears in his hand with no new summon
        g.call("studio", action="summon", kind="character", id=0)
        settle(g, "character", 0)
        bare = shot(g, "ashley_bare")
        g.call("studio", action="look", set="model.hold", value=16)
        g.call("studio", action="look", set="model.hold_material", value=3)
        g.wait_presents(10)
        settle(g, "character", 0)
        armed = shot(g, "ashley_armed")
        g.call("studio", action="look", set="model.hold", value=-1)
        g.wait_presents(10)
        settle(g, "character", 0)
        bare_again = shot(g, "ashley_bare_again")
        differ = float(np.abs(centre(bare) - centre(armed)).mean())
        check(differ > 0.3, f"a weapon chosen with no new summon is drawn in his hand ({differ:.2f} levels of difference)")
        back = float(np.abs(centre(bare) - centre(bare_again)).mean())
        check(back < differ * 0.2, f"and clearing it takes it out again ({back:.2f} levels from the bare picture)")
    finally:
        g.close()
        rood_rpc.BINARY = old_binary

    # where a model's texture goes: native_model's slots against the game's own slot records (its init builds them from native_model's slots)
    code, log = studio("--check-slots", slot_tables.hex())
    check(code == 0, f"the texture slots are the game's records\n{log}")

    # the smooth pose against the game's steps, in the player's own poses: whole steps are exactly the stepped pose, halfway each bone's turn is between its neighbours' and the bones keep
    # their lengths (an idle, a long idle, a wait that stands still and a bigger enemy's attack, with the loop's wrap)
    for enemy, animation in ((4, 101), (14, 101), (34, 179), (127, 164)):
        code, log = studio("--check-smooth", str(enemy), str(animation))
        check(code == 0, f"smooth animation: enemy {enemy} animation {animation}: whole steps exact, turns slerped between, bone lengths kept\n{log}")

    # every model the catalog names
    code, log = studio("--check-catalog")
    check(code == 0, f"the catalog's models all decode\n{log}")

    # a normal start: the rest pose from the model's own sequence block, path tracing on
    mine = out / "rest_pose_gi.ppm"
    mine.unlink(missing_ok=True)
    code, log = studio("--character", "3", "--frames", "40", "--dump", str(mine), gi="1")
    if check(code == 0 and mine.exists(), "rood-studio starts with no game: a character in the rest pose, path tracing on"):
        a = image(mine)
        Image.fromarray(a).save(mine.with_suffix(".png"))
        mine.unlink()
        centre = a[120:600, 300:660].astype(int)
        check(centre.std() > 12, f"the picture holds a model on the stage (spread {centre.std():.1f})")
    print("FAIL" if failures else "OK")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
