#!/usr/bin/env python3
"""A save state taken in a cast's early windows resumes with the heap elsewhere and plays on as the uninterrupted game.

    ROOD_ARCH=64 python3 pc/tests/snapshot_cast_windows_smoke.py [--binary rood_battle_probe] [--card card.mcd]

In the casts lane's room (zone 9 room 18) Ashley casts Solid Shock through the menus. Each vsync of the cast is looked at,
and a state is saved at the first vsync of each window (found by its condition, no renderer attached in any):
- no-attachments: the particle pool taken, an effect instance, no particle in use;
- pool-no-instance: the pool taken, no instance (between the plug-in's read and its first instance);
- stream: a sound stream playing (its chunk and loop pointers are named places, sound_stream.c);
- texture-load: the effect's textures being read and uploaded (vs_effects_textureLoadBuffer, a heap block, held): four
  states, each LOAD_STEP vsyncs after the last (a state saved there once resumed with the block's address raw, and the
  next upload read it in the moved heap and crashed). The charging skip loads the files back to back in the hold it
  hides, where no state can be taken, so these come from a Solid Shock cast first with the skip off (the default, as
  a player reaches them), and resume with it off; the block must be held at the save and after the resume.
Each state's kind (the file's header and RPC snapshot kind) must be "effects". The game then plays on to 30 vsyncs past
the cast's end, saving a state every SAMPLE vsyncs, and is rewound. Each window's state is resumed in a new process, whose
heap must be elsewhere, and played the same vsyncs: every sample must equal the first run's (the saved regions and the SPU,
the host's own statics event_seam_smoke leaves out aside) and its sound stream position too.

Then more spells are cast (CASTS), and a state is saved the first vsync the renderers attached are a window's set: one per
payload shape with a layout (EFFECT/payloadLayout.h) and sets that mix them. Each must be an effects state that resumes
elsewhere as above. (Every renderer has a payload shape: build_boot.py fails a build where one has none.)"""
import argparse
import bisect
import contextlib
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
import snapshot_diff  # noqa: E402
from test_saves import default_save  # noqa: E402
from checkpoints import launch_at  # noqa: E402
from event_seam_smoke import HOST_MACHINE_STATICS  # noqa: E402
import charge_skip_soak as soak  # noqa: E402
import skip_charging_smoke as smoke  # noqa: E402

SAMPLE = 16
LIGHTNING_BOLT, DARK_CHANT, EXPLOSION, FLAME_SPHERE, GAEA_STRIKE, AVALANCHE, RADIAL_SURGE = 98, 103, 106, 114, 118, 122, 126
# (warlock spells: vs_main_actions ids)
LOAD_STEP = 4
TEXTURE_LOADS = tuple(f"texture-load-{n}" for n in range(4))
WINDOWS = ("no-attachments", "pool-no-instance", "stream") + TEXTURE_LOADS
# The spells cast, in order: (school, spell id, whether its early windows are looked for, {window: the renderers attached
# then, by their own names (their payloads' shapes)}).
CASTS = (
    ("warlock", smoke.SOLID_SHOCK, True, {"tiled ring": {"vs_effect_solidShock_0"}}),
    ("warlock", EXPLOSION, False, {"grid": {"vs_effect_explosionLv1_0"}, "closed ring": {"vs_effect_explosionLv1_1"}}),
    ("warlock", DARK_CHANT, False, {"trail": {"vs_effect_darkChant_1"},
                                    "ring and trail": {"vs_effect_darkChant_0", "vs_effect_darkChant_1"}}),
    ("warlock", RADIAL_SURGE, False, {"ring, grid and trails": {"vs_effect_radialSurgeLv1_0", "vs_effects_plg073UpdateAnalyzeGrid",
                                                               "vs_effects_plg073UpdateTrailEmitter"}}),
    ("warlock", AVALANCHE, False, {"ten-point mesh": {"vs_effect_avalancheLv1_0"}}),
    ("warlock", FLAME_SPHERE, False, {"surface": {"vs_effect_flameSphereLv1_0"}}),
    ("warlock", LIGHTNING_BOLT, False, {"textured particles": {"vs_effect_lightningBolt_0"}}),
    ("warlock", GAEA_STRIKE, False, {"line particles": {"vs_effects_plg065UpdateLineParticles"}}),
)


def sound(g):
    s = g.call("spu")
    return s["stream"]["bytes_left"], s["stream"]["next_block"], s["keyed"]


def effects(g):
    """(pool, instances, instances with a renderer, particles in use)."""
    count = renderers = 0
    for path in ("vs_effects_primaryInstances", "vs_effects_secondaryInstances"):
        for _ in range(32):
            if not g.value(path):
                break
            count += 1
            renderers += bool(g.value(path + "->context.renderer"))
            path += "->next"
    return g.value("vs_effects_particlePool"), count, renderers, g.value("vs_effects_usedParticleCount")


def window(g):
    pool, count, renderers, used = effects(g)
    if renderers:
        return None
    if sound(g)[0]:
        return "stream"
    if pool and not count:
        return "pool-no-instance"
    if pool and count and not used:
        return "no-attachments"
    return None


def own_name(symbol):
    """A plug-in renderer's own name: plgNNN_ prefix off."""
    return symbol.split("_", 1)[1] if symbol.startswith("plg") and symbol[3:6].isdigit() else symbol


def symbol_table(binary):
    """address -> its function's own name (plug-in renderers by their own names)."""
    rows = sorted((int(p[0], 16), own_name(p[2])) for p in (line.split() for line in subprocess.run(
        ["nm", "--defined-only", str(binary)], capture_output=True, text=True, check=True).stdout.splitlines())
        if len(p) == 3 and p[1] in "Tt")
    addresses = [a for a, _ in rows]
    return lambda a: rows[bisect.bisect_right(addresses, a) - 1][1] if a else None


def renderers(g, name):
    """The renderers attached to the effect instances, by name."""
    out = set()
    for path in ("vs_effects_primaryInstances", "vs_effects_secondaryInstances"):
        for _ in range(32):
            if not g.value(path):
                break
            node = path + "->context.renderer"
            for _ in range(16):
                if not g.value(node):
                    break
                out.add(name(g.value(node + "->renderer")))
                node += "->next"
            path += "->next"
    return out


def cast(r, school, spell):
    """Ashley casts `spell` of `school` through the menus, on a target (the casts lane's way)."""
    g = r.g
    r.refill()
    r.shell("magick")
    for _ in range(8):
        if r.ui()["magick"].get("sub") == school:
            break
        g.press("r2", vsyncs=3, settle=4)
    spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == school)
    row = next(i for i, x in enumerate(spells) if x["id"] == spell)
    for _ in range(24):
        c = r.ui()["magick"]["cursor"]
        if c == row:
            break
        g.press("down" if c < row else "up", vsyncs=3, settle=4)
    g.call("skip_charging", reset=True)
    g.press("circle", vsyncs=3, settle=1)
    r.wait(lambda: r.mode_now() == (2, smoke.CLOSED), 120, "the target")
    g.run(10)
    for _ in range(6):
        g.call("input", buttons=["circle"], vsyncs=3)
        g.run(4)
        if r.camera_mode() not in (1, 2, 3):
            break
        g.run(30)
    assert r.camera_mode() not in (1, 2, 3), f"spell {spell} took no target"


def heap_address(game):
    """Where the game's heap is in its process (RPC snapshot ranges: a file holds no address)."""
    return next(r["start"] for r in game.call("snapshot", action="ranges")["ranges"] if r["name"] == "heap")


def keep_log(g, name):
    """A failed game's log, kept past the test's folder, and its end printed (a refused save's reason is there)."""
    kept = ROOT / f"pc/build/cast-windows-failed/{name}.log"
    kept.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(g.log, kept)
    print(f"{name}: its log is kept as {kept.relative_to(ROOT)}; its end:\n"
          + "\n".join(kept.read_text(errors="replace").splitlines()[-25:]), flush=True)


def differences(a, b, symbols):
    """The differing bytes of two states by symbol, but for the host's machine statics; the SPU's count too."""
    out = {}
    for key in set(a["regions"]) | set(b["regions"]):
        x, y = a["regions"].get(key), b["regions"].get(key)
        if x is None or y is None:
            out[f"region {key:#x}"] = "in one state only"
            continue
        n = max(len(x), len(y))
        x, y = x.ljust(n, b"\0"), y.ljust(n, b"\0")
        if x == y:
            continue
        for i in range(n):
            if x[i] == y[i]:
                continue
            name = symbols.place(key, i).split("+")[0].split("[")[0]
            if name not in HOST_MACHINE_STATICS:
                out[name] = out.get(name, 0) + 1
    if a["spu"] != b["spu"]:
        out["SPU"] = sum(p != q for p, q in zip(a["spu"], b["spu"]))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--binary", default=str(rood_rpc.BINARY))
    parser.add_argument("--card", default=str(default_save()))
    args = parser.parse_args()
    binary = pathlib.Path(args.binary)
    os.environ.update(ROOD_BINARY=str(binary), ROOD_SYMBOLS=str(binary), ROOD_ARCH="64", ROOD_TEST_SNAPSHOTS="0")
    rood_rpc.BINARY = binary
    symbols = snapshot_diff.Symbols(binary)
    symbols_of = symbol_table(binary)
    keep = os.environ.get("CAST_WINDOWS_KEEP")  # a folder to keep the states and logs in
    with (contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="cast-windows-", dir=ROOT / "pc/build")) as directory:
        work = pathlib.Path(directory)
        work.mkdir(parents=True, exist_ok=True)
        card = rood_rpc.save_copy(args.card, work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\nqol_skip_charging 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_TEST_INTERPOLATE": "0", "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}

        charge = ["skip"]  # the charging skip of the cast being looked at (a host setting: the resume sets it again)

        def host(g, mode="skip"):  # (host settings: not in a save state)
            g.call("ui_menu", modern=True)
            g.call("skip_charging", mode=mode, who="all", name=smoke.NAME_SECONDS)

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

        r = soak.Soak("cast", room, card, env, work, f"/tmp/rood-cast-windows-{os.getpid()}.sock", fast=True)
        g = r.g
        found, wrong = {}, {}
        try:
            host(g)
            for name, size in soak.SCHOOLS:
                for spell in g.data(f"vs_battle_{name}SpellIds", size):
                    g.store(f"vs_main_actions[{spell}].unlocked", 1)

            def leg(tag):
                """A state every SAMPLE vsyncs until 30 vsyncs past the cast's end: [(vsync, path, sound)]."""
                rows, free = [], None
                for i in range(4000):
                    if i % SAMPLE == 0:
                        path = work / f"{tag}-{i:04d}.snap"
                        g.call("snapshot", action="save", path=str(path))
                        rows.append((i, path, sound(g)))
                        if free is not None and i >= free + 30:
                            return rows
                    if free is None and i > 8 and r.mode_now()[0] == 1:
                        free = i
                    g.run(1)
                raise AssertionError(f"{tag}: the cast did not end")

            def take(w, i, what):
                """A window's state: an effects state, played on to the cast's end (then rewound)."""
                snap = work / f"{w}.snap"
                g.call("snapshot", action="save", path=str(snap))
                kind = snapshot_diff.resume_kind(snap)
                told = g.call("snapshot", action="kind")
                print(f"{w}: cast vsync {i}, {what}, kind {kind}", flush=True)
                if kind != "effects" or told["kind"] != "effects":
                    wrong[w] = f"{w}: the state resumes by {kind} (RPC snapshot kind: {told}), not with the effects relocated"
                    return
                g.mark()
                found[w] = (snap, leg(w), charge[0], heap_address(g))
                g.rewind()

            # The texture loads: Solid Shock with the charging skip off.
            charge[0] = "off"
            host(g, "off")
            cast(r, "warlock", smoke.SOLID_SHOCK)
            load_start = None
            for i in range(2500):
                if g.value("vs_effects_textureLoadBuffer"):
                    load_start = i if load_start is None else load_start
                    n, step = divmod(i - load_start, LOAD_STEP)
                    if not step and n < len(TEXTURE_LOADS) and TEXTURE_LOADS[n] not in found.keys() | wrong.keys():
                        take(TEXTURE_LOADS[n], i, f"texture load {g.value('vs_effects_textureLoadIndex')} of "
                             f"{g.value('vs_effects_textureLoads.assetCount')}, buffer held")
                if i > 10 and r.mode_now()[0] == 1:
                    break
                g.run(1)
            g.run(30)
            charge[0] = "skip"
            host(g)

            for school, spell, early, shapes in CASTS:
                cast(r, school, spell)
                for i in range(2500):
                    w = window(g) if early else None
                    if w and w not in found and w not in wrong:
                        take(w, i, f"effects {effects(g)}, stream {sound(g)}")
                    bias = snapshot_diff.load_bias(g, symbols)  # (the image is where this process loaded it)
                    attached = renderers(g, lambda at: symbols_of(at - bias) if at else None)
                    for w, wanted in shapes.items():
                        if w not in found and w not in wrong and attached == wanted:
                            take(w, i, f"renderers {sorted(attached)}")
                    if i > 10 and r.mode_now()[0] == 1:
                        break
                    g.run(1)
                g.run(30)
        except (AssertionError, rood_rpc.RpcError):
            keep_log(g, "cast")
            raise
        finally:
            g.close()
        assert not wrong, "; ".join(wrong.values())
        wanted = list(WINDOWS) + [w for c in CASTS for w in c[3]]
        missing = [w for w in wanted if w not in found]
        assert not missing, f"no {', '.join(missing)} window (a spell's renderers changed? the CASTS table says what is looked for)"

        failed = []
        for w, (snap, rows, mode, saved_heap) in found.items():
            second = rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"resume-{w}.log", extra_env=env, snapshot=snap)
            try:
                host(second, mode)
                if w in TEXTURE_LOADS:
                    assert second.value("vs_effects_textureLoadBuffer"), f"{w}: the resumed game holds no texture load buffer"
                at = 0
                for i, path, heard in rows:
                    if i > at:
                        try:
                            second.run(i - at)
                        except rood_rpc.RpcError as e:
                            raise AssertionError(f"{w}: the resumed game, {i} vsyncs after the save: {e}") from e
                    at = i
                    mine = work / f"{w}-resumed-{i:04d}.snap"
                    second.call("snapshot", action="save", path=str(mine))
                    if i == 0:
                        moved = saved_heap, heap_address(second)
                        assert moved[0] != moved[1], f"{w}: resumed with the heap at its saved address {moved[0]:#x}"
                    d = differences(snapshot_diff.read(path), snapshot_diff.read(mine), symbols)
                    assert not d, f"{w}: vsync {i} after the save differs from the uninterrupted game: {d}"
                    assert sound(second) == heard, f"{w}: vsync {i}: the sound stream at {sound(second)}, not {heard}"
                    path.unlink()
                    mine.unlink()
            except (AssertionError, rood_rpc.RpcError) as e:
                print(f"FAIL {w}: {e}", flush=True)
                keep_log(second, f"resume-{w}")
                failed.append(str(e) if str(e).startswith(w) else f"{w}: {e}")
                continue
            finally:
                second.close()
            print(f"{w}: resumed with the heap at {moved[1]:#x} (saved at {moved[0]:#x}); equal to the uninterrupted game "
                  f"at {len(rows)} samples through {rows[-1][0]} vsyncs, the sound stream too", flush=True)
        assert not failed, f"{len(failed)} of {len(found)} windows: " + "; ".join(failed)
    print(f"PASS: {len(found)} windows resume with the effects relocated")
    return 0


if __name__ == "__main__":
    sys.exit(main())
