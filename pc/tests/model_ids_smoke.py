#!/usr/bin/env python3
"""The texture and palettes the native decoders upload for a model are the ones the game's own loader uploads (native renderer plan K3).

    python3 pc/tests/model_ids_smoke.py [--out DIR]

For each model (characters, enemies, a weapon: ITEMS) the game's studio shows the model through the game's loaders (ROOD_STUDIO_BOOT) and rood-studio
loads it from the disc with the decoders of pc/src/native_model, each run writing its VRAM stream log (ROOD_VRAM_STREAM_LOG: every write with the
FNV-1a id of its payload). Every upload of rood-studio's run (the texture and the palettes) has to be among the uploads the game made while that model
was summoned: the same size and the same id (the slot it lands in is the loader's choice). The decoders are the converter of the model's textures: when this holds, a texture and palettes
baked from them are what the loader would have put into VRAM. (rood_studio_smoke.py compares the polygons, pages and CLUTs; this compares the
texels and the colours.) No pictures: GI off, no stage render waited for. Skips without the disc image.

Since the studio draws its retained native scene (2026-12-08), the game's studio loads a summoned model with the same decoders (rood_studio.c, held
over the paused game, named and logged by pc_vram_upload_held), not with the game's loader: the two sides agree by construction until the game side
is again a model the game's own loader brought in (a room's enemies, Ashley)."""
import argparse
import glob
import os
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
sys.path.insert(0, str(ROOT / "pc/tests"))
import rood_rpc  # noqa: E402
from rood_rpc import OUT, Game  # noqa: E402

ITEMS = (("character", 3), ("character", 0), ("character", 16), ("character", 179), ("character", 58), ("enemy", 14), ("enemy", 4), ("enemy", 26),
         ("enemy", 40), ("enemy", 70), ("enemy", 95), ("weapon", 1))
MIN_BYTES = 32  # (a palette of 16 colours: the smallest upload that is part of a model)


def disc_present():
    if os.environ.get("ROOD_DISC") and pathlib.Path(os.environ["ROOD_DISC"]).exists():
        return True
    return (ROOT / "disks/SLUS-01040.bin").exists()


def events(path):
    """The uploads (kind 1) of a stream log: (x, y, w, h, bytes, id). (A line's first nine fields; the callers' addresses follow where the build has them.)"""
    out = []
    for line in pathlib.Path(path).read_text().splitlines():
        f = line.split()
        if len(f) >= 9 and f[1] == "1":
            out.append((int(f[2]), int(f[3]), int(f[4]), int(f[5]), int(f[7]), f[8]))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out")
    args = parser.parse_args()
    if not disc_present():
        print("SKIP: no disc image")
        return 77
    out = pathlib.Path(args.out) if args.out else OUT / "model_ids"
    out.mkdir(parents=True, exist_ok=True)
    work = out / "work"
    work.mkdir(exist_ok=True)
    (work / "lights").mkdir(exist_ok=True)
    (work / "settings.cfg").write_text("aspect 4:3\nui_menus 0\nlight_animation 0\ndust 0\naa off\nskip_intro 1\n")
    env = {"ROOD_WINDOW": "640x480", "ROOD_SETTINGS": str(work / "settings.cfg"), "ROOD_GI": "0", "ROOD_LIGHTS": str(work / "lights"),
           "ROOD_STUDIO": str(work / "studio.json"), "ROOD_CARD1": str(work / "no-card.mcd"), "ROOD_PAUSED_REDRAW_HZ": "60",
           "ROOD_MATERIAL_CATALOG_USER": str(work / "material_catalog_user.json")}
    failures = []
    decoded = {}

    def check(ok, message):
        print(("ok:   " if ok else "FAIL: ") + message, flush=True)
        if not ok:
            failures.append(message)

    # the game's loaders: the uploads between a summon and the studio settling on the model
    game_uploads = {}
    for old in glob.glob(str(out / "game.stream.*")):
        os.unlink(old)
    g = Game.launch(fast=True, log=out / "game.log", extra_env={**env, "ROOD_STUDIO_BOOT": "1", "ROOD_VRAM_STREAM_LOG": str(out / "game.stream")})
    try:
        g.pause()
        g.run(1500)
        g.call("studio", action="enter")
        g.call("studio", action="look", name="flat")
        g.run(1)
        log = next(iter(glob.glob(str(out / "game.stream.*"))))
        for kind, ident in ITEMS:
            before = len(events(log))
            g.call("studio", action="summon", kind=kind, id=ident)
            deadline = time.time() + 60
            while True:
                s = g.call("studio")
                if s["entered"] and s["settled"] and s.get("item") and s["item"]["id"] == ident:
                    break
                if time.time() > deadline:
                    raise SystemExit(f"{kind} {ident}: the game's studio did not settle")
                time.sleep(0.05)
            g.run(3)
            game_uploads[(kind, ident)] = events(log)[before:]
    finally:
        g.close()

    # rood-studio: the decoders' uploads
    binary = rood_rpc.BUILD / "rood-studio"
    if not binary.exists() or binary.is_symlink():
        raise SystemExit("pc/build/boot64/rood-studio is the studio's own executable (build_boot.py makes it): build first")
    for kind, ident in ITEMS:
        for old in glob.glob(str(out / f"studio_{kind}_{ident}.stream.*")):
            os.unlink(old)
        e = {**os.environ, **env, "ROOD_ARCH": "64", "ROOD_VRAM_STREAM_LOG": str(out / f"studio_{kind}_{ident}.stream"), "SDL_VIDEO_DRIVER": "offscreen"}
        e.pop("DISPLAY", None), e.pop("WAYLAND_DISPLAY", None)
        r = subprocess.run([str(binary), "--window", "--skip-movies", "--fast", f"--{kind}", str(ident), "--frames", "20"], cwd=ROOT, env=e,
                           capture_output=True, text=True, timeout=180)
        logs = glob.glob(str(out / f"studio_{kind}_{ident}.stream.*"))
        mine = [u for u in events(logs[0]) if u[4] >= MIN_BYTES] if logs else []
        # (where it lands is the loader's choice of a texture slot and a palette row; what it uploads is the model's)
        theirs = {u[2:] for u in game_uploads[(kind, ident)]}
        decoded[(kind, ident)] = mine
        missing = [u for u in mine if u[2:] not in theirs]
        # (a weapon's palettes, x 928 and up of the palette rows, go through the game's CLUT stager (vs_main_loadClut) and reach VRAM inside its 256 x 14 commit: no
        # upload of their own to compare, so they are counted, not compared)
        stager = [u for u in missing if u[0] >= 928 and u[3] == 1]
        missing = [u for u in missing if u not in stager]
        check(r.returncode == 0 and mine and not missing,
              f"{kind} {ident}: rood-studio's {len(mine) - len(stager)} uploads ({sum(u[4] for u in mine if u not in stager) // 1024} KB) are the game's loader's"
              + (f" ({len(stager)} weapon palettes through the CLUT stager, not compared)" if stager else "")
              + (f"; not among the game's {len(theirs)}: {missing[:3]}" if missing else ""))
    # the ids tell models apart: one model's texture is not among another's uploads
    other = {u[2:] for u in game_uploads[ITEMS[1]]}
    check(any(u[2:] not in other for u in decoded[ITEMS[0]]), f"{ITEMS[0][0]} {ITEMS[0][1]}'s uploads are not the game's {ITEMS[1][0]} {ITEMS[1][1]}'s (the ids differ between models)")
    print("PASS" if not failures else f"FAIL ({len(failures)})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
