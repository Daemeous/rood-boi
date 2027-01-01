#!/usr/bin/env python3
"""Run the port's test suites, several at once, and print one table.

    python3 pc/tests/run.py                 everything (-j by CPU count)
    python3 pc/tests/run.py -j 2 rpc input  suites whose names contain "rpc" or "input"
    python3 pc/tests/run.py --list          the suites, without running them
    python3 pc/tests/run.py --headless xvfb software GL on Xvfb instead of EGL
    python3 pc/tests/run.py --renderer vulkan   the Vulkan renderer (64-bit only)
    python3 pc/tests/run.py --arch 32       the retired 32-bit build (pc/build/boot; not kept up)

Suites: the CTest probes (pc/build), the RPC and checkpoint smokes, the X11
window smoke, every input case in start_button_smoke.sh, golden frames and
short soaks (from New Game, and from the pinned test saves pc/build/test-saves: native JSON saves made once from the pinned card
pc/build/test-card1.mcd, itself a copy of pc/save/card1.mcd; $ROOD_TEST_SAVES or $ROOD_TEST_CARD overrides). Each runs in its own process group with a private output
directory pc/build/tests/<suite>/ (ROOD_OUT: game log, frames, scratch memory
cards, its output.log), RPC socket, X display (rood_rpc.start_xvfb) and an
empty lights and prefab directories (ROOD_LIGHTS, ROOD_PREFABS), so parallel runs cannot collide and the
user's settings, lights and saves never leak in.

Headless rendering (rood_rpc.headless_mode): egl renders on a GPU without an X
server (SDL offscreen + EGL device), xvfb on a private Xvfb with software GL.
X11-input suites (window_smoke) always use Xvfb. window_mode_smoke switches
a real window (fullscreen on the desktop for a few seconds; the only way to
reach the Vulkan swapchain) only when asked:
    ROOD_TEST_DESKTOP=1 python3 pc/tests/run.py window_mode   (else headless)

Save states (pc/tests/checkpoints.py, pc/src/snapshot.c): suites that start
from a test checkpoint (the card's save room, New Game after the opening
pan, ...) resume a save state of it instead of booting. snapshot_equivalence
runs first: it makes them for this build in pc/build/test-snapshots/ and
proves each exact against booting (game state and frames); one that is not
stays unused and its suites boot. Suites about the boot path always boot.
    python3 pc/tests/run.py --no-snapshots  every suite boots (ROOD_TEST_SNAPSHOTS=0)
One directory of save states is kept per configuration (arch, renderer,
headless mode): a new game binary replaces it. `run.py --clean` removes the
test outputs (pc/tools/clean_build.py).

Suites start longest first by the last run's times (<out>/durations.json).
--budget MINUTES (verify.sh's quick lane): the selection is cut to fit, the
shortest suites first by those times (unknown ones at a quarter of their
timeout); the rest are named as deferred (<out>/deferred.txt) and left to the
daily full lane, so a big change never makes the quick lane run for hours.
--profile adds <suite>/rpc-profile.txt and python.prof (profile_report.py).

The game binaries are not rebuilt here (pc/tools/build_boot.py --arch 64, and
--arch 32 with and without --battle for the retired 32-bit builds); a warning names stale ones. Exit status 0
when every selected suite passed.
"""
import argparse
import difflib
import fcntl
import hashlib
import json
import os
import pathlib
import re
import shlex
import shutil
import signal
import subprocess
import sys
import threading
import time
import traceback

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "pc/tools"))
import rood_rpc  # noqa: E402
import play_mode  # noqa: E402

TESTS = ROOT / "pc/tests"
OUT = ROOT / "pc/build/tests"  # --out
PY = sys.executable
IONICE = shutil.which("ionice")
# --profile: run a Python suite under cProfile, keeping its exit status
# (python -m cProfile swallows SystemExit).
PROFILED = """import cProfile, os, runpy, sys
out, sys.argv = sys.argv[1], sys.argv[2:]
sys.path.insert(0, os.path.dirname(os.path.abspath(sys.argv[0])))
profile, code = cProfile.Profile(), 0
try:
    profile.runcall(runpy.run_path, sys.argv[0], run_name="__main__")
except SystemExit as e:
    code = e.code
finally:
    profile.dump_stats(out)
sys.exit(code)
"""


# Suites whose checks are field or present timing: under --play they keep play mode's CPUs but not
# its idle scheduling class, which starves a game whenever anything else wants the CPU and so fails
# them on a busy machine. host_pump_stall_smoke, rpc_io_stall_smoke, rpc_host_stall_smoke, field_lateness_smoke,
# plugin_thread_smoke: how late paced fields start (wall clock);
# present_pacing_smoke: the spacing of presents; photo_pace_smoke: photo mode's pictures a second
# (wall clock); display_rate_smoke: images per field at the display rate; input_latency_smoke: a key press to the screen (wall clock).
TIMING_SUITES = {"input_latency_smoke", "host_pump_stall_smoke", "rpc_io_stall_smoke", "rpc_host_stall_smoke", "field_lateness_smoke", "plugin_thread_smoke", "present_pacing_smoke", "photo_pace_smoke", "display_rate_smoke"}
# Suites that load play mode's CPUs themselves (determinism_smoke's burners, two a CPU): in the idle class every
# other task on the machine stops them, games and burners alike, and their time follows the machine's load (four
# times slower at a load of 40), not the work; they keep play mode's CPUs and nice.
SELF_LOADED_SUITES = {"determinism_smoke"}


class Suite:
    """gpu selects the GPU lane (--gpu-jobs), independently of binary dependencies.
    Explicit null game suites use the CPU lane (--cpu-jobs). sources: files the suite
    reads besides its command's scripts (--changed, affected.py)."""
    def __init__(self, name, command, timeout, binary: "str | None" = "rood_battle_probe", note="", sources=(), gpu=None):
        self.name, self.command, self.timeout, self.binary, self.note = name, command, timeout, binary, note
        self.idle_exempt = name in TIMING_SUITES | SELF_LOADED_SUITES
        self.gpu = binary is not None if gpu is None else gpu
        self.sources = list(sources)

    def scaled(self, factor):
        self.timeout *= factor
        return self


def input_cases(scale):
    """The `run "name" args...` cases of start_button_smoke.sh as suites."""
    text = (TESTS / "start_button_smoke.sh").read_text().replace("\\\n", " ")
    cases = []
    for line in text.splitlines():
        words = shlex.split(line, comments=True)
        if len(words) > 2 and words[0] == "run":
            slug = re.sub(r"[^a-z0-9]+", "-", words[1].lower()).strip("-")
            realtime = "--realtime" in words
            timeout = (600 if realtime else 420) * scale
            cases.append(Suite(f"input:{slug}", [PY, str(TESTS / "input_smoke.py"), *words[2:],
                                                 "--deadline", str(timeout - 30)], timeout, note=words[1],
                                sources=[TESTS / "start_button_smoke.sh"]))
    return cases


# Game suites safe on the null renderer (CPU only, no pictures). verify.sh's
# null lane runs them, so the quick lane does not repeat them on Vulkan.
NULL_SAFE = {"null_backend_smoke", "ownership_smoke", "zig_hotswap_smoke", "engine_rewind_smoke", "classic_parity:battle",
             "classic_parity:menus", "classic_parity:scenes",
             "menu_model_smoke"}


CRAFTING_SMOKE_S = 900     # seconds (measured 91 s before the large inventory's search and the overflow lanes)
CRAFTING_SCREENS_S = 180


def suites(args, mode="egl"):
    # Software GL on Xvfb is several times slower than a GPU.
    scale = args.timeout_scale * (3 if mode == "xvfb" else 1)
    return [suite.scaled(scale) if not suite.name.startswith("input:") else suite for suite in [
        Suite("ctest", ["ctest", "--test-dir", str(ROOT / "pc/build"), "--no-tests=error", "--output-on-failure", "-j", "4"],
              600, binary=None,
              # --no-tests=error: an unconfigured pc/build (a fresh worktree) finds no test and must fail, not pass
              note="CMake probes in pc/build", sources=[ROOT / "pc/tools/ownership.py",
                  ROOT / "game/ownership.toml", TESTS / "ownership_test.py", ROOT / "pc/src/ownership.c",
                  TESTS / "state_diff_test.c", ROOT / "pc/src/state_diff.c", ROOT / "pc/src/state_diff.h",
                  ROOT / "game/common/route.zig",
                  TESTS / "state_rewind_test.c", ROOT / "pc/src/state_rewind.c",
                  TESTS / "input_record_test.c", ROOT / "pc/src/input_record.c"]),
        *([Suite("null_backend_smoke", [PY, str(TESTS / "null_backend_smoke.py")], 300,
                 gpu=False, note="CPU null backend: no display or GPU resources")]
          if args.renderer == "null" else []),
        Suite("ownership_smoke", [PY, str(TESTS / "ownership_smoke.py")], 300,
              note="oracle checkpoint, rewind and replay", sources=[ROOT / "pc/src/state_rewind.c",
                  ROOT / "pc/src/state_diff.c", ROOT / "pc/src/snapshot.c", ROOT / "pc/src/input_record.c"]),
        Suite("ps1_address_lint", [PY, str(ROOT / "pc/tools/ps1_address_lint.py")], 60, binary=None,
              note="the PS1 addresses and guest-pointer helpers in the game's code may only go down"),
        Suite("snapshot_pointer_lint", [PY, str(ROOT / "pc/tools/snapshot_pointer_lint.py")], 60, gpu=False,
              note="every pointer word in the saved statics is registered, a codec's or has a named reason (the build "
                   "checks it too)", sources=[ROOT / "pc/names/snapshot_pointer_reasons.tsv", ROOT / "pc/src/snapshot.c"]),
        Suite("lua_stub_static", [PY, str(TESTS / "lua_stub_test.py"), "--static"], 60, binary=None, gpu=False,
              note="the editor's type stub (pc/docs/lua) against the host's list of its functions (lua_api_table.cpp), no "
                   "game: every quick lane, so a module added without its stub fails at once"),
        Suite("ps1_inputs", [PY, str(ROOT / "pc/tools/ps1_inputs.py"), "--check"], 1200, binary=None, gpu=False,
              note="the Linux LP64 build's PS1 input counts may only go down",
              sources=[TESTS / "ps1_inputs_baseline.json"]),
        Suite("import_data_absent_check", [PY, str(TESTS / "import_data_absent_check.py")], 300, binary=None, gpu=False,
              note="the built game holds none of the original's bytes (T11 P4): 64-byte windows of the executable, overlays and effect plug-ins are not in the binary, and the "
                   "pre-P4 control (--expect-hits) sees them",
              sources=[TESTS / "import_data_absent_check.py", ROOT / "pc/src/import_data.c"]),
        Suite("import_tables_check", [PY, str(TESTS / "import_tables_check.py")], 60, binary=None, gpu=False,
              note="symbolic native import regions and relocations match the build and disc",
              sources=[TESTS / "import_tables_check.py", ROOT / "pc/tools/import_tables.py"]),
        Suite("name_table_check", [PY, str(TESTS / "name_table_check.py")], 60, binary=None, gpu=False,
              note="proposed names cover the current placeholders and can be selected by file",
              sources=[TESTS / "name_table_check.py", ROOT / "pc/tools/apply_names.py",
                       ROOT / "pc/tools/name_table.py"]),
        Suite("function_tables_check", [PY, str(TESTS / "function_tables_check.py")], 60, binary=None, gpu=False,
              note="the generated function tables and BATTLE callbacks match the extracted PS1 files"),
        Suite("string_headers_check", [PY, str(TESTS / "string_headers_check.py")], 120, binary=None, gpu=False,
              note="the committed string headers and table sizes (pc/names/string_headers) equal what the user's disc files make (T11 P6)",
              sources=[TESTS / "string_headers_check.py", ROOT / "pc/tools/string_assets.py"]),
        Suite("material_agent", [PY, str(TESTS / "material_agent_test.py")], 120, binary=None,
              note="the mask maths of the AI-assisted material layers tool (pc/tools/material_agent.py), offline: the texels a triangle covers, islands from "
                   "shared edges, the colour numbering, a layer's mask (union of colours inside only_islands, outside minus_islands), the plan schema",
              sources=[TESTS / "material_agent_test.py", ROOT / "pc/tools/material_agent.py", ROOT / "pc/tools/material_agent_schema.json",
                       ROOT / "pc/tools/material_agent_prompt.md", ROOT / "pc/assets/materials/agent-hints.json", ROOT / "pc/assets/materials/paint-presets.json"]),
        *([Suite("material_agent_hints_smoke", [PY, str(TESTS / "material_agent_hints_smoke.py")], 600, binary=None,
                 note="the material agent's hint layers against rood-studio: the Hoplite Shield's three masks (body, embers, glow) by the studio's own colour "
                      "selection are disjoint, 1430 texels in all, the glow only on the bright vein colours and the body on none, the same in another palette; each "
                      "selection method (colour with tolerance and Contiguous, island, polygon, region, rect, all, subtract by a layer's name)",
                 sources=[TESTS / "material_agent_hints_smoke.py", ROOT / "pc/tools/material_agent.py", ROOT / "pc/assets/materials/agent-hints.json"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        Suite("ps1_address_lint_test", [PY, str(TESTS / "ps1_address_lint_test.py")], 60, binary=None,
              note="the lint's rules, comment stripping and ratchet"),
        Suite("snapshot_names", [PY, str(TESTS / "snapshot_names_test.py")], 60, binary=None,
              note="a symbol rename (pc/names) leaves the save states' keys as they were"),
        Suite("asset_catalog", [PY, str(TESTS / "asset_catalog_test.py")], 60, binary=None,
              note="the disc's file catalog the build generates: sorted, disjoint, every VS_*_LBA file in it",
              sources=[ROOT / "pc/src/asset_catalog.c"]),
        Suite("asset_digests", [PY, str(TESTS / "asset_digests_test.py")], 60, binary=None, gpu=False,
              note="every disc file's size and SHA-256 in the build, as import_files.tsv and the extracted tree have them",
              sources=[ROOT / "pc/tools/asset_ids.py", ROOT / "pc/tools/asset_digests.py", ROOT / "pc/names/asset_digests.tsv"]),
        Suite("setup_disc_smoke", [PY, str(TESTS / "setup_disc_smoke.py")], 600, gpu=False,
              note="the disc image checked and unpacked by the game (--setup): each refusal in a sentence, the tree byte for byte "
                   "extract_disc.py's, marked only when whole, resumed after a kill",
              sources=[ROOT / "pc/src/setup_disc.c", ROOT / "pc/tools/extract_disc.py", ROOT / "pc/names/asset_digests.tsv"]),
        Suite("asset_source_smoke", [PY, str(TESTS / "asset_source_smoke.py")], 300,
              note="a whole unpacked tree is what the game plays from, with no image; not an unmarked one; ROOD_ASSETS and ROOD_DISC come "
                   "first; a game folder that cannot be written: the user's folder",
              sources=[ROOT / "pc/src/asset_catalog.c", ROOT / "pc/src/data_root.cpp", ROOT / "pc/src/setup_disc.c"]),
        Suite("player_start_smoke", [PY, str(TESTS / "player_start_smoke.py")], 300,
              note="the executable alone, with no arguments, from another folder: finds its files, reaches the title, keeps its settings; the "
                   "setup screen when there are no game files; in a game folder that cannot be written they are the user's",
              sources=[ROOT / "pc/src/player_start.cpp", ROOT / "pc/src/data_root.cpp"]),
        Suite("player_start_windows_smoke", [PY, str(TESTS / "player_start_smoke.py"), "--windows"], 400,
              note="the same under Wine, the game's folder and the disc image named outside any one code page; skipped without Wine or a Windows build",
              sources=[ROOT / "pc/src/player_start.cpp", ROOT / "pc/windows/rood.manifest"]),
        Suite("setup_sets", [PY, str(TESTS / "setup_sets_test.py")], 30, binary=None, gpu=False,
              note="the setup screen's sets and Custom pages hold only keys Options writes, no motion key, no battle charging skipped by a set",
              sources=[ROOT / "pc/assets/ui/setup.json", ROOT / "pc/plugins/rood.options/main.lua"]),
        Suite("setup_screen_smoke", [PY, str(TESTS / "setup_screen_smoke.py")], 600,
              note="the first-run setup screen: images refused with a sentence, unpacked (stopped, gone on with), Original / Enhanced / Custom as "
                   "setup.json has them, the title; from Options: the files checked again and one repaired",
              sources=[ROOT / "pc/src/ui/ui_setup.cpp", ROOT / "pc/src/ui/ui_setup_draw.cpp", ROOT / "pc/src/setup_disc.c", ROOT / "pc/assets/ui/setup.json"]),
        Suite("asset_spans_smoke", [PY, str(TESTS / "asset_spans_smoke.py")], 120,
              note="every zone and room file's records of files become spans at the read (asset_catalog.c pc_asset_spans)",
              sources=[ROOT / "pc/src/asset_catalog.c"]),
        Suite("event_catalog", [PY, str(TESTS / "event_catalog_test.py")], 120, binary=None, gpu=False,
              note="the event opcode catalog: counts, lengths and handlers against BATTLE.PRG, the disc's scripts covered",
              sources=[ROOT / "pc/assets/events/opcodes.json", ROOT / "pc/tools/story_scan.py"]),
        Suite("lighting_lint", [PY, str(ROOT / "pc/tools/lighting_lint.py")], 60, binary=None,
              note="lighting packs in lighting/: syntax, keys, ids, dangling overrides, rooms"),
        Suite("window_lights", [PY, str(TESTS / "window_lights_test.py")], 60, binary=None,
              note="disc-free rect-light matching: palettes, room surfaces, mask shapes and filters",
              sources=[ROOT / "pc/tools/generate_lighting.py"]),
        Suite("material_catalog", [PY, str(TESTS / "material_catalog_test.py")], 60, binary=None,
              sources=[ROOT / "pc/assets/materials/catalog.json", ROOT / "pc/src/materials.cpp",
                       ROOT / "pc/tools/check_material_maps.py", ROOT / "pc/tools/material_agent.py",
                       ROOT / "pc/tools/material_presets.py", ROOT / "pc/tools/paint_channels.py",
                       ROOT / "pc/tools/aseprite/channels.json", ROOT / "pc/assets/materials/paint-presets.json",
                       ROOT / "pc/assets/materials/agent-hints.json", ROOT / "pc/assets/materials/texturecan-manifest.json"],
              note="material catalog schema, presets and grayscale publish guard"),
        Suite("weapon_materials", [PY, str(TESTS / "weapon_materials_test.py")], 120, binary=None,
              sources=[TESTS / "weapon_materials_test.py", ROOT / "pc/tools/weapon_materials.py", ROOT / "pc/assets/materials/weapon_materials.json"],
              note="which weapon exists in which game material: the table covers the 90 blades and 16 shields, no blade in Wood or Leather, the plan follows it, "
                   "and with the disc the table is derived again from the game's data"),
        Suite("texturecan_import", [PY, str(TESTS / "texturecan_import_test.py")], 60, binary=None,
              sources=[TESTS / "texturecan_import_test.py", ROOT / "pc/tools/texturecan_import.py",
                       ROOT / "pc/assets/materials/texturecan-manifest.json", ROOT / "pc/assets/materials/paint-presets.json"],
              note="offline TextureCan ZIP allowlist, safe extraction, receipts, linear statistics and preset suggestions"),
        Suite("material_rollout", [PY, str(TESTS / "material_rollout_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/material_rollout.py", ROOT / "pc/tools/material_rollout_apply.py",
                       ROOT / "pc/tools/material_rollout_rules.json", ROOT / "pc/assets/materials/catalog.json"],
              note="material rollout: resumable room targets, texture looks, preset proposals, palette "
                   "aggregation, the review page, applying a review to a catalog copy"),
        Suite("material_bake", [PY, str(TESTS / "material_bake_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/material_bake.py", ROOT / "pc/tools/material_bake.json"],
              note="material bake: height, roughness, metal from made-up textures (sizes, mortar below "
                   "blocks, no slope from painted shading, no speckle, metal only on metal presets), targets, "
                   "dry run, tunables, refusals"),
        Suite("room_blender", [PY, str(TESTS / "room_blender_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/room_blender.py", ROOT / "pc/tools/room_blender.json", ROOT / "pc/tools/blender/bake_room.py"],
              note="the one-room Blender round trip without the game or Blender: the dump's polygons to texture boxes, "
                   "the glTF (a primitive and material per texture, UVs over the box, tags), the maps made from a bake"),
        Suite("model_blender", [PY, str(TESTS / "model_blender_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/model_blender.py", ROOT / "pc/tools/room_blender.py", ROOT / "pc/tools/room_blender.json"],
              note="a model through the Blender bake without the game or Blender: the model's settings over the room's, an "
                   "entry per texture keyed by the model, the maps cut from an atlas bake into each texture's folder"),
        Suite("paint_roundtrip", [PY, str(TESTS / "paint_roundtrip_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/subcraft_project.py", ROOT / "pc/tools/room_blender.py",
                       ROOT / "pc/tools/paint_channels.py", ROOT / "pc/tools/aseprite/channels.json"],
              note="the painting round trip without the game: the seed (the bake's normals, texel for texel), nothing written unpainted, one "
                   "texel on one object, a painted normal alone, a model's atlas cut into its boxes, a glTF a painter re-saved"),
        Suite("aseprite", [PY, str(TESTS / "aseprite_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/aseprite_io.py", ROOT / "pc/tools/miniws.py", ROOT / "pc/tools/paint_live.py",
                       ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/room_blender.py", ROOT / "pc/tools/paint_channels.py",
                       ROOT / "pc/tools/material_presets.py", ROOT / "pc/tools/aseprite/channels.json", ROOT / "pc/tools/paint_layer.py",
                       ROOT / "pc/tools/aseprite/rood-live/rood-live.lua", ROOT / "pc/tools/aseprite/rood-live/package.json",
                       TESTS / "aseprite_extension_test.lua"],
              note="painting height, metal and roughness in Aseprite without Aseprite or the game (the channel table's rows): the .aseprite reader (offsets, linked and "
                   "raw cels, groups, palettes, other colour depths), the export's files, import and watch writing only the painted "
                   "channel and texels, the WebSocket framing, the live bridge up to the RPC call"),
        Suite("photocraft", [PY, str(TESTS / "photocraft_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/paint_photocraft.py", ROOT / "pc/tools/photocraft_ctl.py", ROOT / "pc/tools/psd_io.py",
                       ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/paint_live.py", ROOT / "pc/tools/paint_channels.py", ROOT / "pc/tools/paint_layer.py", TESTS / "photocraft_fixture.py"],
              note="painting in PhotoCraft without PhotoCraft or the game: the control handshake against a fake server, the .psd the export writes, a group's "
                   "picture as the game's map (masks and partial alpha), the link's polling (a revision must settle, only the changed channel pushed, a save imported, closing ends it)"),
        Suite("photocraft_layer", [PY, str(TESTS / "photocraft_layer_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/paint_layer.py", ROOT / "pc/tools/paint_photocraft.py", ROOT / "pc/tools/photocraft_ctl.py", ROOT / "pc/tools/psd_io.py",
                       ROOT / "pc/tools/aseprite_io.py", ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/paint_live.py", TESTS / "photocraft_fixture.py"],
              note="editing one layer of a model's material stack in an external painter, against a fake studio and a fake PhotoCraft: the per-channel export of a "
                   "model with a stack is refused, a layer's mask or attribute exported as a single-layer file, a stroke changing exactly its texels of the stack, and the "
                   "PhotoCraft link's document listing never probing past the open documents"),
        Suite("build_compare_shaders", [PY, str(TESTS / "build_compare_shaders_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/build_compare.py"],
              note="build_compare runs each probe with the shaders it was built with (every lane that launches a game calls own_shaders)"),
        Suite("rt_skin_stride", [PY, str(TESTS / "rt_skin_stride_test.py")], 60, binary=None,
              sources=[ROOT / "pc/shaders/vulkan/rt_skin.comp", ROOT / "pc/src/vk_hw.h"],
              note="rt_skin.comp's vertex and polygon strides follow VK_MESH_VERTEX_BYTES (no game)"),
        Suite("shader_compiler", [PY, str(TESTS / "shader_compiler_test.py")], 600, binary=None,
              sources=[TESTS / "shader_compiler_probe.cpp", ROOT / "pc/src/shader_compiler.cpp",
                       ROOT / "pc/src/shader_compiler.h", ROOT / "pc/src/vk_shader_lookup.c",
                       ROOT / "pc/src/vk_shader_lookup.h", ROOT / "pc/tools/vk_shaders.py"],
              note="shader hot reload's compiler: every Vulkan stage compiled in process equals the build's "
                   "SPIR-V byte for byte, the includes it read are reported, a broken stage fails with its line"),
        Suite("emissive_metadata", [PY, str(TESTS / "emissive_metadata_test.py")], 60, binary=None,
              note="lossless emissive scope metadata: duplicate/empty groups, repeated round trips and membership edits"),
        Suite("emissive_catalog", [PY, str(TESTS / "emissive_catalog_test.py")], 300, binary=None,
              sources=[ROOT / "pc/assets/emissive/catalog.json", ROOT / "pc/tools/generate_lighting.py"],
              note="curated emissive entries: masks, tints, light settings in range; with the disc, every room's "
                   "emissive glows within the 32 traced, window lights generated and at most 16 a room"),
        Suite("lp64_alias_scan", [PY, str(TESTS / "lp64_alias_scan_test.py")], 60, binary=None,
              note="no data import is a field of another across the LP64 native move "
                   "(pc/tools/lp64_alias_scan.py on pc/build/boot64; synthetic cases always)"),
        Suite("engine_saved_state_test", [PY, str(TESTS / "engine_saved_state_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/engine_boundary.py", ROOT / "pc/tools/engine_lib.py",
                       ROOT / "pc/tools/snapshot_layout.py"],
              note="split engine refuses stranded saved sections before publishing, including private statics"),
        Suite("save_input_test", [PY, str(TESTS / "save_input_test.py")], 30, binary=None,
              sources=[TESTS / "checkpoints.py", ROOT / "pc/tools/rood_rpc.py", TESTS / "save_fixtures.py",
                       TESTS / "test_saves.py"],
              note="the tests' save inputs: a native save folder or a card image, copied, digested, keyed and seeded; "
                   "the JSON save fixtures (a container filled from the save's own bag)"),
        Suite("checkpoints_test", [PY, str(TESTS / "checkpoints_test.py")], 30, binary=None,
              sources=[TESTS / "checkpoints.py"],
              note="checkpoint launch failures close the mocked game and preserve the original exception"),
        Suite("build_cache", [PY, str(TESTS / "build_cache_test.py")], 120, binary=None,
              note="shared build caches: objects reused across checkouts and identical to a compile there, "
                   "edits/flags/compiler miss, LRU cap, third-party entries built once under the lock"),
        Suite("fast_travel_scan",[PY, str(TESTS / "fast_travel_scan_test.py")], 120, binary=None,
              note="fast travel R9: every room and event script walked op by op; every Circle records itself; "
                   "no script tests unkB5 or writes a Circle state other than 1 unless blocks.json mirrors it"),
        Suite("snapshot_equivalence", [PY, str(TESTS / "snapshot_equivalence.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 600,
              note="save states: booting to each test checkpoint and resuming its snapshot give identical "
                   "game state and frames; makes the checkpoints' save states (first job)"),
        *([Suite("snapshot_stale_links_smoke", [PY, str(TESTS / "snapshot_stale_links_smoke.py"), "--card", str(args.save)], 300,
                 note="after a heap starts over the codec knows no link into the old one (snapshot stale: 0), with the "
                      "heap as it was and with 15-7 loaded into a grown heap, at the title and after Continue")]
          if args.save.exists() else []),
        *([Suite("snapshot_heap_restart_smoke", [PY, str(TESTS / "snapshot_heap_restart_smoke.py"), "--card", str(args.save)], 300,
                 note="a heap started over leaves no link into the old one: room 15-7 loaded into a grown heap, a soft "
                      "reset, and every save at the title encodes (props' roster, navigation, actors), then Continue")]
          if args.save.exists() else []),
        Suite("snapshot_stale_slots_smoke", [PY, str(TESTS / "snapshot_stale_slots_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 300,
              note="stale slots are not state: draw markers past the count, and free disc-queue destinations "
                   "holding host places or places past the heap's end after a soft reset never make a "
                   "save, the encoded hash or the census fail"),
        Suite("snapshot_census_smoke", [PY, str(TESTS / "snapshot_census_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 600,
              note="the pointer census: no raw pointer into a saved region, the stack or the image is left in a "
                   "state at any checkpoint, as taken and after its frames and a menu"),
        Suite("snapshot_route_census_smoke", [PY, str(TESTS / "snapshot_route_census_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 900,
              note="the pointer census between the checkpoints: none along determinism's warps through the five "
                   "platform rooms (every 10 vsyncs), nor through Game Over and Continue's load menu, DATA > SAVE's overwrite "
                   "prompt or the title's Continue (every vsync)"),
        Suite("snapshot_resume_smoke", [PY, str(TESTS / "snapshot_resume_smoke.py")], 300,
              note="64-bit: the engine relinked elsewhere resumes a snapshot through RPC restart at the same "
                   "moment and state (and as the original build does 60 vsyncs on); other game code refused"),
        Suite("plugin_images_smoke", [PY, str(TESTS / "plugin_images_smoke.py")], 600,
              note="64-bit: each effect plug-in's tables are its own data section: a re-read of the same plug-in file puts them back "
                   "(A, B, A, A with changed tables), a mark and a save state during a cast hold and restore them exactly"),
        Suite("snapshot_cast_windows_smoke", [PY, str(TESTS / "snapshot_cast_windows_smoke.py")], 600,
              note="64-bit: a state saved in a cast's early windows (instance before particles, pool before the instance, a "
                   "sound stream) resumes with the effects relocated, the heap elsewhere, equal to the uninterrupted cast; a "
                   "renderer whose payload has no layout still resumes on the stack"),
        Suite("snapshot_held_words_smoke", [PY, str(TESTS / "snapshot_held_words_smoke.py")], 600,
              note="64-bit: a state saved while a static holds a heap block for a few vsyncs (the move into and out of first "
                   "person, a chest's loot, the loot menu after a fight in classic and modern UI, a training spawn, an "
                   "orbiting boss) resumes with the heap elsewhere, equal to the uninterrupted game"),
        Suite("snapshot_heap_kinds_smoke", [PY, str(TESTS / "snapshot_heap_kinds_smoke.py")], 300,
              note="64-bit: a save refuses a raw address in Ashley's actor block (a pointers kind), naming the kind and "
                   "the word, and saves again once it is put back; a load refuses a state with a block of a retired kind "
                   "and the game plays on (the walk's other cases: ctest heap_kinds_walk_probe)"),
        Suite("snapshot_two_part_smoke", [PY, str(TESTS / "snapshot_two_part_smoke.py")], 900,
              note="64-bit: a state saved in a fight with a two-part enemy (a Ghost's, a Wraith's, the Ghost's attack and its "
                   "death, The Paling's pair) resumes with the heap elsewhere and plays on equal to the uninterrupted game, both "
                   "parts moving, and loads in a running game the same"),
        Suite("snapshot_warp_smoke", [PY, str(TESTS / "snapshot_warp_smoke.py")], 300,
              note="a state saved while warped (Room Browser), or while the warp's room loads, resumes in a new process as "
                   "warped: save_safe and fast travel refuse, the way back and the Circles before the warps are kept"),
        Suite("capture_pure_smoke", [PY, str(TESTS / "capture_pure_smoke.py")], 300,
              note="a screenshot does not change the game: the state hash before equals the hash after, and the game run on from a mark "
                   "equals with or without one"),
        Suite("engine_reload_smoke", [PY, str(TESTS / "engine_reload_smoke.py")], 600,
              note="64-bit: the engine library (build_boot.py --engine-library) reloads in place at a vsync: "
                   "state, pause and settings survive, a rebuilt unit takes effect, a broken library falls "
                   "back, and 120 vsyncs on the game equals one never reloaded"),
        Suite("engine_reload_render_smoke", [PY, str(TESTS / "engine_reload_render_smoke.py"), "--card", str(args.save)], 900,
              note="64-bit: the engine reloads in place with the renderer thread on (ROOD_RENDER_THREAD=2): drained and ended before the unload, "
                   "restarted after; a fight and the original menu equal a run without the reload in state and picture, an engine edit shows, 10 reloads in a row"),
        *([Suite("photo_engine_reload_smoke", [PY, str(TESTS / "photo_foundation_smoke.py"), "--card", str(args.save),
                       "--engine-reload"], 400,
                 note="64-bit: the photo mode foundation on the split build, then an engine reload while a plugin "
                      "holds the pause, camera, hidden layers, post and input: all given back, the moment kept")]
          if args.save.exists() else []),
        Suite("engine_rewind_smoke", [PY, str(TESTS / "engine_rewind_smoke.py"), "--card", str(args.save)], 600,
              note="64-bit split host: no reload, one mark and two rewind/600-frame GPU replays are byte exact",
              sources=[ROOT / "pc/src/render_state.c", ROOT / "pc/src/render.c",
                       ROOT / "pc/tools/engine_boundary.py", ROOT / "pc/tools/build_boot.py"]),
        Suite("zig_hotswap_smoke", [PY, str(TESTS / "zig_hotswap_smoke.py"), "--card", str(args.save)], 900,
              note="64-bit Linux: edited private Zig battle source rebuilt/reloaded in one PID; paused state "
                   "unchanged, shadow names the wrong field/frame, clean restore and running reload",
              sources=[ROOT / "pc/tools/game_lib.py", ROOT / "game/battle/root.zig",
                       ROOT / "game/common/route.zig", ROOT / "pc/src/game_host.inc"]),
        Suite("rpc_smoke", [PY, str(TESTS / "rpc_smoke.py")], 180),
        Suite("layout_smoke", [PY, str(TESTS / "layout_smoke.py")], 180,
              note="the layout table (memory lane S2): RPC field/symbol_info name state by path, agree with the generator",
              sources=[ROOT / "pc/tools/layout_table.py", ROOT / "pc/src/dev_layout.c"]),
        Suite("rpc_tcp_token_smoke", [PY, str(TESTS / "rpc_tcp_token_smoke.py")], 180,
              note="TCP RPC with a token: refused without it, with a wrong one, HTTP lines; never logged"),
        Suite("lua_smoke", [PY, str(TESTS / "lua_smoke.py")], 300,
              note="plugins in one game: every Lua test (rood.test), runaway and failing scripts stopped "
                   "within their budgets, sandbox, capabilities, hot reload, settings from Lua"),
        Suite("lua_stub_test", [PY, str(TESTS / "lua_stub_test.py")], 180,
              note="the editor's type stub (pc/docs/lua) names exactly what the game binds into rood: a plugin with every "
                   "capability walks the real table, every name and type must match the stub, and the HUD kinds the source's",
              sources=[*sorted((ROOT / "pc/docs/lua").glob("*.lua")), ROOT / "pc/src/hud/hud_elements.cpp"]),
        Suite("gi_smoke", [PY, str(TESTS / "gi_smoke.py")], 300),
        Suite("rt_camera_smoke", [PY, str(TESTS / "rt_camera_smoke.py")], 300,
              note="ray-traced surfaces follow the picture's camera (Vulkan)"),
        Suite("renderer_readback_smoke", [PY, str(TESTS / "renderer_readback_smoke.py")], 300,
              note="read-backs asked from the game thread (gi_dump, gi_probe) run on the renderer thread: 200 while it draws (Vulkan)"),
        Suite("nrd_smoke", [PY, str(TESTS / "nrd_smoke.py")], 300,
              note="NVIDIA NRD denoises the indirect light (Vulkan built with NRD)"),
        Suite("window_light_shadow_smoke", [PY, str(TESTS / "window_light_shadow_smoke.py")], 600,
              note="the shipped window lights (City Walls East, aperture model) brighten the floor, and shadow toggles change the crates' crop",
              sources=[ROOT / "pc/assets/emissive/catalog.json", ROOT / "lighting/default/generated/zone28_room14.txt",
                       ROOT / "pc/src/lights.cpp", ROOT / "pc/src/window_pattern.h", ROOT / "pc/shaders/vulkan/window_pattern.glsl",
                       ROOT / "pc/shaders/vulkan/rt_lights.glsl", ROOT / "pc/shaders/vulkan/rt_paths.glsl"]),
        Suite("gi_repeat_smoke", [PY, str(TESTS / "gi_repeat_smoke.py")], 600,
              note="a paused game redrawn many times keeps its path-traced picture (the GI target is bit-identical); with the radiance cache on, a story scene traces the same in two runs",
              sources=[ROOT / "pc/shaders/vulkan/rt_cache.glsl", ROOT / "pc/shaders/vulkan/rt_cache_resolve.comp",
                       ROOT / "pc/shaders/vulkan/rt_cache_update.comp"]),
        *([Suite("vk_validation_menu_smoke", [PY, str(TESTS / "vk_validation_menu_smoke.py"), "--card", str(args.save)], 600,
                 note="battle menus opened and closed, an effect load and a rewound save state under the Vulkan validation layer "
                      "(synchronization validation, GI on): no validation message (issue 31, device lost on AMD)")]
          if args.save.exists() else []),
        Suite("probe_gi_smoke", [PY, str(TESTS / "probe_gi_smoke.py")], 600,
              note="probe GI: converges, energy vs path traced, stable, no wall leak, light/room changes"),
        Suite("hw_calls_smoke", [PY, str(TESTS / "hw_calls_smoke.py")], 300,
              note="every game-side request into the renderer (hw_calls.c) has a definition and answers, in render_thread 0, 1 and 2"),
        Suite("interpolation_smoke", [PY, str(TESTS / "interpolation_smoke.py")], 180,
              note="interpolated frames move the camera (opening pan)"),
        Suite("vertex_jitter_smoke", [PY, str(TESTS / "vertex_jitter_smoke.py")], 400,
              note="vertex positions are smooth: the opening pan's vertex paths, the camera and the room groups' origins with vertex_snap 0 against the PS1's whole-unit snapping (vertex_snap 1)"),
        *([Suite("vertex_seams_smoke", [PY, str(TESTS / "vertex_seams_smoke.py"), "--card", str(args.save)], 600,
                 note="no seams between a room's polygons at 4x without vertex snapping (depth view gap pixels, three rooms)")]
          if args.save.exists() else []),
        *([Suite("render_thread_room_smoke", [PY, str(TESTS / "render_thread_room_smoke.py"), "--card", str(args.save)], 600,
                 note="async Vulkan through the title idle cutscene, a door and a native save/load, with present guards"),
           Suite("render_thread_room_fatal_smoke",
                 [PY, str(TESTS / "render_thread_room_smoke.py"), "--card", str(args.save), "--fatal-guards"], 600,
                 note="the same async room route with fatal renderer ownership guards")]
          if args.save.exists() and args.renderer == "vulkan" else []),
        Suite("render_thread_tsan", [PY, str(TESTS / "render_thread_tsan.py")], 300,
              note="the renderer thread's mailbox under ThreadSanitizer, lockstep and async (order, copies, calls, drains)"),
        Suite("glyph_worker_tsan", [PY, str(TESTS / "glyph_worker_tsan.py")], 600,
              note="ui_text's glyph worker under ThreadSanitizer with real fields: the bytes a first use makes, replaced lists dropped, whole lists, a prompt stop"),
        Suite("render_exit_smoke", [PY, str(TESTS / "render_exit_smoke.py")], 300,
              note="every way the game ends with the renderer thread on (quit, exit(), SIGTERM/SIGINT/SIGHUP, a fatal signal): ends at once, thread stopped where the process tears down, no hang"),
        Suite("stack_selftest_smoke", [PY, str(TESTS / "stack_selftest_smoke.py")], 180,
              note="the present-thread stack switch (context code) runs and returns"),
        Suite("present_pacing_smoke", [PY, str(TESTS / "present_pacing_smoke.py")], 600,
              note="present_pacing display/classic: phase-locked images per field at 60/90/140 Hz and VRR"),
        Suite("vsync_row_smoke", [PY, str(TESTS / "vsync_row_smoke.py")], 300,
              note="vsync held on under display pacing (choice kept), really off under classic pacing; present mode FIFO / mailbox"),
        Suite("present_canary_smoke", [PY, str(TESTS / "present_canary_smoke.py")], 900,
              note="scramble canary: the presenter reads only the frame header, not live game state"),
        Suite("render_jitter_smoke", [PY, str(TESTS / "render_jitter_smoke.py")], 1500,
              note="renderer-thread readiness: the same pictures under render jitter (3 routes x 3 seeds)"),
        *([Suite("interp_menu_2d_smoke", [PY, str(TESTS / "interp_menu_2d_smoke.py"), "--card", str(args.save)],
                 600, note="16:9, interpolation on (present_rate 1 and 3): original Status, Equip affinity "
                           "and card list in-between images keep the game's 2D (no stray glyphs or lines, no "
                           "double-blended title; issues #8, #14); the title's card screen leaves no bars in the "
                           "view's sides")]
          if args.save.exists() else []),
        Suite("animation_smoke", [PY, str(TESTS / "animation_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 300,
              note="character in-betweens: held poses, fast rotations, weapons in hand"),
        Suite("movie_smoke", [PY, str(TESTS / "movie_smoke.py")], 300),
        Suite("movie_resume_smoke", [PY, str(TESTS / "movie_resume_smoke.py")], 600),
        Suite("stream_smoke", [PY, str(TESTS / "stream_smoke.py"), "--card", str(args.save)], 300,
              note="the intro movie (TITLE.STR) and the ending's XA (ENDING.XA) through the catalog: pictures and sound, "
                   "the same from the image, the tree (ROOD_ASSETS=files) and with no image (ROOD_DISC=a missing file)"),
        Suite("skip_intro_smoke", [PY, str(TESTS / "skip_intro_smoke.py")], 300,
              note="skip_intro 1: straight to the title (no logos, no movie), same title; off = the original start"),
        Suite("verify_args_test", [PY, str(TESTS / "verify_args_test.py")], 60, binary=None,
              sources=[ROOT / "pc/tools/verify.sh"],
              note="verify.sh: its lanes' steps, changed revisions stay separate from null suite patterns"),
        Suite("gpu_memory_check_test", [PY, str(TESTS / "gpu_memory_check_test.py")], 60, binary=None, gpu=False,
              note="a test game's own failed Vulkan allocation (the graphics card out of memory) fails its suite with a last "
                   "line saying so (rood_rpc's check, run.py's look at every log of a suite); a resumed game's saved log is "
                   "not its own"),
        Suite("run_outcome_test", [PY, str(TESTS / "run_outcome_test.py")], 60, binary=None, gpu=False,
              note="run.py: a skip is counted and named, and a named suite's skip fails the run"),
        Suite("affected_test", [PY, str(TESTS / "affected_test.py")], 120, binary=None,
              sources=[TESTS / "affected.toml"],
              note="--changed: tracked files only, tool folders ignored, no full-suite fallback, the quick "
                   "lane per renderer, recent merges select tens of suites"),
        Suite("build_noop_test", [PY, str(TESTS / "build_noop_test.py")], 120, binary=None,
              note="build_boot.py: a second build with nothing changed does nothing (< 2 s); the build "
                   "stamp and object cache notice edits, reverts, new files and option changes"),
        Suite("replace_file_test", [PY, str(TESTS / "replace_file_test.py")], 300, binary=None,
              note="saves replace their file again and again (pc_replace_file), natively and as a "
                   "Windows build under Wine when installed"),
        Suite("windows_smoke", [PY, str(TESTS / "windows_smoke.py"), "--card", str(args.save)], 400,
              note="the Windows build (pc/build/win64/rood.exe) under Wine, no display or sound: the title, the save's room, a "
                   "walk, status 0; the RPC's readings, a plugin's player and the pictures equal the Linux build's; "
                   "skipped without Wine or a Windows build as new as the sources",
              sources=[ROOT / "pc/tools/shared_cache.py"]),
        Suite("window_smoke", [PY, str(TESTS / "window_smoke.py")], 180, binary="rood_boot",
              note="X11 events on Xvfb"),
        Suite("focus_pause_smoke", [PY, str(TESTS / "focus_pause_smoke.py")], 300,
              note="a window told it lost the focus holds the game (vsync and battle frame stand, still presenting; "
                   "no key reaches it) and runs on from the same vsync; pause_unfocused 0 and test windows never hold"),
        Suite("host_pump_stall_smoke", [PY, str(TESTS / "host_pump_stall_smoke.py")], 300,
              note="the window's event pump held 80 ms every 5 pumps: no paced field starts more than 40 ms late "
                   "(the pump runs on the window thread, not the game's: T1 W1)"),
        Suite("rpc_io_stall_smoke", [PY, str(TESTS / "rpc_io_stall_smoke.py")], 300,
              note="the RPC's socket work held 80 ms every 3 reads, a client that never reads its replies, another that sends "
                   "half a line: no paced field starts more than 40 ms late (the socket work runs on the RPC thread: T1 W2)"),
        Suite("rpc_host_stall_smoke", [PY, str(TESTS / "rpc_host_stall_smoke.py")], 300,
              note="a host request (symbols) held 80 ms each, asked for again and again: no paced field starts more than 40 ms "
                   "late (host methods are answered on the RPC thread: T1 W3); the method table and the boundary's handlers agree"),
        Suite("field_lateness_smoke", [PY, str(TESTS / "field_lateness_smoke.py")], 300,
              note="the game's clock counts every paced field: none late after the game is held between steps, and every one "
                   "late when the game thread takes 25 ms a field (T1 W6)"),
        Suite("plugin_thread_smoke", [PY, str(TESTS / "plugin_thread_smoke.py"), "--card", str(args.save)], 600,
              note="plugins' ticks on the plugin thread (T1 W4): a 10 ms tick beside 8 ms of the game's own a field leaves "
                   "paced fields on time, a 40 ms one makes the game wait and is named for it; a ticking plugin's trace and the game's state the same whether its "
                   "ticks take no time or a random 0..30 ms"),
        Suite("opening_smoke", [PY, str(TESTS / "opening_smoke.py")], 120),
        Suite("scene_smoke", [PY, str(TESTS / "scene_smoke.py")], 300,
              note="the title's idle cutscene presented: a lit 3D scene and dialogue bubbles in the presented picture"),
        *([Suite("editor_cutaway_smoke", [PY, str(TESTS / "editor_cutaway_smoke.py"), "--card", str(args.save)], 300,
                 note="free camera sees into the save room; game camera unchanged"),
            Suite("editor_undo_smoke", [PY, str(TESTS / "editor_undo_smoke.py"), "--card", str(args.save)], 300,
                  note="undo/redo transactions (actors, glows, groups), Delete, no shortcuts while typing"),
            Suite("editor_selection_smoke", [PY, str(TESTS / "editor_selection_smoke.py"), "--card", str(args.save)],
                  420, note="editor selection: RPC, clicks (lights, actors, glows, fog volumes by ray), Shift/Ctrl, "
                            "box select, Outliner scroll, Details follows, hide/isolate, copy/paste/duplicate, "
                            "delete, F"),
            Suite("editor_schema_smoke", [PY, str(TESTS / "editor_schema_smoke.py"), "--card", str(args.save)], 300,
                  note="property schema: lint, RPC get/set/reset per kind (lights, actors, fog presets), Details drawn "
                       "from it (categories, search, lock, reset arrow), the value ladder (middle-drag, Esc)"),
            Suite("editor_transform_smoke", [PY, str(TESTS / "editor_transform_smoke.py"), "--card", str(args.save)],
                  300, note="W/E/R and World/Local; R scales a light's reach or size, an actor's lights and radii, a fog "
                            "volume's size, never brightness; the scale gizmo's centre with the mouse"),
            Suite("barn_doors_smoke", [PY, str(TESTS / "barn_doors_smoke.py"), "--card", str(args.save)], 300,
                  note="light shapes in the picture: a rect's barn doors cut its spill beside it, a spot's inner cone "
                       "sets its edge (OpenGL; Vulkan with --arch 64 --renderer vulkan)"),
            Suite("editor_handles_smoke", [PY, str(TESTS / "editor_handles_smoke.py"), "--card", str(args.save)], 600,
                  note="viewport handles (mouse drags): each changes one field, Ctrl fine, Shift snap, Esc, one undo "
                       "step, hidden while flying; point/spot/rect/sun handles; the colour popover and eyedropper"),
            Suite("emissive_tools_smoke", [PY, str(TESTS / "emissive_tools_smoke.py"), "--card", str(args.save)],
                  300, note="emissive pixel tools in a scratch user layer: pencil, eraser, connected fill, colour "
                            "selection, undo/redo and unknown metadata/rect_light save-reload round trips"),
            Suite("emissive_entries_smoke", [PY, str(TESTS / "emissive_entries_smoke.py"), "--card", str(args.save)],
                  300, note="emissive entries: Duplicate and Delete (a confirm first) by RPC and the panel, one undo step "
                            "each, undo and redo; the texture view: wheel zoom about the pointer's texel, middle-drag "
                            "pan, Fit, hover readout, rect drags and brush dabs on the right texels at any zoom"),
            Suite("editor_library_smoke", [PY, str(TESTS / "editor_library_smoke.py"), "--card", str(args.save)], 600,
                  note="the library: sources, filters, favourites, thumbnails (deterministic, cached), drops on a floor "
                       "and a wall per kind (one undo step, selected), a real drag from a tile, the panel's views, "
                       "Save as prefab round trips (lights, an actor, a fog volume)"),
            Suite("facing_cutaway_smoke", [PY, str(TESTS / "facing_cutaway_smoke.py"), "--card", str(args.save)], 300,
                  note="game camera cutaway walls: native = packet path at 8 yaws, during turns (save room, room 13); the "
                       "cutaway angle (45 the game's mask, 30/15/0 the model's narrower cut, also while turning)"),
            Suite("camera_stick_smoke", [PY, str(TESTS / "camera_stick_smoke.py"), "--card", str(args.save)], 300,
                  note="right-stick camera: continuous yaw, facing masks, L1/R1, zoom limits, walls, R3, "
                       "first-person/targeting, RT camera (Vulkan), opening's scripted camera unchanged"),
            Suite("camera_stick_menus_smoke", [PY, str(TESTS / "camera_stick_menus_smoke.py"), "--card",
                                               str(args.save)], 300,
                  note="right-stick camera in menus over the scene (command, chest; classic and modern): turns, "
                       "game state as without; full-screen menus and camera_stick_menus none: nothing"),
            Suite("analog_move_smoke", [PY, str(TESTS / "analog_move_smoke.py"), "--card", str(args.save)], 300,
                  note="analog movement (stick angle, walk/run, dead zone; off: unchanged) and rumble (actuator "
                       "bytes to the host motors, strength)"),
            Suite("actor_subunit_smoke", [PY, str(TESTS / "actor_subunit_smoke.py"), "--card", str(args.save)], 300,
                  note="characters move smoothly: the fraction of a unit the game's whole-unit position loses (a slow walk's 0, 0, 1 steps) is "
                       "kept beside it and the actor drawn there, never a unit from the game's position; vertex_snap 1 and warps and rewinds as before"),
            Suite("analog_angle_smoke", [PY, str(TESTS / "analog_angle_smoke.py"), "--card", str(args.save)], 300,
                  note="analog movement at odd angles: displacement and facing follow the stick (70, 110, 160, "
                       "200 degrees) to 1.5 degrees (the step's lost fraction carried), walls slide; screenshots"),
            Suite("analog_pace_smoke", [PY, str(TESTS / "analog_pace_smoke.py"), "--card", str(args.save)], 300,
                  note="analog speed by pressure at 30/60/100%, the stride's rate follows it (feet do not slide), "
                       "analog_anim_rate 0 and analog_pace 0 as the original, curve, floor, deterministic"),
            Suite("analog_turn_smoke", [PY, str(TESTS / "analog_turn_smoke.py"), "--card", str(args.save)], 300,
                  note="his turn takes the same time at 30%, 60% and 100% of the stick (only the stride's frame is gated by its pace)"),
            Suite("analog_corner_smoke", [PY, str(TESTS / "analog_corner_smoke.py"), "--card", str(args.save)], 300,
                  note="a stick pressed into stair-stepped walls at odd headings does not ratchet: no back-and-forth over "
                       "120 game frames (Snowfly Forest 290-320 degrees and three more rooms)"),
            Suite("ledge_grab_smoke", [PY, str(TESTS / "ledge_grab_smoke.py"), "--card", str(args.save)], 300,
                  note="a stick's running jump reaches a ledge as the D-pad's does: Forest River's rocks to its banks, five "
                       "distances each, every jump ends on the bank with either input (issue 80)"),
            Suite("input_latency_smoke", [PY, str(TESTS / "input_latency_smoke.py"), "--card", str(args.save)], 300,
                  note="a key press from SDL's queue to the screen at 60 and 144 Hz (simulated, real time): every probe seen, the "
                       "window thread quick, the frame on the next field's first vblank, read before/after the wait, a pump stall seen"),
            Suite("input_replay_stick_smoke", [PY, str(TESTS / "input_replay_stick_smoke.py"), "--card", str(args.save)], 300,
                  note="an input recording keeps the left stick (L lines): Forest River, a stick walk at off-D-pad angles "
                       "and the stick jump recorded, rewound and replayed: position and facing equal at every vsync"),
            Suite("pose_blend_smoke", [PY, str(TESTS / "pose_blend_smoke.py"), "--card", str(args.save)], 300,
                  note="anim_blend: Ashley's slowed stride (30% stick) is drawn between its ticks: a new pose on every "
                       "image, bones keep their length, game state bit-identical on and off, a full push unchanged"),
            Suite("analog_interact_smoke", [PY, str(TESTS / "analog_interact_smoke.py"), "--card", str(args.save)],
                  300, note="interaction's tile direction holds past the 45 degree boundary (analog_hysteresis); the "
                            "D-pad, hysteresis 0 and analog_move 0 are the original's rounding"),
            Suite("enemy_free_angle_smoke", [PY, str(TESTS / "enemy_free_angle_smoke.py"), "--card", str(args.save)],
                  300, note="enemy_free_angle on/off: an enemy's free-angle steps carry their lost fraction (exact "
                            "heading); off is the original's truncated steps"),
            Suite("analog_sweep_smoke", [PY, str(TESTS / "analog_sweep_smoke.py"), "--card", str(args.save)], 600,
                  note="odd-angle sweep (13, 37, 52, 77 degrees) in rooms with walls, doors, stairs, ledges: no "
                       "stuck, jitter, fall or clip"),
            Suite("camera_options_smoke", [PY, str(TESTS / "camera_options_smoke.py"), "--card", str(args.save)],
                  300, note="map panning and first-person up/down inversions off and on; the right stick looks "
                            "around in first person; R3 leaves it"),
            Suite("editor_snap_smoke", [PY, str(TESTS / "editor_snap_smoke.py"), "--card", str(args.save)], 300,
                  note="editor overlays (edges, points) and point/edge/surface snapping in the save room"),
            Suite("editor_roomload_smoke", [PY, str(TESTS / "editor_roomload_smoke.py"), "--card", str(args.save)],
                  600, note="editor open through room loads (warps, a walked door) stepped every vsync: its room "
                            "groups are the loaded block's or none (never a freed one), no crash"),
            Suite("editor_roomload_auto_smoke", [PY, str(TESTS / "editor_roomload_smoke.py"), "--card", str(args.save), "--load-screen", "auto"],
                  600, note="the same with the default load_screen auto: a room change is one load, no vsync presented between the "
                            "freed block and the new one (no 'loading' or unloaded sample, the block changes between two vsyncs)"),
            Suite("editor_shell_smoke", [PY, str(TESTS / "editor_shell_smoke.py"), "--card", str(args.save)], 600,
                  note="editor shell: docking, the game picture as the Game panel (picking through it), the default "
                       "layout and Reset layout, the command registry and palette (Ctrl+Shift+P), plugin windows and "
                       "commands (rood.dev.window / command), the editor closed gives the picture the window back",
                  sources=[TESTS / "editor_shell_smoke.py", ROOT / "pc/src/editor_shell.cpp",
                           ROOT / "pc/src/editor_commands.cpp", TESTS / "lua/plugins/test.shell/main.lua"]),
            Suite("editor_inspect_smoke", [PY, str(TESTS / "editor_inspect_smoke.py"), "--card", str(args.save)], 600,
                  note="click-to-inspect: a click on a room surface or a drawn model selects it (kinds surface / "
                       "model), Details describes it (mesh, texture, palette, material entry and layer, shader), the "
                       "Outliner lists it, where-used names its rooms with Go, view modes by name set and restore",
                  sources=[TESTS / "editor_inspect_smoke.py", ROOT / "pc/src/editor_inspect.cpp",
                           ROOT / "pc/src/editor_scene.cpp", ROOT / "pc/shaders/vulkan/scaled.frag"]),
            Suite("material_instances_smoke", [PY, str(TESTS / "material_instances_smoke.py"), "--card", str(args.save)], 600,
                  note="master materials and instances: a format-1 layer read as instances (presets roots, entries "
                       "their children) resolving as the old reader, migrated and read back the same, parents and "
                       "reset to parent, assignment to the selection, the Materials and preview panels, the Keep "
                       "byte-identical on the migrated layer, a 20-step drag (every frame, no file read), the preview "
                       "lit like the room with the relief (the same digests on GL and Vulkan)",
                  sources=[TESTS / "material_instances_smoke.py", ROOT / "pc/src/materials.cpp",
                           ROOT / "pc/src/material_instances.cpp", ROOT / "pc/src/material_preview.cpp",
                           ROOT / "pc/assets/materials/masters/standard_surface.json"]),
            Suite("material_object_smoke", [PY, str(TESTS / "material_object_smoke.py"), "--card", str(args.save)], 300,
                  note="materials by object: the pick names its room group and polygon, an instance assigned to the "
                       "selection's object (this texture, all of its textures, one polygon) applies to that object "
                       "only, the file keeps `object`, groups without a room are refused",
                  sources=[TESTS / "material_object_smoke.py", ROOT / "pc/src/materials.cpp",
                           ROOT / "pc/src/material_instances.cpp", ROOT / "pc/src/material_editor.cpp"]),
            Suite("weapon_held_smoke", [PY, str(TESTS / "weapon_held_smoke.py"), "--card", str(args.save)], 600,
                  note="the shipped weapon materials apply in play: the card's weapon and shield in battle mode, then a Short Sword and a Tower Shield in "
                       "Hagane (the weapon slots' swap) carry variants of the shipped entries, and the model studio gives the same model and palette keys",
                  sources=[TESTS / "weapon_held_smoke.py", ROOT / "pc/src/model_key.c", ROOT / "pc/src/emissive.cpp", ROOT / "pc/src/studio.cpp",
                           ROOT / "pc/src/actor_prepare.c", ROOT / "pc/tools/weapon_materials.py", ROOT / "pc/assets/materials/catalog.json"]),
            Suite("paint_roundtrip_smoke", [PY, str(TESTS / "paint_roundtrip_smoke.py"), "--card", str(args.save)], 900,
                  note="the paint round trip: the room as a glTF per object, imported unpainted writes nothing, one texel painted metal lands "
                       "on one object, painting while the game runs shows without a reload, maps found by name",
                  sources=[TESTS / "paint_roundtrip_smoke.py", ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/room_blender.py",
                           ROOT / "pc/src/materials.cpp", ROOT / "pc/src/render.c"]),
            Suite("aseprite_smoke", [PY, str(TESTS / "aseprite_smoke.py"), "--card", str(args.save)], 900,
                  note="Aseprite painting reaches the running game: a saved .aseprite imported by watch changes the picture, strokes over "
                       "the WebSocket bridge change it with no file written (latency measured), erasing resets",
                  sources=[TESTS / "aseprite_smoke.py", ROOT / "pc/tools/paint_live.py", ROOT / "pc/tools/paint_roundtrip.py",
                           ROOT / "pc/tools/paint_channels.py", ROOT / "pc/tools/aseprite/channels.json", ROOT / "pc/tools/miniws.py", ROOT / "pc/src/materials.cpp", ROOT / "pc/src/material_editor.cpp"]),
            Suite("model_blender_smoke", [PY, str(TESTS / "model_blender_smoke.py"), "--card", str(args.save)], 600,
                  note="a model through Blender and back: Ashley's glTF opens in Blender (one mesh, welded, outward, UVs in the atlas), the "
                       "bake and import make his textures' maps in the folder of his model, and they change his picture in the game",
                  sources=[TESTS / "model_blender_smoke.py", ROOT / "pc/tools/model_blender.py", ROOT / "pc/tools/room_blender.py",
                           ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/blender/check_gltf.py", ROOT / "pc/tools/blender/bake_room.py"]),
            Suite("material_graph_smoke", [PY, str(TESTS / "material_graph_smoke.py"), "--card", str(args.save)], 600,
                  note="node material graphs: the node library and generation (RPC material_graph), the standard "
                       "surface as a graph byte-identical in the Keep (Vulkan), a tint graph live through the hot "
                       "reload, a broken graph kept out, a promoted knob set per instance, slider-speed values "
                       "(knobs and parameters from the values table: the next frame, no reload), colour "
                       "parameters, the game time (Pulse; held while paused, the same in every photo render), "
                       "the Lua editor",
                  sources=[TESTS / "material_graph_smoke.py", ROOT / "pc/src/material_graph.cpp",
                           ROOT / "pc/src/vk_render.inc", ROOT / "pc/src/materials.cpp",
                           ROOT / "pc/src/material_instances.cpp", ROOT / "pc/assets/materials/nodes/pulse.json",
                           ROOT / "pc/shaders/vulkan/material_graph.glsl", ROOT / "pc/shaders/vulkan/native_frag.glsl",
                           ROOT / "pc/plugins/rood.material_graph/main.lua"]),
            Suite("room_browser_smoke", [PY, str(TESTS / "room_browser_smoke.py"), "--card", str(args.save)], 300,
                  note="Room Browser: rooms from the disc, warps across zones and back; lighting layers in the game"),
            Suite("room_entry_sound_smoke", [PY, str(TESTS / "room_entry_sound_smoke.py"), "--card", str(args.save)],
                  300, note="fresh warps (scripts, enemies) to 15/0 and 48/3: entry sounds slide an auto-pan depth "
                            "with no auto-pan wave (read through guest RAM 0), no crash"),
            Suite("absent_actor_smoke", [PY, str(TESTS / "absent_actor_smoke.py"), "--card", str(args.save)], 900,
                  note="rooms entered out of the story's order: a scene whose boss isn't there ends, says so in the log and leaves the doors open"),
            Suite("determinism_smoke", [PY, str(TESTS / "determinism_smoke.py"), "--card", str(args.save)], 900,
                  note="the same warp (room_goto hold) and steps, four times through five rooms under CPU load: every step's game state hash is identical"),
            Suite("route_continuation_smoke", [PY, str(TESTS / "route_continuation_smoke.py"), "--card",
                                               str(args.save)], 300,
                  note="enemies holding a room link (gate) continue their route (L800DF8A4) in zone 9 room 5"),
            Suite("platform_shadow_smoke", [PY, str(TESTS / "platform_shadow_smoke.py"), "--card", str(args.save)],
                  300, note="a moving platform's square shadow (Rue Vermillion, zone 32 room 3) darkens the water "
                            "under it like the packet path, not black"),
            Suite("platform_tint_smoke", [PY, str(TESTS / "platform_tint_smoke.py"), "--card", str(args.save)],
                  240, note="a moving platform's frozen tint (red and green swapped) reaches the raster draw and the "
                            "ray-traced scene, writes no polygons and survives a save state"),
            Suite("room_mover_motion_smoke", [PY, str(TESTS / "room_mover_motion_smoke.py"), "--card", str(args.save)],
                  300, note="the room's moving groups (a platform, a door, a script's object) are where the raster draw has "
                            "them in the path tracer, with their motion, and none once they stop"),
            Suite("room_group_follow_smoke", [PY, str(TESTS / "room_group_follow_smoke.py"), "--card", str(args.save)],
                  240, note="a moving room group's captured triangles follow its record through a full travel (what the "
                            "shadow maps and the probe field draw it with)"),
            Suite("two_model_enemy_smoke", [PY, str(TESTS / "two_model_enemy_smoke.py"), "--card", str(args.save)],
                  300, note="a Ghost (two-model enemy, zone 13 room 4) through _zoneContext.zndEnemies; leaving a "
                            "room frees its spawn table (game heap steady); the LP64 import aliases"),
            Suite("ending_smoke", [PY, str(TESTS / "ending_smoke.py"), "--card", str(args.save)], 300,
                  note="ENDING.PRG twice from the save: credits, skip, MISSION COMPLETE rank screen, title"),
            Suite("end_screen_close_smoke", [PY, str(TESTS / "end_screen_close_smoke.py"), "--card", str(args.save)], 300,
                  note="every screen of MENUF opens and closes naming only placed images, the ending's heal bonus (no picture) too"),
            Suite("light_actors_smoke", [PY, str(TESTS / "light_actors_smoke.py"), "--card", str(args.save)], 300,
                  note="Place Actors drag and drop, light actor prefabs, overrides, flicker, glow links (save room)"),
            Suite("fixture_lighting_smoke", [PY, str(TESTS / "fixture_lighting_smoke.py"), "--card", str(args.save)],
                  600, note="generated fixture lights: types, lit, shadow exclusion, glow links, suppressed glows, "
                            "live type edits, catalog save, regenerate (zone 9)"),
            Suite("sky_smoke", [PY, str(TESTS / "sky_smoke.py"), "--card", str(args.save)], 300,
                  note="sun and sky: roofed room unchanged, outdoor room's generated sun shadows and sky fill, "
                       "energy, NRD, probes, shadow-map fallback, save/load, generated tags stable"),
            Suite("game_sky_smoke", [PY, str(TESTS / "game_sky_smoke.py"), "--card", str(args.save)], 300,
                  note="the sky's light from the game's own sky: the town's sphere, the forest's backdrop, "
                       "source game/manual, game_scale, save; a roofed room and a black-sky room unchanged"),
            Suite("sky_native_smoke", [PY, str(TESTS / "sky_native_smoke.py"), "--card", str(args.save)], 1800,
                  note="the sky is the renderer's: one draw item a frame, the RPC's kind and colours, runs agree, the dome's tuning shows "
                       "in the free camera's pictures (sphere) and not in the flat backdrop's; --against a recording: pixel-identical"),
            Suite("weather_native_smoke", [PY, str(TESTS / "weather_native_smoke.py"), "--card", str(args.save)], 1800,
                  note="the weather is the renderer's: Snowfly's sparkles are one draw item a frame, the opening's rain and forced rain, snow and streaks are weather items the renderer projects, the RPC's counts, runs agree, "
                       "weather_density / size / brightness change the pictures and the defaults do not; --against a recording: pixel-identical"),
            Suite("trail_edge_smoke", [PY, str(TESTS / "trail_edge_smoke.py"), "--card", str(args.save)], 600,
                  note="a weapon's trail stands in the world with its newest edge on the drawn blade: a Break Art with two weapons, a turned view, the display rate, "
                       "after a rewind and a loaded state; vertex_snap draws the game's quads"),
            Suite("prims_native_smoke", [PY, str(TESTS / "prims_native_smoke.py"), "--card", str(args.save)], 1800,
                  note="the effect plugins' items are primitives: the casts' census sees prim items and the RPC prims names patches and batches, effect_brightness changes the cast's "
                       "picture and its default draws the first one again, rood.effects retains a ring drawn in the battle and drops it on remove and on unload"),
            Suite("effects_world_smoke", [PY, str(TESTS / "effects_world_smoke.py"), "--card", str(args.save)], 1800,
                  note="a spell's rings and surfaces are world-space polygons of an effects list: the casts' patches are native, a free camera draws them where its view puts them (turned, moved, "
                       "gone when turned away), the replay between two game frames blends them"),
            Suite("effects_world_attached_smoke", [PY, str(TESTS / "effects_world_smoke.py"), "--card", str(args.save), "--spell", "100"], 1800,
                  note="the same for a spell drawn in an actor's space (the 0x20000 flag, spell 100): the patches are native and attached, a free camera draws them where its view puts them (turned, moved, "
                       "gone when turned away), the replay between two game frames blends them"),
            Suite("effects_stage_native_smoke", [PY, str(TESTS / "effects_stage_native_smoke.py"), "--card", str(args.save)], 1800,
                  note="spell 122's trails and spell 98's particle ribbons, 4:3 and widescreen: every staged batch is drawn from an effects list as ribbons the renderer builds "
                       "from samples in the world, and the effect is in the pictures; --against a recording of the build before: within a one-pixel shift"),
            Suite("effects_particles_native_smoke", [PY, str(TESTS / "effects_particles_native_smoke.py"), "--card", str(args.save)], 1800,
                  note="Blasphemous Howl's ring, a particle node on the game's front layer, 4:3 and widescreen: the fixed layers' nodes are native sprites and none is left "
                       "to the game's draw items; --against a recording of the build before: within a one-pixel shift"),
            Suite("actor_action_smoke", [PY, str(TESTS / "actor_action_smoke.py"), "--card", str(args.save)], 1800,
                  note="the action driver's actor actions: a Hellhound's Fire Breath from its own ability entry plays to its end, Bloody Sin by an enemy "
                       "that does not carry it starts and the game runs on, the action table's unused slots (166, 183) are refused, saying why"),
            Suite("effects_native_census_smoke", [PY, str(TESTS / "effects_native_census_smoke.py")], 3600,
                  note="every spell and the room's enemies' abilities, played through the action driver: none leaves a patch or a staged batch on the screen path (its native ones equal its made)"),
            Suite("weather_box_smoke", [PY, str(TESTS / "weather_box_smoke.py"), "--card", str(args.save)], 1800,
                  note="the box of rain, snow and streaks about a free camera (forced in Snowfly): not drawn at the game's camera, no pop at the handover, "
                       "the game's density per volume where the free camera looks, box size / density / fade at run time"),
            Suite("bubbles_native_smoke", [PY, str(TESTS / "bubbles_native_smoke.py"), "--card", str(args.save)], 900,
                  note="the talk bubbles are the renderer's: the opening's first bubble is two draw items a box and no polygon, the RPC's boxes and cells, "
                       "runs agree, the shadow's offset / colour and the outline's colour / width change the pictures and the game's values do not; "
                       "--against a recording: pixel-identical"),
            Suite("baked_lighting_defaults_smoke", [PY, str(TESTS / "baked_lighting_defaults_smoke.py"), "--card", str(args.save)], 300,
                  note="room settings' defaults by class and GI method: 0.6 baked light indoors under path GI, 1.0 outdoors, "
                       "probes or off 1.0, follows a run-time switch; the room's value and the user's defaults win"),
            Suite("atmosphere_smoke", [PY, str(TESTS / "atmosphere_smoke.py"), "--card", str(args.save)], 300,
                  note="haze, ground fog, fog volumes: fog follows height, volumes keep to their bounds, save/load, "
                       "generated forest fog, the moon's shafts in the haze, steady frame to frame"),
            Suite("atmosphere_sweep", [PY, str(ROOT / "pc/tools/atmosphere_sweep.py"), "--quick", "--card",
                                       str(args.save)], 300,
                  note="atmosphere never washes out the view: town, forest, Undercity rooms at several camera "
                       "angles and toward the moon (full sweep: pc/tools/atmosphere_sweep.py)"),
            Suite("void_fog_smoke", [PY, str(TESTS / "void_fog_smoke.py"), "--card", str(args.save)], 300,
                  note="the void past cut-away walls (Undercity, zone 48 room 0) stays black with the fog and "
                       "haze on; fog still on the floor; interior/void switches; ghost walls; a volume draws"),
            Suite("fog_sim_smoke", [PY, str(TESTS / "fog_sim_smoke.py"), "--card", str(args.save)], 300,
                  note="interactive fog prototype (sim=1, off by default): Ashley clears his footprint, a wake "
                       "when walking, settles back"),
            Suite("fog_volume_smoke", [PY, str(TESTS / "fog_volume_smoke.py"), "--card", str(args.save)], 300,
                  note="fog volumes' own renderer: thick (opacity >= 0.9), its own opacity cap, depth, a light "
                       "brightens and tints it, dim grey not black in a dark room, still frames steady (haze too)"),
            Suite("particles_smoke", [PY, str(TESTS / "particles_smoke.py"), "--card", str(args.save)], 600,
                  note="particles: emitters round-trip through the lighting file; motes deterministic, counted by "
                       "Dust; Dust Off pixel-identical, shadowed motes never show, lit ones are square game pixels; "
                       "editor select/move/reset/delete; GPU/CPU cost; the town house's dust (34/0)"),
            Suite("glow_stability_smoke", [PY, str(TESTS / "glow_stability_smoke.py"), "--card", str(args.save)], 600,
                  note="save point: one steady glow, stable id, overrides persist; prologue fight: effect glows unshadowed, smooth"),
            Suite("effects_lighting_smoke", [PY, str(TESTS / "effects_lighting_smoke.py"), "--card", str(args.save)], 300,
                  note="Vulkan: effects composed over the lit picture: the save point's column adds as much at baked 0.3 as at 1.0"),
            Suite("emissive_smoke", [PY, str(TESTS / "emissive_smoke.py"), "--card", str(args.save)], 300,
                  note="emissive texels: 0 is the picture without them (pixel-identical), marked panes glow and "
                       "nothing else changes, curated entries found in their rooms, editor mask saved and "
                       "reloaded, scopes (room, surfaces, models) and show other uses, filtered masks still "
                       "lights; Vulkan: the coals light the hood (path traced), narrowed too"),
            Suite("emissive_colour_map_smoke", [PY, str(TESTS / "emissive_colour_map_smoke.py"), "--card", str(args.save)], 300,
                  note="emissive_rgb map: a half red, half blue colour map shows red and blue in the emissive view, "
                       "the CPU glow sampling agrees, wrong size refused, map_clear gives the entry's colour back"),
            Suite("material_smoke", [PY, str(TESTS / "material_smoke.py"), "--card", str(args.save)], 300,
                  note="material response: catalog layers, scopes and live edits, roughness maps painted, written "
                       "on disk, of another size; no entries or specular off is pixel-identical; Vulkan: only "
                       "material pixels change, the highlight moves with the camera; OpenGL: no response"),
            Suite("material_palette_anim_smoke", [PY, str(TESTS / "material_palette_anim_smoke.py"), "--card", str(args.save)], 300,
                  note="an animated palette (9/0's enemies) keeps its palette entry on every frame, whatever its colours; "
                       "the survey names it by its identity"),
            Suite("emissive_palette_anim_smoke", [PY, str(TESTS / "emissive_palette_anim_smoke.py"), "--card", str(args.save)], 300,
                  note="an emissive entry's palette (clut) applies through its palette's animation (9/0's enemies): the glow "
                       "stays every frame; the emissive picker names the palette by its identity"),
            Suite("material_relief_smoke", [PY, str(TESTS / "material_relief_smoke.py"), "--card", str(args.save)], 300,
                  note="the relief fades to flat where the texture is stretched: the Keep's arch side smooth, the broad "
                       "faces unchanged and still bumped; the limits are tunables"),
            Suite("relief_shade_steps_smoke", [PY, str(TESTS / "relief_shade_steps_smoke.py"), "--card", str(args.save)], 300,
                  note="the baked light's tilt under the relief (9/4's wall as rough stone) is smooth: no steps along the light's contours "
                       "from a shade target of too few bits"),
            Suite("material_height_paint_smoke", [PY, str(TESTS / "material_height_paint_smoke.py"), "--card", str(args.save)], 300,
                  note="a painted height map (RPC material map_set, what the Aseprite Height layer sends) shades as the baked one does: "
                       "a flat one is the estimate's picture, painted_texture_relief 0 makes it the whole relief, a ramp painted equals the "
                       "same ramp baked at each share, a column of texels changes only its own pixels, map_clear takes it away",
                  sources=[TESTS / "material_height_paint_smoke.py", ROOT / "pc/src/emissive.cpp", ROOT / "pc/src/materials.cpp",
                           ROOT / "pc/src/material_editor.cpp"]),
            Suite("model_key_smoke", [PY, str(TESTS / "model_key_smoke.py"), "--card", str(args.save)], 300,
                  note="a model's paint follows its content key: Ashley is named by it (pick, model_ids), the user's own Ashley paint (copied, "
                       "never written) is the same picture migrated to content keys, from the content folders alone, and through an alias line "
                       "for a legacy id that is not his (skipped without that paint)",
                  sources=[TESTS / "model_key_smoke.py", ROOT / "pc/src/model_key.c", ROOT / "pc/src/actor_native.c",
                           ROOT / "pc/src/materials.cpp", ROOT / "pc/src/emissive.cpp", ROOT / "pc/tools/paint_roundtrip.py"]),
            Suite("material_key_light_smoke", [PY, str(TESTS / "material_key_light_smoke.py"), "--card", str(args.save)], 300,
                  note="the per-room key light: its data (tunables, room settings, exterior and interior defaults), steady and "
                       "deterministic frames, off byte-identical, the walls' relief shows with the mean luminance kept"),
            Suite("material_baked_smoke", [PY, str(TESTS / "material_baked_smoke.py"), "--card", str(args.save)], 300,
                  note="the baked material layer: picked up live, under the user's maps, materials_baked off "
                       "byte-identical to no baked layer"),
            Suite("material_survey_smoke", [PY, str(TESTS / "material_survey_smoke.py"), "--card", str(args.save)], 300,
                  note="material survey: the textures in view by share, agreeing with the picker; the one-click "
                       "preset makes a texture or palette entry, live, saved and read back"),
            Suite("material_review_smoke", [PY, str(TESTS / "material_review_smoke.py"), "--card", str(args.save)], 300,
                  note="material review: proposals loaded, a palette's preset previewed in place, before / after, "
                       "tuned, highlighted; accept writes one user entry with the room list, reject recorded, the "
                       "session resumes; Go into a room with a door and one without"),
            Suite("shader_reload_smoke", [PY, str(TESTS / "shader_reload_smoke.py"), "--card", str(args.save)], 300,
                  sources=[ROOT / "pc/src/shader_reload.cpp", ROOT / "pc/src/shader_compiler.cpp",
                           ROOT / "pc/src/vk_shader_lookup.c"],
                  note="Vulkan shader hot reload: an edit shows within 3 s, an include reloads the stages that "
                       "read it, a broken stage keeps the last good one and names its line, restored is byte "
                       "exact, a save in two writes applies once, 5 reloads leak nothing, no sources: off"),
            Suite("watch_files_smoke", [PY, str(TESTS / "watch_files_smoke.py"), "--card", str(args.save)], 300,
                  sources=[ROOT / "pc/src/files_due.h", ROOT / "pc/src/shader_reload.cpp", ROOT / "pc/src/lua/lua_plugins.cpp"],
                  note="the watch_files setting: not watched, an edited plugin, emissive layer and shader do not reload until F1 opens "
                       "or the editor opens (or a Reload); watched, they do; settings.cfg always, lighting packs set there too; a missing "
                       "or bad theme is looked for once; the default 0 on Windows, 1 elsewhere"),
            Suite("save_point_glow_smoke", [PY, str(TESTS / "save_point_glow_smoke.py"), "--card", str(args.save)], 300,
                  note="standing in a save point keeps its light (its glow is the column's side); Ashley still "
                       "shadows the floor behind him (High, Ultra)")]
          if args.save.exists() else []),
        *([Suite("lighting_presets_smoke", [PY, str(TESTS / "lighting_presets_smoke.py"), "--card", str(args.save)],
                 600, note="lighting quality presets apply, render and persist; the backend's reduced form too"),
            Suite("gi_lag_smoke", [PY, str(TESTS / "gi_lag_smoke.py"), "--card", str(args.save)], 300,
                  note="a path tracer slower than the frame (ROOD_GI_SLOW): no black frame, presents go on (GL)")]
          if args.save.exists() else []),
        *([Suite("texture_animation_smoke", [PY, str(TESTS / "texture_animation_smoke.py"), "--card", str(args.save)],
                 240, note="room texture animations (the save point) play on the native room")]
          if args.save.exists() else []),
        *([Suite("widescreen_smoke", [PY, str(TESTS / "widescreen_smoke.py"), "--card", str(args.save)], 360,
                 note="16:9: fades and pictures cover the view, menu rows reach the edges, title/VKP still/map "
                      "laid out, SetDispMask black; HUD unchanged")]
          if args.save.exists() else []),
        Suite("widescreen_scene_smoke", [PY, str(TESTS / "widescreen_scene_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 420,
              note="16:9: the sky panorama and weather motes fill the view's sides (opening's manor; forest)"),
        Suite("item_frame_settings_smoke", [PY, str(TESTS / "item_frame_settings_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 600,
              note="the saved item list is the same with widescreen_layout, widescreen_scene or menu_slide off, and every item "
                   "placed as the old gated rule placed it (save room's Items, a centred name-window band, Snowfly Forest); "
                   "the layout's corner x listed as known (T6 plan)"),
        Suite("widescreen_undrawn_smoke", [PY, str(TESTS / "widescreen_undrawn_smoke.py")], 420,
              note="16:9: every pixel of the view drawn every frame through the opening (no trails); "
                   "the background sphere's old placement left the sides undrawn"),
        Suite("view_aspect_smoke", [PY, str(TESTS / "view_aspect_smoke.py")], 600,
              note="the picture takes the window's shape (view_aspect auto): 16:9, 21:9 and a tall window fill it, 21:9 holds the 16:9 picture "
                   "in its middle, narrower than 4:3 clamps to 4:3, the old widescreen key reads as 16:9"),
        Suite("view_square_smoke", [PY, str(TESTS / "view_square_smoke.py")], 600,
              note="square pixels at any shape (render thread 2, internal resolution auto): at 21:9 an internal column covers at most one window "
                   "pixel (it covered 1.44 with the height alone), 16:9 no softer, 4:3 the same picture with either setting"),
        *([Suite("save_menu_smoke", [PY, str(TESTS / "save_menu_smoke.py"), "--card", str(args.save)], 300,
                 note="DATA > LOAD slot images = disc data decode, on interpolated frames too (CLUT swaps); "
                      "16:9 save confirm rows; Game Over > LOAD without the room flickering in the side")]
          if args.save.exists() else []),
        *([Suite("save_native_smoke", [PY, str(TESTS / "save_native_smoke.py"), "--card", str(args.save)], 420,
                 note="native saves: the card is imported once (card untouched), the game Continues from it, DATA > SAVE "
                      "writes a native file, export to a card image, a second start loads the new save")]
          if args.save.exists() else []),
        *([Suite("save_picture_smoke", [PY, str(TESTS / "save_picture_smoke.py"), "--card", str(args.save)], 420,
                 note="the save list: Continue shows it without a card step; DATA > SAVE stores a picture of the room (HUD and "
                      "save point hidden) next to the JSON; a save without one still loads")]
          if args.save.exists() else []),
        *([Suite("file_cue_smoke", [PY, str(TESTS / "file_cue_smoke.py"), "--card", str(args.save)], 420,
                 note="the file screens' select and done sounds stay two cues: the done sound starts after the select sound "
                      "has ended and file_cue_extra_ms more (title Continue, DATA > SAVE, DATA > LOAD with the setting raised)")]
          if args.save.exists() else []),
        *([Suite("screen_owner_smoke", [PY, str(TESTS / "screen_owner_smoke.py"), "--card", str(args.save)], 300,
                 note="16:9: Game Over (opaque 2D over the whole 4:3 screen) clears the room from the view's sides; "
                      "a field frame with the command menu never completes a screen")]
          if args.save.exists() else []),
        Suite("scanline_sides_smoke", [PY, str(TESTS / "scanline_sides_smoke.py")], 300,
              note="16:9: the event film's scanlines (lines the width of the 4:3 screen) cover the view's sides too, "
                   "as polygons and rectangles that wide do; 4:3 unchanged"),
        Suite("ui_text_snap_smoke", [PY, str(TESTS / "ui_text_snap_smoke.py")], 300,
              note="ui_text_snap: glyphs at the window's resolution start on a whole window pixel (1080p and 1440p); "
                   "letter centroids move under a window pixel (max), 0 reproduces the unsnapped picture"),
        Suite("menu_open_scale_smoke", [PY, str(TESTS / "menu_open_scale_smoke.py")], 900,
              note="16:9 (1760x1216, the dev64 split build): the menu's emblem keeps its size through the open of a screen "
                   "(plain / original fade, classic claims; 4:3 control)"),
        Suite("camera_moving_groups_smoke", [PY, str(TESTS / "camera_moving_groups_smoke.py")], 300,
              note="the room's moving groups do not stop the camera's arms: zone 24 room 2's risen lift left no ghost that pulls the eye view in"),
        Suite("camera_stick_close_smoke", [PY, str(TESTS / "camera_stick_close_smoke.py")], 600,
              note="the follow camera does not pull out and ease back when COMMAND closes (Cross on the virtual gamepad) with the right stick's zoom away from 1"),
        Suite("camera_stick_action_smoke", [PY, str(TESTS / "camera_stick_action_smoke.py")], 2100,
              note="the right stick orbits and zooms the view drawn during an attack, a spell and a Break Art; the game's modes, camera and actors the same every vsync of the action; "
                   "back in the field the follow camera takes the turn over without a jump"),
        Suite("sound_view_smoke", [PY, str(TESTS / "sound_view_smoke.py")], 300,
              note="the sounds of an attack are panned by where their sources are in the view drawn, the action camera's and the turned stick's too; the game's random numbers are the same"),
        Suite("bone_place_smoke", [PY, str(TESTS / "bone_place_smoke.py")], 400,
              note="a carried crate stands between the hands, and effects at the bones they are attached to, whatever way the camera looks; no renderer and no view drawn is in an effect's place"),
        Suite("cast_turn_smoke", [PY, str(TESTS / "cast_turn_smoke.py")], 900,
              note="a held right stick turns the view drawn in every game frame of a spell, an item, a grimoire read first, a Break Art, a kill and its loot and the weapon "
                   "drawn, at the field's own speed; let go, the turn stays; the game the same with the stick as without"),
        Suite("action_camera_smoke", [PY, str(TESTS / "action_camera_smoke.py")], 1500,
              note="the view during actions: everyone an action concerns whole in the picture at a close, the normal and the far zoom, moved only when it must, "
                   "the lens and the player's zoom untouched; Original: the game's framing, a closer zoom let out until both fit"),
        Suite("action_view_bodies_smoke", [PY, str(TESTS / "action_view_bodies_smoke.py")], 300,
              note="an enemy's spell in the default action camera with the game's own camera past everybody and on their other side: the same bodies, weapons and "
                   "shields in the picture, solid and see-through, as when it is left alone"),
        Suite("outside_map_smoke", [PY, str(TESTS / "outside_map_smoke.py")], 900,
              note="an enemy and Ashley two tiles outside the room's map on each side, standing and walking: 200 vsyncs without a stop, a trap, "
                   "a fall or a door; Guildenstern's last fight: his charge, and back from outside by himself"),
        Suite("camera_return_smoke", [PY, str(TESTS / "camera_return_smoke.py")], 900,
              note="with the right stick's zoom in, the view after an attack and after a kill returns to the player's distance without passing it "
                   "(before: out to the game's own distance at the action's close, then back)"),
        Suite("fps_camera_smoke", [PY, str(TESTS / "fps_camera_smoke.py")], 1200,
              note="the optional first-person camera (rood.fps_camera): off, the views as before; on (its button), the view at "
                   "Ashley's eyes on his head, his head hidden and his body drawn, walking where the view looks; an attack and a "
                   "kill keep the eye at his head; menus and photo mode suspend it; in a corridor the eye never inside a wall"),
        Suite("camera_stick_sphere_smoke", [PY, str(TESTS / "camera_stick_sphere_smoke.py")], 600,
              note="the follow camera does not pull out and ease back when the targeting sphere closes (No target in range) with the right stick's zoom away from 1"),
        Suite("menu_open_slide_smoke", [PY, str(TESTS / "menu_open_slide_smoke.py")], 900,
              note="16:9 (1760x1216): ITEMS opened from COMMAND: the label and rows slide in from the view's own edges (menu_slide 1; 0: "
                   "clipped at the 4:3 screen's), the 4:3 part of every frame the 4:3 slide's, no pop at the 4:3 edge"),
        Suite("file_flash_smoke", [PY, str(TESTS / "file_flash_smoke.py")], 600,
              note="Data > LOAD: the slot's completion flash ends clean (no bright band above the file for two frames: its last step "
                   "read past the table), from two rooms, 16:9 and 4:3"),
        Suite("effect_opcode_smoke", [PY, str(TESTS / "effect_opcode_smoke.py")], 300,
              note="an effect script whose cursor is not on a command (Rending Gale by an enemy that does not carry it, zone 24 room 1: effect id 188 past the bound block 8) "
                   "ends with a report instead of calling the byte past the handler table; no crash"),
        *([Suite("narrowed_2d_smoke", [PY, str(TESTS / "narrowed_2d_smoke.py"), "--card", str(args.save)], 600,
                 note="16:9: menu bars and headers never drawn as projected 2D with the menu's Ashley on screen "
                      "(render_stats, stat bands in one piece, even header letters); battle number popups over an "
                      "enemy in their compressed boxes on every landing frame; the area-targeting floor "
                      "fill drawn projected (no bands beside it) with smooth edges")]
          if args.save.exists() else []),
        *([Suite("hud_figure_smoke", [PY, str(TESTS / "hud_figure_smoke.py"), "--card", str(args.save)], 600,
                 note="the battle HUD's figure as Ashley's shaded model (hud_figure model): each of the five conditions takes its hue on every part, "
                      "each limb's part its own, the toggle live both ways with the sprites unchanged, and the model fades with the screen")]
          if args.save.exists() and args.arch == "64" and args.renderer == "vulkan" else []),
        *([Suite("range_disk_smoke", [PY, str(TESTS / "range_disk_smoke.py"), "--card", str(args.save)], 900,
                 note="the battle range disk (the floor circle of the targeting sphere; Explosion's target on the Wine Cellar's stairs): range_disk decal draws one "
                      "disk the presenter paints on the scene, and changing the collision tiles under it changes nothing; the game's own fill (classic) "
                      "is cut by those tiles (the control)")]
          if args.save.exists() and args.arch == "64" and args.renderer == "vulkan" else []),
        *([Suite("image_cells_smoke", [PY, str(TESTS / "image_cells_smoke.py"), "--card", str(args.save)], 600,
                 note="T5 A7 S3: an actor's key planes by its twin image: areas made for a user layer, the CPU's rule and the shaders' image agree "
                      "with the space; a card that refuses every area (forced) reads the space, counted, the frame unchanged")]
          if args.save.exists() else []),
        *([Suite("tex_resources_smoke", [PY, str(TESTS / "tex_resources_smoke.py"), "--card", str(args.save)], 600,
                 note="T5-7b: the page and palette resources (ROOD_TEX_CHECK) equal the sampled copy of VRAM over every box a draw samples; a rewind keeps only what its frames draw with: no fill refused after it, its restored frames drawn alike rewind after rewind")]
          if args.save.exists() and args.renderer == "vulkan" else []),
        *([Suite("tex_pool_smoke", [PY, str(TESTS / "tex_pool_smoke.py"), "--card", str(args.save)], 600,
                 note="the texture resources' palette slots all bound (ROOD_TEX_SLOTS): no recording let go, no fill refused, the images of a run with every slot")]
          if args.save.exists() and args.renderer == "vulkan" else []),
        *([Suite("tex_present_text_smoke", [PY, str(TESTS / "tex_present_text_smoke.py"), "--card", str(args.save)], 600,
                 note="held text presented at 144 Hz through Game Over's palette crossfade: its palettes made current before the presenter's rendering (validation layer on)")]
          if args.save.exists() and args.arch == "64" and args.renderer == "vulkan" else []),
        *([Suite("image_table_smoke", [PY, str(TESTS / "image_table_smoke.py"), "--card", str(args.save)], 600,
                 note="T5 slice 2: every write into the texture space is named where the game made it (title, save room, field menu, a fight: 0 unnamed)")]
          if args.save.exists() else []),
        *([Suite("palette_release_smoke", [PY, str(TESTS / "palette_release_smoke.py"), "--card", str(args.save)], 300,
                 note="render_stats palette_reads_released fires when a palette row is given up while drawn, and only then")]
          if args.save.exists() else []),
        *([Suite("model_images_smoke", [PY, str(TESTS / "model_images_smoke.py"), "--card", str(args.save)], 900,
                 note="T5 A7-3: the models' and weapons' images are the texture slots in use, both ways, through re-equips, a fight, Game Over and Continue, the soft reset, Continue and New Game")]
          if args.save.exists() else []),
        *([Suite("image_digest_smoke", [PY, str(TESTS / "image_digest_smoke.py"), "--card", str(args.save)], 600,
                 note="the texture memory's digest by name takes the placed images at each hash: equal states agree whenever the first hash ran; a freed image's word is in a digest")]
          if args.save.exists() else []),
        *([Suite("weapon_records_smoke", [PY, str(TESTS / "weapon_records_smoke.py"), "--card", str(args.save)], 600,
                 note="an actor past slot 9 has no weapon records: a two-part enemy's second part in 12 or 13 leaves records 0-3 as they were")]
          if args.save.exists() else []),
        *([Suite("texture_slots_smoke", [PY, str(TESTS / "texture_slots_smoke.py"), "--card", str(args.save)], 600,
                 note="T5 A7-3: a 2-slot texture never goes over a held 1-slot one, and the slot-20 fallback stays while an actor shares it; every enemy parsed with its own texels; "
                      "an actor mesh with no twin (forced) is counted once and drawn from the space in a player's game, and stops a test run"),
           Suite("texture_slots_effects_smoke", [PY, str(TESTS / "texture_slots_smoke.py"), "--card", str(args.save), "--cases", "parks,moves,effects-free,effects-full"], 900,
                 note="T5 A7-4: an effect's pages over an enemy's lent page: the enemy's image moves off with its slot, or with no lent page free gives its place up; nothing left")]
          if args.save.exists() else []),
        *([Suite("effect_images_smoke", ["env", "ROOD_EFFECT_IMAGES_PART=casts", PY, str(TESTS / "effect_images_smoke.py")], 900,  # (the default saves: event_seam_smoke, which the cast harness imports, reads the command line)
                 note="T5 A7-4: every page the effects hold has its effect image, every effect image a page they hold; none left after a cast"),
           Suite("effect_images_retiring_smoke", ["env", "ROOD_EFFECT_IMAGES_PART=retiring", PY, str(TESTS / "effect_images_smoke.py")], 900,
                 note="T5 A7-4: a spell's pages asked for again while the last images there retire: placed exactly there, its own texels"),
           Suite("effect_images_chain_smoke", ["env", "ROOD_EFFECT_IMAGES_PART=chain", PY, str(TESTS / "effect_images_smoke.py")], 900,
                 note="T5 A7-4: spells chained on the first free frame, a rewind and a resumed state between a release and the reload")]
          if args.save.exists() else []),
        *([Suite("image_tenant_smoke", [PY, str(TESTS / "image_tenant_smoke.py"), "--card", str(args.save)], 300,
                 note="a shared image claims its home over a picture drawn by handle (Game Over's under the LOAD menu's card sheet): the picture moves to free pages, no fault")]
          if args.save.exists() else []),
        *([Suite("tex_list_halved_smoke", [PY, str(TESTS / "tex_list_halved_smoke.py"), "--card", str(args.save)], 600,
                 note="a native list that reads the resources has the pages its polygons halve to (tpage - 1) current too, after a rewind (ROOD_TEX_CHECK list audit)")]
          if args.save.exists() and args.renderer == "vulkan" else []),
        *([Suite("gimmick_fall_heap_smoke", [PY, str(TESTS / "gimmick_fall_heap_smoke.py"), "--card", str(args.save)], 300,
                 note="internal issue #88: a crate that falls keeps its object id, and the two 9/12 crates sharing a model "
                      "free it once when the room is left (ROOD_HEAP_CHECK on, heap walked over RPC)")]
          if args.save.exists() else []),
        *([Suite("heap_growth_smoke", [PY, str(TESTS / "heap_growth_smoke.py"), "--card", str(args.save)], 600,
                 note="T12: the game heap grows when a request does not fit (from the original's capacity, in its 256 MB "
                      "reservation): the log line, whole blocks, the Ashley tab's model with the heap full, a rewind and "
                      "a new process across the growth, a soft reset back to the original's capacity")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("port_arena_smoke", [PY, str(TESTS / "port_arena_smoke.py"), "--card", str(args.save)], 300,
                 note="memory lane S6: the port arena is a snapshot range, holds the decoded weapon file's header "
                      "and nothing left over, and a rewind restores it")]
          if args.save.exists() else []),
        *([Suite("weapon_slots_smoke", [PY, str(TESTS / "weapon_slots_smoke.py"), "--card", str(args.save)], 300,
                 note="QoL weapon slots: off = the game's L2 overlay; swaps, assign mode, shields, D-pad, drawn; "
                      "the mod's save bytes survive a save and reload")]
          if args.save.exists() else []),
        *([Suite("hud_label_solid_smoke", [PY, str(TESTS / "hud_label_solid_smoke.py"), "--card", str(args.save)],
                 300, note="HUD: the HP / MP labels drawn opaque like their digits (solid black outline, the field "
                           "not showing through), ui_text font and original")]
          if args.save.exists() else []),
        *([Suite("hud_bench_smoke", [PY, str(TESTS / "hud_bench_smoke.py"), "--card", str(args.save)], 300,
                 note="Lua HUD layer: SLOW! summoned and held (rood.dev.show), claimed by a plugin (suppressed, "
                      "drawn), hot-reloaded while held; the game's own drawing with no claim, a draw error, the "
                      "plugin off, the classic look")]
          if args.save.exists() else []),
        *([Suite(f"classic_parity:{group}", [PY, str(TESTS / "classic_parity.py"), "--card", str(args.save), "--group", group,
                                              "--out", str(OUT / f"classic_parity-{group}")], seconds, gpu=False,
                 note=f"the classic look in Lua, {what}: rood.classic's draws against the game's own in the same "
                      "frames (the null renderer), waivers = its declared overrides, on by default, the game's "
                      "drawing as the fallback, state parity")
           for group, seconds, what in (("battle", 900, "the save room's battle HUD"),
                                        ("menus", 1500, "the menus, the file screens and the ending's"),
                                        ("scenes", 600, "a new game's image, the targeting marker and the opening"))]
          if args.save.exists() else []),
        *([Suite("classic_parity_vulkan", [PY, str(TESTS / "classic_parity.py"), "--card", str(args.save), "--renderer", "vulkan",
                                           "--file-lists", "--out", str(OUT / "classic_parity_vulkan")], 600,
                 note="classic_parity's file lists on Vulkan (the title's LOAD, the game over's, Data's SAVE: the "
                      "elements read and swap a palette): with a real renderer's frame reads, which the null renderer "
                      "never makes, rood.classic's draw leaves the state as the game's does; state parity")]
          if args.save.exists() else []),
        *([Suite("menu_model_smoke", [PY, str(TESTS / "menu_model_smoke.py"), "--card", str(args.save)], 300,
                 gpu=False,
                 note="the classic menus' model rood.game.menu() against RPC options in the game's Option screen "
                      "(the list's cursor, a page's rows and help, a flyout; one read-only table per vsync)")]
          if args.save.exists() else []),
        *([Suite("classic_hud_smoke", [PY, str(TESTS / "classic_hud_smoke.py"), "--card", str(args.save)], 300,
                 note="rood.classic on a renderer: its typeset decides the status words' typography (one space, on "
                      "screen at 16:9), hot-reloaded (timed), the REPL, place as data (the gate sees dx), the same "
                      "picture as the game's")]
          if args.save.exists() else []),
        *([Suite("classic_panels_smoke", [PY, str(TESTS / "classic_panels_smoke.py"), "--card", str(args.save)], 300,
                 note="a classic panel (rood.draw.panel {classic = true}: window, translucent rect, gradient) is on the picture "
                      "and steady at rest")]
          if args.save.exists() else []),
        Suite("lua_imgui_smoke", [PY, str(TESTS / "lua_imgui_smoke.py")], 300,
              note="Lua developer windows: rood.imgui behind the dev.tools grant, Window menu entries, values "
                   "round-tripping, rood.dev.rpc, keys, a failing or unbalanced draw shown failed with the overlay "
                   "going on, Retry, hot reload"),
        *([Suite("repl_smoke", [PY, str(TESTS / "repl_smoke.py"), "--card", str(args.save)], 300,
                 note="Lua REPL bridge: rood_repl.py -e sessions across processes, sandboxes, inspection, "
                      "rood.hud's draw redefined live (next frame), then its file reloaded wins")]
          if args.save.exists() else []),
        *([Suite("photo_foundation_smoke", [PY, str(TESTS / "photo_foundation_smoke.py"), "--card", str(args.save)],
                 300, note="the photo mode foundation in Lua: pause (the state digest held), the free camera (orbit, "
                           "fov, roll), post overrides, the HUD and 2D hidden, a PNG photo, input capture (Start, "
                           "Escape), the example plugin's session; everything given back, settings.cfg unchanged")]
          if args.save.exists() else []),
        *([Suite("photo_mode_smoke", [PY, str(TESTS / "photo_mode_smoke.py"), "--card", str(args.save)], 300,
                 note="the shipped photo mode (rood.photo): refused in a menu; F12 enters (held, HUD hidden, the "
                      "input and camera its own), each card row live through rood.post, the camera keys, a PNG, "
                      "Cross / the pad button / Start leave with everything restored (state digest, post values, "
                      "the picture, settings.cfg)")]
          if args.save.exists() else []),
        *([Suite("photo_pose_smoke", [PY, str(TESTS / "photo_pose_smoke.py"), "--card", str(args.save)], 300,
                 note="photo mode: the left stick (analog_move, anim_blend on) never changes the held picture of Ashley: "
                      "the retained pose and position stay fixed through camera moves")]
          if args.save.exists() else []),
        *([Suite("photo_firstmove_smoke", [PY, str(TESTS / "photo_firstmove_smoke.py"), "--card", str(args.save)], 300,
                 note="photo mode: the first redraw keeps Ashley walking, the column and the NPC at their displayed poses; "
                      "holding, redrawing and resuming preserves the game state")]
          if args.save.exists() else []),
        *([Suite("photo_savepoint_smoke", [PY, str(TESTS / "photo_savepoint_smoke.py"), "--card", str(args.save)], 300,
                 note="photo mode hides save points (rood.ui.hide{savepoints}): the save room's circle and column leave the "
                      "picture (and nothing else), shown again the same picture, the state digest held")]
          if args.save.exists() else []),
        *([Suite("photo_pace_smoke", [PY, str(TESTS / "photo_pace_smoke.py"), "--card", str(args.save)], 300,
                 note="photo mode in real time: turning the camera keeps play's present rate (a render's time "
                      "counts toward the field; it once ran about 37 pictures a second against 60)")]
          if args.save.exists() else []),
        *([Suite("photo_full_room_smoke", [PY, str(TESTS / "photo_full_room_smoke.py"), "--card", str(args.save)],
                 300, note="the photo mode's free camera sees the whole room (every group: no facing cutaway, no "
                           "hide list; the picture not black where the mesh projects) and the sky (Rue Vermillion, "
                           "looking up); the game's camera and culling exactly as before afterwards")]
          if args.save.exists() else []),
        *([Suite("photo_equipment_smoke", [PY, str(TESTS / "photo_equipment_smoke.py"), "--card", str(args.save)],
                 300, note="the reversed game camera rejects Ashley's weapon and shield; the retained moved view "
                           "matches the equipment's live footprint at the same frame")]
          if args.save.exists() else []),
        *([Suite("studio_smoke", [PY, str(TESTS / "studio_smoke.py"), "--card", str(args.save)], 600,
                 note="the model studio (photo mode holds the game, every picture a render): the catalog (every "
                      "character, Bestiary enemy and weapon of the disc), the stage's backdrop in the flat look exactly "
                      "the Look's grey and a lit gradient in the neutral look, an enemy, a character and a weapon "
                      "summoned in both looks (on the stage, centred), orbit and zoom, leaving gives the game back "
                      "(state digest, picture, settings, environment) and a second visit draws the same",
                 sources=[TESTS / "studio_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/studio.c",
                          ROOT / "pc/tools/studio_scan.py", ROOT / "pc/assets/studio/studio.json"])]
          if args.save.exists() else []),
        *([Suite("grouped_mesh_smoke", [PY, str(TESTS / "grouped_mesh_smoke.py"), "--card", str(args.save)], 600,
                 note="the grouped model builders' alternate-palette records through native_model's one reader: in the fight room with the weapon "
                      "drawn, the mask written (0, 0x55, 0x0F, 0xFF) and the renderer's input dumped: one CLUT, both CLUTs (the alternate +0x480), "
                      "all alternate",
                 sources=[TESTS / "grouped_mesh_smoke.py", ROOT / "pc/src/actor_native.c", ROOT / "pc/src/native_model/native_model.c",
                          ROOT / "pc/src/native_model/native_model.h"])]
          if args.save.exists() else []),
        *([Suite("room_reload_flat_smoke", [PY, str(TESTS / "room_reload_flat_smoke.py"), "--card", str(args.save)], 300,
                 note="reloading rooms leaves nothing behind (issue 28): five rounds through the Keep's run of identical corridor rooms by the "
                      "game's door transitions, and after each the meshes, instances, emissive uses, shadow casters, counted frame work and "
                      "resident memory are what the second round had",
                 sources=[TESTS / "room_reload_flat_smoke.py", ROOT / "pc/src/room_native.c", ROOT / "pc/src/scene_capture.c",
                          ROOT / "pc/src/emissive.cpp", ROOT / "pc/src/render.c"])]
          if args.save.exists() else []),
        *([Suite("candle_flame_smoke", [PY, str(TESTS / "candle_flame_smoke.py"), "--card", str(args.save)], 600,
                 note="candle flames on their wicks (room_flames.h): in zone 26 room 0 and zone 18 room 0, at several stick yaws and zooms "
                      "and at 4:3 and 16:9, each flame in the picture is within about a unit of its wick across the view; the "
                      "wicks are the geometry's candle tops; zone 9 room 6's bonfires (no candle) keep the game's place; RPC flames edits",
                 sources=[TESTS / "candle_flame_smoke.py", ROOT / "pc/src/room_flames.c", ROOT / "pc/src/room_native.c",
                          ROOT / "pc/assets/fixtures/flame_anchors.txt"])]
          if args.save.exists() else []),
        *([Suite("room_pairs_tour_smoke", [PY, str(TESTS / "room_reload_flat_smoke.py"), "--card", str(args.save), "--tour"], 600,
                 note="the (page, palette) pairs the rays keep as resources (issue 28): a tour of 40 rooms with the ray-query lighting engaged, and back in the "
                      "save room the table holds what it did the first time; with gi_tex_pairs_max lowered it never holds more and counts what did not fit",
                 sources=[TESTS / "room_reload_flat_smoke.py", ROOT / "pc/src/gpu_hw.c", ROOT / "pc/src/ptgi.c", ROOT / "pc/src/project_settings.cpp"])]
          if args.save.exists() else []),
        *([Suite("rood_studio_smoke", [PY, str(TESTS / "rood_studio_smoke.py")], 900,
                 note="rood-studio, the standalone model studio (no game): the native SHP/WEP/ZUD decoders against the in-game studio "
                      "(polygons, texture words, CLUT words, content keys, the skeleton's chain: characters of both record layouts, an "
                      "enemy, a weapon), the same picture in the flat look from the game's palette and camera, every model the catalog "
                      "names decodes, a normal start draws a character in the rest pose with path tracing",
                 sources=[TESTS / "rood_studio_smoke.py", ROOT / "pc/src/rood_studio.c", ROOT / "pc/src/native_model/native_model.c",
                          ROOT / "pc/src/native_model/native_model.h", ROOT / "pc/src/actor_prepare.c", ROOT / "pc/src/studio_stage.c", ROOT / "pc/src/studio.cpp",
                          ROOT / "pc/src/studio.c", ROOT / "pc/assets/studio/studio.json", ROOT / "pc/assets/studio/catalog.json"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        *([Suite("mesh_race_stress_test", [PY, str(TESTS / "mesh_race_stress_test.py")], 300,
                 note="rood-studio with path tracing and the renderer thread on summons 600 models in a row: the game thread creates, replaces and destroys "
                      "meshes while the renderer thread's GI movers walk them (the slot table, the polygons and the vertex ranges are freed only once the "
                      "thread is done with the frames posted before); the app must survive",
                 sources=[TESTS / "mesh_race_stress_test.py", ROOT / "pc/src/render.c", ROOT / "pc/src/vk_render.inc", ROOT / "pc/src/render_thread.c"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        *([Suite("studio_names_smoke", [PY, str(TESTS / "studio_names_smoke.py")], 600,
                 note="the model studio's names as data (rood-studio): names.json and the user's overlay merged by id, the disc's names where the data has none "
                      "(Bestiary names, a character file that is an enemy's model named and hidden, weapons named by their blades), the list sorted by category "
                      "and natural name, hidden only with all=true, a model key resolving to the enemy entry, RPC names reload applying an edit and reporting a "
                      "malformed entry or file",
                 sources=[TESTS / "studio_names_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/assets/studio/names.json",
                          ROOT / "pc/assets/studio/catalog.json"]),
              Suite("studio_lights_smoke", [PY, str(TESTS / "studio_lights_smoke.py")], 900,
                 note="the studio's light setups in rood-studio: the looks strips (softbox rect lights on a dark surround) and three_point (key, fill, rim) load and "
                      "draw the empty stage and the Arbalest with no black hole; polished steel differs clearly from rough steel over the model's pixels on strips, "
                      "more in the shape of its light than on neutral, and on three_point; the key's shadow is on the floor; the lights go round with the turntable's "
                      "light angle; the pointer light (RPC studio pointer_light) lights the model near it, follows the pointer to the other side and is gone when off",
                 sources=[TESTS / "studio_lights_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/studio.h", ROOT / "pc/src/lights.cpp",
                          ROOT / "pc/assets/studio/studio.json", ROOT / "pc/assets/materials/paint-presets.json"]),
              Suite("studio_ghost_smoke", [PY, str(TESTS / "studio_ghost_smoke.py")], 900,
                 note="the studio's shadow of a moving model leaves no trail: the Arbalest turned by the turntable at a fixed step, each presented image matched to the "
                      "converged picture of its angle; the lit floor far from the true shadow is no darker than 4 levels in more than a few pixels with the "
                      "visibility's history clipped to the neighbourhood (shadow_motion_clip), the trail is there with the clip off (the measurement sees it), and a "
                      "still shadow is unchanged by the clip",
                 sources=[TESTS / "studio_ghost_smoke.py", ROOT / "pc/shaders/vulkan/rt_temporal.comp", ROOT / "pc/src/vk_rt.inc", ROOT / "pc/src/studio.cpp"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        *([Suite("studio_orient_smoke", [PY, str(TESTS / "studio_orient_smoke.py")], 600,
                 note="the model's orientation in rood-studio: shields carry the group shield (list, state), a shield summons with the group's default, RPC orient "
                      "changes the picture and is kept per file in the user's overlay and back on a summon, reset restores the default and its picture, the turned "
                      "model is framed with its lowest point where it was, the facing still turns it about the vertical, a pick on a turned shield returns a "
                      "texel of its texture, a blade has no default",
                 sources=[TESTS / "studio_orient_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/rood_studio.c", ROOT / "pc/assets/studio/studio.json"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        *([Suite("studio_layers_smoke", [PY, str(TESTS / "studio_layers_smoke.py")], 900,
                 note="the material layer stack in rood-studio (RPC studio layers): open makes the summoned model's stack and its stack.json, "
                      "add gives distinct ID colours, fill and a preset put the maps in the renderer's live layer and hiding or deleting the layer takes "
                      "them away again, paint changes single texels, every edit autosaves, a stack of a model that does not exist is listed unplaced "
                      "and left byte for byte as it was; the brushes (Fill island is exactly the island's rasterised texels, round dabs, a stroke is one undo entry) and "
                      "the Texture and Split views' pictures differ from the Model view's; painting on the model (paint_screen: a texel on two places is painted once, "
                      "texels seen only from behind the disc stay untouched, a stroke is one undo entry over every page, a left drag with the brush paints and "
                      "does not orbit, with the tool Off it orbits)",
                 sources=[TESTS / "studio_layers_smoke.py", TESTS / "material_stack_io_test.py", ROOT / "pc/src/studio_layers.cpp",
                          ROOT / "pc/src/studio_locate.cpp", ROOT / "pc/src/studio_locate.h",
                          ROOT / "pc/src/studio_brush.cpp", ROOT / "pc/src/studio_brush.h",
                          ROOT / "pc/src/studio_layers.h", ROOT / "pc/src/material_stack.cpp", ROOT / "pc/src/material_stack.h",
                          ROOT / "pc/src/material_stack_io.cpp", ROOT / "pc/src/png_io.cpp", ROOT / "pc/src/studio.cpp",
                          ROOT / "pc/assets/studio/studio.json", ROOT / "pc/assets/materials/paint-presets.json"]),
              Suite("material_stack_io", [PY, str(TESTS / "material_stack_io_test.py")], 900,
                 note="a material stack whose model key resolves nowhere (the model's id changed) is listed unplaced by the studio and its folder is "
                      "never rewritten, dropped or blanked",
                 sources=[TESTS / "material_stack_io_test.py", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/material_stack_io.cpp",
                          ROOT / "pc/src/studio.cpp"]),
              Suite("material_layers_bake", [PY, str(TESTS / "material_layers_bake_test.py")], 1200,
                 note="Save of a material layer stack (RPC studio layers bake) writes the maps and catalog entries the import of a painter's package "
                      "writes (same maps, same entries), writes nothing for a stack that changes nothing, and a second bake gives the same maps "
                      "(the game layer is the snapshot, not the earlier bake)",
                 sources=[TESTS / "material_layers_bake_test.py", TESTS / "material_stack_io_test.py", ROOT / "pc/src/studio_layers.cpp",
                          ROOT / "pc/src/material_stack.cpp", ROOT / "pc/src/png_io.cpp", ROOT / "pc/src/materials.cpp", ROOT / "pc/src/studio.cpp",
                          ROOT / "pc/tools/paint_roundtrip.py", ROOT / "pc/tools/paint_channels.py", ROOT / "pc/tools/aseprite/channels.json"]),
              Suite("studio_mask_source", [PY, str(TESTS / "studio_mask_source_test.py")], 360,
                 note="live AO on an original skinned stand-in: painted coverage, disk cache reuse, adjustments, round-trip and legacy PNG parity",
                 sources=[TESTS / "studio_mask_source_test.py", TESTS / "actor_standin.py", ROOT / "pc/src/generated_mask.cpp",
                          ROOT / "pc/src/studio_mask_bake.cpp", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/studio.cpp",
                          ROOT / "pc/src/render.c", ROOT / "pc/assets/materials/mask-sources.json"]),
              Suite("studio_layers_live", [PY, str(TESTS / "studio_layers_live_test.py")], 600,
                 note="a material layer edit shows on a model with no catalog entry before any Save (the Arbalest: polished steel changes the "
                      "picture, nothing is written; hidden or undone, the game's own look is back; Save keeps the preview's look)",
                 sources=[TESTS / "studio_layers_live_test.py", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/materials.cpp",
                          ROOT / "pc/src/emissive.cpp", ROOT / "pc/src/studio.cpp"]),
              Suite("studio_layers_vary", [PY, str(TESTS / "studio_layers_vary_test.py")], 900,
                 note="presets with variation: worn_steel on a weapon's layer gives metal and roughness maps that vary across the texels and follow the "
                      "texture's brightness (bright = smoother, more metallic), vary 0 and noise 0 give the flat maps exactly, a second bake writes the same "
                      "files, a preset without ranges is flat as before, and a format 1 stack file (no variation) loads and bakes flat",
                 sources=[TESTS / "studio_layers_vary_test.py", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/material_stack.cpp",
                          ROOT / "pc/src/material_stack.h", ROOT / "pc/src/material_stack_io.cpp", ROOT / "pc/assets/materials/paint-presets.json"]),
              Suite("studio_layers_palette", [PY, str(TESTS / "studio_layers_palette_test.py")], 1200,
                 note="material layers per palette: a weapon's game materials are palettes of one texture and each has its own stack, maps and catalog "
                      "entry (a bake in Wood leaves Hagane as it was, Hagane's own bake leaves Wood's); a stack made before palettes opens as All materials, "
                      "shows on every material, and Copy to this material makes the material's own stack and leaves the old files byte for byte",
                 sources=[TESTS / "studio_layers_palette_test.py", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/material_stack_io.cpp",
                          ROOT / "pc/src/materials.cpp", ROOT / "pc/src/emissive.cpp", ROOT / "pc/src/studio.cpp"]),
              Suite("shipped_stacks", [PY, str(TESTS / "shipped_stacks_test.py")], 1500,
                 note="the layer stacks that ship with the weapon materials open in the game's studio as shipped, re-bake to the shipped maps' pixels (one weapon of each "
                      "game material), an edit makes the user's copy and leaves the shipped files as they were, and revert removes the copy",
                 sources=[TESTS / "shipped_stacks_test.py", ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/material_stack_io.cpp", ROOT / "pc/tools/weapon_materials.py"]),
              Suite("material_detail_smoke", [PY, str(TESTS / "material_detail_smoke.py")], 900,
                 note="material detail (a TextureCan tile's normal and roughness on a weapon layer's binding, a synthetic tile in a temp cache): "
                      "material_detail 0, strength 0 and a cache without the tile give the off frame; on changes the picture only inside the bound "
                      "layer's mask (ID-colour view), not the other layer's",
                 sources=[TESTS / "material_detail_smoke.py", ROOT / "pc/src/material_detail.cpp", ROOT / "pc/src/emissive.cpp",
                          ROOT / "pc/src/studio_layers.cpp", ROOT / "pc/src/material_stack.cpp", ROOT / "pc/shaders/vulkan/material_detail.glsl",
                          ROOT / "pc/shaders/vulkan/native_frag.glsl", ROOT / "pc/assets/materials/material-detail.json",
                          ROOT / "pc/assets/materials/paint-presets.json"]),
              Suite("actor_detail_smoke", [PY, str(TESTS / "actor_detail_smoke.py")], 900,
                 note="material detail on skinned actors, on an original stand-in figure (no game model in a picture): detail off equals no "
                      "binding, strength 0 and a cache without the tile; on changes the picture only inside the bound masks, across bone seams "
                      "(the bind-pose frame); the Mimic and Dark Eye regression picks stay inside their masks",
                 sources=[TESTS / "actor_detail_smoke.py", TESTS / "actor_standin.py", ROOT / "pc/src/actor_native.c",
                          ROOT / "pc/src/material_detail.cpp", ROOT / "pc/shaders/vulkan/native_frag.glsl",
                          ROOT / "pc/assets/materials/actor-materials.json", ROOT / "pc/assets/materials/material-detail.json"])]
          if (ROOT / "disks/SLUS-01040.bin").exists() or os.environ.get("ROOD_DISC") else []),
        *([Suite("studio_window_smoke", [PY, str(TESTS / "studio_window_smoke.py"), "--card", str(args.save)], 600,
                 note="the model studio as used in the editor: the game running live (not RPC-paused), Window > Studio docked "
                      "short and wide; entering shows the stage and a summoned character in the Game panel (not the live "
                      "room), Leave and the camera controls stay in view (the window does not scroll), leaving gives the "
                      "room back",
                 sources=[TESTS / "studio_window_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/photo.cpp",
                          ROOT / "pc/assets/studio/studio.json"])]
          if args.save.exists() else []),
        *([Suite("studio_locate_smoke", [PY, str(TESTS / "studio_locate_smoke.py"), "--card", str(args.save)], 600,
                 note="the model studio's texel locator (Aseprite <-> studio): picks over a summoned character, each texel asked for lands on the model "
                      "where it was picked and a pick at the footprint gives it back (by page, label and texture key), the marker is in the picture in its "
                      "data colour with the rest of the picture exactly the one without it, steady, following an orbit, on each place a shared texel "
                      "has; a nothing-texel has no footprint, clearing and leaving take the marker away; hovering and clicking the model in the window pick",
                 sources=[TESTS / "studio_locate_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/studio_locate.cpp",
                          ROOT / "pc/src/studio_locate.h", ROOT / "pc/assets/studio/studio.json"])]
          if args.save.exists() else []),
        *([Suite("open_in_studio_smoke", [PY, str(TESTS / "open_in_studio_smoke.py"), "--card", str(args.save)], 900,
                 note="Open in Studio: every model the save room draws is picked (RPC editor_inspect pick), selected and opened with the registered "
                      "command; the studio holds exactly that model (its content key the picked one, the dummy is catalog character 94), "
                      "framed and drawn; summon by key and its refusals; rood-studio started as a detached child and by --model KEY",
                 sources=[TESTS / "open_in_studio_smoke.py", ROOT / "pc/src/studio.cpp", ROOT / "pc/src/editor_inspect.cpp", ROOT / "pc/src/rood_studio.c",
                          ROOT / "pc/assets/studio/catalog.json"])]
          if args.save.exists() else []),
        Suite("cutscene_sequencer_smoke", [PY, str(TESTS / "cutscene_sequencer_smoke.py")], 600,
              note="sampled event tracks, exact key seek, scene lighting timing and save/reload; "
                   "synthetic SDL camera input with F1 closed/open (private Xvfb for keyboard focus)"),
        Suite("cutscene_freecam_smoke", [PY, str(TESTS / "cutscene_freecam_smoke.py")], 600,
              note="the opening's story scenes from the free camera: no rain beneath the hall's ceiling or "
                   "through its walls, rain still in the courtyard; the shot dissolve's afterimage (the game "
                   "camera's previous frame) left out of the free view only, stable; a group an event hid stays "
                   "hidden; play / seek give the camera back; the credits card black behind its text (game "
                   "camera, editor open, editor's and viewer's free cameras); the far slab the PS1 baked dark "
                   "stays dark under the courtyard's moon and sky (baked shadow)"),
        Suite("cutscene_viewer_smoke", [PY, str(TESTS / "cutscene_viewer_smoke.py")], 900,
              note="the story scene viewer: five story scenes from five chapters started from the list on a fresh "
                   "load (from the title, then each from the one before) run their event (frames, script places, "
                   "dialogue going on by itself), seeking back and forth exact (per-vsync digests, state, picture), "
                   "Back to the game gives the game's state back"),
        Suite("event_roundtrip", [PY, str(TESTS / "event_roundtrip_test.py")], 600, gpu=False,
              sources=[ROOT / "pc/src/event_import.cpp", ROOT / "pc/src/event_codec.cpp", ROOT / "pc/src/event_text.cpp",
                       ROOT / "pc/src/data_names.cpp", ROOT / "pc/assets/events/opcodes.json",
                       ROOT / "pc/assets/schemas/events/event-script.schema.json"],
              note="every event script of the disc imported into a temp content tree (--events-import): each compiles "
                   "back to the disc's bytes, the documents are the disc's (EVTs, room entry and door scripts, the "
                   "subroutine), each validates against the schema; a stale manifest entry is imported again at startup"),
        Suite("event_seam_smoke", [PY, str(TESTS / "event_seam_smoke.py")], 1200,
              sources=[ROOT / "pc/src/event_scripts.cpp", ROOT / "game/battle/vs_event_updateEventPlayback.zig",
                       ROOT / "game/battle/load_mpd_cleared_script_door_sections.zig"],
              note="every event script runs from its compiled document: two room entry scenes with every frame's "
                   "state hashes those main's binary recorded (pc/build/event_seam, --record --binary), a door scene's "
                   "script places as main's, a chained EVT run, a user layer's edit is what runs; a broken base, a "
                   "door's place past its section and an oversized script refused (the event ends, the camera back, "
                   "the player moves), never the disc's bytes"),
        Suite("status_catalog_smoke", [PY, str(TESTS / "status_catalog_smoke.py")], 300,
              sources=[ROOT / "pc/src/status_catalog.cpp", ROOT / "pc/src/data_layers.cpp", ROOT / "pc/src/content_root.cpp"],
              note="the catalogs generated into a temp content tree with manifest entries, read through the data "
                   "layers (a user file and a plugin's data/catalogs/ patch them), validation naming the layers, "
                   "refused layer files skipped and named"),
        Suite("data_layer_smoke", [PY, str(TESTS / "data_layer_smoke.py")], 180,
              sources=[ROOT / "pc/src/data_layers.cpp", ROOT / "pc/src/content_root.cpp",
                       ROOT / "pc/src/lua/lua_api_data.cpp"],
              note="the data layer engine in the game: RPC data get/base/layers/list on a temp content root and user "
                   "layer, rood.data get/patch/layers from a plugin, its dynamic patch dropped when the plugins reload"),
        Suite("cutscene_player_smoke", [PY, str(TESTS / "cutscene_player_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 600,
              note="the cutscene player on the opening: a take from New Game, back to an earlier mark and replayed "
                   "(per-vsync digests, state and pictures identical, the work counter logged), one frame back, "
                   "capture PNGs, a repro written and reopened on the same frame, 1/4 slow motion, the instant "
                   "replay frozen by its key and replayed, the free camera; the credits' tear wipes across the "
                   "whole 16:9 view; with the card a warp scene (9/1)"),
        *([Suite("frame_cost_smoke", [PY, str(TESTS / "frame_cost_smoke.py"), "--card", str(args.save)], 300,
                 note="per-frame cost (ROOD_PERF counters): no read-backs (sphere, Status rows: GPU copies), "
                      "emissive not re-hashed")]
          if args.save.exists() else []),
        *([Suite("display_rate_smoke", [PY, str(TESTS / "display_rate_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 baseline (simulated 144 Hz display, present_steps.py): which regions step at the game's rate (classic menus, "
                      "HUD, pop-up digits, the sphere, talk bubbles), the host's field (modern menu glides) or the display's (3D); "
                      "a landed attack's number, badge and sparks")]
          if args.save.exists() else []),
        *([Suite("gauge_present_smoke", [PY, str(TESTS / "gauge_present_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 slice 1 gauges (simulated 144 Hz display): the HP, MP and risk bars are drawn from the record at each image's moment "
                      ": drain, appear and empty between the game's frames, more pictures than the game frames'; the game's memory is the "
                      "same vsync by vsync at the game's rate")]
          if args.save.exists() else []),
        *([Suite("options_slider_present_smoke", [PY, str(TESTS / "options_slider_present_smoke.py"), "--card", str(args.save)], 1200,
                 note="the classic Option pages' slider gauges (Controls' ZOOM SPEED, Interface's, Audio's) are the same on every image while a page "
                      "holds still and the cursor moves between its rows, at 60 and 144 Hz with the owner's look (16:9): with the information band on "
                      "the screen, the UI's records are drawn at their places among the game's draws, so a row's band never covers an option's gauge")]
          if args.save.exists() else []),
        *([Suite("menu_present_smoke", [PY, str(TESTS / "menu_present_smoke.py"), "--card", str(args.save)], 1500,
                 note="T2 slice 2 classic menus (simulated 144 Hz display): the pointing hand glides between cells (the command list, Battle "
                      "Abilities, Items, Status, Options, the quick list, Container) at the display's rate; on a 119.88 Hz display every game-frame "
                      "picture (pinned to its tick) is among its images and the settled image is the game frame's; rows slide in and out and a list's "
                      "rows slide a place when it scrolls; only the hand's path changes; the game's memory is the same vsync by vsync with and without "
                      "drawing at the display's rate")]
          if args.save.exists() else []),
        *([Suite("title_present_smoke", [PY, str(TESTS / "title_present_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 title menu (simulated 144 Hz display), 4:3 and 16:9: the cursor's outlines and strips move at the display's rate "
                      "and on a 119.88 Hz display every game-frame picture (pinned to its tick) is among its images; only the menu's box changes; "
                      "the game's memory is the same vsync by vsync with and without drawing at the display's rate")]
            if args.save.exists() else []),
        *([Suite("title_panel_fade_smoke", [PY, str(TESTS / "title_panel_fade_smoke.py"), "--card", str(args.save)], 600,
                 note="The title menu's dim panel is crossfaded in from the backdrop over the menu's fade-in (simulated 144 Hz display), "
                      "not laid in one image as the labels begin to come in")]
            if args.save.exists() else []),
        *([Suite("modern_present_smoke", [PY, str(TESTS / "modern_present_smoke.py"), "--card", str(args.save)], 900,
                 note="Modern menus at the display's rate (issue #33, simulated 144 Hz display): the focus glide changes the picture on most "
                      "image pairs, the game-frame pictures (pinned to their ticks) at the game's rate; the game's memory is the same vsync by vsync")]
          if args.save.exists() else []),
        *([Suite("kept_runs_smoke", [PY, str(TESTS / "kept_runs_smoke.py"), "--card", str(args.save)], 900,
                 note="the draws at once kept as items (title, title LOAD, MENU7's Data list, the soft reset): every run drawn in its own game "
                      "frame, none open when a frame begins")]
          if args.save.exists() else []),
        *([Suite("item_state_smoke", [PY, str(TESTS / "item_state_smoke.py"), "--card", str(args.save)], 600,
                 note="draw items set the draw state as items (B9 S2): the decoder takes no state command for an item; the inherited mode in the "
                      "walk, a text record and kept runs; a tile drawn at once inherits a mode item's blend; the draw state through a save state")]
          if args.save.exists() else []),
        *([Suite("text_native_smoke", [PY, str(TESTS / "text_native_smoke.py"), "--card", str(args.save)], 900,
                 note="the classic menus' text at rest is a native presenter's (the text census, pc/tools/text_census.py): on each screen of the tour "
                      "and the targeting sphere no glyph of the game's printers is drawn as the game's own quad")]
          if args.save.exists() else []),
        *([Suite("text_present_smoke", [PY, str(TESTS / "text_present_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 slice 3 text boxes (simulated 144 Hz display): a talk bubble zooms at the display's rate; only the bubble's "
                      "rectangle changes; the game's memory is the same vsync by vsync at the game's rate (interpolation off)")]
          if args.save.exists() else []),
        # Four suites of 14 scenes each (each scene runs at 144 and 119.88 Hz), each well within its time: the first quarter (the title
        # and its run at the game's rate, the door, the Items screens, the dialogue boxes) is the heaviest, about 1000 s.
        *([Suite(f"fade_present_smoke_{k}", [PY, str(TESTS / "fade_present_smoke.py"), "--card", str(args.save), "--part", f"{k}/4"], 1500,
                 note=f"T2 slice 4 fades, scenes {14 * k - 13}-{14 * k} (four suites) (simulated 144 Hz display): the title's fade-out, a door's screen fade and the Items screen's background fade change the "
                      "picture on every image and the game-frame pictures (pinned to their ticks) step at the game's rate; the first and settled pictures are the "
                      "game frames' and the game's memory the same; on a 60 Hz display the image between two game frames is between their levels")
           for k in range(1, 5)]
          if args.save.exists() else []),
        *([Suite("damage_present_smoke", [PY, str(TESTS / "damage_present_smoke.py"), "--card", str(args.save)], 1200,
                 note="Native battle damage numbers at 144 Hz, at 4:3 and 16:9, with render_thread 0 and 2: the number moves on nearly "
                      "every image; the game's memory is the same vsync by vsync at the game's rate (interpolation off).")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("door_black_smoke", [PY, str(TESTS / "door_black_smoke.py"), "--card", str(args.save)], 900,
                 note="A door's black (simulated 144 and 90 Hz displays, every presented image of the warp): once the picture is black the room left behind "
                      "does not come back for single images (the fade of a picture the target keeps is a level of it, not a step), and the new room is lit at the end")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("cutscene_entry_black_smoke", [PY, str(TESTS / "cutscene_entry_black_smoke.py"), "--card", str(args.save)], 990,
                 note="Rooms whose cutscene starts on entry (the Wine Cellar's 9/4, the Sanctum's 15/0 and 17/0, the Town Center's 32/3, 32/17 and "
                      "34/0; simulated 144 and 60 Hz displays, every presented image): the load's black holds until the cutscene reveals its picture; "
                      "the picture before the camera cut is never shown under a lower fade, nor any picture where the black turns to white")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("actor_word_present_smoke", [PY, str(TESTS / "actor_word_present_smoke.py"), "--card", str(args.save)], 1200,
                 note="Native MISS squash and combat-word slide at 144 Hz: the word moves on nearly every image; the game's memory is "
                      "the same vsync by vsync at the game's rate.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("status_labels_smoke", [PY, str(TESTS / "status_labels_smoke.py"), "--card", str(args.save)], 600,
                 note="The battle's floating words at 16:9 and 144 Hz: every combat label of the game's table, a lowered stat's, MISS, "
                      "timing words, chain counts, stat changes and the battle-mode word drawn as text where the game draws them, in "
                      "every presented image, none of their glyphs the game's quads (item census); ui_text original keeps the game's "
                      "glyphs and pictures.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("hud_marker_present_smoke", [PY, str(TESTS / "hud_marker_present_smoke.py"), "--card", str(args.save), "--thread", "2"], 2400,
                 note="Battle HUD records at 144 Hz (status carousel, chain ability icons, emote balloons, area target marker, target row "
                      "leader): each moves on nearly every image; the game's memory is the same vsync by vsync at the game's rate.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("emote_edge_smoke", [PY, str(TESTS / "emote_edge_smoke.py")], 600,
                 note="The enemies' emote balloons draw no bar beside them while they move (simulated 144 Hz display, 16:9): a balloon facing "
                      "left takes the PS1's texels from its record's cells as from the game's polygons, not the next image's edge column")]
          if args.arch == "64" else []),
        *([Suite("window_present_smoke", [PY, str(TESTS / "window_present_smoke.py"), "--card", str(args.save), "--thread", "2"], 2400,
                 note="The classic menus' windows as records at 144 Hz (the Items screen's category icons and STATUS button, the file "
                      "menu's panels sliding and their colour ramp): each moves on nearly every image; the game's memory is the same "
                      "vsync by vsync at the game's rate.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("status_present_smoke", [PY, str(TESTS / "status_present_smoke.py"), "--card", str(args.save), "--thread", "2"], 1200,
                 note="The Status menu at 144 Hz, at rest and turning Ashley with L2+Right: his model, and while he turns the chosen limb's leader line, "
                      "each move on nearly every image; the game's memory is the same vsync by vsync at the game's rate.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("gauge_native_present_smoke", [PY, str(TESTS / "gauge_native_present_smoke.py"), "--card", str(args.save)], 1200,
                 note="Native battle HUD fills and slide at 144 Hz: they move on nearly every image; the game's memory is the same "
                      "vsync by vsync at the game's rate.")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("fade_hud_smoke", [PY, str(TESTS / "fade_hud_smoke.py"), "--card", str(args.save)], 1500,
                 note="Every screen fade takes the HUD with the picture (simulated 144 Hz display, 16:9, font text, the model figure): a room exit and "
                      "entry, the death into Game Over, the soft reset, a cutscene's load, the file menu's load and the title; the HUD is never "
                      "brighter than the fade leaves the picture")]
          if args.save.exists() and args.arch == "64" else []),
        *([Suite("screen_fade_smoke", [PY, str(TESTS / "screen_fade_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 native UI slice 1 ( the screen fade layer, simulated 144 Hz display): a fade the game draws as a full-screen quad over a screen of 2D alone "
                      "(the credits' skip) changes the picture on every image; on a 119.88 Hz display every game-frame picture (pinned to its tick) is "
                      "among its images and the settled one is the game frame's; the game's memory is the same once the fade is done")]
          if args.save.exists() else []),
        *([Suite("sphere_present_smoke", [PY, str(TESTS / "sphere_present_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 slice 3 targeting sphere (simulated 144 Hz display): the wire is drawn from the shape's records between the game's frames "
                      "(native_sphere 1: the lines change on every image, 144 a second, against the game's 35) and at a game frame is the game's picture; "
                      "the game's memory is the same")]
          if args.save.exists() else []),
        *([Suite("map_present_smoke", [PY, str(TESTS / "map_present_smoke.py"), "--card", str(args.save)], 1500,
                 note="T2 map screen (simulated 144 Hz display): the rooms' shapes are drawn at each image's moment between two game frames': "
                      "scrolling, turning and zooming the map change the picture on the display's images, the game-frame pictures (pinned to their "
                      "ticks) at the game's frames; on a 119.88 Hz display every game-frame picture is among the images and the settled one is the "
                      "game frame's; the game's memory is the same vsync by vsync")]
          if args.save.exists() else []),
        *([Suite("minimap_present_smoke", [PY, str(TESTS / "minimap_present_smoke.py"), "--card", str(args.save)], 900,
                 note="T2 the field's area map (the minimap in the corner; simulated 144 Hz display): its frame (the box) is drawn in every image, its rooms' shapes are "
                      "drawn at each image's moment between two game frames' while the camera turns, the game-frame pictures (pinned to their ticks) change "
                      "at the game's frames and on a 119.88 Hz display are all among the images; the game's memory is the same vsync by vsync")]
          if args.save.exists() else []),
        *([Suite("map_label_state_smoke", [PY, str(TESTS / "map_label_state_smoke.py"), "--card", str(args.save)], 600,
                 note="a save state made on the open Map loads with its labels as they were: the printers' tags are their items' "
                      "(saved state); the images after the load are the saved run's, vsync by vsync")]
          if args.save.exists() else []),
        *([Suite("picture_state_smoke", [PY, str(TESTS / "picture_state_smoke.py"), "--card", str(args.save)], 900,
                 note="a save state and a rewind mark hold no picture of the target: after a load the window keeps the image it presented last "
                      "while the frame in flight at the load and the two begun after it are presented (render_stats restore_partial), also while paused, "
                      "then the Map and Status are the saved run's (the Map's afterimage within a level after "
                      "eight game frames)")]
          if args.save.exists() else []),
        *([Suite("render_list_memory_smoke", [PY, str(TESTS / "render_list_memory_smoke.py"), "--card", str(args.save)], 600,
                 note="the draw lists' arrays follow the lists drawn: after rooms of several sizes (29/0 twice) the small room's figure "
                      "(render_stats list_bytes) comes back within 15% of its first, where it used to keep the largest lists the ring had held")]
          if args.save.exists() else []),
        *([Suite("gauge_rewind_smoke", [PY, str(TESTS / "gauge_rewind_smoke.py"), "--card", str(args.save)], 600,
                 note="the native gauge presenter while HP drains: a claim whose draw raises falls back to the game's gauge; a plugin reload "
                      "and a rewind mid-drain leave one picture of the bar once HP is held, and the presenter resumes")]
          if args.save.exists() else []),
        *([Suite("button_roles_smoke", [PY, str(TESTS / "button_roles_smoke.py"), "--card", str(args.save)], 300,
                 note="QoL button roles: Cross confirms (settings file, title and loading, menus, the modern "
                      "menus' tabs), Cross attacks in the field; each alone, both, neither; the ability lists")]
          if args.save.exists() else []),
        *([Suite("targeting_smoke", [PY, str(TESTS / "targeting_smoke.py"), "--card", str(args.save)], 600,
                 note="battle targeting (rood.battle, rood.targeting): targets() = the screen's list, facing + best "
                      "part preselect and follow a turn, action mode's tap attacks the faced enemy's best part with no "
                      "screen and a hold opens it, plugin off unchanged; the L2 shortcut menu held and tapped "
                      "(Wine Cellar 9/18, two enemies placed by RPC)")]
          if args.save.exists() else []),
        *([Suite("shortcut_menu_smoke", [PY, str(TESTS / "shortcut_menu_smoke.py"), "--card", str(args.save)], 600,
                 note="the shortcut menu's opening (shortcut_menu hold | tap) by RPC input, classic and modern UI: hold's "
                      "vsync trace unchanged (as 0 and in the modern UI too), tap opens, stays and closes on L2, Cross "
                      "on an empty slot or a chosen shortcut; R2 with the menu tapped open shows the weapon slots")]
          if args.save.exists() else []),
        *([Suite("actor_rim_smoke", [PY, str(TESTS / "actor_rim_smoke.py"), "--card", str(args.save)], 600,
                 note="the game's rim light drawn on the body (actor_rim.h), never as a second copy: a Ghast's status "
                      "figure (the game's white rim), the Ghast in the field given a rim as event opcode 0x3E does, and "
                      "the cutscene evt-0001 (Ashley's warm rim): each body drawn once, the rim lighting its edge")]
          if args.save.exists() else []),
        *([Suite("enemy_spawn_smoke", [PY, str(TESTS / "enemy_spawn_smoke.py"), "--card", str(args.save)], 900,
                 note="training spawns (RPC spawn_enemy): the bestiary table resolves 78 of 78; a Goblin, a Bat, a "
                      "Minotaur, a Ghost and a Wraith from five zones spawned in the Wine Cellar (9/18, enemies benched "
                      "and untargetable) with their records' stats, aggressive ones attack Ashley with their own sounds "
                      "heard, passive ones stand, targeted and killed with no kill, kill flag, weapon kill or loot counted")]
          if args.save.exists() else []),
        *([Suite("button_roles_symbols_smoke", [PY, str(TESTS / "button_roles_symbols_smoke.py"), "--card",
                       str(args.save)], 300,
                 note="QoL button roles: the game's own ○ / × sprites and text glyphs follow Cross confirms "
                      "(original drawing, ui_text font, prompts); text naming unmoved buttons keeps them")]
          if args.save.exists() else []),
        *([Suite("ui_menus_smoke", [PY, str(TESTS / "ui_menus_smoke.py"), "--card", str(args.save)], 300,
                 note="modern menus: off = the game's menu; shell tabs, original Status and back, "
                      "System > Menus from the next open, L2 shortcut stays original, greyed Break arts opens, close")]
          if args.save.exists() else []),
        *([Suite("menu0_levelled_smoke", [PY, str(TESTS / "menu0_levelled_smoke.py"), "--card", str(args.save)], 300,
                 note="original Magic menu, levelled Warlock spell: LV picker with '--' boxes (GPU sprite size "
                      "masked as on hardware), LV1 and LV2 cast: hand-off id, MP drops by the cost")]
          if args.save.exists() else []),
        *([Suite("fast_travel_smoke", [PY, str(TESTS / "fast_travel_smoke.py"), "--card", str(args.save)], 1200,
                 note="fast travel (original menus): unlock from the first Circle, free cost, R6 audit, Room Browser "
                      "hygiene, travel then save then decode then Continue, refusals, the game's own unlock, the "
                      "Travel button, the prompt (the game picture's upper right, the modern UI's font; old "
                      "settings migrate)")]
          if args.save.exists() else []),
        *([Suite("save_safe_smoke", [PY, str(TESTS / "save_safe_smoke.py"), "--card", str(args.save)], 900,
                 note="whether the game can be saved now, and why not: ok in the save room; a menu, the prologue, an enemy, a "
                      "jump, a climb, a carried crate, a crate underfoot, a warp, a countdown, Time Attack, crates, traps, "
                      "a platform, an opened door, a kill until its loot is taken and a cutscene each refuse")]
          if args.save.exists() else []),
        *([Suite("save_anywhere_smoke", [PY, str(TESTS / "save_anywhere_smoke.py"), "--card", str(args.save)], 900,
                 note="DATA > Save away from a save point (rood.save_rest): grey as the original with the plugin off, grey with "
                      "its reason beside an enemy and in a room with crates; a save in a clear room comes back there, facing as "
                      "he did, with the plugin on and off; at a save point the save is as before")]
          if args.save.exists() else []),
        *([Suite("autosave_smoke", [PY, str(TESTS / "autosave_smoke.py"), "--card", str(args.save)], 1200,
                 note="autosaves (rood.save_rest): off, nothing; a clear room entered, and a fight once its loot is taken, saved "
                      "once; one asked for and dropped; a folder that refuses; the lists, where they cannot be saved over")]
          if args.save.exists() else []),
        *([Suite("room_state_smoke", [PY, str(TESTS / "room_state_smoke.py"), "--card", str(args.save)], 900,
                 note="what a room keeps across a save made in it and Continue: cleared rooms stay cleared, a room never entered "
                      "has its enemies, and so has the cleared one once the save's record of the rooms is emptied")]
          if args.save.exists() else []),
        *([Suite("fast_travel_shell_smoke", [PY, str(TESTS / "fast_travel_smoke.py"), "--card", str(args.save),
                                             "--menus", "on"], 1200,
                 note="fast travel with the modern menus: Magick > Teleport on the same unlock, cost, mask and "
                      "refusals; save (System > Data) and Continue; the Travel button")]
          if args.save.exists() else []),
        *([Suite("skip_charging_smoke", [PY, str(TESTS / "skip_charging_smoke.py"), "--card", str(args.save)], 1500,
                 note="battle charging skip (paced): Solid Shock, a Cure Root and a Break Art off and on: the same "
                      "outcome, release view, flags, score and clean state; skipped wind-ups short and unpresented; "
                      "with the random numbers pinned, the enemies (who: all) act the same; the holds shown first "
                      "(mine / enemy: paced, their length, clamped to the original's) and a defence press after an "
                      "enemy's release judged as off")]
          if args.save.exists() else []),
        *([Suite("charge_skip_soak", [PY, str(TESTS / "charge_skip_soak.py"), "--card", str(args.save)], 1500,
                 note="battle charging skip soak (unpaced): every spell of the four schools, 40 misc items "
                      "(grimoires too) and the equipped weapon's Break Arts: wind-ups <= 32 vsyncs, none "
                      "presented, a 2000-vsync watchdog, clean afterwards")]
          if args.save.exists() else []),
        *([Suite("break_art_particles_smoke", [PY, str(TESTS / "break_art_particles_smoke.py"),
                                                "--card", str(args.save)], 300,
                 note="Break Arts 202 and 210 cast through the live menu and finish their particle effects")]
          if args.save.exists() else []),
        *([Suite("gim_text_loading_smoke", [PY, str(TESTS / "gim_text_loading_smoke.py"), "--card", str(args.save)], 900,
                 note="the loading screen's NOW LOADING as real text with a glow: the pack measured from the executable's picture; original text "
                      "(with or without a pack) and modern text with no pack are the picture byte for byte; the words and halo are drawn at the picture's "
                      "place at 4:3 and 16:9; gim_text_glow 0 removes the halo; a fill's glow colour is live")]
          if (ROOT / "data/SLUS_010.40").exists() and args.save.exists() else []),
        *([Suite("gim_text_smoke", [PY, str(TESTS / "gim_text_smoke.py")], 3000,
                 note="pictures of text as real text: a pack made from the staff card's and the quote's own ink replaces their lines (one band of "
                      "changed rows per line), the rule under the title stays, the words follow the game's scanline wipe and the quote's fade, with "
                      "ui_text_overlay auto and off and at 16:9; original text with or without a pack, and modern text with no pack, are the picture "
                      "byte for byte")]
          if (ROOT / "data/GIM/STAFF004.GIM").exists() else []),
        *([Suite("gim_text_generated_smoke", [PY, str(TESTS / "gim_text_generated_smoke.py")], 900,
                 note="the opening quote as real text with no pack of the player's and no manual step: the build's pack (pc/build/gim_text, from the "
                      "disc, its words checked by hash) is read, the quote's lines are drawn as text (pc_gim_text_drawn, one band of changed rows per "
                      "line), a player's pack of the file wins over it and one without the file leaves it in use")]
          if (ROOT / "data/GIM/JO.GIM").exists() else []),
        *([Suite("battle_message_label_smoke", [PY, str(TESTS / "battle_message_label_smoke.py"), "--card", str(args.save)], 300,
                 note="battle message box (\"No target in range!\"): its header label (CAUTION) sits at the view's left edge in 16:9 "
                      "and the 4:3 screen's in 4:3, not inside the widened box")]
          if args.save.exists() else []),
        *([Suite("end_screen_font_smoke", [PY, str(TESTS / "end_screen_font_smoke.py"), "--card", str(args.save)], 300,
                 note="the boss-clear screen's score, map, rank and bonus pictures are each set in Rood Inscription over their box "
                      "with a margin, none falling back to the sheet's lettering; with ui_text original none is")]
          if args.save.exists() else []),
        *([Suite("menu_end_fade_smoke", [PY, str(TESTS / "menu_end_fade_smoke.py"), "--card", str(args.save)], 300,
                 note="the end rows of a menu list (OPTIONS scrolled): at 4x the setting menu_end_fade 0 (the game's stepped lines) "
                      "differs from 1 only in those rows, and at 1 the row fades out smoothly toward the list's edge, stronger "
                      "than at 0.5")]
          if args.save.exists() else []),
        *([Suite("info_box_smoke", [PY, str(TESTS / "info_box_smoke.py"), "--card", str(args.save)], 600,
                 note="the battle text boxes' band (\"No target in range!\", the CAUTION header's box) at 1440x1080, 1920x1080, "
                      "2520x1080 and 1760x1216 (render thread 2): the viewport the box lays out in, one steady ramp from the picture "
                      "to black (monotonic, no step over 0.15 of the picture, no flat runs), black across the whole view past it with "
                      "no seam, the header at the viewport's left edge plus its inset in every shape, the text centred on the view")]
          if args.save.exists() else []),
        *([Suite("menu_edges_smoke", [PY, str(TESTS / "menu_edges_smoke.py"), "--card", str(args.save)], 300,
                 note="16:9 classic menus hold the 4:3 screen edge: the COMMAND rows' labels keep their 4:3 distance to the "
                      "right edge, the information label and the tab arrow to the left, in the plugin's drawing and the game's own")]
          if args.save.exists() else []),
        *([Suite("menu_edges_screens_smoke", [PY, str(TESTS / "menu_edges_screens_smoke.py"), "--card", str(args.save)], 900,
                 note="Edges held on four more screens, 16:9: Data's SAVE (MENU7's file menu: the card bar at the right edge, the message and the "
                      "Overwrite prompt's YES bar at the left), the title's LOAD (its copy), the rename grid (table right, commands left) and the "
                      "time attack's results (rating left, stored times right) keep their 4:3 distance to their edge, in the plugin's drawing "
                      "and the game's own")]
          if args.save.exists() else []),
        *([Suite("menu_edges_tour_smoke", [PY, str(TESTS / "menu_edges_tour_smoke.py"), "--card", str(args.save)], 2400,
                 note="a tour of the classic menus (COMMAND, Items misc / weapons / status view, Equip's list and compare, Status, Abilities, "
                      "Data, the container, the loot menu, the workshop's Setup, the quick list, the Option pages, the title's Continue) at "
                      "16:9 and 21:9 against 4:3: every left- or right-held piece of text, counts, hand and icons keeps its 4:3 distance to its edge")]
          if args.save.exists() else []),
        *([Suite("text_banner_steady_smoke", [PY, str(TESTS / "text_banner_steady_smoke.py"), "--card", str(args.save)], 300,
                 note="the battle's spell banner (Spell: \"Lightning Bolt\"): laid out centred in its box on every vsync, and in one place, "
                      "centred where the game's own glyphs are, in every presented image (at the game's rate and three images to a frame)")]
          if args.save.exists() else []),
        *([Suite("text_banner_stutter_smoke", [PY, str(TESTS / "text_banner_steady_smoke.py"), "--card", str(args.save), "--stride", "3"], 300,
                 note="the spell banner again with the layout's clock running three counts to a frame (a slow game's): still centred in its box, "
                      "in one place and centred where the game's glyphs are in every image")]
          if args.save.exists() else []),
        *([Suite("cast_speed_smoke", [PY, str(TESTS / "cast_speed_smoke.py"), "--card", str(args.save)], 300,
                 note="battle charging skip at fractional holds (0.75 s, 0.4 s, 1.3 s, mine and enemy, issue 25): "
                      "Ashley's Solid Shock and the casters' room (Information on and off) never hang (a 2400-vsync "
                      "watchdog on BATTLE's action state), the wind-ups run, no crash")]
          if args.save.exists() else []),
        *([Suite("eureka_smoke", [PY, str(TESTS / "eureka_smoke.py"), "--card", str(args.save)], 600,
                 note="Eureka cast in Dream of the Holy Land (53/1, no section 9: a null trap list, count 0; issue 73): "
                      "the action runs and ends, no panic")]
          if args.save.exists() else []),
        *([Suite("item357_smoke", [PY, str(TESTS / "charge_skip_soak.py"), "--card", str(args.save),
                                   "--first", "357", "--items", "1", "--only", "items", "--mode", "off"], 600,
                 note="misc item 357 (unnamed, action 0) used in battle, charging skip off: BATTLE frames the empty "
                      "actor slot 1 (read from PS1 address 0, as the PS1); no crash, back in the field, clean")]
          if args.save.exists() else []),
        Suite("wav_flush_smoke", [PY, str(TESTS / "wav_flush_smoke.py")], 120, gpu=False,
              sources=[ROOT / "pc/src/audio_output.c"],
              note="a ROOD_AUDIO=wav: recording holds every frame reported as recorded when the game is killed (tests read it after close)"),
        *([Suite("xa_clock_smoke", [PY, str(TESTS / "xa_clock_smoke.py"), "--card", str(args.save)], 90,
                 gpu=False, sources=[ROOT / "pc/src" / name for name in
                                     ("xa_audio.c", "audio_libspu.c", "audio_output.c", "audio_spu.cpp")],
                 note="SDL dummy device clock: the ending's XA continues through a 300 ms game-thread stall, decoded as the SPU needs it (no backlog)")]
          if args.save.exists() else []),
        *([Suite("xa_replace_smoke", [PY, str(TESTS / "xa_replace_smoke.py"), "--card", str(args.save)], 120,
                 gpu=False, sources=[ROOT / "pc/src" / name for name in
                                     ("xa_audio.c", "movie.c", "project_settings.cpp", "lua/lua_plugins.cpp")],
                 note="plugin WAV PCM positions, CD gain, EOF silence, rewind and process resume for ending and intro XA")]
          if args.save.exists() else []),
        Suite("audio_golden_smoke", [PY, str(TESTS / "audio_golden_smoke.py"), "--card", str(args.save)], 600,
              note="field-clocked PCM digests for the title, New Game, a fight, field menus, a Cure Root stream, the intro and the ending"),
        *([Suite("sound_bank_smoke", [PY, str(TESTS / "sound_bank_smoke.py"), "--card", str(args.save)], 90,
                 gpu=False, sources=[ROOT / "pc/src" / name for name in
                                     ("sound_bank.c", "sound_bank.h", "audio_spu.cpp", "game/SLUS_010.40/25AC.c")],
                 note="whole-SPU-RAM and instrument digests at title, New Game, a fight and ending XA")]
          if args.save.exists() else []),
        *([Suite("sample_replace_smoke", [PY, str(TESTS / "sample_replace_smoke.py"), "--card", str(args.save)], 120,
                 gpu=False, sources=[ROOT / "pc/src" / name for name in
                                     ("sound_bank.c", "audio_spu.cpp", "project_settings.cpp", "lua/lua_plugins.cpp")],
                 note="bank WAV round-trip, one-shot timing, smpl loops and mid-sample process resume")]
          if args.save.exists() else []),
        *([Suite("heal_audio_smoke", [PY, str(TESTS / "heal_audio_smoke.py"), "--card", str(args.save)], 300,
                 note="Cure Root in the field (audio recorded): its streamed sound refilled by the host feeder and "
                      "keyed off at its end; afterwards the room's level and no repeating phrase (no endless echo)")]
          if args.save.exists() else []),
        *([Suite("field_heal_smoke", [PY, str(TESTS / "field_heal_smoke.py"), "--card", str(args.save)], 600,
                 note="Heal and two more spells cast from the field menu with the camera's turn left within 0x78 of its "
                      "line (a tap on L1 from the right stick's yaw): the cast ends, HP and MP change, the effect "
                      "runs and Ashley walks again")]
          if args.save.exists() else []),
        *([Suite("sound_stream_smoke", [PY, str(TESTS / "sound_stream_smoke.py"), "--card", str(args.save)], 120,
                 gpu=False,
                 note="Cure Root stream: midstream snapshot and rewind PCM, plus the driver's explicit stop command")]
          if args.save.exists() else []),
        *([Suite("ui_equip_smoke", [PY, str(TESTS / "ui_equip_smoke.py"), "--card", str(args.save)], 900,
                 note="Equipment screen: same RAM as the original equip page (MENU3) for weapon/shield/armor/"
                      "accessory changes, snapshot, quick swap, mouse, hold on close, bare hands, drawn")]
          if args.save.exists() else []),
        *([Suite("ui_ashley_smoke", [PY, str(TESTS / "ui_ashley_smoke.py"), "--card", str(args.save)], 300,
                 note="Ashley tab: summary = RAM (stats, limbs, effects), live model shown/turned (stick, drag, "
                      "no auto-turn), tabs/Status/weapon change, world and camera restored, 16:9, soft reset")]
          if args.save.exists() else []),
        *([Suite("ui_ashley_stability_smoke", [PY, str(TESTS / "ui_ashley_stability_smoke.py"), "--card",
                       str(args.save)], 300,
                 note="Ashley tab model, lit (GI, traced shadows, haze): every image shows it, no flicker "
                      "still or turning (live and interpolated images lit alike), window-resolution detail view")]
          if args.save.exists() else []),
        *([Suite("ui_ashley_detail_smoke", [PY, str(TESTS / "ui_ashley_detail_smoke.py"), "--card",
                       str(args.save)], 300,
                 note="Ashley tab model at 4x, 8 views: studio light on, the game's rim copy left out, no thin "
                      "holes in the clone alone (object culling at drawn positions), no bright slivers inside it")]
          if args.save.exists() else []),
        *([Suite("ui_ashley_backdrop_smoke", [PY, str(TESTS / "ui_ashley_backdrop_smoke.py"), "--card",
                       str(args.save)], 300,
                 note="Ashley tab opened first, low ui_menu_opacity: a world picture kept (backdrop_kept), the "
                      "world behind as on Equipment; back from the original Status: no HUD in the picture")]
          if args.save.exists() else []),
        *([Suite("ui_abilities_smoke", [PY, str(TESTS / "ui_abilities_smoke.py"), "--card", str(args.save)], 300,
                 note="Abilities tab: Chain/Defense mapping = the original MENU2 screen's bytes (set, move, replace, "
                      "off; list, pick, mouse), learned lists, break arts states and greyed reasons, cast and cancel")]
          if args.save.exists() else []),
        *([Suite("ui_magick_smoke", [PY, str(TESTS / "ui_magick_smoke.py"), "--card", str(args.save)], 300,
                 note="Magick tab: snapshot = RAM (schools, learned spells, MP costs, levels), Heal's hand-off = "
                      "the original MENU0's, cast and cancel, LV2 (Right / chip), greyed (MP, silence), Teleport")]
          if args.save.exists() else []),
        *([Suite("ui_items_smoke", [PY, str(TESTS / "ui_items_smoke.py"), "--card", str(args.save)], 300,
                 note="Items tab: same inventory bytes as the original MENU3 for discard (refused, gems, quantity, "
                      "all), sort, move/merge; Use's hand-off, completed and cancelled; keys; quick slot; mouse")]
          if args.save.exists() else []),
        *([Suite("quick_sort_smoke", [PY, str(TESTS / "quick_sort_smoke.py"), "--card", str(args.save)], 300,
                 note="Classic quick misc list (L2 + Up): Square opens the Items menu's Sort flyout; by id, quantity and "
                      "name reorder the list only (records byte for byte), the order stays reopened; Cross / Triangle")]
          if args.save.exists() else []),
        *([Suite("ui_items_pickup_smoke", [PY, str(TESTS / "ui_items_pickup_smoke.py"), "--card", str(args.save)],
                 600, note="Items tab after pickups (loot lists, the save room's chest, a full misc bag organized): "
                           "no row on Loading..., MAINMENU resident, the CD queue clean; a menu load whose CD slot "
                           "is lost starts over")]
          if args.save.exists() else []),
        *([Suite("ui_loot_smoke", [PY, str(TESTS / "ui_loot_smoke.py"), "--card", str(args.save)], 300,
                 note="Loot screen (direct entry 12): same bag, indices, key flags, result, heap, HUD / world flags "
                      "and Items memories as the original MENUB for take, take all, keys, leave, the save room's "
                      "real chest, chests, disassemble (weapon, shield), consolidate, organize (discard, quantity, "
                      "merge, sort), difficulty filter, two lists, No paths; mouse; soft reset")]
          if args.save.exists() else []),
        *([Suite("list_paging_smoke", [PY, str(TESTS / "list_paging_smoke.py"), "--card", str(args.save)], 300,
                 note="L1 / R1 paging (list_page_step): the classic quick misc list and loot list and the modern Loot "
                      "screen and the workshop gem picker move the step a press, stop at both ends (no wrap), step 0 (the default) moves nothing; "
                      "classic Items and Storage and the modern Container: L1 / R1 their category with paging off (L2 / R2 nothing), "
                      "with it on L1 / R1 page and L2 / R2 change the category (the Container's prompt L2 / R2)")]
          if args.save.exists() else []),
        *([Suite("ui_map_smoke", [PY, str(TESTS / "ui_map_smoke.py"), "--card", str(args.save)], 300,
                 note="Map frame (MENU5 with the shell's chrome): same map status, mapPaling, cursor memories, "
                      "settings, menu / HUD state, scene buffer, camera and VRAM as the original map screen by pad "
                      "and by pointer; areas, completion, pad and pointer limits, the area list, paling, close, "
                      "soft resets, 16:9")]
          if args.save.exists() else []),
        *([Suite("ui_manual_smoke", [PY, str(TESTS / "ui_manual_smoke.py"), "--card", str(args.save)], 300,
                 note="Quick manual (MENUE native): manualDisplayState, cursor memories, HUD/world flags, heap as "
                      "the original by pad and pointer; sounds played = the original's (pad) and the manual's "
                      "requests (pad, pointer); text = disc decode for 14 topics; sprite/rule counts, a blink, "
                      "canvas pixels; button art as device prompts; 16:9; reset")]
          if args.save.exists() else []),
        *([Suite("ui_score_smoke", [PY, str(TESTS / "ui_score_smoke.py"), "--card", str(args.save)], 600,
                 note="Score (MENU9 native, its own _calculateProgress): scoredata, roomFlags, cursor memories, "
                      "score / rank, sounds and the close state as the original by pad; boundaries against a port "
                      "of the rules; Square idempotent; text = MENU9's statics; MON.BIN = _monBinData; pointer at "
                      "4:3 and 16:9 (one SDL click); theme reload and RPC override; card copy unchanged")]
          if args.save.exists() else []),
        *([Suite("ui_scale_smoke", [PY, str(TESTS / "ui_scale_smoke.py"), "--card", str(args.save)], 2400,
                 note="Interface size (ui_scale): 100 % the layout as designed; at 175 % at 4:3 and 16:9 and with "
                      "ui_text_min 2.2 and 3.0, every tab (an unreachable one fails), the System pages and Score's sections with no text past the "
                      "edges, none cut at the side, none on another (the RPC ui_menu layout audit, paragraphs too); the classic "
                      "screens at the defaults the same pixels as with the keys absent; the ui_text scale round trip at 150 %")]
          if args.save.exists() else []),
        *([Suite("ui_hits_display_rate_smoke", [PY, str(TESTS / "ui_hits_display_rate_smoke.py"), "--card", str(args.save)], 300,
                 note="The Score list's hit rectangles at the display's rate (144 Hz sim) are the builds' alone (interpolation off), "
                      "step by step through a focus glide: the display-rate passes publish none")]
          if args.save.exists() else []),
        *([Suite("ui_bestiary_viewer_smoke", [PY, str(TESTS / "ui_bestiary_viewer_smoke.py"), "--card", str(args.save)],
                 600,
                 note="Bestiary viewer: MENU9's own Encyclopaedia viewer runs (ui_menus off); native: a foe's model "
                      "through MENU9's ZUD loader on the shared model host (shown, stick / drag turn, R1 next foe, "
                      "Cross: heap and slot 1 back), a close during the load drains it; the wait for a HUD-free backdrop is its own; "
                      "an abandoned session finishes the load at once; the Ashley tab on the host")]
          if args.save.exists() else []),
        *([Suite("ui_workshop_smoke", [PY, str(TESTS / "ui_workshop_smoke.py"), "--card", str(args.save)], 300,
                 note="Items > Workshop: same bag, indices and MENUC cursor memories as the original Setup screen "
                      "(MENUC / MENU8) for repair, gems, disassemble (equipped too), assemble, rename, combine x3")]
          if args.save.exists() else []),
        *([Suite("crafting_smoke", [PY, str(TESTS / "crafting_smoke.py"), "--card", str(args.save)], CRAFTING_SMOKE_S,
                 note="rood.game.effect workshop.combine / container.fetch / workshop.assemble / equip.weapon: the bag, "
                      "indices and Ashley's record as the original Assemble / Equip / Combine screens leave them (blades, armour, "
                      "shields, a fetched blade with the worn weapon), the reload's busy; container.fetch against MENUD's "
                      "take-out (bag, containerEmpty, counts); the menu.workshop_screen hook, classic and modern: open, "
                      "buttons, back, classic, close mid-route, plugin off is the original, a reload settles; the rood.crafting "
                      "route runner: its Lua tests, and routes run by the plugin (a stored input, through the worn weapon "
                      "with Reassemble, two stored copies) equal to the same by hand in the original screens"),
          Suite("crafting_screens_smoke", [PY, str(TESTS / "crafting_smoke.py"), "--card", str(args.save), "--only",
                                           "craft_screens"], CRAFTING_SCREENS_S,
                 note="the rood.crafting screens (Make, Any weapon, Confirm, one press runs a route): the rows drawn, "
                      "the classic look's window / font / prompts the game's with the hand on the focused row, the pieces "
                      "holding their edges (classic 16:9), the modern look's rows, margins, theme colours, sections, "
                      "sort card and Details (4:3 and 16:9), the route's bag equal to the runner's; "
                      "its own suite: run it when the plugin's screens or the classic draw change")]
          if args.save.exists() else []),
        *([Suite("save_state_keys_smoke", [PY, str(TESTS / "save_state_keys_smoke.py"), "--card", str(args.save)], 300,
                 note="save states off: F5 and F9 say to enable them in Options, once a press; no state written or loaded")]
          if args.save.exists() else []),
        *([Suite("snapshot_field_wait_smoke", [PY, str(TESTS / "snapshot_field_wait_smoke.py"), "--card", str(args.save)], 300,
                 note="outside the field wait no state is taken: RPC save refused, F5 says so, the autosave waits for the "
                      "field wait, the in-process rewind still marks there")]
          if args.save.exists() else []),
        *([Suite("player_state_smoke", [PY, str(TESTS / "player_state_smoke.py"), "--card", str(args.save)], 300,
                 note="rood.game inventory / weapons / armour / equipment / workshop / combine / craftable and RPC "
                      "game_state / combine_preview: the records, the Items screen's lists, Lua tables once per vsync; "
                      "the preview leaves the state hash unchanged and equals the original Combine screen's record")]
          if args.save.exists() else []),
        *([Suite("data_menu_gutter_smoke", [PY, str(TESTS / "data_menu_gutter_smoke.py"), "--card", str(args.save)], 300,
                 note="the original Data page in 16:9 and 4:3: the field HUD kept drawn behind its picture shows nowhere "
                      "beside it (the view's sides are black)")]
          if args.save.exists() else []),
        *([Suite("ui_data_smoke", [PY, str(TESTS / "ui_data_smoke.py"), "--card", str(args.save)], 600,
                 note="Data screen (MENU7 under a native frame): save bytes = the original's by pad and by mouse "
                      "(pinned keystream), one write, overwrite No / Yes, load = the original's blocks, errors "
                      "(no card, corrupt, full, blank, refused, unformatted), exits; player cards hashed unchanged")]
          if args.save.exists() else []),
        *([Suite("container_import_check", [PY, str(TESTS / "container_import_check.py"), "--card", str(args.save)], 120,
                 binary=None,
                 note="the card's own container and one built from its bag import into the resident store and write back "
                      "as a card image gets it: byte for byte")]
          if args.save.exists() else []),
        *([Suite("container_resident_check", [PY, str(TESTS / "container_resident_check.py"), "--card", str(args.save)], 600,
                 note="a loaded save's container becomes the resident one: the card's imported, a matching sidecar's whole "
                      "(past the card's limits, references past a byte), a stale / unknown-version / damaged sidecar ignored")]
          if args.save.exists() else []),
        *([Suite("container_journey_check", [PY, str(TESTS / "container_journey_check.py"), "--card", str(args.save)], 600,
                 note="items sent to storage, an ordinary save writes the file's sidecar (the container's items, sound), "
                      "and a new process's Continue holds the same container")]
          if args.save.exists() else []),
        *([Suite("ui_container_smoke", [PY, str(TESTS / "ui_container_smoke.py"), "--card", str(args.save)], 2400,
                 note="Container (MENU7 framed, MENUD native): at MENUD's exit the bag, the storage, containerEmpty, "
                      "the menu state and pointers = the original's by pad (sorts, discard, merge / swap, staging, "
                      "cancel warning and revert, no card: each checked done) and by mouse (Remove, prompts, "
                      "save list), cursor memories = by pad; saved cards byte-identical (pinned keystream); "
                      "soft resets; player cards hashed unchanged")]
          if args.save.exists() else []),
        *([Suite("ui_system_smoke", [PY, str(TESTS / "ui_system_smoke.py"), "--card", str(args.save)], 300,
                 note="System screen through the shell: a row per settings page live + saved (debounce, Cross), "
                      "greyed rows, slider drag, binding capture (blocks navigation, Esc, pad, reset), Data, relaunch")]
          if args.save.exists() else []),
        Suite("cursor_autohide_smoke", [PY, str(TESTS / "cursor_autohide_smoke.py")], 180,
              note="the mouse cursor hides after a gamepad event and returns on the mouse or a key; the F1 overlay "
                   "keeps it; off never hides; saved (injected SDL events, RPC system cursor)"),
        Suite("system_settings_smoke", [PY, str(TESTS / "system_settings_smoke.py"),
                                        *(["--card", str(args.save)] if args.save.exists() else [])], 360,
              note="System settings: brightness, master volume (WAV), window mode, binding capture (SDL events; "
                   "key works in the field), saved and back after a relaunch with widescreen / perspective kept"),
        *([Suite("options_classic_smoke", [PY, str(TESTS / "options_classic_smoke.py"), "--card", str(args.save)], 400,
                 note="Option pages in the game's Option screen (classic): entries after the nine rows, rows = the "
                      "page model's, values live + saved on leaving, the flyout, a sub-page, a plugin's page (header "
                      "skipped, action, hot reload), cursor memory past nine, Triangle; vs_main_settings and the "
                      "card unchanged; goldens of the Display page (original, font) when present")]
          if args.save.exists() else []),
        *([Suite("options_preview_all_smoke", [PY, str(TESTS / "options_preview_all_smoke.py"), "--card", str(args.save)], 900,
                 note="Every Option page (classic): each choice, toggle and slider offers the preview but the catalog's "
                      "opt-outs; a sample of each kind on each page: Square held hides the menu's pixels (the field in "
                      "play shows), the readout in a TrueType font, Left / Right while held apply at once; a binding "
                      "offers none")]
          if args.save.exists() else []),
        *([Suite("plugins_page_smoke", [PY, str(TESTS / "plugins_page_smoke.py"), "--card", str(args.save)], 400,
                 note="Options > Plugins (classic): the optional plugins listed with a switch each and no core one, a switch "
                      "turns rood.storage on and off at once (settings.cfg plugin_enabled) and the Items action menu follows")]
          if args.save.exists() else []),
        *([Suite("options_confirm_smoke", [PY, str(TESTS / "options_confirm_smoke.py"), "--card", str(args.save)], 400,
                 note="Keep these settings? (classic and modern): applied at once, the old value saved until kept, "
                      "KEEP / Cross / no answer (3 s, real time) / RPC keep; modern and classic rows = the page "
                      "model's for every core page")]
          if args.save.exists() else []),
        *([Suite("quit_smoke", [PY, str(TESTS / "quit_smoke.py"), "--card", str(args.save)], 900,
                 note="Quit to title (the soft reset's path) and Quit to desktop: the modern System entries, the "
                      "classic Option screen's last two entries, the RPC quit {to}; No keeps the game, Yes goes "
                      "(the title and Continue again; exit code 0 with the settings written)")]
          if args.save.exists() else []),
        Suite("window_mode_smoke", [PY, str(TESTS / "window_mode_smoke.py"),
                                    *(["--card", str(args.save)] if args.save.exists() else [])], 300,
              note="window mode cycled both ways twice (save room): no device loss, presents go on, windowed "
                   "image = window size; real window (Vulkan swapchain) only with ROOD_TEST_DESKTOP=1, else headless"),
        Suite("frame_space_smoke", [PY, str(TESTS / "frame_space_smoke.py")], 600,
              note="writes outside the frames in use reach the target before it is read: copies out of and into a buffer after "
                   "many texture-space uploads, a screen copy ended by a texture-space copy (widescreen), an upload after an engine reload"),
        Suite("flipped_sprite_smoke", [PY, str(TESTS / "flipped_sprite_smoke.py")], 180,
              note="textured quads (flipped sprites too) sample only their own texels: CPU, hardware 1x and 4x"),
        Suite("button_cells_smoke", [PY, str(TESTS / "button_cells_smoke.py")], 180,
              note="the ○ / × cells follow the button roles in a textured polygon as in a sprite (synthetic cells, hardware target)"),
        Suite("precise_quads_smoke", [PY, str(TESTS / "precise_quads_smoke.py")], 180,
              note="a closing talk bubble's glyph quads take the sub-pixel corners recorded by their items' keys (ui_subpixel)"),
        Suite("ui_lines_smoke", [PY, str(TESTS / "ui_lines_smoke.py")], 420,
              note="2D lines: 1x = CPU, 4x scale-thick, joins closed, no light dots along outlines; "
                   "vector talk bubbles follow the game's zoom, all shapes; options saved"),
        Suite("wire_sphere_smoke", [PY, str(TESTS / "wire_sphere_smoke.py"), *(["--card", str(args.save)] if args.save.exists() else [])], 300,
              note="the battle targeting sphere's wire drawn from the GTE's unrounded ends at ui_wire_width output pixels: thinner as the width falls"),
        Suite("menu_tint_classic_smoke", [PY, str(TESTS / "menu_tint_classic_smoke.py"), *(["--card", str(args.save)] if args.save.exists() else [])], 300,
              note="the menu tint on the game's own menus: the Command rows' panels take Slate / Crimson, the HUD and the 3D do not, the Original tint is the picture as it was"),
        Suite("lane_frozen_test", [PY, str(TESTS / "lane_frozen_test.py")], 300,
              note="build_compare lanes do not follow their worktree: shader_reload 0 and frozen plugins: an edited shader stage and plugin reload nothing; without them both reload"),
        Suite("rood_rpc_launch_test", [PY, str(TESTS / "rood_rpc_launch_test.py")], 300,
              note="games launched by rood_rpc: one from a short-lived thread survives it (PDEATHSIG follows the thread); one whose script ends on an exception does not outlive it"),
        Suite("text_fade_smoke", [PY, str(TESTS / "text_fade_smoke.py"), *(["--card", str(args.save)] if args.save.exists() else ["--skip-caution"])], 900,
              note="text without a box fading out (type 0 closing, type 6): glyphs at the opacity, no "
                   "PS1-resolution rectangle (font, original, overlay); the game's upload is seen with it off; a CAUTION box "
                   "closing at 144 Hz (render thread 2): its text and band change on at least 0.9 of the image pairs"),
        Suite("ui_text_msdf_smoke", [PY, str(TESTS / "ui_text_msdf_smoke.py")], 300,
              note="ui_text_field msdf | sdf: the setting, the label drawn from the three-channel field, its glyphs where "
                   "the one-channel field puts them"),
        Suite("ui_text_darken_smoke", [PY, str(TESTS / "ui_text_darken_smoke.py"), "--card", str(args.save)], 400,
              note="ui_text_stem_darkening: small lettering's ink rises with the amount (the Items status view in a 640 x 480 "
                   "window), large lettering (2880 x 2160) is unchanged by the default"),
        Suite("menu_fade_smoke", [PY, str(TESTS / "menu_fade_smoke.py")], 400,
              note="menu_fade plain: Items opening dims the frame to black in its own colour and the picture comes in "
                   "from black; the original's fade does not; the HUD's text is smooth in every closing frame"),
        Suite("ui_upscale_smoke", [PY, str(TESTS / "ui_upscale_smoke.py"),
                                   *(["--card", str(args.save)] if args.save.exists() else [])], 300,
              note="2D/UI MMPX: only 2D changes, atlas = CPU reference, palette kept, cache, VRAM rewrites"),
        Suite("settings_defaults_smoke", [PY, str(TESTS / "settings_defaults_smoke.py")], 120,
              note="the settings file keeps the keys that differ from the defaults (a default the user never chose is "
                   "not frozen into it); a file with every key still loads"),
        Suite("ui_text_smoke", [PY, str(TESTS / "ui_text_smoke.py"),
                                *(["--card", str(args.save)] if args.save.exists() else [])], 600,
              note="ui_text fonts: off = original path; bubble, HUD, menu change only inside glyph boxes, "
                   "text extents kept, settings"),
        *([Suite("menu_list_end_fade_smoke", [PY, str(TESTS / "menu_list_end_fade_smoke.py"), "--card", str(args.save)], 300,
                 note="a menu list's faded end rows keep their whole text with the text overlay (the Teleportation list "
                      "scrolled: the top row's text equals the overlay off's, not its first letter)")]
          if args.save.exists() else []),
        *([Suite("menu_row_align_smoke", [PY, str(TESTS / "menu_row_align_smoke.py"), "--card", str(args.save)], 600,
                 note="every menu row's label keeps its place in its band, and agrees with the other rows', on every image at "
                      "60 Hz (the field menu, Magic's classes and the Teleportation list coming in and at rest: no row set centred)")]
          if args.save.exists() else []),
        *([Suite("ui_text_columns_smoke", [PY, str(TESTS / "ui_text_columns_smoke.py"), "--card", str(args.save)], 600,
                 note="ui_text line layout keeps the columns the game pads a list into (the magic class list's \"(ATT)\" "
                      "starts every row at one x, also in the row that becomes the spells' heading), and sets no sentence in "
                      "them: the information box beside the list, the Quick Manual's pages, on a 144 Hz display too")]
          if args.save.exists() else []),
        *([Suite("ui_text_info_align_smoke", [PY, str(TESTS / "ui_text_info_align_smoke.py"), "--card", str(args.save)], 600,
                 note="a left-aligned line of the information box stays left at any width (the Equip screen's help as a two-line "
                      "message, the first line 200-260 pixels wide): both lines start at the margin, the printer's word (left) kept")]
          if args.save.exists() else []),
        *([Suite("ui_text_pictograph_smoke", [PY, str(TESTS / "ui_text_pictograph_smoke.py"), "--card", str(args.save)], 600,
                 note="the game's pictographs (○ △ □ × arrows Lv.) are glyphs of their line in the upgraded typography: each drawn between "
                      "its neighbours with the line's word spaces, where it stays while the message types out, and the Abilities help's")]
          if args.save.exists() else []),
        *([Suite("ui_text_body_colour_smoke", [PY, str(TESTS / "ui_text_body_colour_smoke.py"), "--card", str(args.save)], 600,
                 note="every glyph of a run of the upgraded typography in one palette is drawn in one full colour, icons included (the "
                      "style's letters' body index, not each original's highest): the Abilities help and rows, a manual page with a "
                      "coloured word, a talk bubble; coloured words and the rows' fades kept")]
          if args.save.exists() else []),
        *([Suite("ui_text_stroke_match_smoke", [PY, str(TESTS / "ui_text_stroke_match_smoke.py"), "--card", str(args.save)], 600,
                 note="stroke matching (default 0.25): the menu face's w's thinner strokes nearer the n's stem on a Quick Manual page "
                      "at a 4K internal resolution, the n, hyphens and commas as they were, no glyphs touching or past their room")]
          if args.save.exists() else []),
        *([Suite("damage_numbers_smoke", [PY, str(TESTS / "damage_numbers_smoke.py"), "--card", str(args.save)], 300,
                 note="battle number popups (poison damage, regen heal; a stat change): original = PS1 digits; "
                      "font draws them in place, legible, the game's value; UI text scale 2 about their middle")]
          if args.save.exists() else []),
        *([Suite("miss_stroke_smoke", [PY, str(TESTS / "miss_stroke_smoke.py"), "--card", str(args.save)], 300,
                 note="the MISS pop-up at ui_text font: its outline is solid (the CLUT's STP bit on the outline is the "
                      "lettering's to decide, not the stroke's), over a backdrop shown the stroke is near black")]
          if args.save.exists() else []),
        *([Suite("button_prompts_smoke", [PY, str(TESTS / "button_prompts_smoke.py"), "--card", str(args.save)], 400,
                 note="button prompts: original = PS1 glyphs; xbox/playstation/nintendo/keyboard icons only inside "
                      "the glyph boxes; auto follows the device; rebinding changes the icon; 1x; settings")]
          if args.save.exists() else []),
        *input_cases(scale),
        Suite("transition_fade_smoke", [PY, str(TESTS / "transition_fade_smoke.py"), "--card", str(args.save)], 600,
              note="door and cross-zone fades darken the lit picture monotonically to black and back (no unlit pop)"),
        Suite("title_fade_smoke", [PY, str(TESTS / "title_fade_smoke.py")]
              + (["--card", str(args.save)] if args.save.exists() else []), 300,
              note="the title's fade after Continue = the original frame by frame (4:3: no black box over the "
                   "menu, the backdrop fades; 16:9 brightness)"),
        Suite("out_unwritable_smoke", [PY, str(TESTS / "out_unwritable_smoke.py")], 300,
              note="a debug picture the game cannot write (ROOD_OUT missing) is skipped: no exit, no crash on the way out"),
        Suite("new_game_hud_smoke", [PY, str(TESTS / "new_game_hud_smoke.py")], 400,
              note="New Game from the title (the window's resolution as the internal one): no field HUD on the black between the "
                   "title's fade and the opening's picture"),
        Suite("load_screen_smoke", [PY, str(TESTS / "load_screen_smoke.py")], 400,
              note="NOW LOADING: auto loads straight through (no fixed waits, no picture; the restart fades out), always is the "
                   "original's picture and waits, a passed load_screen_delay presents the picture in auto's vblanks"),
        *([Suite("etm_load_fail_smoke", [PY, str(TESTS / "etm_load_fail_smoke.py"), "--card", str(args.save)], 300,
                 note="a failed ETM load (its texture page taken) leaves the loader idle, no read held and the heap as it was; "
                      "the next ETM load runs (load_etm.zig)")]
          if args.save.exists() else []),
        *([Suite("room_load_smoke", [PY, str(TESTS / "room_load_smoke.py"), "--card", str(args.save)], 900,
                 note="room-to-room loads are not waited out: warps through several rooms and zones take at most 4 vblanks "
                      "and 150 ms from the unloaded room to the first frame (auto), always is the original's 15 to 30 vblanks, "
                      "a load past load_screen_delay presents, no picture, and is the same game (vblanks, memory), the state and the recorded mix equal always's")]
          if args.save.exists() else []),
        Suite("post_smoke", [PY, str(TESTS / "post_smoke.py"), "--card", str(args.save)], 600,
              note="post stack: each effect changes only the 3D, defaults neutral, presets, profiles save/load and "
                   "blend, lens blur only in field play (not title, attract, cutscene, menu)"),
        *([Suite("tonemap_ratio_smoke", [PY, str(TESTS / "tonemap_ratio_smoke.py"), "--card", str(args.save)], 300,
                 note="tone curves keep a colour's ratios: saturated texels keep R/B from 0 to +3 EV (aces, agx, filmic, "
                      "neutral), and light far above white still reaches white")]
          if args.save.exists() else []),
        *([Suite("tunables_smoke", [PY, str(TESTS / "tunables_smoke.py"), "--card", str(args.save)], 300,
                 note="tunables in data: settings keys read back and reach their modules, post shoulder / tilt "
                      "feather / sharpen and vignette gains change the 3D (defaults pixel-identical), prompt "
                      "colours recolour the icons, smart walls' timing, fog presets reload live")]
          if args.save.exists() else []),
        Suite("dof_smoke", [PY, str(TESTS / "dof_smoke.py"), "--card", str(args.save)], 600,
              note="physical depth of field: off by default, blur grows with lower f-stops and away from the focus, "
                   "bokeh blade count / squeeze / cat's eye on the test card, unblurred title, attract, cutscene, "
                   "menu; first-person focus follows the centre (eased); Vulkan GPU ms"),
        Suite("dof_subject_smoke", [PY, str(TESTS / "dof_subject_smoke.py"), "--card", str(args.save)], 300,
              note="depth of field on the camera subject (the default): Ashley in the field (as On Ashley), an "
                   "enemy's caster from its wind-up (eased, sharper than on Ashley), Ashley after; a rule as data; "
                   "the targeted actor"),
        Suite("dof_face_smoke", [PY, str(TESTS / "dof_face_smoke.py"), "--card", str(args.save)], 300,
              note="depth of field on a character's face: a close high view of Ashley focuses on his head (his "
                   "skeleton's, not his centre), the in-focus zone holds his whole body, Focus on / Body in focus "
                   "are data"),
        Suite("dof_range_smoke", [PY, str(TESTS / "dof_range_smoke.py"), "--card", str(args.save)], 300,
              note="depth of field on actor and target (the default): an enemy's cast reports both actors and a depth "
                   "range holding both, both sharp in the picture (the target soft on the actor alone), near = far "
                   "equals today's single plane, margin and cap as data"),
        Suite("dof_handover_smoke", [PY, str(TESTS / "dof_handover_smoke.py"), "--card", str(args.save)], 600,
              note="depth of field handovers keep Ashley sharp: on every image of his attack and of the camera's "
                   "return after an enemy's action his chest depth is inside the in-focus zone; the hold is a setting"),
        Suite("dof_loading_smoke", [PY, str(TESTS / "dof_loading_smoke.py"), "--card", str(args.save)], 300,
              note="depth of field on, a save loaded from the title: the loading screen (no 3D) keeps the lens "
                   "blur off (no_3d), the room after it has it again"),
        Suite("occlusion_smoke", [PY, str(TESTS / "occlusion_smoke.py"), "--card", str(args.save)], 300,
              note="occlusion in play: a beam hiding Ashley fades around his (eased, a stable dither, the rest "
                   "solid), silhouettes tint his hidden pixels; in battle a wall hiding an enemy near his fades"),
        Suite("see_through_walls_smoke", [PY, str(TESTS / "see_through_walls_smoke.py"), "--card", str(args.save)], 300,
              note="see-through cut walls (Vulkan): on, the walls in the way solid but for a soft window around "
                   "Ashley, one layer, no black outside; the window follows him; the cutaway angle shows no black slab"),
        Suite("see_player_smoke", [PY, str(TESTS / "see_player_smoke.py"), "--card", str(args.save)], 300,
              note="seeing Ashley through walls (see_player, Vulkan): auto with the game's camera cuts nothing, a "
                   "camera's request holds a frame; on, a wall in front of him opens (soft and dither) to show him, "
                   "the floor at his feet stays, a beam over his legs opens and the wall behind him is never cut"),
        Suite("render_ids_parity_smoke", [PY, str(TESTS / "render_ids_parity_smoke.py"), "--card", str(args.save)], 300,
              note="the renderer's list ids are not the game's state: walls classic against hole (a list more a room "
                   "draw) from one mark, every vsync's saved state the same but for the frame's draw items"),
        Suite("wall_pieces_smoke", [PY, str(TESTS / "wall_pieces_smoke.py"), "--card", str(args.save)], 300,
              note="wall pieces (zone 48 room 4): smart migrates to angle 20; pieces whole at 4 yaws, cut only in "
                   "the way, still, no more black than the game's mask; a fine stick sweep never flickers; zoomed "
                   "in, the wall over the middle near the camera is cut"),
        Suite("walls_classic_smoke", [PY, str(TESTS / "walls_classic_smoke.py"), "--card", str(args.save)], 300,
              note="Walls Classic, the default (zone 43 room 0, zoomed out at yaw 512): the drawn groups and the "
                   "picture over the back of the room are the game's own mask's, the workshop's roof left out"),
        Suite("occlusion_soft_smoke", [PY, str(TESTS / "occlusion_soft_smoke.py"), "--card", str(args.save)], 300,
              note="occlusion's looks: the dither a screen door its cell, density and animation change; the soft look "
                   "a smooth wash that dims to the ellipse's rim, his colours through the beam (Vulkan)"),
        Suite("aa_smoke", [PY, str(TESTS / "aa_smoke.py")], 300,
              note="anti-aliasing: each method renders, smooths edges, keeps texels and 2D; interpolation"),
        *([Suite("resolution_switch_smoke", [PY, str(TESTS / "resolution_switch_smoke.py"), "--card", str(args.save)], 300,
                 note="a change of internal resolution leaves the texture store's versions alone (no refill burst: a save point's "
                      "column blinked out), and a lower need of auto/supersampling waits (internal_resolution_hold) (Vulkan)")]
          if args.save.exists() else []),
        *([Suite("resolution_round_trip_smoke", [PY, str(TESTS / "resolution_round_trip_smoke.py"), "--card", str(args.save)], 300,
                 note="an internal-resolution round trip (auto included, 16:9 and 4:3) comes back to the scales it started at; auto keeps "
                      "the fixed choice for Match window off, and saves as auto (Vulkan)")]
          if args.save.exists() else []),
        *([Suite("aa_flip_smoke", [PY, str(TESTS / "aa_flip_smoke.py"), "--card", str(args.save)], 900,
                 note="flipping the aa setting (MSAA/SSAA/SMAA, photo mode, presets, menus) at real pace under the validation layer "
                      "with attachment checks: no device loss; a lost device is said, saved and restarted once (Vulkan)")]
          if args.save.exists() else []),
        Suite("coplanar_order_smoke", [PY, str(TESTS / "coplanar_order_smoke.py"),
                                       *(["--card", str(args.save)] if args.save.exists() else [])], 420,
              note="coplanar room surfaces (attract cutscene papers; decals in rooms) paint in PS1 order, stable"),
        Suite("actor_room_order_smoke", [PY, str(TESTS / "actor_room_order_smoke.py"),
                                         *(["--card", str(args.save)] if args.save.exists() else [])], 1500,
              note="characters near room surfaces in the room's PS1 order (issue 18: the leg in the zone 4 "
                   "doorway drawn), depth beyond the window (a leg further behind, Ashley behind a beam)"),
        Suite("golden_frames", [PY, str(TESTS / "golden_frames.py")], 600,
              note="references in pc/build/golden"),
        Suite("soak", [PY, str(TESTS / "soak.py"), "--frames", str(args.soak_frames), "--max-launches", "2"],
              900, note=f"{args.soak_frames} vsyncs of play from New Game"),
        *([Suite("soak:save", [PY, str(TESTS / "soak.py"), "--frames", str(args.soak_frames), "--max-launches", "2",
                               "--card", str(args.save)], 900,
                 note=f"{args.soak_frames} vsyncs from a copy of {os.path.relpath(args.save, ROOT)}")]
          if args.save.exists() else []),
    ]]


from test_saves import default_card, default_save  # noqa: E402,F401 (the tests' pinned saves; card_fixtures and the suites use them)


def stale_binaries(selected):
    """Game binaries older than the newest port or game source."""
    newest = max(p.stat().st_mtime for d in ("pc/src",) for p in (ROOT / d).rglob("*")
                 if p.suffix in (".c", ".cpp", ".h", ".comp", ".glsl"))
    names = {s.binary for s in selected if s.binary}
    out = []
    for name in sorted(names):
        if os.environ.get("ROOD_ARCH") == "64":  # one LP64 binary serves every suite
            path = ROOT / "pc/build/boot64/rood_battle_probe"
        else:
            path = ROOT / "pc/build/boot" / name
        if not path.exists():
            out.append(f"{name} is missing")
        elif path.stat().st_mtime < newest:
            out.append(f"{name} is older than the sources")
    return out


# Suites that start from a test checkpoint (checkpoints.launch_at): they wait
# while snapshot_equivalence makes the save states, so it runs first beside
# a suite that does not.
CHECKPOINT_SUITES = {
    "render_ids_parity_smoke", "item_frame_settings_smoke", "platform_tint_smoke", "room_mover_motion_smoke", "room_group_follow_smoke", "camera_moving_groups_smoke",
    "frame_space_smoke", "hw_calls_smoke", "probe_gi_smoke", "animation_smoke", "editor_cutaway_smoke", "editor_undo_smoke", "editor_selection_smoke", "editor_schema_smoke", "editor_transform_smoke", "barn_doors_smoke", "editor_handles_smoke", "facing_cutaway_smoke",
    "camera_stick_smoke", "camera_stick_menus_smoke", "field_heal_smoke", "editor_snap_smoke", "editor_roomload_smoke", "editor_roomload_auto_smoke", "room_browser_smoke", "room_entry_sound_smoke", "absent_actor_smoke", "room_load_smoke", "etm_load_fail_smoke", "determinism_smoke", "route_continuation_smoke", "ending_smoke", "stream_smoke",
    "light_actors_smoke", "fixture_lighting_smoke", "sky_smoke", "game_sky_smoke", "sky_native_smoke", "weather_native_smoke", "prims_native_smoke", "trail_edge_smoke", "effects_world_smoke", "effects_world_attached_smoke", "effects_stage_native_smoke", "effects_particles_native_smoke", "actor_action_smoke", "effects_native_census_smoke", "weather_box_smoke", "bubbles_native_smoke", "glow_stability_smoke", "lighting_presets_smoke",
    "gi_lag_smoke", "texture_animation_smoke", "save_menu_smoke", "screen_owner_smoke", "scanline_sides_smoke", "ui_text_snap_smoke", "menu_open_scale_smoke", "menu_open_slide_smoke", "camera_stick_close_smoke", "camera_stick_sphere_smoke", "camera_stick_action_smoke", "bone_place_smoke", "sound_view_smoke", "cast_turn_smoke", "action_camera_smoke", "outside_map_smoke", "camera_return_smoke", "fps_camera_smoke", "file_flash_smoke", "effect_opcode_smoke", "narrowed_2d_smoke", "range_disk_smoke", "weapon_slots_smoke", "ui_menus_smoke",
    "end_screen_font_smoke", "end_screen_close_smoke", "ui_lines_smoke", "wire_sphere_smoke", "menu_tint_classic_smoke", "ui_text_smoke", "ui_text_columns_smoke", "ui_text_info_align_smoke", "ui_text_pictograph_smoke", "ui_text_body_colour_smoke", "ui_text_stroke_match_smoke", "menu_list_end_fade_smoke", "menu_row_align_smoke", "info_box_smoke", "menu_edges_smoke", "menu_edges_screens_smoke", "menu_edges_tour_smoke", "button_prompts_smoke", "button_roles_symbols_smoke", "coplanar_order_smoke", "actor_room_order_smoke", "atmosphere_smoke", "baked_lighting_defaults_smoke",
    "void_fog_smoke", "snapshot_census_smoke", "snapshot_route_census_smoke", "snapshot_heap_restart_smoke", "snapshot_stale_links_smoke", "snapshot_two_part_smoke", "snapshot_heap_kinds_smoke", "snapshot_warp_smoke",
    "fog_sim_smoke", "fog_volume_smoke", "particles_smoke", "save_point_glow_smoke", "emissive_smoke", "emissive_colour_map_smoke", "ui_ashley_smoke", "ui_ashley_stability_smoke",
    "ui_equip_smoke",
    "ui_system_smoke", "ui_abilities_smoke", "ui_items_smoke", "quick_sort_smoke", "ui_items_pickup_smoke", "menu0_levelled_smoke", "fast_travel_smoke", "fast_travel_shell_smoke", "save_safe_smoke", "save_anywhere_smoke", "autosave_smoke", "room_state_smoke", "post_smoke", "tonemap_ratio_smoke", "dof_smoke", "dof_subject_smoke", "dof_face_smoke", "dof_range_smoke", "dof_handover_smoke", "occlusion_smoke", "occlusion_soft_smoke", "see_through_walls_smoke", "see_player_smoke", "wall_pieces_smoke", "walls_classic_smoke",
    "transition_fade_smoke", "title_fade_smoke", "new_game_hud_smoke", "ui_loot_smoke", "list_paging_smoke", "ui_workshop_smoke", "player_state_smoke", "save_state_keys_smoke", "snapshot_field_wait_smoke", "crafting_smoke", "crafting_screens_smoke", "window_mode_smoke",
    "options_classic_smoke", "options_preview_all_smoke", "plugins_page_smoke", "options_confirm_smoke", "quit_smoke",
    "ui_map_smoke", "ui_manual_smoke", "hud_label_solid_smoke", "damage_numbers_smoke", "damage_present_smoke", "actor_word_present_smoke", "status_labels_smoke", "hud_marker_present_smoke", "emote_edge_smoke", "fade_hud_smoke", "window_present_smoke", "status_present_smoke", "gauge_native_present_smoke", "miss_stroke_smoke", "platform_shadow_smoke",
    "ui_ashley_backdrop_smoke", "ui_data_smoke", "data_menu_gutter_smoke", "ui_container_smoke", "interp_menu_2d_smoke",
    "ui_ashley_detail_smoke", "ui_score_smoke", "ui_bestiary_viewer_smoke", "ui_hits_display_rate_smoke", "ui_scale_smoke", "snapshot_resume_smoke", "engine_reload_smoke", "engine_reload_render_smoke", "frame_cost_smoke", "display_rate_smoke", "gauge_present_smoke", "menu_present_smoke", "text_native_smoke", "kept_runs_smoke", "item_state_smoke", "options_slider_present_smoke", "modern_present_smoke", "title_present_smoke", "title_panel_fade_smoke", "text_present_smoke", "sphere_present_smoke", "map_present_smoke", "minimap_present_smoke", "map_label_state_smoke", "picture_state_smoke", "gauge_rewind_smoke", "render_list_memory_smoke",
    "hud_bench_smoke", "classic_hud_smoke", "classic_panels_smoke", "hud_figure_smoke",
    "repl_smoke", "lua_imgui_smoke", "photo_foundation_smoke", "photo_engine_reload_smoke", "photo_mode_smoke", "photo_pose_smoke", "photo_firstmove_smoke", "photo_savepoint_smoke", "photo_pace_smoke", "photo_full_room_smoke", "photo_equipment_smoke", "studio_smoke", "studio_window_smoke", "studio_locate_smoke",
    "cutscene_player_smoke", "cutscene_viewer_smoke", "cutscene_sequencer_smoke", "cutscene_freecam_smoke",
    "text_fade_smoke", "menu_fade_smoke", "ui_text_msdf_smoke", "ui_text_darken_smoke",
    "renderer_readback_smoke", "watch_files_smoke",
}


# Game suites heavy on the GPU (the path tracer, probe GI, NRD; the light
# they check after N vsyncs): at most --heavy-jobs of them run at once,
# whatever -j is; with more, the shared GPU made them fail. Keep it to
# those: in a full run the capped ones form a queue of their own (their
# summed time / --heavy-jobs is a floor for the run's wall time).
HEAVY_SUITES = {
    "rood_studio_smoke", "mesh_race_stress_test", "studio_lights_smoke", "studio_ghost_smoke", "studio_orient_smoke", "material_agent_hints_smoke",
    "glow_stability_smoke", "save_point_glow_smoke", "probe_gi_smoke", "gi_smoke", "gi_repeat_smoke", "gi_lag_smoke", "nrd_smoke", "window_light_shadow_smoke",
    "rt_camera_smoke", "renderer_readback_smoke", "vk_validation_menu_smoke", "aa_flip_smoke", "studio_smoke", "studio_locate_smoke", "open_in_studio_smoke", "sky_smoke", "game_sky_smoke", "lighting_presets_smoke", "emissive_smoke", "ui_ashley_stability_smoke",
}


def cpu_temperature():
    """The CPU package temperature in degrees C from hwmon (coretemp's
    "Package id 0", k10temp's Tctl, else the hottest coretemp/k10temp/zenpower
    input), or None where there is none."""
    best = None
    for hwmon in pathlib.Path("/sys/class/hwmon").glob("hwmon*"):
        try:
            if (hwmon / "name").read_text().strip() not in ("coretemp", "k10temp", "zenpower"):
                continue
            for label in hwmon.glob("temp*_label"):
                value = int(label.with_name(label.name.replace("_label", "_input")).read_text()) / 1000
                if label.read_text().strip() in ("Package id 0", "Tctl", "Tdie"):
                    return value
                best = value if best is None else max(best, value)
        except (OSError, ValueError):
            continue
    return best


class ThermalGate:
    """Before each suite starts: if the CPU package is at --thermal-pause
    degrees or more, wait (no new suite starts; the running ones go on) until
    it is at --thermal-resume or less, for at most --thermal-wait seconds."""

    def __init__(self, args):
        self.pause, self.resume, self.limit = args.thermal_pause, args.thermal_resume, args.thermal_wait
        self.lock = threading.Lock()
        self.waited = 0.0

    def wait(self, name):
        if not self.pause:
            return
        with self.lock:  # one waiter reports; the others queue behind it
            t = cpu_temperature()
            if t is None or t < self.pause:
                return
            print(f"thermal: CPU package {t:.0f} C (>= {self.pause}); {name} waits for {self.resume} C", flush=True)
            start = time.monotonic()
            while t is not None and t > self.resume and time.monotonic() - start < self.limit:
                time.sleep(2)
                t = cpu_temperature()
            self.waited += time.monotonic() - start
            print(f"thermal: {t:.0f} C after {time.monotonic() - start:.0f} s; {name} starts", flush=True)


def run_lanes(order, args, run):
    """Run `order` ((index, suite) pairs, in that order of preference) in two
    lanes: the game suites (--gpu-jobs at once, of them at most --heavy-jobs
    of HEAVY_SUITES) and the rest (CTest, lints, scans, build checks;
    --cpu-jobs), so a lint never takes a game's slot or waits for one. A free
    game slot takes the first waiting suite it may run, so a capped heavy
    suite never holds a slot while it waits."""
    cond = threading.Condition()
    waiting = {True: [item for item in order if item[1].gpu], False: [item for item in order if not item[1].gpu]}
    heavy = [0]
    gate = ThermalGate(args)

    def take(gpu):
        with cond:
            while True:
                items = waiting[gpu]
                if not items:
                    return None
                # snapshot_equivalence first (the checkpoint suites wait for its save states: a
                # heavy one in every slot would wait for it forever), then a heavy suite while
                # one of their slots is free: their queue starts at once
                free = gpu and heavy[0] < args.heavy_jobs
                for item in sorted(items, key=lambda item: (item[1].name != "snapshot_equivalence",
                                                            not (free and item[1].name in HEAVY_SUITES))):
                    if not gpu or item[1].name not in HEAVY_SUITES or heavy[0] < args.heavy_jobs:
                        items.remove(item)
                        if gpu and item[1].name in HEAVY_SUITES:
                            heavy[0] += 1
                        return item
                cond.wait()  # only capped heavy suites left: until one ends

    def worker(gpu):
        while (item := take(gpu)) is not None:
            index, suite = item
            try:
                gate.wait(suite.name)
                run(suite, index)
            except Exception:  # the runner's own error: the suite shows as NOT RUN
                traceback.print_exc()
            finally:
                with cond:
                    if gpu and suite.name in HEAVY_SUITES:
                        heavy[0] -= 1
                    cond.notify_all()

    threads = [threading.Thread(target=worker, args=(gpu,)) for gpu, n in ((True, args.gpu_jobs), (False, args.cpu_jobs))
               for _ in range(max(1, n))]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    return gate.waited


def file_hash(path, h=None):
    h = h or hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h


def snapshot_cache(config):
    """pc/build/test-snapshots/<config>-<hash of the game binary and the
    disc data>: the checkpoints' save states for this build (older builds'
    directories of the config are removed)."""
    h = file_hash(rood_rpc.BINARY)
    for data in (ROOT / "data/SLUS_010.40", ROOT / "disks/SLUS-01040.bin"):
        if data.exists():
            st = data.stat()
            h.update(f"{data.name} {st.st_size} {st.st_mtime_ns}".encode())
    base = ROOT / "pc/build/test-snapshots"
    directory = base / f"{config}-{h.hexdigest()[:16]}"
    if base.exists():
        for old in base.glob(f"{config}-*"):
            if old != directory:
                shutil.rmtree(old, ignore_errors=True)
    directory.mkdir(parents=True, exist_ok=True)
    return directory


def schedule(selected, timings, config):
    """Longest first by the last run's times (a quarter of the timeout for a
    suite without one), so the lanes finish together; snapshot_equivalence
    first, beside the longest suite that does not wait for its save states."""
    try:
        known = json.loads(timings.read_text()).get(config, {})
    except (OSError, ValueError):
        known = {}
    items = sorted(enumerate(selected), key=lambda item: -known.get(item[1].name, item[1].timeout / 4))
    first = [item for item in items if item[1].name == "snapshot_equivalence"]
    rest = [item for item in items if item[1].name != "snapshot_equivalence"]
    if first:
        free = next((item for item in rest if item[1].name not in CHECKPOINT_SUITES), None)
        if free:
            rest.remove(free)
            rest.insert(0, free)
    return first + rest


# What a budget never defers, whatever the estimates say (a checkout with no recorded times
# estimates high): the game boots, the opening draws, the frames match.
QUICK_CORE = {"ps1_address_lint", "lua_stub_static", "ctest", "rpc_smoke", "opening_smoke", "golden_frames", "title_fade_smoke",
              "ownership_smoke", "null_backend_smoke"}


def fit_budget(selected, timings, config, seconds):
    """(kept, deferred): the selection cut to `seconds` of estimated time
    (the last run's, else a quarter of the timeout): QUICK_CORE first, then
    shortest first, in the selection's order; snapshot_equivalence stays with
    the checkpoint suites it makes save states for, and counts against the
    budget."""
    try:
        known = json.loads(timings.read_text()).get(config, {})
    except (OSError, ValueError):
        known = {}
    def cost(suite):
        return known.get(suite.name, suite.timeout / 4)
    names = {s.name for s in selected}
    used, keep = 0.0, set()
    snapshot = next((s for s in selected if s.name == "snapshot_equivalence"), None)
    for suite in sorted((s for s in selected if s is not snapshot), key=lambda s: (s.name not in QUICK_CORE, cost(s))):
        extra = cost(suite)
        if snapshot and suite.name in CHECKPOINT_SUITES and snapshot.name not in keep:
            extra += cost(snapshot)
        if used + extra > seconds and suite.name not in QUICK_CORE:
            continue
        used += extra
        keep.add(suite.name)
        if snapshot and suite.name in CHECKPOINT_SUITES:
            keep.add(snapshot.name)
    assert keep <= names
    return [s for s in selected if s.name in keep], [s for s in selected if s.name not in keep]


def record_durations(timings, config, results):
    try:
        data = json.loads(timings.read_text())
    except (OSError, ValueError):
        data = {}
    data.setdefault(config, {}).update({name: round(elapsed, 1) for name, (result, elapsed, _, _) in results.items()
                                        if result != "SKIP"})
    timings.write_text(json.dumps(data, indent=1, sort_keys=True) + "\n")


RAW_PACKET_LINE = "[ot] a raw packet is linked in a table"


def raw_packet_lines(out):
    """The tripwire's lines in the logs under a suite's output directory (one per file at most)."""
    found = []
    for path in sorted(pathlib.Path(out).rglob("*.log")):
        try:
            for line in path.read_text(errors="replace").splitlines():
                if RAW_PACKET_LINE in line:
                    found.append(f"{path.name}: {line.strip()}")
                    break
        except OSError:
            pass
    return found


def gpu_memory_lines(out):
    """rood_rpc's graphics memory failures (a game's own failed Vulkan allocations) in the logs under a suite's output
    directory: the games a suite starts without rood_rpc.Game too."""
    found = []
    for path in sorted(pathlib.Path(out).rglob("*.log")):
        message = rood_rpc.gpu_memory_check(path)
        if message:
            found.append(message)
    return found


# The process groups of the suites running now (each starts its own session, so a signal to run.py does not reach
# it): stopping run.py kills them too (stop_suites).
RUNNING = set()
RUNNING_LOCK = threading.Lock()


def stop_suites(signum, _frame):
    """SIGTERM, SIGINT, SIGHUP: kill the running suites' process groups (their games, Xvfb, helpers), then end."""
    with RUNNING_LOCK:
        groups = list(RUNNING)
    for group in groups:
        try:
            os.killpg(group, signal.SIGKILL)
        except ProcessLookupError:
            pass
    print(f"\nrun.py: stopped by signal {signum}; killed {len(groups)} running suite(s)", flush=True)
    os._exit(128 + signum)


def run_suite(suite, index, args, mode, results, lock):
    out = OUT / suite.name.replace(":", "-")
    if suite.name.startswith("soak"):
        suite.command += ["--out", str(out / "soak")]
    command = suite.command
    if args.stall and command[0] == PY:  # its game stopped for a while (stall_inject.py)
        command = [PY, str(TESTS / "stall_inject.py"), *shlex.split(args.stall), "--"] + command[1:]
    if args.profile and command[0] == PY:  # the test's own Python time too (python.prof)
        command = [PY, "-c", PROFILED, str(out / "python.prof")] + command[1:]
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    log = out / "output.log"
    env = {k: v for k, v in os.environ.items()
           if (not k.startswith("ROOD_") or k in ("ROOD_ASSETS", "ROOD_DISC", "ROOD_SAVE_BASE_PROBE"))  # where file loads read from, and the image's path (asset_catalog.c): a lane's choice
           and k not in ("DISPLAY", "WAYLAND_DISPLAY", "SDL_VIDEO_DRIVER")}
    env.update(
        ROOD_OUT=str(out),
        ROOD_SAVE_DIR=str(out / "direct-saves"),
        ROOD_RPC=f"/tmp/rood-run-{os.getpid()}-{index}.sock",  # sun_path is 108 bytes
        ROOD_CARD1=str(out / "test-card1.mcd"),
        ROOD_CARD2=str(out / "test-card2-absent.mcd"),
        ROOD_LIGHTS=str(out / "lights"),
        ROOD_PREFABS=str(out / "prefabs"),
        ROOD_PLUGINS=str(out / "plugins"),  # none of the user's plugins (pc/user/plugins)
        ROOD_PLUGIN_DATA=str(out / "plugin_data"),
        ROOD_CONTENT=str(OUT / "content"),  # the suites' shared content tree, never the per-user folder (content_root.h)
        ROOD_USER_DATA=str(out / "user-data"),  # none of the player's data layer (pc/user/data)
        ROOD_MATERIALS_BAKED=str(out / "baked"),  # not the maps baked on this machine (material_bake.py)
        ROOD_IMGUI_INI=str(out / "imgui.ini"),  # not the player's window layout
        ROOD_HEADLESS=mode,
        ROOD_BUTTON_PROMPTS="original",  # the PS1 glyphs (button_prompts_smoke opts in)
        ROOD_AUDIO=f"wav:{out / 'audio.wav'}" if suite.name.startswith("input:") else "none",
        PYTHONUNBUFFERED="1",
        # A game being played beside the tests keeps the GPU first (Vulkan global priority).
        **({"ROOD_GPU_PRIORITY": "low"} if args.nice else {}),
        # The GPU is what limits the suites at once: a paused game nobody is talking to redraws
        # the same picture less often (after each request it still redraws at once).
        ROOD_PAUSED_REDRAW_HZ=os.environ.get("ROOD_PAUSED_REDRAW_HZ", "20"),
        # NVIDIA's OpenGL spins a core while it waits for the GPU (a frame-in-flight fence); with
        # the GPU shared by several games most of each game's time is that wait: sleep instead.
        __GL_YIELD=os.environ.get("__GL_YIELD", "USLEEP"),
        **({"ROOD_RPC_PROFILE": str(out / "rpc-profile.txt")} if args.profile else {}),
        # Save states of the test checkpoints (checkpoints.py), or none.
        **({"ROOD_TEST_SNAPSHOT_DIR": str(args.snapshot_dir)} if args.snapshot_dir else {"ROOD_TEST_SNAPSHOTS": "0"}),
        # llvmpipe (Xvfb, or EGL without a GPU) otherwise takes every core per game.
        LP_NUM_THREADS=os.environ.get("LP_NUM_THREADS", "4"),
        # The Vulkan pipeline cache (vk_core.c) of the test runs, not the user's.
        ROOD_VK_PIPELINE_CACHE=str(out.parent / "vk-pipelines.bin"),
        # ROOD_TEST_DESKTOP=1: window_mode_smoke opens a real window (fullscreen for a few seconds) on this
        # display; every other suite stays headless.
        **({"ROOD_TEST_DESKTOP": "1", "ROOD_DESKTOP_DISPLAY": os.environ["DISPLAY"]}
           if os.environ.get("ROOD_TEST_DESKTOP") == "1" and os.environ.get("DISPLAY") else {}),
    )
    for key in ("ROOD_EGL_DEVICE", "ROOD_ARCH", "ROOD_RENDERER", "ROOD_VK_DEVICE", "ROOD_VK_VALIDATE",
                "ROOD_VK_RT", "ROOD_VK_PIPELINE_CACHE", "ROOD_RENDER_THREAD", "ROOD_RT_TRACE", "ROOD_STREAM_DIGEST"):  # renderer choices to test under, binary
        if key in os.environ:
            env[key] = os.environ[key]
    if args.nice and IONICE:  # idle I/O class: the player's disk reads first
        command = [IONICE, "-c", "3", *command]
    start = time.monotonic()
    with log.open("w") as output:
        idle = args.play_idle and not suite.idle_exempt

        def child():
            if args.nice:
                os.nice(args.nice)
            if idle:
                play_mode.idle_here()
        p = subprocess.Popen(command, cwd=ROOT, env=env, stdout=output, stderr=subprocess.STDOUT,
                             start_new_session=True, preexec_fn=child if args.nice or idle else None)
        with RUNNING_LOCK:
            RUNNING.add(p.pid)
        try:
            status = p.wait(timeout=suite.timeout)
            result = {0: "PASS", 77: "SKIP"}.get(status, f"FAIL ({status})")
        except subprocess.TimeoutExpired:
            result = "TIMEOUT"
        finally:
            # The suite's game, Xvfb and helpers share its process group.
            try:
                os.killpg(p.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            p.wait()
            with RUNNING_LOCK:
                RUNNING.discard(p.pid)
    elapsed = time.monotonic() - start
    if result == "PASS":  # the tripwire: a raw packet linked in an ordering table (boot_runtime.c raw_tripwire), in any log the suite's games wrote
        raw = raw_packet_lines(out)
        if raw:
            result = "FAIL (raw packet)"
            with log.open("a") as output:
                output.write("FAIL: a raw packet is linked in an ordering table (the tables are going: T4):\n" + "\n".join(raw) + "\n")
    gpu = gpu_memory_lines(out)  # (whatever the suite's own result: never a skip, a retry or a pass)
    if gpu:
        result = "FAIL (graphics memory)"
        with log.open("a") as output:
            output.write("\n".join(gpu) + "\n")
    if suite.name == "snapshot_equivalence" and args.snapshot_dir:
        (args.snapshot_dir / "building").unlink(missing_ok=True)  # the checkpoints' tests may go on
    pathlib.Path(env["ROOD_RPC"]).unlink(missing_ok=True)
    text = log.read_text(errors="replace").strip().splitlines()
    summary = next((line for line in reversed(text) if line.startswith(("PASS", "FAIL", "SKIP", "AssertionError",
                                                                          "RuntimeError", "Error"))),
                   text[-1] if text else "")
    with lock:
        results[suite.name] = (result, elapsed, log, summary)
        print(f"{result:<9} {elapsed:6.1f}s  {suite.name}", flush=True)


def make_parser():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("patterns", nargs="*", help="run suites whose names contain any of these")
    parser.add_argument("-j", "--jobs", type=int, default=int(os.environ.get("ROOD_TEST_JOBS", "3")),
                        help="game suites at once (default 3, $ROOD_TEST_JOBS: kind to the machine's "
                             "temperature; more runs little faster, the GPU being the limit); same as --gpu-jobs")
    parser.add_argument("--gpu-jobs", type=int, help="game suites at once (default: -j)")
    parser.add_argument("--heavy-jobs", type=int, default=2,
                        help="of those, the GPU-heavy ones (HEAVY_SUITES: path tracing) at once (default 2)")
    parser.add_argument("--cpu-jobs", type=int, default=2,
                        help="suites without a game (CTest, lints, scans, build checks) at once, beside the "
                             "game suites (default 2)")
    parser.add_argument("--thermal-pause", type=float, default=float(os.environ.get("ROOD_THERMAL_PAUSE", "0")),
                        help="no new suite starts while the CPU package is this hot (C; default 0 = off: the chip throttles itself at 105; e.g. 102 to pause)")
    parser.add_argument("--thermal-resume", type=float, default=float(os.environ.get("ROOD_THERMAL_RESUME", "96")),
                        help="... until it has cooled to this (C; default 96)")
    parser.add_argument("--thermal-wait", type=float, default=900,
                        help="the longest one such wait (s; default 900), then the suite starts anyway")
    parser.add_argument("--wait-cool", action="store_true",
                        help="only wait as before a suite (--thermal-pause / --thermal-resume), then exit "
                             "(pc/tools/verify.sh runs it between steps)")
    parser.add_argument("--changed", nargs="?", const="main", metavar="BASE",
                        help="only the suites a change since BASE (default main) can affect "
                             "(pc/tests/affected.toml; tracked files only; a core file runs the broad set, "
                             "an unknown one the default set); put -- before suite patterns when omitting BASE")
    parser.add_argument("--changed-files", nargs="+", metavar="PATH",
                        help="as --changed, for these repository paths instead of a diff")
    parser.add_argument("--quick", action="store_true",
                        help="verify.sh's quick lane (with --changed): long suites only when the change touches "
                             "them: the selection plus ctest (Vulkan) or null_backend_smoke (null; affected.toml [quick])")
    parser.add_argument("--budget", type=float, metavar="MINUTES",
                        help="cut the selection to fit MINUTES of the last run's times, shortest first; the "
                             "rest are deferred to the full lane (<out>/deferred.txt)")
    parser.add_argument("--nice", type=int, default=int(os.environ.get("ROOD_TEST_NICE", "10")),
                        help="CPU niceness of the suites (default 10; 0 = as is), with idle I/O priority and "
                             "a low GPU priority where the driver has one (ROOD_GPU_PRIORITY=low)")
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--clean", action="store_true",
                        help="remove this checkout's test outputs (pc/build/verify, pc/build/tests*, "
                             "pc/build/test-snapshots; pc/tools/clean_build.py), then exit")
    parser.add_argument("--profile", action="store_true",
                        help="log every RPC call's time (<suite>/rpc-profile.txt; pc/tests/profile_report.py)")
    parser.add_argument("--headless", choices=["egl", "xvfb"], help="default: $ROOD_HEADLESS, else egl if it works")
    parser.add_argument("--soak-frames", type=int, default=3000, help="vsyncs of soak play (default 3000)")
    parser.add_argument("--save", type=pathlib.Path, default=default_save(),
                        help="the saves the suites continue from: a native save folder (default: the pinned test saves) or a "
                             "card image (copied, never written; suites that need saves are skipped when absent)")
    parser.add_argument("--timeout-scale", type=float, default=1.0, help="multiply every suite's timeout")
    parser.add_argument("--stall", metavar="OPTIONS",
                        help="run each Python suite under pc/tests/stall_inject.py OPTIONS (its game SIGSTOPped "
                             "for a while at a chosen moment, as the thermal guard does), e.g. "
                             "--stall \"--seconds 5 --write settings.cfg\"")
    parser.add_argument("--exclude", action="append", default=[], help="skip suites containing this")
    parser.add_argument("--game-only", action="store_true",
                        help="only suites that run the game (no CTest, lints or unit tests: the renderer does "
                             "not change them; verify.sh --full runs those once, on Vulkan)")
    parser.add_argument("--out", help="output directory (default pc/build/tests); one runner per directory")
    parser.add_argument("--arch", choices=["32", "64"], default=os.environ.get("ROOD_ARCH", "64"),
                        help="game binary: 64 (pc/build/boot64, default) or 32 (pc/build/boot); sets ROOD_ARCH")
    parser.add_argument("--renderer", choices=["vulkan", "null"],
                        default=os.environ.get("ROOD_RENDERER") if os.environ.get("ROOD_RENDERER") in ("vulkan", "null") else None,
                        help="vulkan (the default) or null (CPU-only oracle suites); OpenGL is no longer supported "
                             "(the game refuses it at startup)")
    parser.add_argument("--render-thread", choices=["0", "1", "2"], help="run the games with the renderer thread off (0), on in lockstep (1) or async (2; render_thread.h): ROOD_RENDER_THREAD")
    parser.add_argument("--play", action="store_true", default=os.environ.get("ROOD_PLAY", "0") == "1",
                        help="play mode (also ROOD_PLAY=1; pc/tools/play_mode.py): the efficiency cores only, idle "
                             "scheduling, one game suite and one other at a time, timeouts doubled: the game "
                             "played meanwhile keeps the machine")
    parser.add_argument("--no-snapshots", action="store_true",
                        default=os.environ.get("ROOD_TEST_SNAPSHOTS", "1") == "0",
                        help="boot every suite from scratch: no save states of the test checkpoints "
                             "(also ROOD_TEST_SNAPSHOTS=0)")
    return parser


def renderer_suites(args, mode="egl"):
    """The suites for args.renderer: on null only the CPU-safe ones (NULL_SAFE)
    and those with no game binary; never screenshots or GPU probes merely
    because they can launch the game binary."""
    every = suites(args, mode)
    if args.renderer == "null":
        every = [s for s in every if s.binary is None or s.name in NULL_SAFE]
        for suite in every:
            suite.gpu = False
    if getattr(args, "game_only", False):
        every = [s for s in every if s.binary is not None]
    return every


def default_args():
    """The options run.py takes with no arguments (for affected.py)."""
    return make_parser().parse_args([])


def unknown_names(patterns, suites):
    """What to say of each pattern no suite's name contains, with the closest real names: a run without it would pass unseen."""
    names = [s.name for s in suites]
    said = []
    for p in patterns:
        if not any(p in n for n in names):
            near = difflib.get_close_matches(p, names, 3, 0.6)
            said.append(f"no suite this run can take is named {p!r}" + (f"; the closest: {', '.join(near)}" if near else "") + " (--list names them all)")
    return said


def main():
    args = make_parser().parse_args()
    for signum in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(signum, stop_suites)
    args.play_idle = False
    if args.play and not args.list:
        # The CPUs here; the idle class for each child but TIMING_SUITES and SELF_LOADED_SUITES, which a
        # process already in it could not give them back (play_mode.py -- run.py: they run idle then).
        args.play_idle = play_mode.idle_wanted()
        print(play_mode.apply(idle=False), flush=True)
        if play_mode.is_idle():
            print("play mode: already in the idle class; the timing suites run in it too", flush=True)
        elif args.play_idle:
            print("play mode: idle scheduling for every suite but " + ", ".join(sorted(TIMING_SUITES | SELF_LOADED_SUITES)), flush=True)
        os.environ["ROOD_PLAY"] = "1"
        args.jobs = args.gpu_jobs = args.heavy_jobs = args.cpu_jobs = 1
        args.timeout_scale *= 2
    if args.wait_cool:
        ThermalGate(args).wait("the next step")
        return 0
    if args.clean:
        import clean_build
        return clean_build.clean()
    if args.arch == "32" and args.renderer != "null":
        print("run.py: the 32-bit build has OpenGL only, which is no longer supported; use --renderer null", file=sys.stderr)
        return 2
    if args.renderer is None:
        args.renderer = "vulkan"
    # Always named (the game's own default is Vulkan, and suites ask ROOD_RENDERER which they run on).
    os.environ["ROOD_RENDERER"] = args.renderer
    os.environ["ROOD_ARCH"] = args.arch  # suites and rood_rpc pick the binary from it
    if args.render_thread:
        os.environ["ROOD_RENDER_THREAD"] = args.render_thread
    rood_rpc.BUILD = ROOT / ("pc/build/boot64" if args.arch == "64" else "pc/build/boot")
    rood_rpc.BINARY = rood_rpc.BUILD / "rood_battle_probe"
    global OUT
    if args.out:
        OUT = pathlib.Path(args.out).resolve()

    if args.headless:
        os.environ["ROOD_HEADLESS"] = args.headless
    mode, renderer = rood_rpc.headless_mode()
    every = renderer_suites(args, mode)
    if args.renderer == "null":
        args.no_snapshots = True
    unknown = unknown_names(args.patterns, every)
    if unknown:
        print("\n".join(unknown) + "\nnothing was run", file=sys.stderr)
        return 2
    selected = [s for s in every
                if (not args.patterns or any(p in s.name for p in args.patterns))
                and not any(x in s.name for x in args.exclude)]
    if args.quick and not (args.changed or args.changed_files):
        print("--quick needs --changed [BASE] or --changed-files")
        return 2
    if args.changed or args.changed_files:
        import affected
        selection = affected.select(args.changed_files or affected.changed_files(args.changed), every)
        affected.report(selection, len(every))
        wanted = set(selection.reasons)
        if args.quick:
            lane = affected.quick_lane(selection, every, args.renderer, null_safe=NULL_SAFE)
            print(affected.lane_line(lane, len(every)))
            wanted = set(lane.names)
        if not args.no_snapshots and any(name in CHECKPOINT_SUITES for name in wanted):
            # it makes (or finds) the save states those suites resume
            wanted.add("snapshot_equivalence")
        selected = [s for s in selected if s.name in wanted]
    deferred = []
    if args.budget is not None:
        selected, deferred = fit_budget(selected, OUT / "durations.json", f"{args.arch}-{args.renderer}-{mode}",
                                        args.budget * 60)
        if deferred:
            print(f"--budget {args.budget:g} min: {len(selected)} suite(s) run, {len(deferred)} deferred to the "
                  f"full lane: {', '.join(s.name for s in deferred)}")
    if args.list:
        for s in selected:
            print(f"{s.name:<45} {s.timeout:5.0f}s  {s.note}")
        return 0
    if not selected:
        if args.changed or args.changed_files:
            print("nothing to run for this change")
            return 0
        print("no suites match", args.patterns)
        return 2
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "deferred.txt").write_text("".join(f"{s.name}\n" for s in deferred))
    lock_file = open(OUT / ".lock", "w")
    try:
        fcntl.flock(lock_file, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print(f"another run.py uses {OUT}; pass --out DIR to run concurrently")
        return 2
    print(f"headless: {mode}" + (f" ({renderer})" if renderer else " (software GL on Xvfb)"))
    for warning in stale_binaries(selected):
        print(f"warning: {warning}; rebuild with pc/tools/build_boot.py")
    if any(s.name.startswith("ctest") for s in selected):
        # a fresh worktree has no probe build: configure it, or ctest finds no test and fails for that alone
        if not (ROOT / "pc/build/build.ninja").exists():
            made = subprocess.run(["cmake", "-S", str(ROOT / "pc"), "-B", str(ROOT / "pc/build"), "-G", "Ninja"],
                                  capture_output=True, text=True, preexec_fn=play_mode.idle_here if args.play_idle else None)
            if made.returncode:
                print(made.stdout[-2000:] + made.stderr[-2000:])
        if (ROOT / "pc/build/build.ninja").exists():
            built = subprocess.run(["ninja", "-C", str(ROOT / "pc/build")], capture_output=True, text=True,
                                   preexec_fn=play_mode.idle_here if args.play_idle else None)
            if built.returncode:
                print(built.stdout[-2000:])
    args.gpu_jobs = args.gpu_jobs or args.jobs
    print(f"{len(selected)} suites, {args.gpu_jobs} game ({args.heavy_jobs} heavy) and {args.cpu_jobs} other at a time"
          + (f", nice {args.nice}" if args.nice else "") + f"; logs in {OUT}/<suite>/output.log", flush=True)

    config = f"{args.arch}-{args.renderer}-{mode}"
    args.snapshot_dir = None
    if not args.no_snapshots:
        args.snapshot_dir = snapshot_cache(config)
        if any(s.name == "snapshot_equivalence" for s in selected):
            (args.snapshot_dir / "building").write_text("run.py: snapshot_equivalence is making the cache\n")
        print(f"save states of the test checkpoints: {os.path.relpath(args.snapshot_dir, ROOT)} "
              "(--no-snapshots boots every suite)")
    else:
        print("save states off: every suite boots")

    results, lock = {}, threading.Lock()
    start = time.monotonic()
    timings = OUT / "durations.json"
    order = schedule(selected, timings, config)
    try:
        cooled = run_lanes(order, args, lambda suite, index: run_suite(suite, index, args, mode, results, lock))
    finally:
        if args.snapshot_dir:
            (args.snapshot_dir / "building").unlink(missing_ok=True)
    total = time.monotonic() - start
    record_durations(timings, config, results)

    print()
    width = max(len(s.name) for s in selected)
    for s in selected:
        result, elapsed, log, summary = results.get(s.name, ("NOT RUN", 0, None, ""))
        shown = os.path.relpath(log, ROOT) if log else ""
        print(f"{s.name:<{width}}  {result:<9} {elapsed:6.1f}s  {shown}")
        if result != "PASS" and summary:  # why it failed or was skipped
            print(f"{'':<{width}}  {summary[:160]}")
    status, line = outcome([s.name for s in selected], results, args.patterns)
    print(f"\n{line} in {total:.0f}s ({mode}, {args.renderer}, -j {args.gpu_jobs} + {args.cpu_jobs}"
          + (f"; {cooled:.0f}s waiting for the CPU to cool" if cooled else "") + ")")
    return status


def outcome(names, results, patterns):
    """The run's exit status and last line. A skip is not a pass: the line counts and names every skipped suite, and
    a skip of a suite the command line named (a pattern it matches) fails the run. A run that names none (every suite,
    or --changed's choice, as a contributor without the game's files runs it) still lists its skips and exits 0
    unless something failed."""
    got = {n: results.get(n, ("NOT RUN",))[0] for n in names}
    failed = [n for n, r in got.items() if r not in ("PASS", "SKIP")]
    skipped = [n for n, r in got.items() if r == "SKIP"]
    named = [n for n in skipped if patterns and any(p in n for p in patterns)]
    line = f"{len(names) - len(failed) - len(skipped)}/{len(names)} passed"
    if skipped:
        line += f", {len(skipped)} skipped ({', '.join(skipped)})"
    if named:
        line += f": a suite named on the command line skipped ({', '.join(named)})"
    return (1 if failed or named else 0), line


if __name__ == "__main__":
    sys.exit(main())
