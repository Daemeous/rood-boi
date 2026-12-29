#!/usr/bin/env python3
"""Who writes VRAM, counted: the K9 census (native renderer plan, K9 design).

    ROOD_VRAM_STREAM_LOG=/path/log python3 pc/tools/build_compare.py --play-menus ... (or any run of the game)
    python3 pc/tools/vram_upload_census.py BINARY LOG... [--from FRAME] [--to FRAME]

ROOD_VRAM_STREAM_LOG makes the game write one line per VRAM event of the stream (boot_runtime.c stream_event) to LOG.<pid>: frame, kind
(1 upload, 2 store, 3 fill, 4 fill with a colour of the walk, 5 copy, 6 fence), rectangle, draws so far, bytes, the payload's hash, then the
return addresses of the call (the writer's function and what called it). The game prints them by the binary's own
addresses (its load bias taken off), so they are named from `nm` of BINARY. The source of an event is the innermost caller that is not the plumbing (the walk's wrappers: LoadImage,
MoveImage, ClearImage, the stream and the transfer); the table counts events and kilobytes per source and kind, uploads separately.
"""
import argparse
import bisect
import collections
import subprocess
import sys

PLUMBING = ("stream_event", "vram_transfer", "pc_vram_transfer", "pc_vram_clear", "LoadImage", "LoadImage2", "StoreImage", "ClearImage",
            "MoveImage", "MoveImage2", "pc_frame_move", "vram_fill", "vram_copy", "rvram_", "walk_", "boot_gpu", "gpu_", "pc_hw_", "pc_gpu_",
            "pc_vram_", "ps1_", "boot_sdk", "draw_items", "pc_frame_", "pc_draw_items")
# What a source is for (substring of its function's name): the groups of the K9 design (plan section "K9 design")
GROUPS = (
    ("CLUT stager and palette pulses", ("commitClut", "vs_main_loadClut", "_setMenuItemClut", "_pulse", "palette", "Palette", "loadMaterialPalette")),
    ("zone and room textures", ("load_znd_tims", "loadZndTims", "vs_field_", "loadEtm_", "animateRoomTexture")),
    ("model and weapon textures", ("pc_nm_", "decode_model", "parseShp", "parse_shp")),
    ("effect textures", ("updateEffectTextureLoading", "load_etm", "loadEtm")),
    ("HUD, system and menu sheets", ("initializeGameplayOverlay", "frameworkInitGameInterface", "_loadSystemDat", "unpackMenubg", "menu5_exec", "_loadMapBackground", "menuE_exec", "vs_menu", "_copySprites", "_copyCluts", "_init", "gameOver", "vs_ending")),
    ("dynamic text and images", ("render_text_immediate", "renderTextImmediate", "blendGlyph", "image_store", "_renderImage", "render_image", "renderImage")),
    ("title, load screens and memory card", ("vs_title_exec", "_displayLoadingScreen", "_initMemcard", "immediate_packets", "_drawFileMenuElement", "_sysReinit", "PutDrawEnv", "_bufferLoadingScreen", "_drawImage", "_fadeIn", "_copyTitle", "_gameLoadScreen", "_gameSaveScreen")),
    ("frame copies (MoveImage, copy items)", ("draw_packet", "pc_frame_move", "textureFrameMove", "textureOverlayMove", "stepTextureScrolling")),
)
KINDS = {1: "upload", 2: "store", 3: "fill", 4: "fill", 5: "copy", 6: "fence"}


def symbols(binary):
    out = subprocess.run(["nm", "-n", binary], capture_output=True, text=True, check=True).stdout
    addrs, names = [], []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] in "tTwW":
            addrs.append(int(parts[0], 16))
            names.append(parts[2])
    return addrs, names


def name_of(table, address):
    addrs, names = table
    i = bisect.bisect_right(addrs, address) - 1
    return names[i] if i >= 0 else "?"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("binary")
    parser.add_argument("logs", nargs="+")
    parser.add_argument("--from", dest="first", type=int, default=0, help="only events of frames from this one (the boot to the save room is about 1,613 frames)")
    parser.add_argument("--groups", action="store_true", help="count by what the source is for instead of by function")
    parser.add_argument("--to", dest="last", type=int, default=1 << 30)
    args = parser.parse_args()
    table = symbols(args.binary)
    cache = {}
    count = collections.Counter()
    size = collections.Counter()
    total = collections.Counter()
    frames = collections.defaultdict(set)
    for path in args.logs:
        for line in open(path):
            f = line.split()
            if len(f) < 9:
                continue
            kind = int(f[1])
            if kind == 6 or not args.first <= int(f[0]) <= args.last:
                continue
            w, h, nbytes = int(f[4]), int(f[5]), int(f[7])
            source = "?"
            for hexa in f[9:]:
                a = cache.setdefault(hexa, name_of(table, int(hexa, 16)))
                if not a.startswith(PLUMBING):
                    source = a
                    break
            if args.groups:
                source = next((g for g, names in GROUPS if any(n in source for n in names)), "other: " + source)
            key = (source, KINDS.get(kind, str(kind)))
            count[key] += 1
            frames[key].add((path, int(f[0])))
            size[key] += nbytes if kind == 1 else w * h * 2
            total[KINDS.get(kind, str(kind))] += 1
    print(f"{'source':58} {'kind':7} {'events':>7} {'KB':>8} {'frames':>7}")
    for key, n in sorted(count.items(), key=lambda kv: -size[kv[0]]):
        print(f"{key[0]:58} {key[1]:7} {n:7d} {size[key] / 1024:8.1f} {len(frames[key]):7d}")
    print("total: " + ", ".join(f"{k} {v}" for k, v in sorted(total.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main())
