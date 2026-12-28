#!/usr/bin/env python3
"""A save state taken in a cast's early windows resumes with the heap elsewhere and plays on as the uninterrupted game.

    ROOD_ARCH=64 python3 pc/tests/snapshot_cast_windows_smoke.py [--binary rood_battle_probe] [--card card.mcd]

In the casts lane's room (zone 9 room 18) Ashley casts Solid Shock through the menus. Each vsync of the cast is looked at,
and a state is saved at the first vsync of each window (found by its condition, no renderer attached in any):
- no-attachments: the particle pool taken, an effect instance, no particle in use;
- pool-no-instance: the pool taken, no instance (between the plug-in's read and its first instance);
- stream: a sound stream playing (its chunk and loop pointers are named places, sound_stream.c).
Each state's kind (the file's header and RPC snapshot kind) must be "effects". The game then plays on to 30 vsyncs past
the cast's end, saving a state every SAMPLE vsyncs, and is rewound. Each window's state is resumed in a new process, whose
heap must be elsewhere, and played the same vsyncs: every sample must equal the first run's (the saved regions and the SPU,
raw pointers into a moved arena aside; the host's own statics event_seam_smoke leaves out aside) and its sound stream
position too. Later in the cast, Solid Shock's renderer (a payload with no layout) must still pin: kind "stack", the
renderer named."""
import argparse
import contextlib
import os
import pathlib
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
WINDOWS = ("no-attachments", "pool-no-instance", "stream")
PINNING = "renderer payload without a layout"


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


def heap_address(path):
    return snapshot_diff.read(path)["regions"][snapshot_diff.region_id("heap")][0]


def differences(a, b, symbols):
    """The differing bytes of two states by symbol, but for raw pointers into an arena that moved (the same offset in each
    state's arena) and the host's machine statics; the SPU's count too."""
    xm, ym = snapshot_diff.moved_ranges(a), snapshot_diff.moved_ranges(b)
    out = {}
    for key in set(a["regions"]) | set(b["regions"]):
        if key == snapshot_diff.STACK_REGION:
            continue
        address, x = a["regions"].get(key, (None, None))
        _, y = b["regions"].get(key, (None, None))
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
            if any(base + 8 <= n and snapshot_diff.raw_pointer(int.from_bytes(x[base:base + 8], "little"),
                                                              int.from_bytes(y[base:base + 8], "little"), xm, ym)
                   for base in (i - i % 8, i - i % 4)):
                continue
            name = symbols.name(address + i).split("+")[0].split("[")[0]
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
    keep = os.environ.get("CAST_WINDOWS_KEEP")  # a folder to keep the states and logs in
    with (contextlib.nullcontext(keep) if keep else tempfile.TemporaryDirectory(prefix="cast-windows-", dir=ROOT / "pc/build")) as directory:
        work = pathlib.Path(directory)
        work.mkdir(parents=True, exist_ok=True)
        card = rood_rpc.save_copy(args.card, work / "saves")
        settings = work / "settings.txt"
        settings.write_text("ui_menus 0\nwidescreen 0\ninterpolate 0\nqol_skip_charging 0\ncamera_stick 0\n")
        env = {"ROOD_SETTINGS": str(settings), "ROOD_GI": "0", "ROOD_AUDIO": "none", "ROOD_OUT": str(work),
               "ROOD_LIGHTS": str(work / "lights"), "ROOD_PREFABS": str(work / "prefabs"), "ROOD_WINDOW": "960x720"}

        def host(g):  # (host settings: not in a save state)
            g.call("ui_menu", modern=True)
            g.call("skip_charging", mode="skip", who="all", name=smoke.NAME_SECONDS)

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
        found, pinned = {}, None
        try:
            host(g)
            g.store(f"vs_main_actions[{smoke.SOLID_SHOCK}].unlocked", 1)
            r.refill()
            r.shell("magick")
            for _ in range(8):
                if r.ui()["magick"].get("sub") == "warlock":
                    break
                g.press("r2", vsyncs=3, settle=4)
            spells = next(s["spells"] for s in r.ui()["magick"]["schools"] if s.get("id") == "warlock")
            row = next(i for i, x in enumerate(spells) if x["id"] == smoke.SOLID_SHOCK)
            for _ in range(24):
                if r.ui()["magick"]["cursor"] == row:
                    break
                g.press("down", vsyncs=3, settle=4)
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
            assert r.camera_mode() not in (1, 2, 3), "Solid Shock took no target"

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

            for i in range(2500):
                w = window(g)
                if w and w not in found:
                    snap = work / f"{w}.snap"
                    g.call("snapshot", action="save", path=str(snap))
                    kind = snapshot_diff.resume_kind(snap)
                    print(f"{w}: cast vsync {i}, effects {effects(g)}, stream {sound(g)}, kind {kind}", flush=True)
                    assert kind == "effects", f"{w}: the state resumes by {kind}, not with the effects relocated"
                    told = g.call("snapshot", action="kind")
                    assert told["kind"] == "effects", f"{w}: RPC snapshot kind says {told}"
                    g.mark()
                    found[w] = (snap, leg(w))
                    g.rewind()
                if pinned is None and len(found) == len(WINDOWS):
                    told = g.call("snapshot", action="kind")
                    if told["why"] == PINNING:
                        pinned = (i, told)
                        break
                if i > 10 and r.mode_now()[0] == 1:
                    break
                g.run(1)
        finally:
            g.close()
        missing = [w for w in WINDOWS if w not in found]
        assert not missing, f"Solid Shock's cast showed no {', '.join(missing)} window"
        assert pinned, "Solid Shock's renderer never pinned the state (its payload has a layout now? then pick another)"
        i, told = pinned
        assert told["kind"] == "stack" and told["renderer"] not in ("(nil)", "0x0", "0000000000000000"), f"a renderer with no layout: {told}"
        print(f"pinned: cast vsync {i}, {told}")

        for w, (snap, rows) in found.items():
            second = rood_rpc.Game.launch(card=str(card), fast=True, log=work / f"resume-{w}.log", extra_env=env, snapshot=snap)
            try:
                host(second)
                at = 0
                for i, path, heard in rows:
                    if i > at:
                        second.run(i - at)
                    at = i
                    mine = work / f"{w}-resumed-{i:04d}.snap"
                    second.call("snapshot", action="save", path=str(mine))
                    if i == 0:
                        moved = heap_address(path), heap_address(mine)
                        assert moved[0] != moved[1], f"{w}: resumed with the heap at its saved address {moved[0]:#x}"
                    d = differences(snapshot_diff.read(path), snapshot_diff.read(mine), symbols)
                    assert not d, f"{w}: vsync {i} after the save differs from the uninterrupted game: {d}"
                    assert sound(second) == heard, f"{w}: vsync {i}: the sound stream at {sound(second)}, not {heard}"
                    path.unlink()
                    mine.unlink()
            finally:
                second.close()
            print(f"{w}: resumed with the heap at {moved[1]:#x} (saved at {moved[0]:#x}); equal to the uninterrupted game "
                  f"at {len(rows)} samples through {rows[-1][0]} vsyncs, the sound stream too")
    print(f"PASS: {len(found)} windows of the cast resume with the effects relocated; a renderer with no layout still pins")
    return 0


if __name__ == "__main__":
    sys.exit(main())
