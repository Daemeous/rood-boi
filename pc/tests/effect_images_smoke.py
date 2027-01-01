#!/usr/bin/env python3
"""The effects' package textures are images the host places (T5 A7-4, game/battle/effect_images.zig).

    ROOD_ARCH=64 python3 pc/tests/effect_images_smoke.py

(No options: event_seam_smoke, which the cast harness imports, reads the command line. The binary is ROOD_BINARY's, the saves the default.)

In the casts lane's room (zone 9 room 18) Ashley casts spells through the menus (snapshot_cast_windows_smoke's way), and each
vsync of each cast is looked at. Every page the effects hold (vs_effects_loadedTextureSlots bits 24-31, but 24: the interface's
effect.system_sprites) has a live "effect.<effect>.<n>" image of a page's size (64 x 256) at the page's place, and every live
effect image's page is one the effects hold. Some cast must hold one. 30 vsyncs past a cast's end no effect image is left (given
up with its page, freed after the game's retirement frames).

Then the same pages asked for again before the last image there is freed (an effect's draws name the page by its word, so its image
must land exactly there: effect_images.zig checks it and faults otherwise). The menus' casts leave their state for the action driver,
which starts a spell on the battle's first free frame: Solid Shock again right after its end (reported: whether its old images were
still retiring then); Solid Shock with an image of each of its names placed at its pages and given up again every vsync until the load
(the same names retiring at the load: kept, there); Explosion with images of another name retiring at its pages the same way (written
over, gone after); each spell of the list in a chain, each started on the first free frame after the last one's end, skip charging on;
and a state marked between a release and the reload: rewound to (the same images retiring, freed after the retirement frames, the spell
placed again), and saved and resumed in a new process (the same). Each load: the spell's images by name at the pages its first cast
used, holding the texels they held then."""
import os
import pathlib
import re
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
import charge_skip_soak as soak  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402
from snapshot_cast_windows_smoke import cast, EXPLOSION, DARK_CHANT, RADIAL_SURGE, AVALANCHE, FLAME_SPHERE, LIGHTNING_BOLT  # noqa: E402

CASTS = (("warlock", smoke.SOLID_SHOCK), ("warlock", EXPLOSION), ("warlock", DARK_CHANT), ("warlock", RADIAL_SURGE),
         ("warlock", AVALANCHE), ("warlock", FLAME_SPHERE), ("warlock", LIGHTNING_BOLT))
NAME = re.compile(r"effect\.\d+\.\d+$")
# ROOD_EFFECT_IMAGES_PART (to keep a run short; all of them when unset): casts (the seven casts' checks), retiring (two casts, the reloads
# into a retirement), chain (two casts, the chain, the rewind and the resumed state)
PART = os.environ.get("ROOD_EFFECT_IMAGES_PART", "")
SYSTEM_PAGE = 24


def place(page):
    return (page & 15) * 64, (page >> 4) * 256


def words(g, page):
    x, y = place(page)
    reply = g.call("texmem", x=x, y=y, w=64, h=256)
    return reply.get("words") or reply.get("hex")


def bits(g):
    return g.value("vs_effects_loadedTextureSlots") & 0xFFFFFFFF


def held_pages(g):
    return [p for p in range(24, 32) if bits(g) >> p & 1 and p != SYSTEM_PAGE]


def drive(r, spell, decoys=(), at_release=False):
    """Spell `spell` started again by the action driver (the menus' state for its kind, captured), vsync by vsync to its end. decoys:
    (name, page) images placed at those pages by RPC and given up at once, every vsync until the effect holds the page, so that each is
    still retiring when the effect's load asks for the page (the window a reload can fall in: the last image there given up, its
    retirement frames not yet run). Returns the vsyncs at which each of the effect's images appeared ({name: (vsync, page, retiring
    images there then)}) and the vsync of its end."""
    g = r.g
    g.call("skip_charging", reset=True)
    started = g.call("action")["started"]
    assert g.call("action", id=spell)["accepted"], f"spell {spell}: the driver refused it"
    seen, end, taken = {}, None, set()
    for i in range(3000):
        taken |= set(held_pages(g))  # (a page the effect has held: no more decoys there)
        for name, page in decoys:
            if page in taken:
                continue
            x, y = place(page)
            try:
                g.call("images", place={"name": name, "w": 64, "h": 256, "kind": 1, "depth": 0, "x": x, "y": y})
            except Exception:
                pass  # (the effect's own image there, of that name: no decoy)
            g.call("images", release=name)
        before = [d for d in g.call("images", allocations=True)["live"] if d["retiring"]]  # (retiring as the vsync's load runs)
        g.run(1)
        everything = g.call("images", allocations=True)["live"]
        for e in everything:
            if e["name"].startswith("effect.") and not e["retiring"] and e["name"] not in seen and NAME.match(e["name"]):
                page = e["x"] // 64 + 16 * (e["y"] // 256)
                seen[e["name"]] = (i, page, [d for d in before if (d["x"], d["y"]) == (e["x"], e["y"])], words(g, page))
        if at_release and taken and not held_pages(g):  # (the vsync its pages were given up: its images retiring)
            end = i
            break
        if g.call("action")["started"] > started and i > 10 and r.mode_now()[0] == 1 and not held_pages(g):
            end = i
            break
    return seen, end


def again(r, held, texels, failures, work):
    """The same pages asked for again before the last image there is freed (see the module's notes)."""
    g = r.g

    def landed(what, spell, seen):
        want = {n: texels[n][0] for n in held[spell]}
        got = {n: page for n, (i, page, _, _) in seen.items()}
        if got != want:
            failures.append(f"{what}: spell {spell}'s images at {got}, the pages its draws name {want}")
        for n, (i, page, _, now) in seen.items():
            if n in texels and now != texels[n][1]:
                failures.append(f"{what}: {n} at page {page} does not hold its file's texels as it is placed")

    spells = [s for _, s in CASTS if s in held]
    first = spells[0]
    if PART not in ("", "retiring"):
        return chain(r, held, texels, failures, work, spells, first, landed)
    # 1. the same effect again on the first frame the driver can start it after its end (the battle free again)
    drive(r, first)
    seen, end = drive(r, first)
    print(f"again: spell {first} reloaded at once, its images at vsyncs { {n: i for n, (i, _, _, _) in seen.items()} } of the drive, retiring "
          f"there then: { {n: [d['name'] for d in rs] for n, (_, _, rs, _) in seen.items()} }", flush=True)
    landed("again", first, seen)
    # 2. the same effect while its own images are still retiring at its pages (each given up again every vsync until the load)
    seen, end = drive(r, first, decoys=[(n, texels[n][0]) for n in held[first]])
    caught = {n: [d["name"] for d in rs] for n, (_, _, rs, _) in seen.items()}
    print(f"same name retiring: {caught}", flush=True)
    if not any(caught.values()):
        failures.append(f"same name retiring: no load fell in a retirement ({caught})")
    landed("same name retiring", first, seen)
    # 3. another effect at the same pages while an image of another name retires there
    other = spells[1]
    seen, end = drive(r, other, decoys=[(f"effect.999.{texels[n][0]}", texels[n][0]) for n in held[other]])
    caught = {n: [d["name"] for d in rs] for n, (_, _, rs, _) in seen.items()}
    print(f"another name retiring: {caught}", flush=True)
    if not any(caught.values()):
        failures.append(f"another name retiring: no load fell in a retirement ({caught})")
    landed("another name retiring", other, seen)
    left = [e["name"] for e in g.call("images", allocations=True)["live"] if e["name"].startswith("effect.999.")]
    if left:
        failures.append(f"another name retiring: the retiring images written over are gone, not {left}")
    if PART == "retiring":
        return None
    return chain(r, held, texels, failures, work, spells, first, landed)


def chain(r, held, texels, failures, work, spells, first, landed):
    g = r.g
    # 4. the chain: each spell started on the first free frame after the last one's end, skip charging on
    for spell in spells:
        seen, end = drive(r, spell)
        landed("chain", spell, seen)
    # 5. a rewind and a resumed state between a release and the reload
    seen, end = drive(r, first, at_release=True)
    retiring = sorted(e["name"] for e in effect_images(g) if e["retiring"])
    if not retiring:
        failures.append(f"rewind: no image retiring on the vsync its pages were given up ({effect_images(g)})")
    g.mark()
    snap = work / "retiring.snap"
    g.call("snapshot", action="save", path=str(snap))
    states = work / "states.bin"
    g.call("action", save=str(states))
    g.run(5)
    g.rewind()
    back = sorted(e["name"] for e in effect_images(g) if e["retiring"])
    if back != retiring:
        failures.append(f"rewind: the images retiring at the mark ({retiring}) are not those after the rewind ({back})")
    if not freed(g):
        failures.append(f"rewind: after the retirement frames, effect images left: {effect_images(g)}")
    seen, end = drive(r, first)
    landed("after a rewind", first, seen)
    print(f"rewind: retiring at the mark {retiring}, reloaded {sorted(seen)}", flush=True)
    return snap, states, retiring


def freed(g):
    """The retiring effect images freed within the game's two retirement frames (battle frames: at an action's tick speed, a frame
    is more than one vsync): True when none is left by 30 vsyncs."""
    for _ in range(30):
        if not effect_images(g):
            return True
        g.run(1)
    return False


def effect_images(g):
    return [e for e in g.call("images", allocations=True)["live"] if e["name"].startswith("effect.")]


def main():
    binary = pathlib.Path(rood_rpc.BINARY)
    os.environ.update(ROOD_BINARY=str(binary), ROOD_SYMBOLS=str(binary), ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    rood_rpc.BINARY = binary
    failures, held, texels = [], {}, {}
    with tempfile.TemporaryDirectory(prefix="effect-images-", dir=ROOT / "pc/build") as directory:
        work = pathlib.Path(directory)
        card = rood_rpc.save_copy(str(default_save()), work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\nqol_skip_charging 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}
        room = work / "room.snap"
        g = launch_at("save_room", card=str(card), fast=True, log=work / "boot.log", extra_env=env)
        try:
            g.call("room_goto", hold=True, zone=smoke.ROOM[0], room=smoke.ROOM[1], enemies=True, scripts=False)
            for _ in range(80):
                g.run(20)
                if g.call("room_goto", action="status")["phase"] in (0, 4):
                    break
            g.run(smoke.APPROACH)
            g.call("snapshot", action="save", path=str(room))
        finally:
            g.close()

        r = soak.Soak("effects", room, card, env, work, f"/tmp/rood-effect-images-{os.getpid()}.sock", fast=True)
        g = r.g
        try:
            g.call("ui_menu", modern=True)
            g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)
            for name, size in soak.SCHOOLS:
                for spell in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{spell}].unlocked", 1)
            g.call("action", capture=True)  # (the menus' casts leave their state for the driver: the reloads below)
            for school, spell in (CASTS if PART in ("", "casts") else CASTS[:2]):
                cast(r, school, spell)
                end = None
                for i in range(2500):
                    bits = g.value("vs_effects_loadedTextureSlots") & 0xFFFFFFFF
                    pages = [p for p in range(24, 32) if bits >> p & 1 and p != SYSTEM_PAGE]
                    live = [e for e in effect_images(g) if not e["retiring"]]
                    for p in pages:
                        x, y = place(p)
                        mine = [e for e in live if (e["x"], e["y"]) == (x, y)]
                        if len(mine) != 1 or (mine[0]["w"], mine[0]["h"]) != (64, 256) or not NAME.match(mine[0]["name"]):
                            failures.append(f"spell {spell} vsync {i}: page {p} held, its image {mine}")
                        else:
                            held.setdefault(spell, set()).add(mine[0]["name"])
                            if mine[0]["name"] not in texels:
                                texels[mine[0]["name"]] = (p, words(g, p))
                    for e in live:
                        page = e["x"] // 64 + 16 * (e["y"] // 256)
                        if page not in pages:
                            failures.append(f"spell {spell} vsync {i}: {e['name']} at page {page}, which the effects do not hold")
                    if end is None and i > 10 and r.mode_now()[0] == 1:
                        end = i
                    if end is not None and i >= end + 30:
                        break
                    g.run(1)
                left = effect_images(g)
                if left and not g.value("vs_effects_loadedTextureSlots") & 0xFE000000:
                    failures.append(f"spell {spell}: 30 vsyncs past its end, effect images left: {left}")
                print(f"spell {spell}: images {sorted(held.get(spell, ()))}", flush=True)
                if len(failures) > 20:
                    break
            resume = again(r, held, texels, failures, work) if not failures and PART != "casts" else None
        finally:
            r.close()
        if resume:
            # the state saved between a release and the reload, resumed in a new process: its retiring images freed after the game's
            # retirement frames, then the same spell placed at its pages again
            snap, states, retiring = resume
            r = soak.Soak("resumed", snap, card, env, work, f"/tmp/rood-effect-images-resumed-{os.getpid()}.sock", fast=True)
            g = r.g
            try:
                now = sorted(e["name"] for e in effect_images(g) if e["retiring"])
                if now != retiring:
                    failures.append(f"resumed: the images retiring when the state was saved ({retiring}) are not those resumed ({now})")
                if not freed(g):
                    failures.append(f"resumed: after the retirement frames, effect images left: {effect_images(g)}")
                g.call("action", load=str(states))
                first = next(s for _, s in CASTS if s in held)
                seen, end = drive(r, first)
                got = {n: page for n, (_, page, _, _) in seen.items()}
                want = {n: texels[n][0] for n in held[first]}
                if got != want:
                    failures.append(f"resumed: spell {first}'s images at {got}, the pages its draws name {want}")
                print(f"resumed: retiring {now}, reloaded {got}", flush=True)
            finally:
                r.close()
    for f in failures[:20]:
        print("FAIL:", f)
    assert not failures, f"{len(failures)} failures"
    assert held, "no cast held an effect page: the casts no longer load package textures?"
    print("effect_images_smoke: all ok")


if __name__ == "__main__":
    main()
