#!/usr/bin/env python3
"""Exercise build_boot's Linux cache with temporary edits in a test worktree.

Run from a disposable worktree with the private build inputs and toolchain
already in place. The build and cache directory must be idle.
"""

import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "pc/build/boot64"
BATTLE = ROOT / "pc/src/game/BATTLE/BATTLE.PRG"
GENERATED_OBJECTS = {"snapshot_key.o"}
C_OBJECT = "menu2_143C"
HEADER = BATTLE / "44F14.h"
VIEWS = "zig/views_44F14.json"
SHADER = "fullscreen_vert.spv"


def build(*, cold=False):
    env = os.environ.copy()
    if cold:
        env.update(ROOD_OBJECT_CACHE="0", ROOD_ANALYSIS_CACHE="0")
    subprocess.run([sys.executable, "pc/tools/build_boot.py", "--arch", "64", "--battle"],
                   cwd=ROOT, env=env, check=True)


def digest(path):
    with path.open("rb") as handle:
        return hashlib.file_digest(handle, "sha256").digest()


def outputs():
    files = [*OUT.glob("*.i"), *OUT.glob("*.o"), *OUT.glob("vk_spv/*.spv"), *OUT.glob("zig/*.json"),
             *OUT.glob("*table.c"), OUT / "lp64_imports.json", OUT / "rood_battle_probe",
             OUT / "vk_shaders.h", OUT / "vk_shaders_digest.h"]
    return {str(path.relative_to(OUT)): digest(path) for path in files}


def changed(before, after):
    return {name for name in before.keys() | after.keys() if before.get(name) != after.get(name)}


def check_edit(name, path, edit, required, allowed):
    original = path.read_bytes()
    modified = edit(original)
    if original == modified:
        raise RuntimeError(f"{name}: fixture no longer matches {path.relative_to(ROOT)}")
    before = outputs()
    try:
        path.write_bytes(modified)
        started = time.monotonic()
        build()
        elapsed = time.monotonic() - started
        difference = changed(before, outputs())
        if not required <= difference or difference - allowed:
            raise AssertionError(f"{name}: missing {sorted(required - difference)}, "
                                 f"unexpected {sorted(difference - allowed)}")
        print(f"{name} ({elapsed:.1f}s): changed {', '.join(sorted(difference))}", flush=True)
    finally:
        path.write_bytes(original)
    build()
    difference = changed(before, outputs())
    if difference:
        raise AssertionError(f"{name}: restoring the input changed {sorted(difference)}")


def main():
    if subprocess.check_output(["git", "status", "--porcelain", "--untracked-files=no", "--",
                                "pc/src", "game", "pc/shaders/vulkan"], cwd=ROOT):
        raise SystemExit("Use a clean disposable worktree.")
    build()
    final_exe = {"rood_battle_probe"}
    rebuild = GENERATED_OBJECTS | final_exe
    marker = b"\nstatic const int pc_cache_smoke_marker __attribute__((used)) = 43;\n"

    c_file = ROOT / "pc/src/game/MENU/MENU2.PRG/143C.c"
    c_outputs = {f"{C_OBJECT}.i", f"{C_OBJECT}.o"}
    check_edit("C source", c_file, lambda data: data + marker, c_outputs, c_outputs | rebuild)

    # The preprocessor's line markers identify all of this header's current
    # consumers, independently of the cache's manifest.
    pattern = re.compile(rb'^# \d+ "([^"]+)"', re.M)
    units = {path.stem for path in OUT.glob("*.i")
             if any(os.path.normpath(ROOT / os.fsdecode(name)) == str(HEADER)
                    for name in pattern.findall(path.read_bytes()))}
    if not units:
        raise AssertionError("the header fixture has no compiled users")
    preprocessed = {f"{unit}.i" for unit in units}
    dependents = preprocessed | {f"{unit}.o" for unit in units} | {f"{unit}.views.o" for unit in units}
    check_edit("C header", HEADER, lambda data: data + marker, preprocessed,
               dependents | rebuild | {"battle_zig.o"})

    check_edit("DWARF type", BATTLE / "44F14.c",
               lambda data: data.replace(b"    SVECTOR rotation;\n} actorTransformScratch;",
                                         b"    SVECTOR rotation;\n    int cache_probe;\n} actorTransformScratch;", 1),
               {"battle_44F14.i", "battle_44F14.views.o", VIEWS},
               {"battle_44F14.i", "battle_44F14.o", "battle_44F14.views.o", VIEWS, "battle_zig.o"} | rebuild)

    check_edit("Zig", ROOT / "game/battle/vector_lerp.zig",
               lambda data: data.replace(b") +% start0);", b") +% start0 +% 1);", 1),
               {"battle_zig.o"} | final_exe, {"battle_zig.o"} | rebuild)
    check_edit("shader", ROOT / "pc/shaders/vulkan/fullscreen.vert",
               lambda data: data.replace(b", 0.0, 1.0);", b", 0.125, 1.0);", 1),
               {f"vk_spv/{SHADER}", "vk_shaders.h", "vk_shaders_digest.h"}, rebuild |
               {f"vk_spv/{SHADER}", "vk_shaders.h", "vk_shaders_digest.h", "vk_shader_lookup.o", "vk_core.o"})

    before = outputs()
    # Keep the pinned third-party dependencies available. This rebuild
    # starts in an empty output tree with both reusable build caches off.
    with tempfile.TemporaryDirectory(dir=OUT.parent, prefix="cache-smoke-") as scratch:
        warm = Path(scratch) / "warm"
        OUT.rename(warm)
        try:
            build(cold=True)
            difference = changed(before, outputs())
            if difference:
                raise AssertionError(f"clean cache: changed {sorted(difference)}")
        finally:
            if OUT.exists():
                OUT.rename(Path(scratch) / "cold")
            warm.rename(OUT)
    print("clean cache: artifacts match", flush=True)


if __name__ == "__main__":
    main()
