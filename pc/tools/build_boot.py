#!/usr/bin/env python3
"""Build a fail-fast x86 startup diagnostic from the original C and committed symbolic tables."""

import os
import sys

import argparse
import collections
import concurrent.futures
import functools
import hashlib
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import zlib

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument(
    "--battle",
    action="store_true",
    help="also link BATTLE and INITBTL for the startup probe",
)
parser.add_argument(
    "--no-audio",
    action="store_true",
    help="compile the original sound calls out (silent diagnostic build)",
)
parser.add_argument(
    "--arch",
    choices=["32", "64"],
    default="64",
    help="64 (the default): the LP64 build (every source -m64 into pc/build/boot64, "
    "report.txt; links pc/build/boot64/rood_battle_probe when all compile). 32: the retired "
    "32-bit build (pc/build/boot, OpenGL only, untested)",
)
parser.add_argument(
    "--nrd",
    choices=["auto", "on", "off"],
    help="--arch 64: NVIDIA NRD for the Vulkan GI denoiser, fetched and built "
    "pinned into pc/build/nrd (pc/tools/nrd.py; default $ROOD_NRD, else auto: "
    "without it when it cannot be built)",
)
parser.add_argument(
    "--verbose",
    action="store_true",
    help="--arch 64: also print the warnings of units that compile",
)
parser.add_argument(
    "--target",
    choices=["linux", "windows"],
    default="linux",
    help="windows: also cross-compile every object with MinGW-w64 and link "
    "pc/build/win64/rood.exe (implies --arch 64; the symbol analysis runs on "
    "the ELF twins, pc/docs/Platform_Support.md)",
)
parser.add_argument(
    "--check",
    action="store_true",
    help="only report whether this configuration is up to date (exit 0) or "
    "would rebuild (exit 1); builds nothing",
)
parser.add_argument(
    "--engine-library",
    action="store_true",
    help="--arch 64, Linux: the development split into pc/build/dev64: rood_host (the game "
    "and its state) and librood_engine.so (the rest of pc/), which the running host reloads "
    "in place (pc/docs/plans/2026-10-19-engine-reload.md, pc/tools/engine_lib.py)",
)
parser.add_argument(
    "--coff",
    action="store_true",
    help="--target windows: compile only the MinGW-w64 objects and run the "
    "symbol analysis on them (no ELF twins, no host gcc); the only mode on a "
    "Windows host (MSYS2)",
)
parser.add_argument(
    "--callo",
    action="store_true",
    help="with the Callo Merlose companion mod (pc/src/game/BATTLE/BATTLE.PRG/mod; VS_CALLO and "
    "VS_SELECTABLE_ROULETTE): its hooks in the game's C and Zig (game/battle, @hasDecl on the "
    "unit's c_ module, mod/hooks.h); builds into *_callo",
)
parser.add_argument(
    "--extras",
    action="store_true",
    help="the Merlose build's extras without Merlose: permanent stat-up items always give +4 "
    "(VS_MAX_STAT_ITEMS) and the bonus wheel is chosen (VS_SELECTABLE_ROULETTE), each unless "
    "--random-stat-items / --spin-bonus-wheel; builds into *_extras",
)
parser.add_argument(
    "--random-stat-items",
    action="store_true",
    help="with --callo or --extras: permanent stat-up items keep their random +1 to +4 instead of always +4",
)
parser.add_argument(
    "--spin-bonus-wheel",
    action="store_true",
    help="with --callo or --extras: the bonus wheel after a boss spins as in the original, instead of being chosen",
)
parser.add_argument(
    "--big-inventory",
    choices=["container"],
    help="with --callo: the bigger bag (VS_BIG_INVENTORY, pc/src/game/BATTLE/BATTLE.PRG/mod/inventory.h): "
    "twice the equipment, its extra half saved in the container's last slots ('container'); "
    "builds into *_callo_biginv",
)
parsed = parser.parse_args()
win = parsed.target == "windows"
# COFF-only: the analysis reads the PE/COFF objects themselves with MinGW's
# binutils, so the build needs no Linux toolchain (a native Windows host).
coff = win and (parsed.coff or os.name == "nt")
if win:
    parsed.arch = "64"
arch64 = parsed.arch == "64"
engine_library = parsed.engine_library
if engine_library and (win or not arch64):
    parser.error("--engine-library is the 64-bit Linux build only")
# The 64-bit pass compiles every source the full (battle) build does.
battle = parsed.battle or arch64
no_audio = parsed.no_audio

root = pathlib.Path(__file__).resolve().parents[2]
if audit_output := os.environ.get("ROOD_BUILD_AUDIT"):
    from ps1_inputs import install_build_audit
    install_build_audit(audit_output, __file__)

names_dir = root / "pc/names"
# ROOD_BUILD_OUT: a scratch output directory under the repository (the census, ps1_inputs.py, builds into its own so that
# it never relinks the binary the test suites running beside it launch).
out = root / (os.environ.get("ROOD_BUILD_OUT") or ("pc/build/win64" if win else "pc/build/dev64" if engine_library
                                                    else "pc/build/boot64" if arch64 else "pc/build/boot"))
if parsed.callo and parsed.extras:
    parser.error("--extras is the extras without Merlose; --callo already has them")
if parsed.extras and parsed.random_stat_items and parsed.spin_bonus_wheel:
    parser.error("--extras with neither extra is the plain build")
if parsed.callo:
    out = out.with_name(out.name + "_callo")
if parsed.extras:
    out = out.with_name(out.name + "_extras")
if parsed.big_inventory:
    if not parsed.callo:
        parser.error("--big-inventory goes with --callo")
    out = out.with_name(out.name + "_biginv")
out.mkdir(parents=True, exist_ok=True)
# One build at a time per output tree: every run recompiles the objects and then
# renames symbols in place (name -> name__overlay), so a second run in the same
# tree reads objects the first already renamed ("Unclassified import:
# _fontTable__title") or half-written ones. The 64-bit Linux and Windows builds
# share one lock. The third-party builds (SDL, glslang, NRD) are shared by every
# checkout (pc/tools/shared_cache.py) and have locks of their own.
lock = open(root / ("pc/build/build_boot-dev64.lock" if engine_library else "pc/build/build_boot-64.lock" if arch64
                    else "pc/build/build_boot-32.lock"), "w")
if os.name == "nt":
    import msvcrt
    import time

    try:
        msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        print(f"Waiting for another build_boot.py using {out.relative_to(root)}...", flush=True)
        while True:
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
                break
            except OSError:
                time.sleep(1)
else:
    import fcntl

    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print(f"Waiting for another build_boot.py using {out.relative_to(root)}...", flush=True)
        fcntl.flock(lock, fcntl.LOCK_EX)
# Generated sources included by path from src/ ("pc/build/boot/x.inc"); the
# 64-bit pass shadows that path with -iquote so the 32-bit tree is untouched.
generated = out / "include/pc/build/boot" if arch64 else out
generated.mkdir(parents=True, exist_ok=True)


import asset_ids
import string_assets

analysis_enabled = os.environ.get("ROOD_ANALYSIS_CACHE", "1") != "0"

text_sources = string_assets.generate(out / "include")  # (the menus' string tables: the committed headers; the text from the disc at start-up)
asset_ids.write_headers(out / "include")  # before any game unit compiles: they include them (-iquote out/include)
if not parsed.check:
    # The text packs of the pictures of text the game draws as real text (the opening quote, the loading screen: pc/tools/gim_text_pack.py --generate), made from the
    # player's own disc files into pc/build/gim_text, which holds the game's text and so is never committed. A failure only leaves the pictures as they are.
    subprocess.run([sys.executable, str(root / "pc/tools/gim_text_pack.py"), "--generate"], cwd=root, check=False)


def run(args, **kwargs):
    # The probes' C compiles get the game's C dialect (GCC 15 defaults to C23, where the PSX
    # headers' `void exit();` takes no arguments) unless they name one.
    if args and args[0] == "gcc" and any(str(a).endswith(".c") for a in args) \
            and not any(str(a).startswith("-std=") or str(a) == "-x" for a in args):
        args = [args[0], *c_only_flags, *args[1:]]
    return subprocess.run(args, cwd=root, check=True, **kwargs)


def run_long(args, rsp):
    """run() for a command line that can pass Windows' 32767-character limit (the final link
    lists every object): the arguments after the program go in a GCC response file, which GCC
    also hands on to the linker."""
    if os.name != "nt":
        return run(args)
    quote = lambda a: '"' + str(a).replace("\\", "\\\\").replace('"', '\\"') + '"'
    rsp.write_text("\n".join(quote(a) for a in args[1:]) + "\n")
    return run([args[0], f"@{rsp}"])


flags = [
    "-m32",
    "-fno-pie",
    "-fno-pic",
    "-funsigned-char",
    "-fno-strict-aliasing",
    "-fwrapv",
    "-fno-builtin",
    "-fgnu89-inline",
    "-ffunction-sections",
    "-fdata-sections",
    "-O2",
    "-g",
]
# The game's C is GNU C23 (f() takes no arguments: every declaration carries
# its parameters), named gnu2x: GCC 13's only name for it, and the same standard
# as gnu23 to GCC 14+. GCC 14+ rejects the decompilation's loose pointer
# conversions: keep GCC 13's warnings-not-errors for those.
def gcc_major(compiler):
    # "13", "14.2.0", or MinGW's "13-posix"
    version = subprocess.run([compiler, "-dumpversion"], capture_output=True, text=True).stdout
    return int(re.match(r"\d+", version).group())


# (a typed heap block kept as another type does not build, -fpermissive or not: pc/src/game_heap.h VS_HEAP_NEW)
c_only_flags = ["-std=gnu2x", "-Werror=incompatible-pointer-types"]
if gcc_major("gcc") >= 14:
    c_only_flags.append("-fpermissive")
flags += c_only_flags
# The ELF objects and executables keep their debug information compressed
# (about half the size on disk; gdb, addr2line, objdump and readelf read it as
# is). $ROOD_DEBUG_COMPRESS: zlib (default), zstd, or none. PE/COFF (the
# Windows twins and rood.exe) has no compressed sections: win_command drops it.
debug_compress = os.environ.get("ROOD_DEBUG_COMPRESS", "zlib")
if debug_compress in ("0", "off", "no", "none"):
    debug_compress = "none"
debug_compress_flags = [] if debug_compress == "none" else [f"-gz={debug_compress}"]
link_compress_flags = [] if debug_compress == "none" else [f"-Wl,--compress-debug-sections={debug_compress}"]
flags += debug_compress_flags
if arch64:
    # The executable is non-PIE (native code and data below 4 GB, so a native
    # address fits a 4-byte psx_ptr field), but the code is compiled as PIE:
    # data imports sit at their PS1 addresses (0x80000000..0x801FFFFF), which
    # the small code model cannot address absolutely (R_X86_64_32S is
    # sign-extended); RIP-relative references reach them from code at
    # 0x400000. Truncating pointer casts are errors.
    flags = ["-m64" if f == "-m32" else "-fpie" if f == "-fno-pie" else f
             for f in flags if f != "-fno-pic"] + [
        "-DROOD_PC_LP64",  # selects psx_types.h's 4-byte guest pointers
        "-Werror=pointer-to-int-cast",
        "-Werror=int-to-pointer-cast",
    ]
# Per-file results of the 64-bit pass: (kind, source, returncode, stderr).
arch64_results = []


# --target windows: every object also has a PE/COFF twin (name.obj next to
# name.o) built by MinGW-w64 from the same source. The ELF
# objects drive the analysis below (nm, objdump -r, readelf, gdb's DWARF);
# each symbol edit made to an ELF object is repeated on its twin, and the
# twins are what rood.exe links.
MINGW = "x86_64-w64-mingw32-"
# Ubuntu's MinGW-w64 compilers come in two thread models; the build uses the
# POSIX one. Arch's plain gcc and g++ are POSIX already (no -posix names). On a
# Windows host (MSYS2's MINGW64) they are plain gcc and g++.
MINGW_GCC, MINGW_GXX = MINGW + "gcc-posix", MINGW + "g++-posix"
if not shutil.which(MINGW_GCC) and shutil.which(MINGW + "gcc"):
    MINGW_GCC, MINGW_GXX = MINGW + "gcc", MINGW + "g++"
if os.name == "nt":
    MINGW, MINGW_GCC, MINGW_GXX = "", "gcc", "g++"
mingw_permissive = win and gcc_major(MINGW_GCC) >= 14
win_include = out / "win_include"
if win:
    # Vulkan headers (platform-neutral; vk_platform.h handles _WIN32) without
    # the rest of the host's /usr/include.
    win_include.mkdir(parents=True, exist_ok=True)
    for name in ["vulkan", "vk_video"]:
        link = win_include / name
        if not link.exists() and pathlib.Path("/usr/include", name).exists():
            link.symlink_to(pathlib.Path("/usr/include", name))


def twin(path):
    return pathlib.Path(path).with_suffix(".obj")


# The objects the symbol analysis reads, and its binutils: the ELF objects, or
# with --coff the COFF ones (name.obj) and MinGW-w64's tools.
def aobj(path):
    return twin(path) if coff else pathlib.Path(path)


NM, OBJDUMP = ([MINGW + "nm"], [MINGW + "objdump"]) if coff else (["nm"], ["objdump"])


def defined_name(symbol, kind):
    """The name an nm line ("<kind> <symbol>", kind uppercase) defines, or None.
    COFF spells a weak definition .weak.<name>.<other symbol>; its absolute
    ("A") form is a weak reference's default, not a definition."""
    if not coff:
        return symbol
    weak = re.fullmatch(r"\.weak\.(\w+)\.\w+", symbol)
    if weak:
        return weak.group(1) if kind != "A" else None
    return None if symbol.startswith(".") else symbol


def win_command(args):
    """A host gcc/g++ command as its MinGW-w64 equivalent (output .obj)."""
    tool = {"gcc": MINGW_GCC, "g++": MINGW_GXX}[args[0]]
    command = [tool]
    # The host's -fpermissive follows the host gcc's version; MinGW's own
    # version decides for the twin (GCC 13 warns that it is C++-only).
    if args[0] == "gcc" and mingw_permissive:
        command.append("-fpermissive")
    rest = iter(args[1:])
    for a in rest:
        if a in ("-m64", "-fpie", "-fno-pie", "-fpermissive") or a.startswith("-gz"):
            continue
        if a == "-o":
            command += ["-o", str(twin(next(rest)))]
            continue
        command.append(a)
    # Small code model: extern data is addressed RIP-relative, not through
    # .refptr stubs (comdats named after the symbol, which the overlay-local
    # renames below would leave pointing at the wrong copy). Code sits at
    # 0x400000, within reach of the guest addresses (0x1F800000, 0x80000000).
    # Host code (not the game's -nostdinc units) sees windows.h through
    # win_compat.h first.
    # The vendored Lua core (-DROOD_LUA_CORE) needs none of it either: Windows'
    # macros stay away from its identifiers.
    # Nor does msdfgen's core (-DMSDFGEN_PUBLIC=: its own names against windows.h's macros).
    host = ("-nostdinc" not in args and not any(a.endswith(".i") for a in args) and "-DROOD_LUA_CORE" not in args
            and "-DMSDFGEN_PUBLIC=" not in args)
    # GCC's (System V) bitfield and packed-struct layout, which the PS1
    # structures assume, not MSVC's.
    return command[:1] + ["-mcmodel=small", "-mno-ms-bitfields", "-D_WIN32_WINNT=0x0A00", "-isystem", str(win_include)] \
        + (["-include", "pc/src/win_compat.h"] if host else []) + command[1:]


_LONG_TOKEN = re.compile(rb'("(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\')|\blong\b(\s+long\b|\s+double\b)?')


def lp64_longs(text):
    """The game units' own `long` as `long long` (preprocessed source). The
    64-bit port is LP64: game code casts pointers
    through long, and the SDK's 4-byte longs are already respelled int;
    Windows' long is 4 bytes, so its twins get Linux's 8-byte long back.
    String and character literals are left alone."""
    def replace(match):
        if match.group(1) or match.group(2):
            return match.group(0)
        return b"long long"
    return _LONG_TOKEN.sub(replace, text)


def compile_twin(args, source, kind="c"):
    if not win or "-c" not in args:
        return True
    result = object_cache.compile(win_command(args))
    arch64_results.append((kind, "win:" + str(source), result.returncode, result.stderr))
    if result.returncode:
        print(f"error: win:{source} ({result.returncode})\n{result.stderr}", file=sys.stderr)
    if result.stderr and result.returncode == 0 and parsed.verbose:
        print(result.stderr, end="")
    return result.returncode == 0


def transform_object(tool, args, obj):
    """Apply an in-place binutils edit; restore identical edits from cache."""
    path = pathlib.Path(obj)
    key = result_cache.key(["objcopy", query_tool(tool), *args], [path])
    value = result_cache.get(key)
    if value is not None:
        path.write_bytes(value)
        return
    result = run([tool, *args, str(path)], capture_output=True)
    if result.stdout or result.stderr:
        sys.stdout.buffer.write(result.stdout)
        sys.stderr.buffer.write(result.stderr)
    else:
        result_cache.put(key, path.read_bytes())


def objcopy(args, obj):
    """Apply a symbol edit to an object and to its COFF twin."""
    if not coff:
        transform_object("objcopy", args, obj)
    if win:
        transform_object(MINGW + "objcopy", args, twin(obj))


# Host units whose statics are game state (state_sections).
STATE_HOST_UNITS = {"analog_state", "frames", "runtime", "game_save_card", "movie", "str_decode", "xa_audio", "audio_libspu", "sound_bank", "sound_stream", "gte", "gte_value", "libgte", "inline"}
# --engine-library: the host executable's units besides the game's own (src/
# and the pc/src units built like them) and the generated tables: those whose
# state is game state, or that read or drive it outside a frame (save states,
# the state digest, memory cards, input recording, the charging
# skip), the audio output and the software SPU (spu_*: the audio thread never
# runs library code), and the library's loader. Every other unit is the
# engine library's (pc/docs/plans/2026-10-19-engine-reload.md).
HOST_UNITS = STATE_HOST_UNITS | {"snapshot", "heap_kinds_walk", "state_diff", "state_rewind", "savestate_slots", "overlay_modules", "import_data", "asset_catalog", "ownership", "routing",
                                 "memory_card", "autosave_writer", "save_store", "game_save", "input_record", "charge_skip", "audio_output", "engine_host", "render_state", "draw_items",
                                 "action_driver", "imgui_status_catalog", "imgui_ui_shell_state", "host_thread", "rpc_transport", "game_clock", "input_latency", "image_table"}
engine_units = {}  # --engine-library: object -> its compile command (position-independent)
engine_side = set()  # every build: the objects that are the engine library's in --engine-library (no saved state may be in them)
host_units = {}  # --engine-library: the host's other compiled units -> command (engine_lib.py reads their headers)


def library_args(args):
    """Notes an engine unit (engine_side, every build). --engine-library: its
    command compiles it position-independent (-fPIC), C++ without unique
    symbols (a library with one is never unloaded by glibc); the command is
    kept for engine_lib.py."""
    if "-c" not in args:
        return args
    obj = pathlib.Path(args[args.index("-o") + 1])
    if any(str(a).endswith(".i") for a in args):
        return args  # the game's (preprocessed) units: their headers come from the preprocessing
    if obj.stem in HOST_UNITS or obj.stem.startswith("spu_"):
        if engine_library:
            host_units[obj] = args
        return args
    engine_side.add(obj)
    if not engine_library:
        return args
    args = ["-fPIC" if a == "-fpie" else a for a in args]
    if args[0] == "g++":
        args.append("-fno-gnu-unique")
    engine_units[obj] = args
    return args


# The builders' progress bar (pc/windows_builder/files/build.sh, build-native.sh): with ROOD_BUILD_PROGRESS set,
# each object prints "@@progress <done> <expected>", expected being how many the last build of this folder
# compiled (progress_total, written at exit) or an estimate before the first one.
_progress = {"on": bool(os.environ.get("ROOD_BUILD_PROGRESS")), "done": 0, "total": None}


def progress_tick():
    if not _progress["on"]:
        return
    if _progress["total"] is None:
        try:
            _progress["total"] = int((out / "progress_total").read_text())
        except (OSError, ValueError):
            _progress["total"] = 1150
        import atexit
        atexit.register(lambda: _progress["done"] > 100 and (out / "progress_total").write_text(str(_progress["done"])))
    _progress["done"] += 1
    print(f"@@progress {_progress['done']} {max(_progress['total'], _progress['done'])}", flush=True)


def compile_object(args, source, kind="c", win_args=None):
    """Compile one object; the 64-bit pass records failures and goes on.
    win_args: the twin's command when it differs (its own preprocessed input)."""
    progress_tick()
    args = library_args(args)
    if not arch64:
        sys.stderr.write(object_cache.compile(args, check=True).stderr)
        return True
    if coff:
        return compile_twin(win_args or args, source, kind)
    result = object_cache.compile(args)
    arch64_results.append((kind, str(source), result.returncode, result.stderr))
    if result.returncode:
        print(f"error: {source} ({result.returncode})\n{result.stderr}", file=sys.stderr) # the failing unit's own messages (the report keeps them too)
    if result.stderr and result.returncode == 0 and parsed.verbose:
        print(result.stderr, end="")
    return result.returncode == 0 and compile_twin(win_args or args, source, kind)


def read_only(section):
    """.data.rel.ro*: a const object that holds addresses (a table of functions or strings, a constant the compiler
    made), written only by the loader's relocation. Not game state: it stays in the image's read-only data, out of
    the saved sections."""
    return section.startswith(".data.rel.ro")


def state_sections(obj):
    """Save states (pc/src/snapshot.c): the object's .data/.bss join the
    sections rood_state_data / rood_state_bss, which a snapshot saves and
    restores whole. For the game's own units and the host units whose statics
    are game state (the SDK layer, the GPU command state and VRAM, GTE, CD drive,
    MDEC, XA, the libspu layer). Variables placed in .data.rood_host (host
    configuration read from the environment) and const data (read_only) stay out. The Windows twin (when
    it is built already) gets state_sections_coff's renames."""
    if win:
        state_sections_coff(obj)
    if coff:
        return
    renames = []
    for line in query(["readelf", "-SW", str(obj)]).splitlines():
        section = re.match(r"\s*\[\s*\d+\]\s+(\.(data|bss)(\.\S+)?)\s+\w+\s+\w+\s+\w+\s+(\w+)", line)
        if section and int(section.group(4), 16) and "rood_host" not in section.group(1) and not read_only(section.group(1)):
            renames.append(f"--rename-section={section.group(1)}=rood_state_{section.group(2)}")
    if renames:
        transform_object("objcopy", renames, obj)


def state_sections_coff(obj):
    """state_sections for a COFF twin: MinGW's GCC puts each static (the
    zero-initialised ones too) in .data$<name>; they all become
    .data$rood.state.m, which ld's grouped-section sort places between
    snapshot.c's zero-length markers .data$rood.state.a and .z (a C name
    cannot hold the dots). .data.rood_host and the overlays' own
    .data$rood_ovl_ sections stay as they are."""
    path = twin(obj)
    if not path.exists():
        return
    renames = []
    headers = query([MINGW + "objdump", "-h", str(path)])
    for section, kind, size in re.findall(r"^\s*\d+\s+(\.(data|bss)(?:\$\S+)?)\s+([0-9a-f]+)\s", headers, re.M):
        if not int(size, 16) or section.startswith(".data$rood_ovl_"):
            continue
        if kind == "bss":
            # The default PE script does not sort .bss$ sections; no marker brackets them.
            raise RuntimeError(f"{path.name}: game state in {section} (expected .data$)")
        renames.append(f"--rename-section={section}=.data$rood.state.m")
    if renames:
        transform_object(MINGW + "objcopy", renames, path)




def compile_generated(args):
    """A generated table (game data: saved with the game state): both
    objects must build."""
    if not coff:
        run(args)
    if win:
        run(win_command(args))
    state_sections(args[args.index("-o") + 1])


# Owned code: ELF objects and, for Windows, COFF twins from the same source.
ZIG_COMMON = ["-O", "ReleaseSafe", "-fllvm", "-fsingle-threaded", "-fno-stack-check",
              "-fno-omit-frame-pointer", "-ffunction-sections", "-fdata-sections"]
ZIG_ELF = ("x86_64-linux-none", "x86_64", ["-fPIE"]) if arch64 else ("x86-linux-none", "i686", ["-fno-PIE", "-fno-PIC"])
ZIG_COFF = ("x86_64-windows-gnu", "x86_64", [])


def zig_command(target, modules, root_name, output):
    """zig build-obj with the root first and flags repeated per module."""
    triple, cpu, pic = target
    args = [ZIG, "build-obj", "-fno-compiler-rt", f"-femit-bin={output}",
            "--cache-dir", str(out / "zig-cache"), "--global-cache-dir", str(zig_toolchain.global_cache())]
    for name in [root_name] + sorted(m for m in modules if m != root_name):
        path, deps = modules[name]
        args += ["-target", triple, "-mcpu", cpu, *ZIG_COMMON, *pic]
        for dep in deps:
            args += ["--dep", dep]
        args.append(f"-M{name}={path}")
    return args


_ZIG_NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def check_zig_object(obj, overlay):
    """Reject odd global names, COFF .refptr stubs, and overlay statics (ELF
    and the COFF twin)."""
    if not coff:
        for line in query(["nm", "-g", "-P", str(obj)]).splitlines():
            name = line.split()[0]
            if not _ZIG_NAME.fullmatch(name):
                raise SystemExit(f"{obj.name}: global symbol {name!r} is not a plain identifier")
        # LLVM folds identical functions into one body, kept under the smallest of their names: renaming one
        # could move the body and the code after it. Identical functions are one definition, routed under each
        # name (game/ownership.toml): names at one address must all route to one Zig function.
        at = collections.defaultdict(list)
        for line in query(["readelf", "-sW", str(obj)]).splitlines():
            parts = line.split()
            if len(parts) == 8 and parts[3] == "FUNC" and parts[4] == "GLOBAL" and parts[6].isdigit():
                at[(parts[6], parts[1])].append(parts[7])
        routed = {name: path for subsystem in ownership_table.subsystems for name, path in subsystem.zig.items()}
        if folded := sorted(sorted(names) for names in at.values()
                            if len({routed.get(name, name) for name in names}) > 1):
            raise SystemExit(f"{obj.name}: identical functions folded into one body: "
                             + "; ".join(", ".join(names) for names in folded)
                             + ": make them one function routed under each name (game/ownership.toml)")
        if overlay:
            for line in query(["readelf", "-SW", str(obj)]).splitlines():
                section = re.match(r"\s*\[\s*\d+\]\s+(\.(data|bss)(\.\S+)?)\s+\w+\s+\w+\s+\w+\s+(\w+)", line)
                # .data.rel.ro: constant tables, read-only after linking.
                if section and int(section.group(4), 16) and not section.group(1).startswith(".data.rel.ro"):
                    raise SystemExit(f"{obj.name}: owned code keeps no mutable statics ({section.group(1)}); "
                                     "keep state in guest memory or host C")
    if win:
        symbols = query([MINGW + "nm", str(twin(obj))])
        if ".refptr." in symbols:
            bad = sorted({s.split(".refptr.")[1] for s in symbols.split() if ".refptr." in s})
            raise SystemExit(f"{twin(obj).name}: .refptr stubs for {', '.join(bad)}: reach globals with psx.Global(T, name).ptr()")
        if overlay:
            # The same rule for the COFF twin: .data, .bss and their grouped
            # .data$/.bss$ forms (.rdata holds the constant tables).
            for line in query([MINGW + "objdump", "-h", str(twin(obj))]).splitlines():
                section = re.match(r"\s*\d+\s+(\.(?:data|bss)(?:\$\S*)?)\s+([0-9a-fA-F]+)\s", line)
                if section and int(section.group(2), 16):
                    raise SystemExit(f"{twin(obj).name}: owned code keeps no mutable statics ({section.group(1)}); "
                                     "keep state in guest memory or host C")


@functools.cache
def zig_sources(directory):
    # Zig imports and @embedFile paths are relative to a module's root.
    return sorted(path for path in directory.rglob("*") if path.is_file())


def build_zig_object(target, modules, root_name, obj):
    args = zig_command(target, modules, root_name, obj)
    # Zig DWARF has absolute source paths. Each checkout retains its own
    # compiled object when the sources and generated modules are unchanged.
    if os.environ.get("ZIG_LIB_DIR") or os.environ.get("ZIG_LIBC"):
        run(args)
        return
    inputs = [root / path for path, _ in modules.values()]
    game_dirs = sorted({path.parent for path in inputs if path.is_relative_to(root / "game")})
    transitive = [path for directory in game_dirs for path in zig_sources(directory)]
    if any(b"@cImport" in path.read_bytes() for path in transitive if path.suffix == ".zig"):
        run(args)
        return
    inputs = sorted(set(inputs + transitive))
    key = result_cache.key(["zig-object-serial", toolchain, root, *args, *inputs], inputs)
    value = result_cache.get(key)
    if value is None:
        run(args)
        result_cache.put(key, obj.read_bytes())
    else:
        obj.write_bytes(value)


def compile_zig(name, modules, root_name, overlay=None, win_modules=None):
    """Compile an owned object (and its COFF twin, from win_modules when the
    twin's generated modules differ); returns its path."""
    obj = out / f"{name}.o"
    if not coff:
        build_zig_object(ZIG_ELF, modules, root_name, obj)
    elif not engine_library:
        # --coff (a Windows host): an ELF copy as well, never linked, only for the data imports' types
        # (lp64_native_imports reads DWARF; a Zig COFF object carries CodeView, so the imports only the
        # Zig declares had no types and stayed pinned). Zig cross-compiles it from the COFF twin's modules.
        build_zig_object(ZIG_ELF, win_modules or modules, root_name, obj)
    if win:
        build_zig_object(ZIG_COFF, win_modules or modules, root_name, twin(obj))
    check_zig_object(obj, overlay)
    print(f"Zig: {obj.name} ({ZIG_ELF[0]}{', ' + ZIG_COFF[0] if win else ''})")
    return obj


# SDL3 (vendored, zlib) for the window, input, gamepads and audio, built as a
# static 32-bit library. Its platform backends (Wayland, X11, PulseAudio,
# PipeWire, ALSA, udev, D-Bus) load their libraries at run time, so only
# headers are needed here; CMake is pointed at the 32-bit runtime libraries,
# which have no development symlinks without the :i386 -dev packages. Built
# once per machine into the shared build cache (pc/tools/shared_cache.py:
# third-party/sdl3-<target>-<key>, keyed by the source, the CMake options and
# the compilers); only libSDL3.a is kept, the headers are the vendored ones.
sys.path.insert(0, str(root / "pc/tools"))
import shared_cache
from build_cache import tool_identity
import coff_weak_refs

sdl_source = root / "pc/third_party/SDL3"
sdl_flags = ["-I" + str(sdl_source / "include")]
WORK = "@WORK@"  # the SDL build directory in its CMake arguments


def sdl_entry(target, args, compilers, files=None):
    """libSDL3.a of the shared cache entry sdl3-<target> (built when
    missing). files: {name: text} written into the build directory first."""
    key = {"source": shared_cache.tree_key(sdl_source), "cmake_args": args, "files": files or {},
           "env": {k: os.environ.get(k) for k in ("CC", "CFLAGS")},
           "tools": tool_identity([*compilers, "cmake", "ninja"])}

    def build(tmp):
        print(f"SDL3 ({target}): building into {tmp.parent}", flush=True)
        work = tmp / "work"
        for name, text in (files or {}).items():
            (work / name).parent.mkdir(parents=True, exist_ok=True)
            (work / name).write_text(text)
        generator = ["-G", "Ninja"] if shutil.which("ninja") else []
        run(["cmake", "-S", str(sdl_source), "-B", str(work), *generator, *[a.replace(WORK, str(work)) for a in args]],
            stdout=subprocess.DEVNULL)
        run(["cmake", "--build", str(work), "--parallel", str(shared_cache.available_cpus())], stdout=subprocess.DEVNULL)
        shutil.copy2(work / "libSDL3.a", tmp / "libSDL3.a")
        shutil.rmtree(work)

    return shared_cache.entry(f"sdl3-{target}", key, build) / "libSDL3.a"


# Shared GLSL for the OpenGL path (the probe GI's compute shaders, written
# once in pc/shaders/vulkan) as C strings.
run([sys.executable, "pc/tools/gl_shaders.py", "--out", str(out / "gl_shaders.h")])
sdl_flags.append("-I" + str(out))
if arch64:
    # The Vulkan renderer (ROOD_RENDERER=vulkan, pc/docs/Vulkan_Renderer.md):
    # its shaders compiled to SPIR-V by the vendored glslang into a header.
    sdl_flags += ["-DROOD_VULKAN", "-I" + str(out)]
    # NVIDIA NRD (not vendored: its license is not CC0): fetched pinned and
    # built once per machine into the shared build cache; None builds
    # without it.
    import nrd as nrd_build

    nrd = nrd_build.ensure(parsed.nrd)
    # Windows: the same NRD compiled by MinGW (its SPIR-V comes from the
    # Linux build).
    win_nrd = nrd_build.ensure_windows(nrd) if win else None
    if win and nrd and not win_nrd:
        nrd = None  # both builds with it, or neither
    print("NRD: " + ("linked (" + nrd["libraries"][0] + ")" if nrd else "off (the GI keeps its own filter)"))
    # glslang as static libraries, for shader hot reload (pc/src/shader_compiler.cpp):
    # built once per machine into the shared build cache, as the standalone compiler.
    import vk_shaders

    glslang_key = vk_shaders.glslang_key()
    if not analysis_enabled:
        run([sys.executable, "pc/tools/vk_shaders.py", "--out", str(out / "vk_shaders.h")])
    else:
        shader_dirs = [vk_shaders.SHADERS, *vk_shaders.INCLUDE_DIRS]
        shader_inputs = {str(path.relative_to(root)): shared_cache._file_digest(path)
                         for directory in shader_dirs for path in sorted(directory.rglob("*")) if path.is_file()}
        shader_key = [glslang_key, shader_inputs, shared_cache._file_digest(root / "pc/tools/vk_shaders.py")]

        def build_shaders(tmp):
            run([sys.executable, "pc/tools/vk_shaders.py", "--out", str(tmp / "vk_shaders.h")])

        shaders = shared_cache.entry("vulkan-shaders", shader_key, build_shaders)
        for path in (shaders / "vk_shaders.h", shaders / "vk_shaders_digest.h", *sorted((shaders / "vk_spv").iterdir())):
            target = out / path.relative_to(shaders)
            if not target.exists() or path.read_bytes() != target.read_bytes():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, target)
    glslang_libraries = [] if coff else [str(p) for p in vk_shaders.glslang_libraries(glslang_key)]
    win_glslang_libraries = [str(p) for p in vk_shaders.glslang_libraries(glslang_key, "windows",
                                                                          (MINGW_GCC, MINGW_GXX))] if win else []
else:
    nrd = win_nrd = None
    glslang_libraries = win_glslang_libraries = []
i386 = pathlib.Path("/usr/lib/i386-linux-gnu")
host_libs = pathlib.Path("/usr/lib/x86_64-linux-gnu") if arch64 else i386
sdl_args = [
    "-DCMAKE_BUILD_TYPE=Release",
    "-DCMAKE_POSITION_INDEPENDENT_CODE=OFF",
    "-DSDL_SHARED=OFF",
    "-DSDL_STATIC=ON",
    "-DSDL_TESTS=OFF",
    "-DSDL_TEST_LIBRARY=OFF",
    "-DSDL_EXAMPLES=OFF",
    "-DSDL_INSTALL=OFF",
    "-DSDL_CAMERA=OFF",
    "-DSDL_GPU=OFF",
    "-DSDL_RENDER_GPU=OFF",
    "-DSDL_VULKAN=" + ("ON" if arch64 else "OFF"),  # the Vulkan renderer is 64-bit only
    "-DSDL_RENDER_VULKAN=OFF",
    "-DSDL_KMSDRM=OFF",
    "-DSDL_X11_XTEST=OFF",  # its header ships only with libxtst-dev
]
for library, variables in [
    ("X11", ["X11_LIB", "X11_X11_LIB"]),
    ("Xext", ["XEXT_LIB"]),
    ("Xcursor", ["XCURSOR_LIB"]),
    ("Xi", ["XI_LIB"]),
    ("Xfixes", ["XFIXES_LIB"]),
    ("Xrandr", ["XRANDR_LIB"]),
    ("Xrender", ["XRENDER_LIB"]),
    ("Xss", ["XSS_LIB"]),
    ("asound", ["ALSA_LIBRARY", "ASOUND_LIB"]),
    ("udev", ["UDEV_LIB"]),
]:
    found = sorted(host_libs.glob(f"lib{library}.so.[0-9]*"))
    if found:
        sdl_args += [f"-D{variable}={found[0]}" for variable in variables]
# D-Bus's arch header comes from the 64-bit -dev package, whose 64-bit integer
# typedefs use long (32 bits here): shadow it with a 32-bit copy.
c_flags_32 = "-m64" if arch64 else "-m32"
arch_deps = pathlib.Path("/usr/lib/x86_64-linux-gnu/dbus-1.0/include/dbus/dbus-arch-deps.h")
sdl_files = {}
if arch_deps.exists() and not arch64:
    text = arch_deps.read_text()
    text = text.replace("typedef long dbus_int64_t", "typedef long long dbus_int64_t")
    text = text.replace("typedef unsigned long dbus_uint64_t", "typedef unsigned long long dbus_uint64_t")
    text = text.replace("(val##L))", "(val##LL))").replace("(val##UL))", "(val##ULL))")
    sdl_files["include32/dbus/dbus-arch-deps.h"] = text
    c_flags_32 += f" -I{WORK}/include32"
sdl_args.append(f"-DCMAKE_C_FLAGS={c_flags_32}")
# --coff links only the Windows SDL below.
sdl_library = out / "no-linux-sdl" if coff else \
    sdl_entry("linux64" if arch64 else "linux32", sdl_args, ["cc", "gcc"], sdl_files)
win_sdl_library = None
if win:
    # SDL 3 for Windows (static; its video, audio and input backends are
    # Win32, WASAPI/DirectSound, XInput/RawInput/HIDAPI).
    win_sdl_args = [
        "-DCMAKE_SYSTEM_NAME=Windows",
        f"-DCMAKE_C_COMPILER={MINGW_GCC}",
        f"-DCMAKE_CXX_COMPILER={MINGW_GXX}",
        f"-DCMAKE_RC_COMPILER={MINGW}windres",
        "-DCMAKE_BUILD_TYPE=Release",
        "-DSDL_SHARED=OFF",
        "-DSDL_STATIC=ON",
        "-DSDL_TESTS=OFF",
        "-DSDL_TEST_LIBRARY=OFF",
        "-DSDL_EXAMPLES=OFF",
        "-DSDL_INSTALL=OFF",
        "-DSDL_CAMERA=OFF",
        "-DSDL_GPU=OFF",
        "-DSDL_RENDER_GPU=OFF",
        "-DSDL_VULKAN=ON",
        "-DSDL_RENDER_VULKAN=OFF",
    ]
    win_sdl_library = sdl_entry("windows", win_sdl_args, [MINGW_GCC, MINGW_GXX, MINGW + "windres"])
# Where this tree's third-party libraries are (pc/tools/rood_rpc.py's EGL
# probe links the SDL; windows_dist.py copies NRD's licenses).
third_party = json.dumps({"sdl": str(sdl_library), "sdl_win": win_sdl_library and str(win_sdl_library),
                          "nrd": nrd, "nrd_win": win_nrd}, indent=1, sort_keys=True) + "\n"
if not (out / "third-party.json").exists() or (out / "third-party.json").read_text() != third_party:
    (out / "third-party.json").write_text(third_party)
# No-op when nothing changed (pc/tools/build_cache.py): the last complete
# build of this configuration in this tree saw the same inputs and left these
# outputs. Otherwise every compile below is checked against the object cache.
from build_cache import ObjectCache, ResultCache, Stamp, parse_depfile

sys.path.insert(0, str(root / "pc/tools"))
import zig_toolchain  # noqa: E402
import symbol_names  # noqa: E402
from import_tables import ImportTables  # noqa: E402
from ps1_tables import FUNCTION_TABLE_IMAGES, NULL_WORD, load_symbols, select_function_tables, table_rows  # noqa: E402

# The pinned Zig for the owned code in game/ (pc/docs/porting/PORTING.md). Optional
# while no game code is owned yet: without it the owned objects are skipped
# (a warning; ROOD_REQUIRE_ZIG=1 makes it an error, as it will be once a
# module is owned).
_zig = None if os.environ.get("ROOD_NO_ZIG") == "1" else zig_toolchain.find()
if _zig is None and os.environ.get("ROOD_NO_ZIG") != "1" and os.environ.get("ROOD_FETCH_ZIG", "1") == "1" \
        and zig_toolchain.host() in zig_toolchain.PIN:
    # The battle code is Zig (game/battle): the players' builders (pc/windows_builder, pc/linux_builder; older
    # zips too) get the pinned, checksummed toolchain here. ROOD_FETCH_ZIG=0 keeps upstream's ask-first.
    print(f"Zig {zig_toolchain.VERSION} is not installed: downloading the pinned toolchain from ziglang.org")
    subprocess.run([sys.executable, str(root / "pc/tools/zig_toolchain.py"), "--fetch"], check=True)
    _zig = zig_toolchain.find()
if _zig is None and os.environ.get("ROOD_REQUIRE_ZIG") == "1":
    _zig = zig_toolchain.ensure()  # exits with the install instructions
ZIG = str(_zig) if _zig else None
if ZIG is None:
    print(f"warning: Zig {zig_toolchain.VERSION} not installed: building without the owned objects (game/); "
          "`python3 pc/tools/zig_toolchain.py --help` installs it")

stamp_tools = ["gcc", "g++", "nm", "objcopy", "objdump", "readelf", "gdb"] \
    + ([MINGW_GCC, MINGW_GXX] + [MINGW + t for t in ["objcopy", "objdump", "nm", "readelf", "windres"]] if win else [])
if ZIG:
    stamp_tools.append(ZIG)
toolchain = tool_identity(stamp_tools)
cpp_search_env = ("CPATH", "C_INCLUDE_PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH",
                  "DEPENDENCIES_OUTPUT", "SUNPRO_DEPENDENCIES")
build_stamp = Stamp(root, out, {
    "battle": battle, "no_audio": no_audio, "arch": parsed.arch, "target": parsed.target, "coff": coff,
    "engine_library": engine_library,
    "debug_compress": debug_compress,
    # the Merlose mod's options change the game units' defines
    "callo": [parsed.callo, parsed.random_stat_items, parsed.spin_bonus_wheel, parsed.extras, parsed.big_inventory],
    "nrd": [nrd and nrd["libraries"], win_nrd and win_nrd["libraries"]], "toolchain": toolchain,
    "glslang": [glslang_libraries, win_glslang_libraries],
    # every variable this script (or a tool it imports) reads that changes what is built: a changed one rebuilds
    "env": {k: os.environ.get(k) for k in ("CC", "CXX", "CFLAGS", "CXXFLAGS", "ROOD_NO_ZIG", "ROOD_ZIG", "ROOD_NRD",
                                                 "SOURCE_DATE_EPOCH", "ZIG_LIB_DIR", "ZIG_LIBC", *cpp_search_env)},
})
stamp_trees = [("include", None), ("pc/src", None),
               ("pc/include", None), ("pc/shaders", None), ("pc/third_party", None), ("tools/etc", ".py"),
               ("pc/tests", (".c", ".h")), ("pc/names", None), ("game", None)] \
    + [(f"pc/tools/{tool}.py", None) for tool in ["build_boot", "build_cache", "lp64_report",
                                                   "import_types", "nrd", "gl_shaders", "vk_shaders", "zig_toolchain", "ownership",
                                                   "snapshot_layout", "shared_cache", "engine_boundary", "game_lib",
                                                   "zig_views", "zig_c", "battle_statics", "asset_ids", "string_assets",
                                                   "symbol_names", "ps1_tables", "layout_table", "import_tables", "coff_weak_refs"]]
stamp_files = [*(names_dir / table for table in ("symbols_ps1.tsv", "function_tables.tsv", "plg_duplicates.tsv", "segments_ps1.tsv",
                                                 "symbols.tsv", "scoped_symbols.tsv", "fields.tsv")),
               root / "pc/docs/porting/battle/MEANINGS.tsv",  # the views' readable names (zig_views.py)
               root / "pc/docs/porting/battle/STATE.tsv",  # the statics the build globalises (battle_statics.py)
               sdl_library, *(nrd["libraries"] if nrd else []), *glslang_libraries,
               *([win_sdl_library, *(win_nrd["libraries"] if win_nrd else []), *win_glslang_libraries] if win else []),
               # the host libraries whose symbols the import classification reads
               "/usr/lib/x86_64-linux-gnu/libstdc++.so.6", "/lib/x86_64-linux-gnu/libc.so.6",
               "/lib/x86_64-linux-gnu/libm.so.6", "/usr/lib/x86_64-linux-gnu/libc_nonshared.a",
               "/usr/lib32/libstdc++.so.6", "/lib/i386-linux-gnu/libc.so.6", "/lib/i386-linux-gnu/libm.so.6",
               "/lib/x86_64-linux-gnu/libgcc_s.so.1", "/lib/i386-linux-gnu/libgcc_s.so.1"]
up_to_date = build_stamp.up_to_date(stamp_trees, stamp_files)
if parsed.check:
    print(f"{out.relative_to(root)}: " + ("up to date" if up_to_date else "would rebuild"))
    raise SystemExit(0 if up_to_date else 1)
if up_to_date and not parsed.verbose:
    print(f"{out.relative_to(root)}: up to date (nothing changed since its last build)")
    raise SystemExit(0)
build_stamp.begin(stamp_trees, stamp_files)  # no stamp until this build completes
import_tables = ImportTables(names_dir)
identities = out / "include/import_file_identities.inc" if arch64 else out / "import_file_identities.inc"
import_tables.write_file_identities(identities)
object_cache = ObjectCache(root, out, build_stamp, toolchain)


class AnalysisCache(ResultCache):
    """Shared results whose inputs are fully described by their key."""

    def __init__(self):
        self.dir = shared_cache.base() / "analysis"
        self.identity = "rood-analysis-v1"
        self._hashes = {}

    def get(self, key):
        if not analysis_enabled:
            return None
        try:
            return zlib.decompress((self.dir / key[:2] / key).read_bytes())
        except (OSError, zlib.error):
            return None

    def put(self, key, value):
        if analysis_enabled:
            shared_cache.atomic_write(self.dir / key[:2] / key, zlib.compress(value, 1))

    def remember(self, parts, files, compute, data=b""):
        key = self.key(parts, files, data)
        value = self.get(key)
        if value is None:
            value = compute()
            self.put(key, value)
        return value


result_cache = AnalysisCache()
query_environment = [os.environ.get(k) for k in ("LANG", "LANGUAGE", "LC_ALL", "LC_MESSAGES", "LC_CTYPE")]


@functools.cache
def query_tool(executable):
    return shared_cache._file_digest(shutil.which(executable))


def query(args):
    """The output of a read-only nm/objdump/readelf of one file (its last
    argument), cached by the file's content."""
    path = pathlib.Path(args[-1])
    # Thin archives refer to separate object files. Keep these queries live.
    if path.suffix == ".a":
        with (root / path).open("rb") as handle:
            if handle.read(8) == b"!<thin>\n":
                return run(args, capture_output=True).stdout.decode()

    def inspect():
        output = run(args, capture_output=True).stdout
        if "objdump" in args[0]:
            # Binutils prints the input path in the header. The callers
            # consume only sections, symbols and relocations.
            output = output.replace(b"\n" + os.fsencode(path) + b":", b"\nobject:", 1)
        return output
    return result_cache.remember(["binutils", query_tool(args[0]), *args[:-1], *query_environment],
                                 [root / path], inspect).decode()


def write_layout(binary):
    import layout_table

    sidecar = pathlib.Path(str(binary) + ".layout")
    inputs = [binary, root / "pc/tools/layout_table.py", root / "pc/tools/symbol_names.py",
              *sorted((root / "pc/names").glob("*.tsv"))]

    def generate():
        layout_table.Table.from_binary(binary).write(sidecar)
        return sidecar.read_bytes()

    value = result_cache.remember(["layout-table", binary.name], inputs, generate)
    asset_ids.write_changed(sidecar, value.decode())


def finish(*outputs):
    """A complete build: the next one with the same inputs is a no-op."""
    build_stamp.write(stamp_trees, stamp_files, [p for p in outputs if p and pathlib.Path(p).exists()])
    print(f"object cache: {object_cache.hits} reused, {object_cache.misses} compiled ({object_cache.store})")
    object_cache.finish()


objects = []
sources = [
    ("pc/src/game/SLUS_010.40/main.c", "main"),
    ("pc/src/game/SLUS_010.40/zndFiles.c", "znd_files"),  # the zone files' table: asset ids, not the executable's sector words
    ("pc/src/game/TITLE/TITLE.PRG/22C.c", "title"),
    ("pc/src/game/TITLE/TITLE.PRG/titleData.c", "title_data"),
    ("pc/src/boot_sdk.c", "sdk"),
    ("pc/src/game/SLUS_010.40/25AC.c", "sound_driver"),
    # The game's VLC table builder for the intro movie (DecDCTvlcBuild).
]
if battle:
    sources += [
        ("pc/src/game/EFFECT/EFFPURGE.BIN/0.c", "effect_dispatch"),
        ("pc/src/game/GIM/SCREFF2.PRG/0.c", "screff2_main"),
        ("pc/src/game/GIM/SCREFF2.PRG/5E8.c", "screff2_border"),
        ("pc/src/battle_helpers.c", "battle_helpers"),
        ("pc/src/battle_gte.c", "battle_gte"),
        ("pc/src/battle_movement.c", "battle_movement"),
        ("pc/src/battle_motion.c", "battle_motion"),
        ("pc/src/actor_prepare.c", "actor_prepare"),
        ("pc/src/snapshot_audio_layout.c", "snapshot_audio_layout"),
        ("pc/src/snapshot_effect_layout.c", "snapshot_effect_layout"),
        ("pc/src/pose_blend.c", "pose_blend"),
        ("pc/src/actor_vertices.c", "actor_vertices"),
        ("pc/src/actor_packets.c", "actor_packets"),
        ("pc/src/actor_blend.c", "actor_blend"),
        ("pc/src/fixed_font.c", "fixed_font"),
        ("pc/src/weapon_packets.c", "weapon_packets"),
        ("pc/src/actor_shadow.c", "actor_shadow"),
        ("pc/src/actor_update.c", "actor_update"),
        ("pc/src/actor_cleanup.c", "actor_cleanup"),
        ("pc/src/navigation.c", "navigation"),
        ("pc/src/room_render.c", "room_render"),
        ("pc/src/room_geometry.c", "room_geometry"),
        ("pc/src/room_lighting.c", "room_lighting"),
        ("pc/src/screff2_warp.c", "screff2_warp"),
        ("pc/src/effect_particles.c", "effect_particles"),
        ("pc/src/map_view.c", "map_view"),
        ("pc/src/dev_state.c", "dev_state"),
        ("pc/src/studio.c", "studio"),
        ("pc/src/room_warp.c", "room_warp"),
        ("pc/src/encounter_lab.c", "encounter_lab"),
        ("pc/src/enemy_difficulty.c", "enemy_difficulty"),
        # the bigger bag itself (a main unit: BATTLE.PRG reloads must not reset it)
        *([("pc/src/big_inventory.c", "big_inventory")] if parsed.big_inventory else []),
        ("pc/src/action_driver.c", "action_driver"),
        ("pc/src/enemy_spawn.c", "enemy_spawn"),
        ("pc/src/battle_targeting.c", "battle_targeting"),
        ("pc/src/story_boot.c", "story_boot"),
        ("pc/src/fast_travel.c", "fast_travel"),
        ("pc/src/save_safe.c", "save_safe"),
        ("pc/src/room_state.c", "room_state"),
        ("pc/src/save_place.c", "save_place"),
        ("pc/src/save_auto.c", "save_auto"),
        ("pc/src/hud/hud_bridge.c", "hud_bridge"),
        ("pc/src/hud/query_bridge.c", "query_bridge"),
        ("pc/src/hud/player_bridge.c", "player_bridge"),
        ("pc/src/classic/classic_bridge.c", "classic_bridge"),
        ("pc/src/classic/menu_model.c", "classic_menu_model"),
        ("pc/src/weapon_slots.c", "weapon_slots"),
        ("pc/src/gim_text_bridge.c", "gim_text_bridge"),
        ("pc/src/button_roles.c", "button_roles"),
        ("pc/src/text_lines.c", "text_lines"),
        ("pc/src/ui/menu_bridge.c", "ui_menu_bridge"),
        ("pc/src/ui/equip_bridge.c", "ui_equip_bridge"),
        ("pc/src/ui/ashley_bridge.c", "ui_ashley_bridge"),
        ("pc/src/ui/model_host.c", "ui_model_host"),
        ("pc/src/ui/abilities_bridge.c", "ui_abilities_bridge"),
        ("pc/src/ui/magick_bridge.c", "ui_magick_bridge"),
        ("pc/src/ui/items_bridge.c", "ui_items_bridge"),
        ("pc/src/ui/inventory_ops.c", "ui_inventory_ops"),
        ("pc/src/ui/container_store.c", "ui_container_store"),
        ("pc/src/ui/container_resident.c", "ui_container_resident"),
        ("pc/src/ui/container_move.c", "ui_container_move"),
        ("pc/src/ui/menu_effects.c", "ui_menu_effects"),
        ("pc/src/ui/menu_ext_text.c", "ui_menu_ext_text"),
        ("pc/src/ui/loot_storage.c", "ui_loot_storage"),
        ("pc/src/ui/container_ops.c", "ui_container_ops"),
        ("pc/src/ui/name_sort.c", "ui_name_sort"),
        ("pc/src/ui/loot_bridge.c", "ui_loot_bridge"),
        ("pc/src/ui/map_bridge.c", "ui_map_bridge"),
        ("pc/src/ui/map_pad.c", "ui_map_pad"),
        ("pc/src/ui/data_bridge.c", "ui_data_bridge"),
        ("pc/src/ui/container_bridge.c", "ui_container_bridge"),
        ("pc/src/ui/manual_bridge.c", "ui_manual_bridge"),
        ("pc/src/ui/score_bridge.c", "ui_score_bridge"),
        ("pc/src/ui/bestiary_bridge.c", "ui_bestiary_bridge"),
        ("pc/src/ui/workshop_bridge.c", "ui_workshop_bridge"),
        ("pc/src/ui/workshop_screen.c", "ui_workshop_screen"),
        ("pc/src/ui/game_options.c", "ui_game_options"),
        ("pc/src/ui/classic_options.c", "ui_classic_options"),
    ]
    sources += [
        (p.relative_to(root).as_posix(), "battle_" + p.stem)
        for p in sorted((root / "pc/src/game/BATTLE/BATTLE.PRG").glob("*.c"))
    ]
    if parsed.callo:
        # Linked with BATTLE.PRG, as in the decompilation's CALLO=1 build; the menu module
        # (menu.c, a separate file on the disc there) is linked in too (mod/callo.h).
        sources += [(f"pc/src/game/BATTLE/BATTLE.PRG/mod/{n}.c", f"battle_mod_{n}") for n in ["callo", "menu", "menu_memory"]]
    sources += [
        (p.relative_to(root).as_posix(), "init_" + p.stem)
        for p in sorted((root / "pc/src/game/BATTLE/INITBTL.PRG").glob("*.c"))
    ]
    # The main menu overlay (loaded at 0x800F9800 like the effect plugins);
    # its data stays in guest RAM where the original loader places it.
    sources += [
        (p.relative_to(root).as_posix(), "mainmenu_" + p.stem)
        for p in sorted((root / "pc/src/game/MENU/MAINMENU.PRG").glob("*.c"))
    ]
    # Submenu overlays MENU0-F share the 0x80102800 slot; their global names
    # are distinct, so they link side by side. Their data is defined in C.
    sources += [
        (p.relative_to(root).as_posix(), p.parent.name.split(".")[0].lower() + "_" + p.stem)
        for p in sorted((root / "pc/src/game/MENU").glob("MENU?.PRG/*.c"))
    ]
    # The ending (credits, score and rank screens; main.c's
    # vs_main_showEndingAndReturnToTitle) loads at 0x80068800 over BATTLE.
    # MENUF reuses some of its global names, so its globals are prefixed
    # ending_ after compiling; its data stays in guest RAM like MAINMENU's.
    sources += [
        (p.relative_to(root).as_posix(), "ending_" + p.stem)
        for p in sorted((root / "pc/src/game/ENDING/ENDING.PRG").glob("*.c"))
    ]
if battle:
    # Effect plug-ins (PLGnnn.BIN) all load at 0x800F9800 and reuse function
    # names, so each object's own symbols are prefixed plgnnn_ after compiling;
    # their data resolves against that PLG's ELF (the loader puts the image in
    # guest RAM). pc/src/effects/plgNNN.c holds native-only translations.
    plg_sources = sorted((root / "pc/src/game/EFFECT").glob("PLG*.BIN/*.c"))
    # The plug-in slot is a buffer of the program (main.c pc_plugin_slot): the words of the files are read as
    # data. A plug-in source that turns one into a pointer would find a PS1 address in it, so none may.
    guest_conversion = re.compile(r"psx_get|psx_set|psx_to_ptr|psx_addr|psx_ptr|0x80[0-9A-Fa-f]{6}\b")
    for source in [*plg_sources, *sorted((root / "pc/src/game/EFFECT").glob("*.h"))]:
        found = guest_conversion.search(source.read_text())
        if found:
            raise RuntimeError(f"{source.relative_to(root)}: {found.group(0)}: no guest-address conversion in effect plug-in "
                               "sources (their slot is a program buffer; see main.c)")
    sources += [
        (p.relative_to(root).as_posix(), p.parent.name.split(".")[0].lower() + "_" + p.stem)
        for p in plg_sources
    ]
    sources += [
        (p.relative_to(root).as_posix(), p.stem.lower() + "_native")
        for p in sorted((root / "pc/src/effects").glob("plg*.c"))
    ]

# Include path and defines of the game sources (src/ and the pc/src files
# built like them). pc/include comes first: its SDK wrappers give the 64-bit
# build the PS1's 32-bit long (pc/include/psx_sdk_long_begin.h).
game_cpp_flags = [
    "-nostdinc",
    "-Ipc/include",
    "-Iinclude/psx",
    "-Ipc/src/game/include",
    *(["-iquote", str(out.relative_to(root) / "include"), "-DROOD_PC_LP64"] if arch64 else []),
    "-I.",
    "-D_LANGUAGE_C",
    "-DOBJDIFF",
    "-DROOD_PC",
    "-DROOD_PC_BOOT_DIAGNOSTIC",
    # The Callo mod's hooks (pc/src/game/BATTLE/BATTLE.PRG/mod/hooks.h) and the selectable bonus wheel
    *(["-DVS_CALLO"] if parsed.callo else []),
    # The bigger bag (1: VS_BIG_INVENTORY_CONTAINER)
    *(["-DVS_BIG_INVENTORY=1"] if parsed.big_inventory == "container" else []),
    *(["-DVS_SELECTABLE_ROULETTE"] if (parsed.callo or parsed.extras) and not parsed.spin_bonus_wheel else []),
    *(["-DVS_CALLO_RANDOM_STAT_ITEMS"] if parsed.callo and parsed.random_stat_items else []),
    *(["-DVS_MAX_STAT_ITEMS"] if parsed.extras and not parsed.random_stat_items else []),
    # psx_ptr/psx_get/PSX_SIZE/PSX_ASSERT_* in every game unit; on 32 bits
    # they expand to the original pointers and literals.
    "-include",
    "pc/src/psx_types.h",
]
# PS1 SDK layouts (packets, OT entries, GTE and environment types) must hold
# on both architectures: a regression stops the build, --arch 64 included.
for layout_pass in [[], ["-DPSX_SDK_LAYOUT_LIBDS"]]:
    if not coff:
        run(["gcc", *flags, *game_cpp_flags, *layout_pass, "-fsyntax-only", "pc/src/psx_sdk_layout.c"])
    if win:  # and under Windows' LLP64
        run(win_command(["gcc", *flags, *game_cpp_flags, *layout_pass, "-fsyntax-only", "pc/src/psx_sdk_layout.c"]))

overlay_statics = {}  # overlay file on the disc -> {"data", "bss"} sections present
win_overlay_statics = {}  # the same for the COFF twins
import ownership as ownership_tool
import battle_statics  # noqa: E402
import zig_c  # noqa: E402
import zig_views  # noqa: E402

ownership_table = ownership_tool.load(root / "game/ownership.toml")
battle_static_list = battle_statics.listed()
# Subsystems of an overlay this build does not have (battle's, without --battle)
# are not active even if their unit is compiled here (pc/src/boot_sdk.c is).
active = ownership_tool.Table([]) if not ZIG else ownership_table.for_build(
    {source for source, _ in sources}, {"battle"} if battle else set())


# The pc/src units that have a subsystem in this build (the D2 asm ports and the
# SDK layer) get every file-scope static of their object globalised, so a port
# reaches the C's own storage through the views (battle_statics.py, PORTING.md
# §6.5). Unit name -> the statics STATE.tsv does not list that were globalised.
pc_static_units = {s.unit for s in active.subsystems if s.unit.startswith("pc/src/")}
unlisted_statics = {}


def pc_unit_statics(source, name, obj, pre, win_pre):
    """battle_statics.globalise_unit on a pc/src unit's object (and its COFF twin)."""
    listed_entries = battle_static_list.get(name, [])
    if not coff:
        unlisted_statics[name] = battle_statics.globalise_unit(
            obj, name, listed_entries, lambda args, o: transform_object("objcopy", args, o),
            work=out / name, source=pre.read_bytes())
    if win:
        extra = battle_statics.globalise_unit(
            twin(obj), name, listed_entries, lambda args, o: transform_object(MINGW + "objcopy", args, o),
            nm=(MINGW + "nm",), work=out / (name + ".win"), source=win_pre.read_bytes())
        unlisted_statics.setdefault(name, extra)


view_globals = {}
for subsystem in active.subsystems:
    view_globals.setdefault(subsystem.unit, set()).update(subsystem.views.get("globals", []))


def views_keep(source):
    """A function that takes the address of every global the unit's Zig views name. The C no longer calls
    the functions that used them, but its declarations are what size and type a data import (the object's
    DWARF; build_boot's LP64 data imports) and the views read: this keeps each in the unit's object."""
    names = sorted(view_globals.get(source, ()))
    if not names:
        return b""
    body = "".join(f'    __asm__ volatile ("" : : "r"(&{n}));\n' for n in names)
    return ("\nstatic void pc_views_keep(void) __attribute__((used));\n"
            f"static void pc_views_keep(void)\n{{\n{body}}}\n").encode()


# The game's -nostdinc compile has a fixed search path. An added file can
# shadow a dependency without changing the old file, so include the names
# in the source, decomp and generated-header trees in the lookup key.
@functools.cache
def include_topology():
    names = []
    for directory, subdirs, files in os.walk(root):
        here = pathlib.Path(directory).relative_to(root)
        if here == pathlib.Path("."):
            subdirs[:] = [d for d in subdirs if not d.startswith(".") and d not in ("data", "disks")]
        elif here == pathlib.Path("pc/build") or here.name == "__pycache__":
            subdirs[:] = []
            files = []
        names.extend(str(here / name) for name in files if name != ".git" and not name.endswith(".pyc"))
    names.extend(str(path.relative_to(root)) for path in generated.rglob("*") if path.is_file())
    return hashlib.sha256("\0".join(sorted(names)).encode()).hexdigest()


def preprocess(command, depfile, depend=()):
    """Cached -E results with GCC's own dependency list."""
    if not analysis_enabled or not arch64 or engine_library or any(os.environ.get(k) for k in cpp_search_env):
        execute = subprocess.run if arch64 else run
        return execute([*command, *depend], capture_output=True, **({"cwd": root} if arch64 else {}))
    key = result_cache.key(["cpp-v2", toolchain, *command, include_topology(), os.environ.get("SOURCE_DATE_EPOCH")],
                           [root / command[-1]])
    index = result_cache.get(key)
    entries = json.loads(index) if index is not None else []
    for dependencies, value_key in entries:
        try:
            valid = all(result_cache.file_hash(root / name) == digest for name, digest in dependencies)
        except OSError:
            valid = False
        if valid:
            value = result_cache.get(value_key)
            if value is not None:
                build_stamp.deps.update(str(root / name) for name, _ in dependencies)
                return subprocess.CompletedProcess(command, 0, value)
    try:
        cpp = subprocess.run([*command, "-Werror=date-time", "-MD", "-MF", str(depfile), "-MT", "preprocessed"],
                             cwd=root, capture_output=True)
        if cpp.returncode:
            return subprocess.run(command, cwd=root, capture_output=True)
        if not depfile.exists():
            return cpp
        names = parse_depfile(depfile.read_text())
        build_stamp.deps.update(str(root / name) for name in names)
        # Keep the fast path on the known search trees. A redirected include
        # or a dependency outside the checkout needs a live search.
        if not names or any(pathlib.Path(name).is_absolute() or
                            (root / name).resolve() != pathlib.Path(os.path.normpath(root / name))
                            for name in names):
            return cpp
        dependencies = [(name, result_cache.file_hash(root / name)) for name in names]
        value_key = result_cache.key(["cpp-output", key, dependencies])
        result_cache.put(value_key, cpp.stdout)
        entries = [[deps, value] for deps, value in entries if value != value_key]
        result_cache.put(key, json.dumps([[dependencies, value_key], *entries[:7]]).encode())
        return cpp
    finally:
        depfile.unlink(missing_ok=True)


string_tools = [pathlib.Path(sys.executable), *sorted((root / "tools/etc").glob("vsString*.py"))]


def encode_game_source(data, windows=False):
    def encode():
        result = run([sys.executable, "-m", "tools.etc.vsStringTransformer"],
                     capture_output=True, input=data).stdout
        return lp64_longs(result) if windows else result

    return result_cache.remember(["game-strings-v1", windows], string_tools, encode, data)

# The host's own C (pc/src) declares what it calls: an implicit declaration returns int, which on a 64-bit build cuts a returned
# pointer to 32 bits and sign-extends it (a missing <string.h> made strchr crash this way). GCC 14+ makes it an error, and the
# decompiled game's -fpermissive above relaxes it for the game's C only; ours (pc/src outside pc/src/game) is held to it.
host_strict = ["-Werror=implicit-function-declaration"]
game_objects = []  # objects of the game's (-nostdinc) units
for source, name in sources:
    cpp_args = [
        "-E",
        *game_cpp_flags,
        *(["-DROOD_PC_NO_AUDIO"] if no_audio else []),
        *[
            f"-D{n}=pc_psx_{n}"
            for n in ["open", "read", "write", "close", "rename"]
        ],
        f"-DMENUBGSZ={asset_ids.constant('MENUBGSZ')}",
        source,
    ]
    # --engine-library: the unit's headers (engine_lib.py: a change to one is a host change).
    depend = ["-MD", "-MF", str(out / (name + ".i.d")), "-MT", str(out / (name + ".o"))] if engine_library else []
    cpp = None if coff else preprocess(["gcc", *cpp_args], out / (name + ".cpp.d"), depend)
    win_pre = None
    if win and (coff or not cpp.returncode):
        # The twin is preprocessed by MinGW: the compiler's own macros
        # (__UINTPTR_TYPE__ is unsigned long long under LLP64) end up in the
        # source.
        win_cpp = preprocess([MINGW_GCC, "-mno-ms-bitfields", "-D_WIN32_WINNT=0x0A00", *cpp_args],
                             out / (name + ".win.cpp.d"))
        if win_cpp.returncode:
            arch64_results.append(("c", "win:" + source, win_cpp.returncode, win_cpp.stderr.decode(errors="replace")))
            print(f"error: win:{source} (preprocessing, {win_cpp.returncode})\n{win_cpp.stderr.decode(errors='replace')}", file=sys.stderr)
            continue
        win_pre = out / (name + ".win.i")
        win_pre.write_bytes(encode_game_source(win_cpp.stdout, windows=True) + views_keep(source))
    if not coff and arch64 and cpp.returncode:  # record it and go on, like a compile error
        arch64_results.append(("c", source, cpp.returncode, cpp.stderr.decode(errors="replace")))
        continue
    pre = out / (name + ".i")
    if not coff:
        encoded = encode_game_source(cpp.stdout)
        pre.write_bytes(encoded + views_keep(source))
    obj = out / (name + ".o")
    # main.c and MAINMENU statics that only other code calls (by address on
    # the PS1) must survive compilation to be exposed below.
    keep = ["-fkeep-static-functions"] if name == "main" or name.startswith("mainmenu_") else []
    if source.startswith("pc/src/") and not source.startswith("pc/src/game/"):
        keep = [*keep, *host_strict]
    if not compile_object(["gcc", *flags, *keep, "-c", str(pre), "-o", str(obj)], source,
                          win_args=win_pre and ["gcc", *flags, *keep, "-c", str(win_pre), "-o", str(obj)]):
        continue
    # Overlay (not executable) C: its .data/.bss go to sections named after the
    # overlay file so the runtime can restart them when the file is reloaded.
    # .data.rood_host (host memory, not game state) and const data (read_only) stay out, as in state_sections.
    parts = pathlib.PurePosixPath(source).parts
    if parts[:3] == ("pc", "src", "game") and parts[3] != "SLUS_010.40":
        overlay_file = "/".join(parts[3:5])
        key = re.sub(r"\W", "_", overlay_file).lower()
        renames = []
        for line in [] if coff else query(["readelf", "-SW", str(obj)]).splitlines():
            section = re.match(r"\s*\[\s*\d+\]\s+(\.(data|bss)(\.\S+)?)\s+\w+\s+\w+\s+\w+\s+(\w+)", line)
            if section and int(section.group(4), 16) and "rood_host" not in section.group(1) and not read_only(section.group(1)):
                kind = section.group(2)
                renames.append(f"--rename-section={section.group(1)}=rood_ovl_{key}_{kind}")
                overlay_statics.setdefault(overlay_file, set()).add(kind)
        if renames:
            transform_object("objcopy", renames, obj)
        if win:
            # COFF: .data$<name> (GCC on MinGW puts zero-initialised statics
            # there too). ld sorts grouped .data$ sections by name, so
            # .data$rood_ovl_<key>_data_m sits between the _a and _z markers
            # of overlay_modules_win.c.
            renames = []
            headers = query([MINGW + "objdump", "-h", str(twin(obj))])
            for section, kind, size in re.findall(r"^\s*\d+\s+(\.(data|bss)(?:\$\S+)?)\s+([0-9a-f]+)\s", headers, re.M):
                if int(size, 16) and kind == "bss":
                    # The default PE script does not sort .bss$ sections the
                    # same way; markers there are unverified.
                    raise RuntimeError(f"{twin(obj).name}: overlay statics in {section} (expected .data$)")
                if int(size, 16):
                    renames.append(f"--rename-section={section}=.{kind}$rood_ovl_{key}_{kind}_m")
                    win_overlay_statics.setdefault(overlay_file, set()).add(kind)
            if renames:
                transform_object(MINGW + "objcopy", renames, twin(obj))
        # The battle statics STATE.tsv lists become globals the owned Zig code
        # links to, in their own section still (battle_statics.py, PORTING.md §6.5).
        statics = battle_static_list.get(name) if overlay_file == "BATTLE/BATTLE.PRG" else None
        if statics and not coff:
            battle_statics.globalise(obj, name, statics, lambda args, o: transform_object("objcopy", args, o),
                                     work=out / name, source=pre.read_bytes())
        if statics and win:
            battle_statics.globalise(twin(obj), name, statics,
                                     lambda args, o: transform_object(MINGW + "objcopy", args, o),
                                     nm=(MINGW + "nm",), work=out / (name + ".win"), source=win_pre.read_bytes())
    else:
        state_sections(obj)
        if source in pc_static_units:
            pc_unit_statics(source, name, obj, pre, win_pre)
    objects.append(obj)
    game_objects.append(obj)
def host_only_objects():
    """The objects of rood-studio's own executable: every object that is not the game's (the game's C and Zig units, their tables and
    glue). The host's units name a few game symbols; pc/src/rood_studio_host.c answers them."""
    own = {"game_core.o", "function_tables.o", "plg_entries.o", "traps.o", "overlay_modules_table.o", "asset_catalog_table.o"}
    # The container model has no game-global dependencies. The editor's
    # card tools share it with the game so imports keep extended storage.
    return [o for o in objects if (o not in game_objects or o.name == "ui_container_store.o") and o.name not in own]
for name in ["runtime", "window", "controller", "gamepad"]:
    obj = out / (name + ".o")
    if compile_object(["gcc", *flags, *host_strict, *sdl_flags, "-c", f"pc/src/boot_{name}.c", "-o", str(obj)], f"pc/src/boot_{name}.c") \
            and name in STATE_HOST_UNITS:
        state_sections(obj)
    objects.append(obj)
for name in ["ownership", "host_thread", "rpc_transport", "game_clock", "input_latency", "audio_libspu", "audio_output", "sound_bank", "sound_stream", "input_record", "movie", "asset_catalog", "xa_audio", "str_decode", "memory_card", "autosave_writer", "save_store", "dev_rpc", "dev_layout", "charge_skip", "camera_stick", "analog_move", "gl_present", "gpu_hw", "image_cells", "render", "render_state", "draw_items", "room_native", "room_flames", "gameplay_walls", "occlusion", "actor_rim", "see_player", "room_effects", "actor_native", "effect_native", "trail_native", "scene_capture", "floor_grid", "shadows", "ptgi", "glows", "overlay_modules", "import_data", "setup_disc", "ui_upscale", "antialias", "ui_text", "glyph_worker", "button_prompts", "ui_bubbles", "ui_shapes", "ui_emotes", "ui_traced", "room_catalog", "fast_travel_rules", "save_safe_rules", "ui/item_names", "ui/vs_encode", "ui/menu_ext", "ui/manual_parse", "ui/manual_cache", "ui/data_plan", "ui/score_format", "ui/score_nav", "ui/mon_parse", "ui/score_mon", "snapshot", "heap_kinds_walk", "state_diff", "state_rewind", "savestate_slots", "frame_cost", "fixed_angle", "photo_view", "render_jitter", "render_thread", "present_header", "range_disk", "hud_figure", "hw_meter", "hw_cmd", "hw_registry", "view", "tex_provider", "image_table", "frames", "model_key", "studio_stage", "native_model/native_model", "rood_studio", "analog_state", "hw_calls", "renderer_rq", "display_confirm", "cursor_autohide", "quit_options", "ui/option_actions", "ui/options_nav", "ui/option_style", "ui/option_peek", "ui/container_caps", "ui/container_store_file", "host_format", "classic/classic_parity", "classic/classic_records", "fight_trace", "santa_hat", "bigbag_file"] + (["vk_core", "vk_shader_lookup", "vk_hw", "vk_present", "vk_shadows"] if arch64 else []) \
        + (["engine_host", "engine_reload", "engine_alloc"] if engine_library else []):
    obj = out / (name.replace("/", "_") + ".o")
    # ui_text rasterizes fonts with the stb_truetype that Dear ImGui vendors.
    extra = ["-Ipc/third_party/imgui"] if name in ("ui_text", "ui_traced") else []
    if name == "import_data":
        extra = ["-iquote", str(identities.parent)]
    if name == "sound_bank":
        extra = ["-I.", "-idirafter", "pc/include", "-idirafter", "include/psx"]
    if name == "ownership" and not ZIG:
        extra = ["-DROOD_NO_OWNED"]  # no game_core object: no ABI to check
    if compile_object(["gcc", *flags, *host_strict, *sdl_flags, *extra, "-c", f"pc/src/{name}.c", "-o", str(obj)], f"pc/src/{name}.c") \
            and name in STATE_HOST_UNITS:
        state_sections(obj)
    objects.append(obj)
save_flags = ["-I.", "-idirafter", "pc/include", "-idirafter", "include/psx", "-DROOD_PC"]
if arch64:
    save_flags.append("-DROOD_PC_LP64")
obj = out / "game_save_card.o"
if compile_object(["gcc", *flags, *host_strict, *save_flags, "-c", "pc/src/game_save_card.c", "-o", str(obj)],
                  "pc/src/game_save_card.c"):
    state_sections(obj)
objects.append(obj)
def views_dump(obj, types, names, path):
    def compute():
        path.unlink(missing_ok=True)
        zig_views.dump_with_gdb(obj, types, names, path)
        return path.read_bytes()

    value = result_cache.remember(["zig-views", query_tool("gdb"), types, names], [obj, root / "pc/tools/zig_views.py"], compute)
    path.write_bytes(value)
    request = pathlib.Path(str(path) + ".request")
    request.write_text(json.dumps({"types": types, "globals": names, "out": str(path), "lenient": False}))
    return json.loads(value)



if ZIG:
    if engine_library:
        # The development host's trampolines into the reloadable library (game_host.inc).
        routing = out / "routing.c"
        routing.write_text(ownership_tool.routing_source(active))
        routing_obj = out / "routing.o"
        compile_object(["gcc", *flags, "-c", str(routing), "-o", str(routing_obj)], str(routing))
        objects.append(routing_obj)
        game_objects.append(routing_obj)
    ownership_module = out / "ownership.zig"
    asset_ids.write_changed(ownership_module, ownership_tool.ownership_zig(ownership_table))
    assets_module = out / "assets.zig"  # the files' ids for the Zig modules (`@import("assets")`)
    asset_ids.write_changed(assets_module, asset_ids.zig_source())
    zig_dir = out / "zig"
    zig_dir.mkdir(exist_ok=True)
    unit_names = dict(sources)
    view_names = zig_views.load_names()
    generated = {}  # overlay -> {module: (path, deps)}, and the COFF twin's
    win_generated = {}
    for owned_overlay in sorted({s.overlay for s in active.subsystems}):
        # Per-unit `views` (DWARF layouts, readable names from MEANINGS.tsv)
        # and `c` (translate-c of the routed .i): PORTING.md §2.
        for unit in sorted({s.unit for s in active.subsystems if s.overlay == owned_overlay and s.views}):
            subs = [s for s in active.subsystems if s.unit == unit and s.views]
            types = sorted({t for s in subs for t in s.views.get("types", [])})
            names = sorted({n for s in subs for n in s.views.get("globals", [])})
            declarations = sorted({d for s in subs for d in s.views.get("declarations", [])})
            stem, unit_name = pathlib.PurePosixPath(unit).stem, unit_names[unit]
            unit_obj = out / f"{unit_name}.o"
            # A static of the other configuration only has no accessor here (battle_statics.py).
            names = battle_statics.configured(names, battle_static_list.get(unit_name, []),
                                              (out / f"{unit_name}{'.win' if coff else ''}.i").read_bytes())
            # The layouts come from the unit's DWARF; every type of the unit's text is kept in a second object
            # (the unit's C may no longer use some of them).
            view_obj = out / f"{unit_name}.views.o"
            view_cmd = ["-O0", "-fno-eliminate-unused-debug-types", "-c"]
            compile_object(["gcc", *flags, *view_cmd, str(out / f"{unit_name}.i"), "-o", str(view_obj)], f"views:{unit}",
                           win_args=win and ["gcc", *flags, *view_cmd, str(out / f"{unit_name}.win.i"), "-o", str(view_obj)])
            dump = views_dump(twin(view_obj) if coff else view_obj, types, names,
                                           zig_dir / f"views_{stem}.json")
            views_path = zig_dir / f"views_{stem}.zig"
            unlisted = sorted(set(dump.get("statics", [])) - {battle_statics.view_name(*e) for e in
                                                               battle_static_list.get(unit_name, [])
                                                               + unlisted_statics.get(unit_name, [])})
            if unlisted:
                raise SystemExit(f"views_{stem}: {', '.join(unlisted)}: a static of the unit that STATE.tsv does not "
                                 f"list, so the build does not globalise it (PORTING.md §6.5)")
            text = zig_views.emit(dump, view_names, unit_object=unit_name)
            if not views_path.exists() or views_path.read_text() != text:
                views_path.write_text(text)
            if win and not coff:
                # The COFF twin compiles with these views (from the ELF unit's
                # DWARF). They are equal by construction (the twin's game longs
                # are respelled long long, -mno-ms-bitfields, the same
                # -funsigned-char): check it against the twin's own DWARF.
                win_text = zig_views.emit(views_dump(
                    twin(view_obj), types, names, zig_dir / f"views_{stem}.win.json"), view_names,
                    unit_object=unit_name)
                if win_text != text:
                    diff = next(f"ELF: {a!r}\n  COFF: {b!r}" for a, b in
                                zip(text.splitlines() + [""], win_text.splitlines() + [""]) if a != b)
                    raise SystemExit(f"views_{stem}: the COFF twin's layouts differ from the ELF unit's:\n  {diff}")
            entry = {f"views_{stem}": (str(views_path), ["common"])}
            win_entry = dict(entry)
            if not coff:
                entry[f"c_{stem}"] = (str(zig_c.translate(ZIG, out / f"{unit_name}.i", zig_dir / f"c_{stem}.zig",
                                                          ZIG_ELF[0], declarations)), [])
            if win:
                # The twin's .i (MinGW-preprocessed, game longs already long long),
                # read with GCC's bitfield layout: translate-c for a Windows target
                # lays bitfields out MSVC's way and fails the units' layout asserts.
                win_entry[f"c_{stem}"] = (str(zig_c.translate(ZIG, out / f"{unit_name}.win.i",
                                                              zig_dir / f"c_{stem}.win.zig", "x86_64-linux-none",
                                                              declarations)), [])
            generated.setdefault(owned_overlay, {}).update(entry)
            win_generated.setdefault(owned_overlay, {}).update(win_entry)
        # game_lib.py (hot swap) builds the same modules for the development library.
        (zig_dir / f"{owned_overlay}_modules.json").write_text(json.dumps(
            {name: [path, deps] for name, (path, deps) in generated.get(owned_overlay, {}).items()}, indent=1))
    for owned_overlay in sorted({s.overlay for s in active.subsystems}):
        extra = generated.get(owned_overlay, {})
        win_extra = win_generated.get(owned_overlay, {})
        modules = {
            # (--coff, a Windows host: the c_ modules exist only for the COFF twin, but root must still depend on them,
            # or zig refuses them as "declared but not used")
            "root": (f"game/{owned_overlay}/root.zig", ["common", "ownership", "assets", *sorted(set(extra) | set(win_extra))]),
            "common": ("game/common/common.zig", []),
            "ownership": (str(ownership_module), []),
            "assets": (str(assets_module), []),
            **extra,
        }
        win_modules = dict(modules, **win_extra)
        if engine_library:
            wrapper = out / (owned_overlay + "_host.zig")
            wrapper.write_text('pub const reload_mode = 1;\npub const panic = @import("impl").panic;\ncomptime { _ = @import("impl"); }\n')
            modules["impl"] = modules["root"]
            modules["root"] = (str(wrapper), ["impl"])
        obj = compile_zig(owned_overlay + "_zig", modules, "root", overlay=owned_overlay,
                          win_modules=dict(win_modules, root=modules["root"]) if win else None)
        objects.append(obj)
        game_objects.append(obj)
    objects.append(compile_zig("game_core", {
        "root": ("game/core/root.zig", ["common"]),
        "common": ("game/common/common.zig", []),
    }, "root"))
if not arch64:
    # Gamepad mapping test, and --hardware to report a connected gamepad.
    run(["gcc", "-m32", "-O2", "-fno-pie", "-no-pie", "-DROOD_CONTROLLER_HARDWARE", "-Ipc/src", *sdl_flags,
        "pc/tests/controller_probe.c", str(out / "controller.o"), str(out / "gamepad.o"), str(sdl_library),
        "-lm", "-ldl", "-lpthread", "-o", str(out / "controller_probe")])
    run([str(out / "controller_probe")])
# Software SPU (C++). Without g++-multilib the 32-bit C++ config header is
# missing; fall back to the 64-bit one, which only differs in word-size macros
# the compiler itself provides. Install g++-multilib to avoid the fallback.
audio_vendor = root / "pc/third_party/psycross-audio"
cxx_flags = (["-m64", "-O2", "-std=c++17", "-fpie", "-g"] if arch64 else
             ["-m32", "-O2", "-std=c++17", "-fno-pie", "-fno-pic", "-g"]) + debug_compress_flags
obj = out / "game_save.o"
compile_object(["g++", *cxx_flags, *save_flags, "-funsigned-char", "-c", "pc/src/game_save.cpp", "-o", str(obj)],
               "pc/src/game_save.cpp", "c++")
objects.append(obj)
probe_cxx = None if coff else subprocess.run(
    ["g++", *cxx_flags, "-x", "c++", "-fsyntax-only", "-"],
    input=b"#include <vector>\n",
    capture_output=True,
)
if probe_cxx and probe_cxx.returncode:
    fallback = out / "cxx32"
    (fallback / "bits").mkdir(parents=True, exist_ok=True)
    version = subprocess.run(["g++", "-dumpversion"], capture_output=True, text=True).stdout.strip()
    shutil.copy(f"/usr/include/x86_64-linux-gnu/c++/{version}/bits/c++config.h", fallback / "bits")
    cxx_flags += ["-I" + str(fallback), f"-I/usr/include/x86_64-linux-gnu/c++/{version}"]
for source in sorted((audio_vendor / "src/audio").glob("*.cpp")) + [root / "pc/src/audio_spu.cpp"]:
    obj = out / ("spu_" + source.stem + ".o")
    compile_object(
        [
            "g++",
            *cxx_flags,
            "-I" + str(audio_vendor / "include"),
            "-I" + str(audio_vendor / "src/audio"),
            "-Ipc/src",
            "-c",
            str(source),
            "-o",
            str(obj),
        ],
        source.relative_to(root),
        "c++",
    )
    objects.append(obj)
# Dear ImGui (vendored, MIT) and the developer overlay.
imgui = root / "pc/third_party/imgui"
for source in [
    imgui / "imgui.cpp",
    imgui / "imgui_draw.cpp",
    imgui / "imgui_tables.cpp",
    imgui / "imgui_widgets.cpp",
    imgui / "backends/imgui_impl_opengl3.cpp",
    imgui / "backends/imgui_impl_sdl3.cpp",
    root / "pc/third_party/ImGuizmo/src/ImGuizmo.cpp",
    root / "pc/src/dev_overlay.cpp",
    root / "pc/src/lights.cpp",
    root / "pc/src/light_actors.cpp",
    root / "pc/src/light_prefabs.cpp",
    root / "pc/src/status_catalog.cpp",
    root / "pc/src/content_root.cpp",
    root / "pc/src/data_root.cpp",
    root / "pc/src/player_start.cpp",
    root / "pc/src/data_layers.cpp",
    root / "pc/src/event_codec.cpp",
    root / "pc/src/event_text.cpp",
    root / "pc/src/data_names.cpp",
    root / "pc/src/event_import.cpp",
    root / "pc/src/event_scripts.cpp",
    root / "pc/src/fixture_catalog.cpp",
    root / "pc/src/fixture_editor.cpp",
    root / "pc/src/emissive.cpp",
    root / "pc/src/emissive_editor.cpp",
    root / "pc/src/materials.cpp",
    root / "pc/src/material_editor.cpp",
    root / "pc/src/material_survey.cpp",
    root / "pc/src/material_review.cpp",
    root / "pc/src/material_instances.cpp",
    root / "pc/src/material_preview.cpp",
    root / "pc/src/material_graph.cpp",
    root / "pc/src/material_detail.cpp",
    root / "pc/src/room_settings.cpp",
    root / "pc/src/lighting_layers.cpp",
    root / "pc/src/lighting_editor.cpp",
    root / "pc/src/environment.cpp",
    root / "pc/src/atmosphere.cpp",
    root / "pc/src/post_profile.cpp",
    root / "pc/src/photo.cpp",
    root / "pc/src/photo_camera.cpp",
    root / "pc/src/photo_ui.cpp",
    root / "pc/src/photo_capture.cpp",
    root / "pc/src/save_picture.cpp",
    root / "pc/src/photo_input.cpp",
    root / "pc/src/studio.cpp",
    root / "pc/src/studio_locate.cpp",
    root / "pc/src/studio_layers.cpp",
    root / "pc/src/studio_brush.cpp",
    root / "pc/src/png_io.cpp",
    root / "pc/src/material_stack.cpp",
    root / "pc/src/generated_mask.cpp",
    root / "pc/src/studio_mask_bake.cpp",
    root / "pc/src/material_stack_io.cpp",
    root / "pc/src/cutscene.cpp",
    root / "pc/src/cutscene_sequencer.cpp",
    root / "pc/src/cutscene_camera.cpp",
    root / "pc/src/cutscene_panel.cpp",
    root / "pc/src/fog_sim.cpp",
    root / "pc/src/particles.cpp",
    root / "pc/src/particle_assets.cpp",
    root / "pc/src/particles_editor.cpp",
    root / "pc/src/room_browser.cpp",
    root / "pc/src/project_settings.cpp",
    root / "pc/src/lighting_quality.cpp",
    root / "pc/src/editor_view.cpp",
    root / "pc/src/editor_overlays.cpp",
    root / "pc/src/editor_undo.cpp",
    root / "pc/src/editor_selection.cpp",
    root / "pc/src/editor_picking.cpp",
    root / "pc/src/editor_scene.cpp",
    root / "pc/src/editor_clipboard.cpp",
    root / "pc/src/editor_schema.cpp",
    root / "pc/src/editor_details.cpp",
    root / "pc/src/editor_math.cpp",
    root / "pc/src/editor_transform.cpp",
    root / "pc/src/editor_handles.cpp",
    root / "pc/src/editor_light_handles.cpp",
    root / "pc/src/editor_volume_handles.cpp",
    root / "pc/src/editor_colour.cpp",
    root / "pc/src/library_model.cpp",
    root / "pc/src/library_thumbs.cpp",
    root / "pc/src/editor_library.cpp",
    root / "pc/src/editor_fit_window.cpp",
    root / "pc/src/editor_shell.cpp",
    root / "pc/src/editor_commands.cpp",
    root / "pc/src/editor_inspect.cpp",
    root / "pc/src/probe_overlay.cpp",
    root / "pc/src/ui_upscale_panel.cpp",
    root / "pc/src/ui/ui_shell.cpp",
    root / "pc/src/ui/ui_shell_state.cpp",
    root / "pc/src/ui/ui_settings.cpp",
    root / "pc/src/ui/option_pages.cpp",
    root / "pc/src/ui/ui_theme.cpp",
    root / "pc/src/ui/ui_theme_view.cpp",
    root / "pc/src/hud/ui_look.cpp",
    root / "pc/src/hud/ui_damage.cpp",
    root / "pc/src/ui/menu_light.cpp",
    root / "pc/src/ui/menu_light_kind.cpp",
    root / "pc/src/ui/ui_tint.cpp",
    root / "pc/src/ui/ui_draw.cpp",
    root / "pc/src/ui/ui_setup.cpp",
    root / "pc/src/ui/ui_setup_draw.cpp",
    root / "pc/src/ui/ui_equip_draw.cpp",
    root / "pc/src/ui/ui_ashley_draw.cpp",
    root / "pc/src/ui/ui_system_draw.cpp",
    root / "pc/src/ui/ui_abilities_draw.cpp",
    root / "pc/src/ui/ui_magick_draw.cpp",
    root / "pc/src/ui/ui_items_draw.cpp",
    root / "pc/src/ui/ui_loot.cpp",
    root / "pc/src/ui/ui_loot_draw.cpp",
    root / "pc/src/ui/ui_map.cpp",
    root / "pc/src/ui/ui_map_draw.cpp",
    root / "pc/src/ui/ui_map_render.cpp",
    root / "pc/src/ui/ui_data.cpp",
    root / "pc/src/ui/ui_data_draw.cpp",
    root / "pc/src/ui/ui_container.cpp",
    root / "pc/src/ui/ui_container_draw.cpp",
    root / "pc/src/ui/ui_workshop.cpp",
    root / "pc/src/ui/ui_workshop_draw.cpp",
    root / "pc/src/ui/ui_manual.cpp",
    root / "pc/src/ui/ui_manual_draw.cpp",
    root / "pc/src/ui/ui_score.cpp",
    root / "pc/src/ui/ui_score_draw.cpp",
    root / "pc/src/prompt_glyphs.cpp",
    root / "pc/src/fast_travel_prompt.cpp",
    root / "pc/src/gim_text.cpp",
    root / "pc/src/savestate_notice.cpp",
    root / "pc/src/hud/hud_elements.cpp",
    root / "pc/src/hud/hud_draw.cpp",
] + ([imgui / "backends/imgui_impl_vulkan.cpp", root / "pc/src/vk_overlay.cpp"] if arch64 else []):
    obj = out / ("imgui_" + source.stem + ".o")
    # The object cache decides what recompiles; the 64-bit pass reports
    # every unit (a cached compile replays its warnings).
    compile_object(["g++", *cxx_flags, *(["-msse2", "-mfpmath=sse"] if source.name == "fog_sim.cpp" else []), "-I" + str(imgui), "-I" + str(root / "pc/third_party/ImGuizmo/src"),
        "-I" + str(root / "pc/src"),
        *(["-I" + str(root / "pc/third_party/lua/src")] if source.name == "status_catalog.cpp" else []),
        # imgui_impl_vulkan loads its entry points (vk_overlay.cpp hands it the loader)
        *(["-DIMGUI_IMPL_VULKAN_NO_PROTOTYPES"] if arch64 else []),
        *sdl_flags, "-c", str(source), "-o", str(obj)], source.relative_to(root), "c++")
    objects.append(obj)
if arch64:
    # The NRD adapter (vk_nrd.cpp; a stub reporting "unavailable" without NRD).
    obj = out / "vk_nrd.o"
    compile_object(["g++", *cxx_flags, *sdl_flags, *(["-DROOD_NRD", "-I" + nrd["include"]] if nrd else []),
        "-c", "pc/src/vk_nrd.cpp", "-o", str(obj)], "pc/src/vk_nrd.cpp", "c++")
    objects.append(obj)
    # Shader hot reload's compiler (glslang's C++ API; its headers are the vendored source).
    obj = out / "shader_compiler.o"
    compile_object(["g++", *cxx_flags, *sdl_flags, "-I" + str(root / "pc/third_party/glslang"),
        "-c", "pc/src/shader_compiler.cpp", "-o", str(obj)], "pc/src/shader_compiler.cpp", "c++")
    objects.append(obj)
    obj = out / "shader_reload.o"
    compile_object(["g++", *cxx_flags, *sdl_flags, "-c", "pc/src/shader_reload.cpp", "-o", str(obj)],
        "pc/src/shader_reload.cpp", "c++")
    objects.append(obj)
# Lua 5.4 (vendored, MIT; pc/third_party/lua) for plugins (pc/docs/Extensions.md):
# the core and its safe libraries only (no io, os, package or debug, no
# standalone interpreters), compiled as C++ so a Lua error is a C++
# exception and the bindings may keep std::string across Lua calls; with
# the pattern matcher's budget hook (rood_luauser.h, ROOD-NOTES.md).
lua_source = root / "pc/third_party/lua/src"
LUA_CORE = ["lapi", "lcode", "lctype", "ldebug", "ldo", "ldump", "lfunc", "lgc", "llex", "lmem", "lobject",
            "lopcodes", "lparser", "lstate", "lstring", "ltable", "ltm", "lundump", "lvm", "lzio", "lauxlib",
            "lbaselib", "lcorolib", "lmathlib", "lstrlib", "ltablib", "lutf8lib"]
for name in LUA_CORE:
    obj = out / ("lua_" + name + ".o")
    compile_object(["g++", *cxx_flags, "-DROOD_LUA_CORE", "-include", "pc/src/lua/rood_luauser.h",
                    "-I" + str(lua_source), "-x", "c++", "-c", str(lua_source / (name + ".c")), "-o", str(obj)],
                   f"pc/third_party/lua/src/{name}.c", "c++")
    objects.append(obj)
# msdfgen's core (vendored, MIT; pc/third_party/msdfgen: unchanged, no FreeType or Skia) and the glue that turns ui_text's glyph
# outlines into multi-channel distance fields (pc/src/ui_msdf.cpp; setting ui_text_field msdf).
msdf_source = root / "pc/third_party/msdfgen"
for source in sorted((msdf_source / "core").glob("*.cpp")):
    obj = out / ("msdfgen_" + source.stem + ".o")
    compile_object(["g++", *cxx_flags, "-DMSDFGEN_PUBLIC=", "-I" + str(msdf_source), "-c", str(source), "-o", str(obj)],
                   source.relative_to(root), "c++")
    objects.append(obj)
obj = out / "ui_msdf.o"
compile_object(["g++", *cxx_flags, "-DMSDFGEN_PUBLIC=", "-I" + str(msdf_source), "-I" + str(imgui), "-Ipc/src",
                "-c", "pc/src/ui_msdf.cpp", "-o", str(obj)], "pc/src/ui_msdf.cpp", "c++")
objects.append(obj)
# The extension system (pc/src/lua): runtime, API, RPC, console.
for source in sorted((root / "pc/src/lua").glob("*.cpp")):
    obj = out / (source.stem + ".o")
    compile_object(["g++", *cxx_flags, "-I" + str(lua_source), "-I" + str(imgui), "-Ipc/src", "-Ipc/src/lua",
                    *sdl_flags, "-c", str(source), "-o", str(obj)], source.relative_to(root), "c++")
    objects.append(obj)
vendor = root / "pc/third_party/psycross"
for name, compiler, source, extra in [
    ("inline", "gcc", "src/psx/INLINE_C.C", ["-x", "c", "-std=gnu11"]),
    ("gte", "g++", "src/gte/PsyX_GTE.cpp", ["-nostdinc++"]),
    (
        "libgte",
        "gcc",
        "src/psx/LIBGTE.C",
        [
            "-x",
            "c",
            "-std=gnu11",
            "-fgnu89-inline",
        ],
    ),
]:
    obj = out / (name + ".o")
    if compile_object(
        [
            compiler,
            *[f for f in flags if compiler != "g++" or f not in ["-fgnu89-inline", *c_only_flags]],
            *extra,
            "-DUSE_PGXP=0",
            "-DUSE_EXTENDED_PRIM_POINTERS=0",
            "-I" + str(vendor / "include"),
            "-c",
            str(vendor / source),
            "-o",
            str(obj),
        ],
        f"pc/third_party/psycross/{source}",
        "c" if compiler == "gcc" else "c++",
    ) and name in STATE_HOST_UNITS:
        state_sections(obj)
    objects.append(obj)
# The GTE maths as values (pc/src/gte_value_core.h), on the same register code.
obj = out / "gte_value.o"
if compile_object(
    [
        "g++",
        *[f for f in flags if f not in ["-fgnu89-inline", *c_only_flags]],
        "-nostdinc++",
        "-Ipc/src",
        "-I" + str(vendor / "include"),
        "-c",
        "pc/src/gte_value.cpp",
        "-o",
        str(obj),
    ],
    "pc/src/gte_value.cpp",
    "c++",
):
    state_sections(obj)
objects.append(obj)
if arch64:
    from lp64_report import write_report

    report = write_report(out, arch64_results)
    print(f"64-bit pass: {report}")
    if any(code for _, _, code, _ in arch64_results):
        # Reports survive failure, but an old executable must never make this
        # build look successful. The stamp stays invalid until finish().
        platform = "Windows" if win else "Linux64"
        raise SystemExit(f"{platform} build: units failed to compile (see {report})")
# SDK/function imports are explicit fail-fast traps. Data imports retain original
# addresses into the private disc image. Never emit a callable MIPS address.
rename_symbol = symbol_names.renamer()
addresses, function_addresses, function_sites, overlay_data = load_symbols(
    names_dir / "symbols_ps1.tsv", rename_symbol, battle
)
scoped_names = symbol_names.scoped()
for (module, old), native in scoped_names.items():
    if module.startswith("PLG") and old.startswith("D_"):
        key = module.lower()
        if key in overlay_data:
            overlay_data[key][native] = overlay_data[key].pop(rename_symbol(old))
functions = set(function_addresses)
plg_duplicates = table_rows(names_dir / "plg_duplicates.tsv")

overlay_keys = sorted(overlay_data, key=len, reverse=True)


@functools.cache
def object_overlay(obj):
    stem = obj.stem
    for key in overlay_keys:
        if stem == key or stem.startswith(key + "_"):
            return key
    return None
# Original code calls some static functions by address: overlays call main's
# (e.g. vs_main_getcurrentMusicSlot, vs_audio_playCutsceneStreamSlotCentered) and BATTLE calls the
# resident MAINMENU overlay's (vs_field_measureTileStack). Expose exactly those local
# functions of the host main and MAINMENU objects that another object imports
# and nothing defines, preserving their C, instead of linking fail-fast traps.
exposing = [out / "main.o"] + sorted(o for o in objects if o.stem.startswith("mainmenu_"))
imported, defined_elsewhere = set(), set()
# --engine-library: the host's Zig object holds only the resident routes; the other functions' imports are the
# reloadable library's. Its object files stand in for the static Zig objects in the import analysis.
library_objects = []
if ZIG and engine_library:
    import game_lib
    game_library = game_lib.build(root / "game", out / "librood_game.so")
    library_objects = list(game_lib.OBJECTS)
for obj in [*objects, *library_objects]:
    for line in query([*NM, str(aobj(obj))]).splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == "U":
            imported.add(parts[1])
        elif len(parts) == 3 and parts[1].isupper() and defined_name(parts[2], parts[1]):
            defined_elsewhere.add(defined_name(parts[2], parts[1]))
local_owner = {}
for obj in exposing:
    for line in query([*NM, "--defined-only", str(aobj(obj))]).splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[1] == "t":
            local_owner.setdefault(parts[2], []).append(obj)
for obj in exposing:
    exposed = sorted(n for n in (imported - defined_elsewhere)
                     if local_owner.get(n) == [obj])
    if exposed:
        objcopy([f"--globalize-symbol={n}" for n in exposed], obj)
        print(f"{obj.name}: exposed static functions {', '.join(exposed)}")
# ENDING's globals (MENUF also defines _renderRiskbreakerRank and the
# renderTextures.h functions) become ending_<name>; main calls the entry point.
ending_objects = [obj for obj in objects if object_overlay(obj) == "ending"]
ending_globals = sorted({line.split()[2] for obj in ending_objects for line in
    query([*NM, "--defined-only", "-g", str(aobj(obj))]).splitlines()
    if len(line.split()) == 3} - {"vs_ending_exec"})
for obj in ending_objects:
    objcopy([f"--redefine-sym={n}=ending_{n}" for n in ending_globals], obj)
natively_defined = set()
for obj in objects:
    for line in query([*NM, "--defined-only", "-g", str(aobj(obj))]).splitlines():
        parts = line.split()
        if len(parts) == 3 and defined_name(parts[2], parts[1]):
            natively_defined.add(defined_name(parts[2], parts[1]))
plg_functions = {}  # plg key -> {its own name: prefixed name}
plg_names = {}  # plg key -> every global name it defines (its own names)
for obj in objects:
    key = object_overlay(obj)
    if not key or not key.startswith("plg"):
        continue
    own = [line.split() for line in query([*NM, "--defined-only", "-g", str(aobj(obj))]).splitlines()]
    names = [parts[2] for parts in own if len(parts) == 3]
    if names:
        objcopy([f"--redefine-sym={n}={key}_{n}" for n in names], obj)
        plg_names.setdefault(key, set()).update(names)
        for parts in own:
            if len(parts) == 3 and parts[1] == "T":
                plg_functions.setdefault(key, {})[parts[2]] = f"{key}_{parts[2]}"
if battle:
    # Native effect entry points, parallel to EFFPURGE's _nativeEffectEntrySymbols:
    # entry i of effect e is plg<nnn>_<name> (the PLG's own name for it) when that PLG is compiled, else 0
    # (the effect then stops with a named diagnostic).
    effpurge = (root / "pc/src/game/EFFECT/EFFPURGE.BIN/0.c").read_text()
    def c_array(name):
        start = effpurge.index(name + "[] = {")
        return effpurge[start: effpurge.index("};", start)].split("{", 1)[1]
    indices = [int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", c_array("_effectEntryPointIndices"))]
    entry_names = re.findall(r"\w+", c_array("_nativeEffectEntrySymbols"))
    plg_files = [v.strip() for v in c_array("_plgFiles").split(",") if v.strip()]
    # Byte-identical plug-ins share the defining overlay's code and names.
    canonical_plg = dict(plg_duplicates)
    entries = ["0"] * len(entry_names)
    payloads = ["0"] * len(entry_names)  # a renderer's payload shape (EFFECT/payloadLayout.h: <name>_payload), else 0
    native, missing_plgs = 0, set()
    # Effects with an entry that has no native function. The original table
    # also holds NULL entries on purpose (the PS1 stores NULL and skips the
    # slot): those stay 0 and do not make the effect unresolved.
    unresolved = [0] * len(plg_files)
    for effect, plg in enumerate(plg_files):
        number = re.match(r"PLG\((\d+)\)", plg)
        if not number:
            continue
        plugin = number.group(1)
        owner = canonical_plg.get(plugin, plugin)
        entry_points = plg_functions.get("plg" + owner, {})
        for i in range(indices[effect], indices[effect + 1]):
            entry = entry_names[i]
            if entry == "NULL":
                continue
            symbol = entry_points.get(entry)
            if symbol:
                entries[i] = "(void*)" + symbol
                native += 1
                if entry + "_payload" in plg_names.get("plg" + owner, ()):
                    payloads[i] = f"&plg{owner}_{entry}_payload"
            else:
                missing_plgs.add(plugin)
                unresolved[effect] = 1
    # Every renderer has its payload's shape, so a save state names every effect's state and none keeps its addresses
    # (snapshot_effect_layout.c): a renderer without one is a build error, not a state that cannot move.
    shapeless = sorted({e[7:] for e, p in zip(entries, payloads) if e != "0" and p == "0"})
    if shapeless:
        raise SystemExit("renderers without a payload shape (EFFECT/payloadLayout.h, a PC_EFFECT_PAYLOAD_* line beside "
                         "each): " + ", ".join(shapeless))
    table = out / "plg_entries.c"
    table.write_text(
        "/* Generated by build_boot.py from EFFPURGE's _nativeEffectEntrySymbols. */\n"
        + "".join(f"extern char {e[7:]}[];\n" for e in sorted(set(entries)) if e != "0")
        + f'void* const pc_plg_entry_points[{len(entries)}] '
          '__attribute__((section(".rood_plg_catalog"))) = { ' + ", ".join(entries) + " };\n"
        + f"const unsigned pc_plg_entry_count = {len(entries)};\n"
        + "".join(f"extern const char {p[1:]}[];\n" for p in sorted(set(payloads)) if p != "0")
        + f"const void* const pc_plg_entry_payloads[{len(payloads)}] = {{ " + ", ".join(payloads) + " };\n"
        + f"unsigned char pc_plg_effect_unresolved[{len(unresolved)}] = {{ "
        + ", ".join(map(str, unresolved)) + " };\n"
        + f"unsigned pc_plg_effect_count = {len(unresolved)};\n"
    )
    compile_generated(["gcc", *flags, "-c", str(table), "-o", str(out / "plg_entries.o")])
    objects.append(out / "plg_entries.o")
    nulls = sum(1 for e in entry_names if e == "NULL")
    print(f"PLG entry points: {native} of {len(entries) - nulls} native ({nulls} NULL in the original); "
          f"PLGs without C: {len(missing_plgs)}; renderer payload shapes: {sum(p != '0' for p in payloads)}")
# Calls: i386 calls are PC32/PLT32 (data is R_386_32); on x86-64 data is
# also PC32 (RIP-relative), so only PLT32 marks a call.
call_relocation = r"R_X86_64_PLT32\s+(\w+)" if arch64 else r"R_386_(?:PC32|PLT32)\s+(\w+)"


def called_names(obj):
    """The names an object calls or jumps to. COFF has one relocation type for
    calls and RIP-relative data (IMAGE_REL_AMD64_REL32), so there the
    instruction holding the relocation decides: a call or a jump."""
    if not coff:
        return set(re.findall(call_relocation, query([*OBJDUMP, "-r", str(obj)])))
    names, instruction = set(), ""
    for line in query([*OBJDUMP, "-dr", "--no-show-raw-insn", str(twin(obj))]).splitlines():
        relocation = re.match(r"\s+[0-9a-f]+: (IMAGE_REL_AMD64_\w+)\s+([\w.$@?]+)", line)
        if relocation:
            if relocation.group(1) == "IMAGE_REL_AMD64_REL32" and re.fullmatch(r"call\w*|j[a-z]+", instruction):
                names.add(relocation.group(2))
            continue
        decoded = re.match(r"\s+[0-9a-f]+:\s+(\S+)", line)
        if decoded:
            instruction = decoded.group(1)
    return names


for obj in objects:
    key = object_overlay(obj)
    if key is None:
        continue
    renames = []
    called = called_names(obj)
    for line in query([*NM, "-u", str(aobj(obj))]).splitlines():
        name = line.split()[-1]
        own = overlay_data[key].get(name)
        # PLG ELFs list every symbol (functions too) as NOTYPE, so for them
        # also take names the global map lacks, but never calls or data the
        # port defines natively.
        local_only = key.startswith("plg") and name not in addresses and name not in called \
            and name not in natively_defined and name not in functions
        if own is not None and (local_only or (name in addresses and addresses[name] != own)) \
            and name not in called:
            renames.append(name)
            addresses[f"{name}__{key}"] = own
    if renames:
        objcopy([f"--redefine-sym={n}={n}__{key}" for n in renames], obj)
        print(f"{obj.name}: overlay-local data imports {', '.join(renames)}")
defined = set()
text_defined = set()
undefined = set()
calls = set()
for obj in [*objects, *library_objects]:
    for line in query([*NM, str(aobj(obj))]).splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == "U":
            undefined.add(parts[1])
        elif obj in library_objects:
            continue
        elif len(parts) == 3 and parts[1].isupper() and defined_name(parts[2], parts[1]):
            defined.add(defined_name(parts[2], parts[1]))
            if parts[1] == "T":
                text_defined.add(defined_name(parts[2], parts[1]))
    calls.update(called_names(obj))
problems = active.problems(function_sites, {source for source, _ in sources}) \
    + ownership_tool.orig_comment_problems(active, root / "game")
if problems:
    raise SystemExit("game/ownership.toml: " + "; ".join(problems))
for name, _ in active.routes():
    if name not in text_defined:
        raise SystemExit(f"routing: no definition of {name}: the Zig exports it, and the library's trampoline does")
libc = {
    "__divdi3",
    "__udivdi3",
    "__moddi3",
    "__umoddi3",
    "rename",
    "clock_gettime",
    "time",
    "ioctl",
    "open",
    "read",
    "close",
    "__errno_location",
    "memset",
    "memcpy",
    "memcmp",
    "strcmp",
    "strlen",
    "strcpy",
    "strcat",
    "sprintf",
    "printf",
    "fprintf",
    "fopen",
    "fclose",
    "fread",
    "fwrite",
    "fseek",
    "ftell",
    "perror",
    "exit",
    "abort",
    "mmap",
    "munmap",
    "strtoul",
    "__isoc23_strtoul",
    "puts",
    "stderr",
    "stdin",
    "stdout",
    "__stack_chk_fail",
    "__stack_chk_fail_local",
    "snprintf",
    "getenv",
    "signal",
    "fflush",
    "fputc",
    "fgetc",
    "calloc",
    "nanosleep",
    "__assert_fail",
    "__libc_single_threaded",
}
# Host libraries the audio objects use (C++ runtime, threads, dlopen, math).
# Windows' system libraries, for rood.exe's link and --coff's scan.
WIN_SYSTEM_LIBS = ["setupapi", "winmm", "imm32", "version", "ole32", "oleaut32", "uuid", "gdi32", "user32",
                   "shell32", "advapi32", "cfgmgr32", "ws2_32", "dbghelp"]
if coff:
    # The MinGW-w64 runtime that g++ -static links (with the console startup
    # objects: crt2.o has atexit), the system libraries rood.exe names, SDL and NRD.
    def mingw_library(name):
        return subprocess.run([MINGW_GXX, f"-print-file-name={name}"], capture_output=True,
                              text=True).stdout.strip()
    host_libraries = [mingw_library(f"lib{n}.a") for n in [
        "stdc++", "gcc", "gcc_eh", "mingw32", "mingwex", "msvcrt", "moldname", "pthread", "winpthread",
        "kernel32", *WIN_SYSTEM_LIBS]] + [mingw_library(n) for n in ["crt2.o", "crtbegin.o", "crtend.o"]] \
        + [str(win_sdl_library)] + (win_nrd["libraries"] if win_nrd else []) + win_glslang_libraries
else:
    def gcc_library(name, *flags):
        result = subprocess.run(
            ["gcc", *flags, f"-print-file-name={name}"],
            capture_output=True, text=True, check=True,
        )
        candidate = result.stdout.strip()
        return candidate if candidate and os.path.isfile(candidate) else ""

    host_libraries = ([
        gcc_library(name) for name in (
            "libstdc++.so.6", "libc.so.6", "libm.so.6",
            "libc_nonshared.a", "libgcc.a", "libgcc_s.so.1",
        )
    ] if arch64 else [
        gcc_library(name, "-m32") for name in (
            "libstdc++.so.6", "libc.so.6", "libm.so.6",
            "libgcc.a", "libgcc_s.so.1",
        )
    ]) + [str(sdl_library)] + (nrd["libraries"] if nrd else []) + glslang_libraries
    host_libraries = [library for library in host_libraries if library]
for library in host_libraries:
    if os.path.exists(library):
        shared = ".so." in os.path.basename(library)  # libc.so.6, libgcc_s.so.1: their dynamic symbols
        for line in run(["nm", "-D", "--defined-only", library] if shared else [*NM, "--defined-only", library],
                        capture_output=True, text=True).stdout.splitlines():
            parts = line.split()
            if len(parts) >= 3:
                libc.add(parts[2].split("@")[0])
libc.update({"_GLOBAL_OFFSET_TABLE_", "__dso_handle", "__data_start", "_end", "__executable_start", "etext",
             "__start_rood_state_data", "__stop_rood_state_data", "__start_rood_state_bss",
             "__stop_rood_state_bss", "__start_rood_pointer_fields",
             "__stop_rood_pointer_fields"})  # linker-provided (snapshot.c: code hash, state sections, pointer fields)
libc.update({"pc_overlay_modules", "pc_overlay_modules_count", "pc_assets", "pc_asset_count", "pc_asset_digests", "pc_import_regions", "pc_import_region_count", "pc_text_sources", "pc_text_source_count"})  # generated before linking
if engine_library:  # engine_boundary.S (generated before linking the host)
    libc.update({"rood_engine_slots", "rood_engine_slot_names", "rood_engine_slot_count", "rood_engine_owned",
                 "rood_engine_owned_count", "rood_engine_unbound"})
if coff:  # provided by the PE linker (ld's default script for PE+)
    libc.update({"__ImageBase", "__image_base__", "__CTOR_LIST__", "__DTOR_LIST__", "_tls_index",
                 "__RUNTIME_PSEUDO_RELOC_LIST__", "__RUNTIME_PSEUDO_RELOC_LIST_END__", "__data_start__",
                 "__data_end__", "__bss_start__", "__bss_end__", "__end__", "_end"})
missing = undefined - defined - libc
image_ranges = [(key, base, import_tables.file_sizes[key])
                for key, base in FUNCTION_TABLE_IMAGES[:2 if battle else 1]]
# Rehome function-pointer tables with native C or fail-fast traps.
# The function_tables_check suite compares them with the extracted images.
generated_tables = {name: entries for _, name, entries in select_function_tables(
    names_dir / "function_tables.tsv", rename_symbol, image_ranges, addresses, functions, missing
)}
for entries in generated_tables.values():
    for e in entries:
        if e != NULL_WORD and e not in defined:
            missing.add(e)
            calls.add(e)
missing -= set(generated_tables)
externs = sorted({e for t in generated_tables.values() for e in t if e != NULL_WORD})
(out / "function_tables.c").write_text(
    "/* Generated by build_boot.py from verified function tables (const: read-only data, not game state). */\n"
    + "".join(f"extern char {e}[];\n" for e in externs)
    + "".join(
        f"void* const {name}[] = {{ "
        + ", ".join("0" if e == NULL_WORD else f"(void*){e}" for e in entries)
        + " };\n"
        for name, entries in generated_tables.items()
    )
)
compile_generated(["gcc", *flags, "-c", str(out / "function_tables.c"), "-o", str(out / "function_tables.o")])
objects.append(out / "function_tables.o")
# The game's const tables of functions and strings written by hand (the generated ones above are const too): read-only data,
# not game state. A save state holds none of them (T17-S3); check_read_only_tables proves the linked file keeps them so.
READ_ONLY_TABLES = ("_opcodeFunctionTable", "vs_event_skipOpcodeHandlers", "vs_effects_scriptOpcodeHandlers",
                    "vs_effects_scriptBehaviors", "vs_render_gimLayerDrawRoutines", "vs_battle_aiDecisionCallbacks",
                    "vs_battle_aiDetourStepHandlers", "vs_field_roomEffectOpcodeHandlers", "vs_field_textureEffectHandlers",
                    "_timeAttackReferenceTimes", "vs_mainMenu_inventoryIndices")


def check_read_only_tables(path, tool_prefix=""):
    """Each const table (READ_ONLY_TABLES and the generated function tables) lies in a section the loader maps read-only:
    one without the writable flag, or (a position-independent ELF) inside its RELRO segment, which the loader makes
    read-only once it has relocated it. A write to one would fault; the build fails instead of a save state holding it."""
    names = set(generated_tables) | (set(READ_ONLY_TABLES) if battle else set())
    symbols = {}
    for line in query([tool_prefix + "nm", "--defined-only", str(path)]).splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] in names:
            symbols.setdefault(parts[2], int(parts[0], 16))
    readonly, relro = [], []
    for line in query([tool_prefix + "objdump", "-h", str(path)]).splitlines():
        head = re.match(r"\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)", line)
        if head:
            section = (head.group(1), int(head.group(3), 16), int(head.group(2), 16))
        elif "ALLOC" in line and "READONLY" in line:
            readonly.append(section)
    # RELRO is an ELF segment: a PE (rood.exe) has none. The tool prefix does not tell them apart: an MSYS2 build on
    # Windows links rood.exe with unprefixed tools.
    with open(path, "rb") as f:
        elf = f.read(4) == b"\x7fELF"
    if elf:
        for line in query(["readelf", "-lW", str(path)]).splitlines():
            parts = line.split()
            if parts and parts[0] == "GNU_RELRO":
                relro.append(("RELRO", int(parts[2], 16), int(parts[5], 16)))
    within = lambda address, spans: any(start <= address < start + size for _, start, size in spans)
    missing = sorted(names - set(symbols))
    writable = sorted(n for n, a in symbols.items() if not within(a, readonly) and not within(a, relro))
    if missing or writable:
        raise SystemExit(f"{path.name}: const tables " + "; ".join(
            ([f"missing: {', '.join(missing)}"] if missing else []) + ([f"in writable data: {', '.join(writable)}"] if writable else [])))


def is_zig(obj):
    """An object of the owned Zig: the static ones are named *_zig; the engine library's objects (--engine-library) are the library's."""
    return obj.stem.endswith("_zig") or obj in library_objects


def lp64_native_imports():
    """64-bit: data imports whose declared type changes layout under LP64
    (pointers, 8-byte longs) get native definitions instead of their PS1
    addresses, where 4-byte pointer slots sit back to back (an 8-byte store
    would clobber the next import). Their types come from the objects' DWARF
    (pc/tools/import_types.py in gdb). Zero-initialised ones start at zero;
    initialised pointer tables get the image's guest addresses zero-extended.
    Imports inside an overlay's file restart with it (overlay statics), as the
    PS1's reload of the file would reset them. Returns the moved names."""
    import json
    import tempfile

    data = {n for n in missing if n in addresses and n not in calls and n not in functions}
    def declared_name(name):
        base, _, key = name.rpartition("__")
        return base if base and key in overlay_data else name
    wanted = {}  # object -> names it references
    users = {}  # import -> overlay keys of the objects that reference it
    for obj in [*objects, *library_objects]:
        owner = object_overlay(obj)
        names = [line.split()[-1] for line in
                 query([*NM, "-u", str(aobj(obj))]).splitlines()]
        for n in names:
            users.setdefault(n, set()).add(owner)
        names = sorted({declared_name(n) for n in names if n in data})
        if names:
            wanted[obj] = names
    scratch = pathlib.Path(tempfile.mkdtemp(prefix="import_types", dir=out))
    def query_types(item):
        obj, names = item
        # (on a Windows host the Zig's types come from its ELF copy: compile_zig)
        typed = obj if coff and is_zig(obj) and pathlib.Path(obj).exists() else aobj(obj)
        key = result_cache.key(["import_types-v2", query_tool("gdb"), *names], [typed, root / "pc/tools/import_types.py"])
        cached = result_cache.get(key)
        if cached is not None:
            return obj, json.loads(cached)
        request, reply = scratch / (obj.stem + ".in.json"), scratch / (obj.stem + ".out.json")
        request.write_text(json.dumps(names))
        subprocess.run(["gdb", "-batch", "-nx", "-iex", "set auto-load off", str(typed), "-ex",
                        f"python import sys; sys.argv = ['import_types', {str(request)!r}, {str(reply)!r}]",
                        "-x", str(root / "pc/tools/import_types.py")],
                       cwd=root, check=True, capture_output=True)
        result_cache.put(key, reply.read_bytes())
        return obj, json.loads(reply.read_text())
    declarations = {}  # declared name -> [(object, info)]
    with concurrent.futures.ThreadPoolExecutor(shared_cache.available_cpus()) as pool:
        for obj, found in pool.map(query_types, wanted.items()):
            for name, info in found.items():
                declarations.setdefault(name, []).append((obj, info))
    shutil.rmtree(scratch)

    def changes(info):
        element = info.get("element")
        if info.get("size", 0) == 0 and element:
            return element["size"] != element["ps1_size"]
        return info.get("size") != info.get("ps1_size")
    overlay_sections = {"ending": ("rood_ovl_ending_ending_prg_data", "ENDING/ENDING.PRG"),
                        "title": ("rood_ovl_title_title_prg_data", "TITLE/TITLE.PRG")}
    overlay_sizes = {owner: import_tables.file_sizes[path] for owner, (_, path) in overlay_sections.items()}
    def plugin_size(owner):
        return import_tables.file_sizes[f"EFFECT/{owner.upper()}.BIN"]
    def image_file(address, size, owner):
        if owner.startswith("plg"):
            return f"EFFECT/{owner.upper()}.BIN", address - 0x800F9800
        if owner in overlay_sections:
            return overlay_sections[owner][1], address - 0x80068800
        for key, base, length in image_ranges:
            if base <= address and address + size <= base + length:
                return key, address - base
        return "-", 0

    import bisect
    battle_end = 0x80068800 + import_tables.file_sizes["BATTLE/BATTLE.PRG"]
    # ENDING loads over BATTLE (both at 0x80068800), so the imports only its
    # objects use there are a separate group: their extents, regions and
    # restart are ENDING's.
    def group(name):
        # An effect plug-in's own data (EFFECT/PLGnnn.BIN: its tables, imports the link used to place in the shared plug-in slot at
        # 0x800F9800): the plug-in's own group, its region, its restart (S9 step 3). Only imports of one plug-in; the same offset named by
        # two plug-ins is two objects.
        if 0x800F9800 <= addresses[name] < 0x80102800 and battle:
            keys = users.get(name, set())
            if len(keys) == 1 and next(iter(keys)).startswith("plg"):
                return next(iter(keys))
            return None
        keys = users.get(name, set())
        if "ending" in keys and len(keys) > 1 and 0x80068800 <= addresses[name] < 0x80068800 + overlay_sizes["ending"]:
            raise RuntimeError(f"LP64 import {name} is shared by ENDING and {keys - {'ending'}}")
        for overlay_group, size in overlay_sizes.items():
            if keys == {overlay_group} and 0x80068800 <= addresses[name] < 0x80068800 + size:
                return overlay_group
        return None
    groups = {n: group(n) for n in data}
    def plugin_of(name):
        """The effect plug-in an import belongs to ('' for any other: the other groups keep their single address space)."""
        g = groups.get(name) or ""
        return g if g.startswith("plg") else ""
    ordered = {g: sorted({addresses[n] for n in data if groups[n] == g}) for g in set(groups.values())}
    # Each moved import covers its PS1 extent (up to the next known symbol, or
    # its declared size). Overlapping or adjacent ones form one region: splat
    # names interior elements separately (vs_battle_actors[1] is also
    # vs_field_auxiliaryActor), so a region is one native block where every 4-byte PS1
    # pointer word becomes 8 bytes and each name sits at twice its PS1 offset.
    def pointer_words(name):
        infos = [info for _, info in declarations.get(declared_name(name), [])]
        return any(changes(i) for i in infos) and all(i.get("pointer_words") for i in infos if changes(i))
    pointer_word_addresses = {(groups[n], addresses[n]) for n in data if pointer_words(n)}
    spans, problems = [], []
    import_spans = {}  # name -> its PS1 extent (start, end)
    for name in sorted(data):
        infos = declarations.get(declared_name(name), [])
        changed = [info for _, info in infos if changes(info)]
        if not changed:
            continue
        if len({(info.get("size"), info.get("ps1_size")) for _, info in infos}) > 1:
            print(f"LP64 import {name}: declarations disagree: "
                  + ", ".join(f"{obj.stem}: {info.get('type')}" for obj, info in infos))
        if not all(info.get("pointer_words") for info in changed):
            problems.append(f"{name} ({changed[0]['type']}: not only pointers)")
            continue
        address = addresses[name]
        # An incomplete array runs to the next import that is not itself a
        # pointer word splat named inside it (vs_battle_actors[] spans
        # vs_field_auxiliaryActor = vs_battle_actors[1]).
        following = [a for a in ordered[groups[name]][bisect.bisect_right(ordered[groups[name]], address):]
                     if (groups[name], a) not in pointer_word_addresses]
        extent = (following[0] - address) if following else 4
        # Owned Zig follows the C's layout, it never defines it: a Zig object's
        # declaration does not size the region (a one-element declaration of
        # an unsized array would shrink it), and must agree with the result.
        complete = [info["ps1_size"] for obj, info in infos
                    if changes(info) and info.get("size") and not is_zig(obj)]
        # Complete types: their PS1 size; incomplete arrays: up to the next import. Where no C declares the
        # import any more (its users are Zig now), the owned code's own complete declaration sizes it.
        owned = [info["ps1_size"] for obj, info in infos if is_zig(obj) and info.get("size")]
        size = max(complete) if complete else max(owned) if owned else extent
        problems += [f"{name}: {obj.stem} declares {info['type']} ({info['ps1_size']} PS1 bytes), the C {size}"
                     for obj, info in infos
                     if is_zig(obj) and info.get("size") and info["ps1_size"] != size]
        spans.append([address, address + size, [name], groups[name] or ""])
        import_spans[name] = (address, address + size)
    regions = []
    for span in sorted(spans, key=lambda span: (span[3], span[0], span[1])):
        if regions and span[3] == regions[-1][3] and span[0] <= regions[-1][1]:
            regions[-1][1] = max(regions[-1][1], span[1])
            regions[-1][2] += span[2]
        else:
            regions.append(span)
    moved = {name for region in regions for name in region[2]}
    import snapshot_pointer_lint
    codec_owned = snapshot_pointer_lint.codec_names() | snapshot_pointer_lint.source_registered_names()
    definitions = []
    placements = []  # (kind, group, start, end, region, pad): where each moved import's bytes went (pointer words are relocated into them)
    for start, end, names, owner in regions:
        # Other imports inside would keep reading the guest copy (symbols
        # nothing imports do not matter).
        inside = sorted(n for n in data - moved if start <= addresses[n] < end and (groups[n] or "") == owner)
        # A 4-byte integer alias of a pointer word (MENU3 tests vs_battle_unusedGlobal2,
        # which is vs_battle_wepModels[3], for zero) maps to the low half of
        # the 8-byte slot: the same value for addresses below 4 GB.
        words = [n for n in inside if addresses[n] % 4 == 0 and all(
            info.get("size") == 4 for _, info in declarations.get(declared_name(n), [(None, {})]))]
        names = names + words
        moved.update(words)
        inside = [n for n in inside if n not in words]
        if inside:
            problems.append(f"region {start:#x}-{end:#x} ({', '.join(names)}) holds other imports "
                            + ", ".join(inside))
            continue
        if (end - start) % 4 or start % 4:
            problems.append(f"region {start:#x}-{end:#x} ({', '.join(names)}) is not word aligned")
            continue
        region = f"rood_lp64_{start:08x}" + (f"_{owner}" if owner else "")
        attributes = "__attribute__((used, aligned(8)"
        if owner in overlay_sections:
            section_name, overlay_file = overlay_sections[owner]
            attributes += f', section("{section_name}")'
            overlay_statics.setdefault(overlay_file, set()).add("data")
            win_overlay_statics.setdefault(overlay_file, set()).add("data")
        elif owner.startswith("plg"):
            attributes += f', section("rood_ovl_effect_{owner}_bin_data")'
            overlay_statics.setdefault(f"EFFECT/{owner.upper()}.BIN", set()).add("data")
            win_overlay_statics.setdefault(f"EFFECT/{owner.upper()}.BIN", set()).add("data")
        elif battle and 0x80068800 <= start < battle_end:
            attributes += ', section("rood_ovl_battle_battle_prg_data")'
            overlay_statics.setdefault("BATTLE/BATTLE.PRG", set()).add("data")
            win_overlay_statics.setdefault("BATTLE/BATTLE.PRG", set()).add("data")
        attributes += "))"
        count = (end - start) // 4
        placements.append(("ptr", owner, start, end, region, 0))
        definitions.append(f"{attributes} void* {region}[{count}];")
        # Its words are pointers, widened from the guest's at load, or the guest's own word where no import is pointed at:
        # a save state names each place (snapshot.h) and keeps a word that is none. A codec in snapshot.c that walks an
        # import, or a line of its own in the sources (snapshot_pointer_lint.codec_names, source_registered_names), names
        # that import's words itself; the pointer lint checks the rest, and that no word is named twice.
        spanned = lambda n: range(max(import_spans[n][0], start), min(import_spans[n][1], end), 4)
        owned = {a for n in names if n in codec_owned and n in import_spans for a in spanned(n)}
        free = sorted({a for n in names if n not in codec_owned and n in import_spans for a in spanned(n)} - owned)
        runs = []
        for address in free:  # (runs of words: one line each)
            if runs and runs[-1][1] == address:
                runs[-1][1] = address + 4
            else:
                runs.append([address, address + 4])
        definitions += [f"PC_SNAPSHOT_FIELD_IDS_OR_POINTERS({region}[{(a - start) // 4}], {(b - a) // 4}, 8);" for a, b in runs]
        for name in names:
            offset = 2 * (addresses[name] - start)
            definitions.append(f'__asm__(".globl {name}\\n.type {name}, @object\\n'
                               f'.set {name}, {region} + {offset}");')
    # Plain data (no pointers, a complete type of at most PLAIN_MAX bytes) the guest image does not point
    # into moves too: defined natively and initialized from the disc, so it no longer needs its PS1 address. It
    # stays pinned when anything could still reach it by address: another import inside, at or around it
    # (an incomplete array before it may run into it), a pointer word in any overlay file, a user that
    # would see it from the wrong overlay. T10/T15 (pc/docs/PS1_Ties.md).
    PLAIN_MAX = 0x40000
    def address_taken(obj):
        if is_zig(obj):
            return set()  # Zig's source is analysed below.
        return set(json.loads(result_cache.remember(
            ["address-taken-v2", query_tool("objdump")], [aobj(obj)],
            lambda: json.dumps(sorted(scan_address_taken(obj))).encode())))

    def scan_address_taken(obj):
        """Imports an object uses other than by a PC-relative load or store: its address is taken (lea, an
        absolute or GOT reference, a relocation in data). Declared types lie about size (vs_menu_textBoxOrderingTables is a u_long
        and the start of the ordering table), and GPU packets and DMA buffers must stay in guest RAM, so an
        import whose address any object takes stays where it is. Owned Zig reaches every import through an
        accessor that returns its address (its object cannot tell a read from a pointer use), so its source
        is read instead: only X().* not under & is a plain load or store. The C's pc_views_keep references
        do not count."""
        taken = set()
        function = ""
        instruction = ""
        for line in query(["objdump", "-dr", "--no-show-raw-insn", str(aobj(obj))]).splitlines():
            label = re.match(r"[0-9a-f]+ <(.+)>:", line)
            if label:
                function = label.group(1)
                continue
            # (ELF names its relocations R_X86_64_*, COFF IMAGE_REL_AMD64_*: a Windows host's objects are COFF)
            relocation = re.match(r"\s+[0-9a-f]+:\s+(R_X86_64_\w+|IMAGE_REL_AMD64_\w+)\s+([\w.]+)", line)
            if relocation:
                pc_relative = relocation.group(1) == "R_X86_64_PC32" or relocation.group(1).startswith("IMAGE_REL_AMD64_REL32")
                if function != "pc_views_keep" and (not pc_relative or instruction.startswith("lea")):
                    taken.add(relocation.group(2))
                continue
            instruction = line.split("\t", 1)[1].strip() if "\t" in line else ""
        section = ""
        for line in query(["objdump", "-r", str(aobj(obj))]).splitlines():
            header = re.match(r"RELOCATION RECORDS FOR \[(.+)\]", line)
            if header:
                section = header.group(1)
                continue
            relocation = re.match(r"[0-9a-f]+\s+(?:R_X86_64|IMAGE_REL_AMD64)_\w+\s+([\w.]+)", line)
            if relocation and not section.startswith(".text"):
                taken.add(relocation.group(1))
        return taken
    taken_names = set()
    with concurrent.futures.ThreadPoolExecutor(shared_cache.available_cpus()) as pool:
        for found in pool.map(address_taken, [*objects, *library_objects]):
            taken_names |= found
    for path in sorted((root / "game").rglob("*.zig")):
        text = path.read_text()
        for match in re.finditer(r"(&?)[\w.]*\b((?:D|func)_80[0-9A-Fa-f]{6}|[A-Za-z_]\w*)\b(\(\)\.\*)?", text):
            name = match.group(2)
            if name in data and (match.group(1) or not match.group(3)):
                taken_names.add(name)
    def complete_size(name):
        infos = declarations.get(declared_name(name), [])
        sizes = [info["ps1_size"] for _, info in infos if info.get("size")]
        return max(sizes) if sizes else 0
    def plain_data(name):
        infos = [info for _, info in declarations.get(declared_name(name), [])]
        def holds_pointers(info):
            return (info.get("pointer") or info.get("pointer_words") or info.get("size") != info.get("ps1_size")
                    or (info.get("element") or {}).get("pointer"))
        return bool(infos) and not any(holds_pointers(info) for info in infos)
    covers = [(addresses[n], addresses[n] + max(complete_size(n), 4), n) for n in data]
    covers += [(start, end, names[0]) for start, end, names, _ in regions]
    covers.sort()
    starts = [start for start, _, _ in covers]
    incomplete_before = set()  # addresses whose nearest import before is an incomplete array (its extent is unknown)
    previous = {}  # per place (the executable and BATTLE, ENDING's overlay, TITLE's): an array of another overlay is at its own addresses
    for n in sorted(data, key=lambda n: addresses[n]):
        before = previous.get(groups[n] or "")
        if before is not None and addresses[before] != addresses[n] and declarations.get(declared_name(before)) \
                and complete_size(before) == 0:
            incomplete_before.add((plugin_of(n), addresses[n]))
        previous[groups[n] or ""] = n
    by_address = {}  # (group, address) -> names: one name per object (the same offset named by two plug-ins is two objects)
    for n in data:
        by_address[(plugin_of(n), addresses[n])] = by_address.get((plugin_of(n), addresses[n]), 0) + 1
    plain = []
    pinned = {}  # import -> why it keeps its PS1 address (lp64_imports.json, PS1_Ties.md T15)
    def plain_array(name):
        """An unsized array (`u_char x[]`) of plain elements: its extent is where the next import starts."""
        infos = [(obj, info) for obj, info in declarations.get(declared_name(name), [])]
        if name == "vs_field_zoneMusicIds":
            # Its C declaration bounds the disc table. The Zig field readers
            # use GlobalMany for indexing, even though the import has a fixed
            # extent independent of the next live symbol.
            infos = [(obj, info) for obj, info in infos if not is_zig(obj)]
        return bool(infos) and any(info.get("size") == 0 for _, info in infos) and not any(
            info.get("pointer") or info.get("pointer_words") or (info.get("element") or {}).get("pointer")
            or not (info.get("ps1_size") or is_zig(obj)) for obj, info in infos)
    # (ENDING's wave table vs_ending_creditsRippleDistanceGrid[4][16] was read at [i + 1][j + 1], past its end into three illustration words and the decode cursors:
    # D4.c names those reads now (pc_phantom_pain_ripple), so nothing depends on the imports lying side by side and the table moves like any other.)
    OVERRUN = set()
    def packet_storage(name):
        """Primitive packets and ordering-table storage. No packet is linked in guest RAM any more (the frame is items and tables of slots:
        pc_frame_table_clear writes no link, boot_runtime.c adopt() walks none, pc_frame_table_check is the tripwire for a link written by
        hand), so nothing here keeps an import at its PS1 address by the GPU's links. What is left is the packet types themselves, and
        none is imported by name: DRAWENV and DISPENV (PutDrawEnv and PutDispEnv read their fields, boot_sdk.c) and P_CODE (a colour word
        copied as a value) are plain data."""
        types = " ".join(str(info.get("type")) for _, info in declarations.get(declared_name(name), []))
        return bool(re.search(r"\b(POLY_\w+|TILE\w*|SPRT\w*|LINE_\w+|DR_\w+|DMA\w*)\b", types))
    def unrelated(name, other):
        """Two imports of overlays that are never loaded together (TITLE's and BATTLE's data share addresses):
        their extents may cross without being one object."""
        a, b = users.get(name, set()), users.get(other, set())
        return bool(a) and bool(b) and not a & b and not (a | b) & {"main"}
    sorted_data = sorted(data, key=lambda n: addresses[n])
    next_address = {}
    for i, n in enumerate(sorted_data):
        j = i + 1
        while j < len(sorted_data) and (addresses[sorted_data[j]] == addresses[n] or groups[sorted_data[j]] != groups[n]):
            j += 1
        next_address[n] = addresses[sorted_data[j]] if j < len(sorted_data) else None
        if next_address[n] is None and (groups[n] or "").startswith("plg"):
            next_address[n] = 0x800F9800 + plugin_size(groups[n])  # the last table of a plug-in runs to the end of its file
    candidates = {}  # import -> (start, size, class of its place, unsized)
    overlaps = {}  # candidate -> the imports its extent crosses
    for name in sorted(data - moved):
        start = addresses[name]
        group_name = groups[name] or ""
        keys = users.get(name, set())
        unsized = plain_array(name)
        if unsized:
            if next_address[name] is None:
                pinned[name] = "type incomplete or larger than %#x bytes" % PLAIN_MAX
                continue
            size = next_address[name] - start
        else:
            size = complete_size(name)
        end = start + size
        if name in OVERRUN:
            pinned[name] = "read past its end by the code, into neighbours that must stay where they are"
        elif len({info.get("ps1_size") for obj, info in declarations.get(declared_name(name), []) if not is_zig(obj)}) > 1:
            # Declared as different things (vs_actors_sheathedWeaponAnimationBases: u_char [] here, vs_actors_TextureAnimationKey [][28] there): the bytes are
            # a table of the larger kind, whose extent the labels after it do not mark.
            pinned[name] = "declared with different sizes: its extent is not the next label's"
        elif not (plain_data(name) or unsized):
            pinned[name] = "holds pointers or an LP64-sized type"
        elif not (0 < size <= (0x10000 if unsized else PLAIN_MAX)):
            pinned[name] = "type incomplete or larger than %#x bytes" % PLAIN_MAX
        elif by_address[(plugin_of(name), start)] != 1:
            pinned[name] = "another name at its address"
        else:
            in_exe = end <= 0x80068800
            in_battle = 0x80068800 <= start and end <= battle_end and not group_name and not keys & {"ending"}
            in_ending = group_name == "ending" and end <= 0x80068800 + overlay_sizes["ending"]
            in_title = group_name == "title" and end <= 0x80068800 + overlay_sizes["title"]
            # (The program's and INITBTL's code reads BATTLE's variables while BATTLE is the loaded overlay, as the game's own save and battle set-up do:
            # one native object in BATTLE's section is re-initialised when BATTLE loads, as the guest bytes are overwritten.)
            in_battle_bss = battle_end <= start and end <= 0x800F9800 and not group_name and not keys & {"ending"}
            in_plugin = group_name.startswith("plg") and end <= 0x800F9800 + plugin_size(group_name)
            if 0x800F9800 <= start < 0x80102800 and not in_plugin:
                pinned[name] = "in the plug-in slot: the link places it in pc_plugin_slot, not at its PS1 address"
            elif not (in_exe or in_battle or in_ending or in_title or in_battle_bss or in_plugin):
                pinned[name] = "shared between BATTLE, INITBTL and the program or menus (one object over several overlays)"
            elif name in taken_names and not unsized and packet_storage(name):
                pinned[name] = "GPU packet or ordering-table storage whose address is taken (the GPU links 24 bits of a guest RAM address)"
            else:
                candidates[name] = (start, size, (group_name, in_exe, in_battle, in_ending, in_title), unsized)
                overlaps[name] = [who for _, b, who in covers[:bisect.bisect_left(starts, end)] if b > start and who != name and not unrelated(name, who)]
    # Imports whose extents cross (members of a larger declaration, or neighbours declared wider than their labels)
    # are one object: they move together, in one region, or not at all.
    changed = True
    while changed:
        changed = False
        for name in sorted(candidates):
            if any(who not in candidates for who in overlaps[name]):
                pinned[name] = "overlaps another import"
                del candidates[name]
                changed = True
    # A packet is written in pieces under several names (a P_CODE word, then its body): what touches packet storage
    # is packet storage too.
    packets = [(addresses[n], addresses[n] + max(complete_size(n), 4), n) for n in data if packet_storage(n)]
    for name in [n for n in candidates if any(
            start <= addresses[n] + candidates[n][1] and addresses[n] <= end and not unrelated(n, who)
            for start, end, who in packets)]:
        pinned[name] = "touches GPU packet or ordering-table storage"
        del candidates[name]
    # An unsized array may run into what follows it: it moves only together with the next import (one region,
    # the layout kept), and an import after an array that stays moves with it or not at all.
    # The scan found no incoming references from pinned data to these candidates.
    # Check the same candidate extents against the committed analysis.
    # The bigger bag defines the inventory natively (big_inventory.c): no import, so its rows are not stale.
    import_tables.check_candidates(candidates, native={"vs_main_inventory", "vs_main_inventoryIndices"} if parsed.big_inventory else ())
    changed = True
    while changed:
        changed = False
        for name in sorted(candidates, key=lambda n: addresses[n]):
            start, size, kind, unsized = candidates[name]
            if unsized:
                follower = next((n for n in candidates if addresses[n] == start + size and n != name and (candidates[n][2] == kind or not plugin_of(name))), None)
                # (the last table of a plug-in runs to the end of its file: nothing follows it)
                at_file_end = kind[0].startswith("plg") and start + size == 0x800F9800 + plugin_size(kind[0])
                if (follower is None and not at_file_end) or (follower is not None and candidates[follower][2] != kind):
                    pinned[name] = "an array of unknown length whose next import stays at its address"
                    del candidates[name]
                    changed = True
                    break
        else:
            for name in sorted(candidates, key=lambda n: addresses[n]):
                if (plugin_of(name), addresses[name]) in incomplete_before and not any(
                        candidates.get(p, (0, 0, 0, False))[3] and addresses[p] + candidates[p][1] == addresses[name]
                        and plugin_of(p) == plugin_of(name) for p in candidates):
                    pinned[name] = "follows an array of unknown length"
                    del candidates[name]
                    changed = True
                    break
    # What follows an unsized array in the same run is read through the array's base too (a table the decomp
    # labelled at each reference: the bytes between the labels are the table's): a member after an array
    # extends to the next import, so the region covers those bytes.
    extended_to = None
    for name in sorted(candidates, key=lambda n: (plugin_of(n), addresses[n])):
        start, size, kind, unsized = candidates[name]
        if unsized or name in taken_names or extended_to == start:
            following = next_address[name]
            if following is not None and following - start <= 0x100000:
                size = max(size, following - start)
                candidates[name] = (start, size, kind, unsized)
            extended_to = start + size
        else:
            extended_to = None
    # Touching imports of one place share a region: the layout of the guest copy is the layout of the native one.
    spans = []
    for name in sorted(candidates, key=lambda n: (plugin_of(n), addresses[n])):
        start, size, kind, _ = candidates[name]
        if spans and spans[-1][4] == kind and spans[-1][1] >= start:
            spans[-1][1] = max(spans[-1][1], start + size)
            spans[-1][2].append(name)
        else:
            spans.append([start, start + size, [name], kind[0], kind])
    for start, end, names, group_name, kind in spans:
        size = end - start
        in_battle, in_ending, in_title = kind[2], kind[3], kind[4]
        attributes = "__attribute__((used, aligned(8)"
        if in_ending or in_title:
            section_name, overlay_file = overlay_sections["ending" if in_ending else "title"]
            attributes += f', section("{section_name}")'
            overlay_statics.setdefault(overlay_file, set()).add("data")
            win_overlay_statics.setdefault(overlay_file, set()).add("data")
        elif group_name.startswith("plg"):
            attributes += f', section("rood_ovl_effect_{group_name}_bin_data")'
            overlay_statics.setdefault(f"EFFECT/{group_name.upper()}.BIN", set()).add("data")
            win_overlay_statics.setdefault(f"EFFECT/{group_name.upper()}.BIN", set()).add("data")
        elif in_battle:
            attributes += ', section("rood_ovl_battle_battle_prg_data")'
            overlay_statics.setdefault("BATTLE/BATTLE.PRG", set()).add("data")
            win_overlay_statics.setdefault("BATTLE/BATTLE.PRG", set()).add("data")
        attributes += "))"
        region = f"rood_lp64_plain_{start:08x}" + (f"_{group_name}" if group_name else "")
        # (the region starts at an address of the guest's alignment: a member keeps the alignment it had)
        pad = start % 8
        placements.append(("plain", group_name, start, end, region, pad))
        definitions.append(f"{attributes} unsigned char {region}[{pad + size}];")
        for name in names:
            definitions.append(f'__asm__(".globl {name}\\n.type {name}, @object\\n.set {name}, {region} + {pad + addresses[name] - start}");')
            moved.add(name)
            plain.append(name)
        regions.append([start, end, names, group_name])
    if plain:
        print(f"LP64: {len(plain)} plain data imports defined natively")
    # The mover's view of every data import, for pc/tools/lp64_alias_scan.py
    # (an import that is a field of another import must live where it does).
    (out / "lp64_imports.json").write_text(json.dumps({
        name: {
            "address": addresses[name],
            "group": groups[name] or "",
            "moved": name in moved,
            "pinned": pinned.get(name, ""),
            "taken": name in taken_names,
            "users": sorted(k or "main" for k in users.get(name, ())),
            "declarations": [dict(info, object=obj.stem) for obj, info in declarations.get(declared_name(name), [])],
        } for name in sorted(data)}, indent=1, sort_keys=True) + "\n")
    if problems:
        raise RuntimeError("LP64 data imports that cannot move natively: " + "; ".join(problems))
    manifest, reloc_lists = import_tables.initializers(placements, image_file)
    declarations_text = "".join(f"extern {'void*' if kind == 'ptr' else 'unsigned char'} {region}[];\n"
                                for kind, _, _, _, region, _ in placements)
    # What the game reads from the disc at start-up (import_data.c): the regions above are zero, their bytes and pointer words come from the original's files,
    # so the built game holds none of them. The pointer words a region holds that point into another moved import are address constants here.
    manifest_text = ""
    for n, (region, _, _, _, _, _, _) in enumerate(manifest):
        if region in reloc_lists:
            manifest_text += f"static const struct pc_import_reloc import_relocs_{n}[] = {{\n" + "".join(
                f"    {{ {offset}, {expression} }},\n" for offset, expression in reloc_lists[region]) + "};\n"
    manifest_text += "const struct pc_import_region pc_import_regions[] = {\n"
    for n, (region, size, kind, path, offset, nbytes, pad) in enumerate(manifest):
        relocs = f"import_relocs_{n}, {len(reloc_lists[region])}" if region in reloc_lists else "0, 0"
        manifest_text += f'    {{ {region}, {size}, {kind}, "{path}", {offset}, {nbytes}, {pad}, {relocs} }},\n'
    manifest_text += f"}};\nconst int pc_import_region_count = {len(manifest)};\n"
    manifest_text += "const struct pc_text_source pc_text_sources[] = {\n" + "".join(
        f'    {{ "{t["key"]}", "{t["file"]}", {t["offset"]}, {t["bytes"]} }},\n' for t in text_sources) + f"}};\nconst int pc_text_source_count = {len(text_sources)};\n"
    source = out / "native_imports.c"
    source.write_text("/* Generated by build_boot.py --arch 64: data imports with an LP64 layout. */\n#include \"import_data.h\"\n#include \"snapshot.h\"\n" + declarations_text
                      + "\n".join(definitions) + "\n" + manifest_text)
    obj = out / "native_imports.o"
    if not coff:
        run(["gcc", *flags, "-Ipc/src", "-c", str(source), "-o", str(obj)])
    state_sections(obj)  # game data (save states); overlay regions keep their rood_ovl_ sections
    if win:
        # PE: no .type directive; overlay data goes to its grouped section.
        text = source.read_text()
        text = re.sub(r"\\n\.type \w+, @object", "", text)
        text = re.sub(r'section\("(rood_ovl_\w+_data)"\)', r'section(".data$\1_m")', text)
        win_source = out / "native_imports_win.c"
        win_source.write_text(text)
        run(win_command(["gcc", *flags, "-Ipc/src", "-c", str(win_source), "-o", str(obj)]))
        state_sections_coff(obj)
    objects.append(obj)
    print(f"LP64: {len(moved)} data imports defined natively in {len(regions)} regions")
    return moved


native_imports = set()
if arch64:
    native_imports = lp64_native_imports()
assign = []
traps = []
for name in sorted(missing):
    if name in native_imports:
        continue
    if name in addresses and name not in calls and name not in functions:
        address = addresses[name]
        if arch64:
            # (the 64-bit game maps no PS1 RAM: an import the mover did not make native would read nothing)
            raise RuntimeError(f"Data import {name} at {address:#x} is not a native object: the 64-bit game has no PS1 address space")
        if not (
            0x80000000 <= address < 0x80200000 or 0x1F800000 <= address < 0x1F800400
        ):
            raise RuntimeError(
                f"Data import {name} at {address:#x} is outside mapped guest memory"
            )
        if 0x800F9800 <= address < 0x80102800:
            # The effect plug-ins' slot is a buffer of the program (main.c): their tables are offsets into it.
            assign.append(f"{name} = pc_plugin_slot + 0x{address - 0x800F9800:x};")
        else:
            assign.append(f"{name} = 0x{address:08x};")
    elif name in calls or name in functions:
        traps.append(name)
    else:
        raise RuntimeError(
            f"Unclassified import: {name}; refusing to fake data with a function"
        )
# --engine-library: the PIC objects (thread-locals: pc_present_inside) call the dynamic loader's own __tls_get_addr. It is no trap: a trap
# defined in the host would take the library's calls (the loader's symbol is found after the executable's) and abort the game at its first one.
if engine_library:
    traps = [n for n in traps if n != "__tls_get_addr" and not n.startswith("__real_")]  # (__real_*: the library's -Wl,--wrap, engine_alloc.c)
extra_traps = [n for n in traps if not n.startswith("_Unwind_")]
if extra_traps:
    raise RuntimeError("Functions called but defined nowhere (they would be traps): " + ", ".join(extra_traps))
# A script assignment silently replaces an object's definition: an import
# must only name what no linked object defines.
shadowed = sorted({line.split(" = ")[0] for line in assign} & defined)
if shadowed:
    raise RuntimeError("Data imports that linked objects also define: " + ", ".join(shadowed))
(out / "imports.ld").write_text("\n".join(assign) + "\n")
(out / "traps.c").write_text(
    "extern void pc_unimplemented(const char*) __attribute__((noreturn));\n"
    + "".join(f'void {n}(void) {{ pc_unimplemented("{n}"); }}\n' for n in traps)
)
compile_generated(["gcc", *flags, "-c", str(out / "traps.c"), "-o", str(out / "traps.o")])
# Bounds of each overlay's native statics (linker-provided __start_/__stop_ of
# the sections renamed above), for overlay_modules.c. Byte-identical PLG copies
# load the same statics.
statics_files = {f: f for f in (win_overlay_statics if coff else overlay_statics)}
for copy, original in plg_duplicates:
    if f"EFFECT/PLG{original}.BIN" in statics_files:
        statics_files[f"EFFECT/PLG{copy}.BIN"] = f"EFFECT/PLG{original}.BIN"


def module_name(path):
    """A module's name: its file's directory and stem, lowercase (MENU/MAINMENU.PRG -> menu/mainmenu); the saved
    state's range names, so one module's statics are found by it."""
    return re.sub(r"\.\w+$", "", path).lower()


def module_kind(name):
    """What a module's file is to the loader (enum pc_overlay_kind, overlay_module.h)."""
    return {"battle/battle": "PC_OVERLAY_BATTLE",
            "title/title": "PC_OVERLAY_SLOT0", "ending/ending": "PC_OVERLAY_SLOT0"}.get(name, "PC_OVERLAY_PLAIN")


module_header = f'#include "{root / "pc/src/overlay_module.h"}"\n'


def module_table(owners, kinds_of, bound_names):
    """The generated pc_overlay_modules[] for one target: a row per overlay file, its .data/.bss bounds spelled by
    bound_names(key, kind) -> (start, stop) (Linux: the linker's __start_/__stop_ of the section; the Windows twin: the markers
    that bracket the sorted .data$ sections). Returns (the symbols the bounds name, the table's C source)."""
    symbols, rows = [], []
    for path, owner in sorted(owners.items()):
        if owner not in kinds_of:
            continue
        key = re.sub(r"\W", "_", owner).lower()
        bounds = []
        for kind in ["data", "bss"]:
            if kind in kinds_of[owner]:
                start, stop = bound_names(key, kind)
                symbols += [(kind, key, start, stop)]
                bounds += [start, stop]
            else:
                bounds += ["0", "0"]
        rows.append(f'    {{ "{module_name(path)}", "{path}", {module_kind(module_name(path))}, {", ".join(bounds)}, 0, 0 }},\n')
    return symbols, ("const struct pc_overlay_module pc_overlay_modules[] = {\n" + "".join(rows) + "    { 0 } };\n"
                     + f"const int pc_overlay_modules_count = {len(rows)};\n")


symbols, table = module_table(statics_files, win_overlay_statics if coff else overlay_statics,
                              lambda key, kind: (f"__start_rood_ovl_{key}_{kind}", f"__stop_rood_ovl_{key}_{kind}"))
(out / "overlay_modules_table.c").write_text(
    "/* Generated by build_boot.py: native statics of each overlay file. */\n" + module_header
    + "".join(f"extern char {n}[];\n" for n in sorted({n for _, _, start, stop in symbols for n in (start, stop)}))
    + table)
# The disc's catalog is its own object, linked wherever asset_catalog.o is (the game, the engine host, rood-studio).
(out / "asset_catalog_table.c").write_text(asset_ids.table_source())
if not coff:
    run(["gcc", *flags, "-c", str(out / "overlay_modules_table.c"), "-o", str(out / "overlay_modules_table.o")])
    run(["gcc", *flags, "-c", str(out / "asset_catalog_table.c"), "-o", str(out / "asset_catalog_table.o")])
if win:
    # PE has no __start_/__stop_ section symbols: zero-length markers in
    # .data$..._a and _z bracket each overlay's sorted .data$..._m sections.
    symbols, table = module_table(statics_files, win_overlay_statics,
                                  lambda key, kind: (f"rood_ovl_{key}_{kind}_start", f"rood_ovl_{key}_{kind}_stop"))
    markers = []
    for kind, key, start, stop in symbols:
        markers += [f'__attribute__((section(".{kind}$rood_ovl_{key}_{kind}_a"))) char {start}[0];',
                    f'__attribute__((section(".{kind}$rood_ovl_{key}_{kind}_z"))) char {stop}[0];']
    (out / "overlay_modules_win.c").write_text(
        "/* Generated by build_boot.py --target windows: native statics of each overlay file. */\n" + module_header
        + "\n".join(sorted(set(markers))) + "\n" + table)
    run(win_command(["gcc", *flags, "-c", str(out / "overlay_modules_win.c"), "-o", str(out / "overlay_modules_table.o")]))
    run(win_command(["gcc", *flags, "-c", str(out / "asset_catalog_table.c"), "-o", str(out / "asset_catalog_table.o")]))
    # The MinGW runtime provides the unwinder (libgcc_eh); it is never a
    # trap (Lua's errors are C++ exceptions).
    (out / "traps_win.c").write_text(
        "extern void pc_unimplemented(const char*) __attribute__((noreturn));\n"
        + "".join(f'void {n}(void) {{ pc_unimplemented("{n}"); }}\n' for n in traps if not n.startswith("_Unwind_")))
    run(win_command(["gcc", *flags, "-c", str(out / "traps_win.c"), "-o", str(out / "traps.o")]))
    # A function or variable declared weak in a header and defined by a unit that includes it
    # is a weak definition in COFF (a weak external aliasing .weak.<name>.<other symbol>). Where
    # other objects also hold weak references to it, ld can resolve the name to one of their
    # defaults (0) instead: the Room Browser's pc_room_warp_* and pc_rooms_* were all null.
    # Each such name gets a strong definition at its weak definition's address.
    # That holds for the other units: one that refers to its own weak definition has the offset in its section counted
    # twice, by gas and by ld, and addresses another place (coff_weak_refs.py): such a unit stops the build.
    def weak_defs_script(objs, path):
        misplaced = coff_weak_refs.report(twin(obj) for obj in objs)
        if misplaced:
            raise SystemExit("a unit refers to its own weak definition away from the start of its section, and would address "
                             "another place than every other unit; define it strong there, as psx_types.h does with "
                             "ROOD_ARENA_OWNER:\n  " + "\n  ".join(misplaced))
        weak_defs, strong = {}, set()
        for obj in objs:
            for line in query([MINGW + "nm", str(twin(obj))]).splitlines():
                parts = line.split()
                if len(parts) != 3 or parts[1] not in "TDBR":
                    continue
                weak = re.fullmatch(r"\.weak\.(\w+)\.\w+", parts[2])
                if weak:
                    weak_defs.setdefault(weak.group(1), parts[2])
                elif not parts[2].startswith("."):
                    strong.add(parts[2])
        path.write_text("".join(f'{name} = "{alias}";\n' for name, alias in sorted(weak_defs.items()) if name not in strong))

    weak_defs_script([*objects, out / "traps.o", out / "overlay_modules_table.o", out / "asset_catalog_table.o"], out / "weak_defs.ld")
    # The save states' pointer registry (snapshot.h PC_SNAPSHOT_POINTERS): its own section, sorted between snapshot.c's two markers
    # and kept, as nothing references its entries by name (--gc-sections drops them otherwise; ld keeps the ELF one by its
    # __start_/__stop_ references). It starts on a page as MinGW's own sections do (BLOCK): a PE section at an address
    # that isn't a multiple of the section alignment makes the exe one Windows refuses to start ("not a valid application").
    # It is the link's only linker script: on Windows binutils 2.47 (MSYS2's) takes any two scripts for the same file (no file
    # ids there) and stops with "appears multiple times" at a -T script after another one, so the imported addresses and the
    # weak definitions go in it too.
    (out / "rood_pointers.ld").write_text(
        (out / "imports.ld").read_text() + (out / "weak_defs.ld").read_text() +
        "SECTIONS { .roodptr BLOCK(__section_alignment__) : { KEEP (*(SORT(.roodptr$*))) } } INSERT AFTER .rdata;\n")
    exe = out / "rood.exe"
    # The application manifest: UTF-8 as the code page of every C call (pc/windows/rood.manifest).
    resources = out / "resources.o"
    run([MINGW + "windres", "-I", str(root / "pc/windows"), str(root / "pc/windows/rood.rc"), str(resources)])

    def check_pe_sections(path):
        """Every section of the exe starts on the section alignment: Windows refuses to start one that doesn't, and nothing else
        in a build on Linux would notice."""
        with open(path, "rb") as f:
            head = f.read(65536)
        pe = struct.unpack_from("<I", head, 0x3C)[0]
        count = struct.unpack_from("<H", head, pe + 6)[0]
        table = pe + 24 + struct.unpack_from("<H", head, pe + 20)[0]
        alignment = struct.unpack_from("<I", head, pe + 24 + 32)[0]
        for at in range(table, table + 40 * count, 40):
            address = struct.unpack_from("<I", head, at + 12)[0]
            if address % alignment:
                name = head[at:at + 8].rstrip(b"\0").decode()
                raise SystemExit(f"{path.name}: section {name} starts at {address:#x}, not a multiple of {alignment:#x}: "
                                 "Windows would refuse to start it")

    def check_absent_weak_names(path, objs):
        """A weak name nothing defines is 0 in the exe as it runs."""
        defined = {parts[2] for parts in (line.split() for line in query([MINGW + "nm", "--defined-only", str(path)]).splitlines())
                   if len(parts) == 3}
        names, why = coff_weak_refs.absent(objs, defined), coff_weak_refs.reaches_zero(path)
        if names and why:
            raise SystemExit(f"{path.name}: {why}, and {sum(names.values())} references to {len(names)} absent weak names "
                             f"would not be 0: {', '.join(sorted(names))}")

    run_long([
        MINGW_GXX,
        "-static",
        "-mconsole",
        # At a fixed place below 2 GB, never moved: the code model needs it. The objects reach every name by a 32-bit offset
        # (-mcmodel=small: a .refptr stub does not survive the overlays' renames), an absent weak function's 0 too. From
        # an image placed higher, or moved, that offset gives another address, `if (pc_engine_start)` is true and the game
        # calls it (coff_weak_refs.reaches_zero, checked below). Linux is placed by the system (-pie: its GOT holds the 0).
        # The heap and the port arena are placed by the system on both.
        "-Wl,--image-base=0x400000", "-Wl,--disable-dynamicbase", "-Wl,--disable-high-entropy-va",
        "-Wl,--gc-sections",
        # Reproducible: no link time in the PE header, so an incremental and a clean build match.
        "-Wl,--no-insert-timestamp",
        # Files open in binary mode unless "t" is given, as on Linux.
        subprocess.run([MINGW_GCC, "-print-file-name=binmode.o"], capture_output=True,
                       text=True).stdout.strip(),
        *[str(twin(o)) for o in objects],
        str(twin(out / "traps.o")),
        str(twin(out / "overlay_modules_table.o")),
        str(twin(out / "asset_catalog_table.o")),
        "-Wl,-T," + str(out / "rood_pointers.ld"),
        str(resources),
        str(win_sdl_library),
        *(win_nrd["libraries"] if win_nrd else []),
        *win_glslang_libraries,
        *[f"-l{n}" for n in WIN_SYSTEM_LIBS],
        "-o", str(exe),
    ], out / "link.rsp")
    # The registry has its entries (snapshot.c walks from one marker to the other; an empty one would save raw pointers).
    marks = {parts[2]: int(parts[0], 16) for parts in (line.split() for line in query([MINGW + "nm", str(exe)]).splitlines())
             if len(parts) == 3 and parts[2] in ("pointer_fields_start", "pointer_fields_stop")}
    if len(marks) != 2 or marks["pointer_fields_stop"] - marks["pointer_fields_start"] < 32 * 8:
        raise SystemExit(f"rood.exe: the save states' pointer registry is empty or missing ({marks})")
    check_pe_sections(exe)
    check_absent_weak_names(exe, [*map(twin, objects), twin(out / "traps.o"), twin(out / "overlay_modules_table.o"),
                                  twin(out / "asset_catalog_table.o")])
    check_read_only_tables(exe, MINGW)
    # rood-studio.exe: the host's objects alone (see the Linux link below: M4b)
    studio_host = out / "rood_studio_host.o"
    run(win_command(["gcc", *flags, *host_strict, "-c", "pc/src/rood_studio_host.c", "-o", str(studio_host)]))
    studio_objects = [*host_only_objects(), studio_host, out / "asset_catalog_table.o"]
    weak_defs_script(studio_objects, out / "weak_defs_studio.ld")
    run_long([
        MINGW_GXX, "-static", "-mconsole", "-Wl,--image-base=0x400000", "-Wl,--disable-dynamicbase", "-Wl,--disable-high-entropy-va",
        "-Wl,--gc-sections", "-Wl,--no-insert-timestamp",
        subprocess.run([MINGW_GCC, "-print-file-name=binmode.o"], capture_output=True, text=True).stdout.strip(),
        *[str(twin(o)) for o in studio_objects],
        str(out / "weak_defs_studio.ld"),
        str(resources),
        str(win_sdl_library),
        *(win_nrd["libraries"] if win_nrd else []),
        *win_glslang_libraries,
        *[f"-l{n}" for n in WIN_SYSTEM_LIBS],
        "-o", str(out / "rood-studio.exe"),
    ], out / "link_studio.rsp")
    check_pe_sections(out / "rood-studio.exe")
    check_absent_weak_names(out / "rood-studio.exe", [twin(o) for o in studio_objects])
    print(f"Built {exe}: {len(assign)} data imports, {len(traps)} fail-fast function imports")
    # The linked objects, for pc/tools/decl_mismatch.py --windows (it reads their COFF twins)
    (out / "objects.txt").write_text("".join(f"{o.relative_to(root)}\n" for o in objects))
    write_layout(exe)  # the RPC's names, from the exe's own DWARF and symbols
    import layout_table
    import snapshot_pointer_lint
    problems = snapshot_pointer_lint.heap_numbers(layout_table.Table.read(str(exe) + ".layout"), whole=False)
    if problems:
        raise SystemExit("snapshot_pointer_lint:\n  " + "\n  ".join(problems))
    finish(exe, out / "objects.txt", report, out / "report.json", out / "lp64_imports.json", str(exe) + ".layout")
    raise SystemExit(0)
# The linked objects, for pc/tools/decl_mismatch.py (stale .o files in the
# directory are not part of the program).
(out / "objects.txt").write_text("".join(f"{o.relative_to(root)}\n" for o in objects))
# Save states across engine rebuilds (pc/tools/snapshot_layout.py): the
# game's code, read-only data and state at their own offset after the engine
# (64 bits: 0x18000000 from the image's start), and the keys a snapshot is
# checked against.
pin_args = []
if arch64:
    from snapshot_layout import generate as generate_snapshot_layout

    # The loader and the library's reload side (--engine-library) hold no
    # game state: left out, the keys equal the static build's.
    linked = [o for o in [*objects, out / "traps.o", out / "overlay_modules_table.o", out / "asset_catalog_table.o"]
              if o.stem not in ("engine_host", "engine_reload", "engine_alloc")]
    # The owned code (game/) is the game's too: its frames sit below the boundary
    # (battle's main loop holds one across the vsync when owned: battle_frame).
    pinned = [o for o in game_objects if o in objects] + [out / "traps.o"] \
        + [o for o in objects if o.name == "game_core.o" or o.name.endswith("_zig.o")]
    pin_script, key_source = generate_snapshot_layout(linked, pinned, 0x18000000, 8, out)
    run(["gcc", *flags, "-c", str(key_source), "-o", str(out / "snapshot_key.o")])
    pin_args = [str(out / "snapshot_key.o"), "-Wl,-T," + str(pin_script)]
if not engine_library and not coff:
    # The engine library's units hold no saved state (engine_boundary.py, which --engine-library checks too): a saved
    # static in one fails every build, not only the split one.
    import engine_boundary

    try:
        for o in objects:
            if o in engine_side:
                engine_boundary.check_saved_sections(o)
    except RuntimeError as e:
        raise SystemExit(f"engine library boundary: {e}")
if engine_library:
    # The development split (pc/docs/plans/2026-10-19-engine-reload.md): the
    # host executable (the game, its state, SDL, NRD, the loader) and the
    # engine library it reloads in place. The snapshot keys above come from
    # the same objects as the static build's, so save states move between them.
    import engine_boundary

    linked = [*objects, out / "traps.o", out / "overlay_modules_table.o", out / "asset_catalog_table.o"]
    engine_objects = [o for o in objects if o in engine_units]
    host_objects = [o for o in linked if o not in engine_units]
    # SDL is the host's (the window, audio and input outlive the library);
    # NRD the library's (hidden symbols: the host could not export them).
    archives = {str(sdl_library): query(["nm", "--defined-only", str(sdl_library)])}
    own_archives = [query(["nm", "--defined-only", str(a)]) for a in [*(nrd["libraries"] if nrd else []),
                                                                       *glslang_libraries]]
    shared = set()  # symbols provided by the host's shared libraries and available archives
    for library in (
        gcc_library("libstdc++.so.6"),
        gcc_library("libc.so.6"),
        gcc_library("libm.so.6"),
        gcc_library("libgcc_s.so.1"),
    ):
        if library:
            shared |= {
                parts[2].split("@")[0]
                for parts in map(str.split, query(["nm", "-D", "--defined-only", library]).splitlines())
                if len(parts) >= 3
            }
    for library in (gcc_library("libc_nonshared.a"), gcc_library("libgcc.a")):
        if library:
            shared |= {
                parts[2]
                for parts in map(str.split, query(["nm", "--defined-only", library]).splitlines())
                if len(parts) == 3
            }
    try:
        boundary = engine_boundary.generate(host_objects, engine_objects, lambda o: query(["nm", str(o)]), archives,
                                            {line.split(" = ")[0] for line in assign}, shared, out, own_archives,
                                            library_objects)
    except RuntimeError as error:
        raise SystemExit(f"engine library boundary: {error}")
    library_data = []  # the data imports only the library uses
    if ZIG:
        # A versioned import (memcpy@GLIBC_2.14: Debug Zig's memset/memcpy of
        # aggregates) comes from libc, not the host. Weak ones (w) are the
        # host hooks psx.weak tests for null: unexported, they bind to null
        # in the library and the owned code silently skips the hook.
        imports = {line.split()[-1] for line in query(["nm", "-D", "--undefined-only", str(game_library)]).splitlines()
                   if line.strip() and line.split()[0] in ("U", "w") and "@" not in line.split()[-1]}
        # A data import is a linker-script symbol: nothing the host runs may refer to it (the C no longer
        # does), and --gc-sections would drop it, so the host would not export it to the library.
        library_data = sorted(imports & {line.split(" = ")[0] for line in assign})
        # Owned edits may access any public game function/global without a
        # host restart. Keep that game ABI exported, not the engine's private
        # internals. New host-service dependencies still require a rebuild.
        for obj in game_objects:
            imports |= {parts[-1] for parts in map(str.split, query(["nm", "-g", "--defined-only", str(obj)]).splitlines())
                        if len(parts) == 3 and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", parts[-1])}
        imports |= {line.split(" = ")[0] for line in assign}
        imports |= {"pc_zig_panic", "pc_psx_bad_pointer", "pc_zig_probe"}  # (pc_zig_probe: zig_hotswap_smoke's witness)
        exports = out / "host_exports.list"
        exports.write_text(exports.read_text().replace("};", "".join(f"  {n};\n" for n in sorted(imports)) + "};"))
    run(["gcc", "-m64", "-c", str(out / "engine_boundary.S"), "-o", str(out / "engine_boundary.o")])
    library = out / "librood_engine.so"
    # Linked to load at 0x64000000 (clear of the pinned game region and the arenas;
    # glibc takes it as a hint): engine addresses fit a 4-byte psx_ptr, as
    # in the non-PIE static build.
    library_link = ["g++", "-m64", "-shared", "-Wl,-Ttext-segment=0x64000000",
                    "-Wl,--version-script=" + str(out / "engine.map"), "-Wl,--gc-sections",
                    # its heap is the host's registry's (engine_alloc.c): freed when the library is unloaded
                    "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup,--wrap=strndup,--wrap=posix_memalign,"
                    "--wrap=aligned_alloc,--wrap=memalign",
                    *[str(o) for o in engine_objects], *(nrd["libraries"] if nrd else []), *glslang_libraries,
                    "-l:libstdc++.so.6", "-l:libgcc_s.so.1", "-lm", "-lpthread", "-ldl", "-o", str(library)]
    staged = library.with_name(library.name + ".new")
    run([*library_link[:-1], str(staged)])
    try:
        engine_boundary.publish_library(staged, library)
    except (RuntimeError, ValueError, OSError) as error:
        raise SystemExit(f"engine library boundary: {error}")
    host_link = ["gcc", "-m64", "-no-pie", "-Wl,--gc-sections", *link_compress_flags, "-Wl,--wrap=free,--wrap=realloc",  # (engine_host.c: a library block the host frees leaves the registry)
                 *[str(o) for o in host_objects], str(out / "engine_boundary.o"), *pin_args, str(out / "imports.ld"),
                 "-Wl,--dynamic-list=" + str(out / "host_exports.list"),
                 *[f"-Wl,--undefined={name}" for name in boundary["from_archives"]],
                 *[f"-Wl,--undefined={name}" for name in library_data],
                 str(sdl_library), "-l:libstdc++.so.6", "-l:libgcc_s.so.1", "-lm", "-lpthread", "-ldl",
                 "-o", str(out / "rood_host")]
    (out / "link_command.json").write_text(json.dumps(host_link) + "\n")
    run(host_link)
    # What pc/tools/engine_lib.py needs to rebuild the library alone.
    (out / "engine_library.json").write_text(json.dumps({
        "units": [{"object": str(o.relative_to(root)), "command": engine_units[o]} for o in engine_objects],
        "link": library_link,
        "host_units": [{"object": str(o.relative_to(root)), "command": c} for o, c in host_units.items()],
        "host_depfiles": sorted(str((out / (o.stem + ".i.d")).relative_to(root)) for o in game_objects
                                if (out / (o.stem + ".i.d")).exists()),
        "shaders": [[sys.executable, "pc/tools/gl_shaders.py", "--out", str(out / "gl_shaders.h")],
                    [sys.executable, "pc/tools/vk_shaders.py", "--out", str(out / "vk_shaders.h")]],
    }, indent=1) + "\n")
    print(f"Built {out / 'rood_host'} and {library}: {len(boundary['functions'])} engine functions and "
          f"{len(boundary['data'])} host-owned engine variables cross, the host exports {len(boundary['exports'])}")
    sys.path.insert(0, str(root / "pc/tools"))
    write_layout(out / "rood_host")  # the RPC's names
    finish(out / "rood_host", library, *([game_library] if ZIG else []),
           out / "engine_library.json", out / "engine_boundary.json", out / "objects.txt",
           report, out / "report.json", out / "lp64_imports.json", str(out / "rood_host") + ".layout")
    raise SystemExit(0)
link = (
    [
        "gcc",
        # 32 bits: native code below 16 MB, where 24-bit OT links can reach
        # it. 64 bits: position-independent, loaded where the system places
        # it (T17-S3: a save state names its places, never an address; the
        # pin script still orders the game's sections, now relative to the
        # image's start).
        *(["-m64", "-pie"] if arch64 else ["-m32", "-no-pie", "-Wl,-Ttext-segment=0x00400000"]),
        "-Wl,--gc-sections",
        *link_compress_flags,
        *[str(o) for o in objects],
        str(out / "traps.o"),
        str(out / "overlay_modules_table.o"),
        str(out / "asset_catalog_table.o"),
        *pin_args,
        str(out / "imports.ld"),
        str(sdl_library),
        *(nrd["libraries"] if nrd else []),
        *glslang_libraries,
        *([] if arch64 else ["-L/usr/lib32"]),
        "-l:libstdc++.so.6",
        "-l:libgcc_s.so.1",  # C++ unwinding (Lua errors are exceptions: pc/docs/Extensions.md)
        "-lm",
        "-lpthread",
        "-ldl",
        "-o",
        str(out / ("rood_battle_probe" if battle else "rood_boot")),
    ]
)
# rood-studio as its own executable: the host's objects alone, no game unit, no tables that bind them (pc/docs/plans/2026-11-24-standalone-studio-design.md, M4b).
# Not a symlink to the game's binary: a link left from before is replaced.
if arch64:
    studio_exe = out / "rood-studio"
    if studio_exe.is_symlink() or studio_exe.exists():
        studio_exe.unlink()
    studio_host = out / "rood_studio_host.o"  # answers the game symbols the host's units name; only this executable has it
    compile_object(["gcc", *flags, *host_strict, "-c", "pc/src/rood_studio_host.c", "-o", str(studio_host)], "pc/src/rood_studio_host.c")
    run(["gcc", "-m64", "-no-pie", "-Wl,--gc-sections", *link_compress_flags, *[str(o) for o in host_only_objects()], str(studio_host), str(out / "asset_catalog_table.o"), str(sdl_library),
         *(nrd["libraries"] if nrd else []), *glslang_libraries, "-l:libstdc++.so.6", "-l:libgcc_s.so.1", "-lm", "-lpthread", "-ldl",
         "-o", str(studio_exe)])
# The link, for pc/tests/snapshot_resume_smoke.py (it relinks with the engine moved).
(out / "link_command.json").write_text(json.dumps(link) + "\n")
run(link)
check_read_only_tables(out / ("rood_battle_probe" if battle else "rood_boot"))
print(
    f"Built {out / ('rood_battle_probe' if battle else 'rood_boot')}: {len(assign)} data imports, {len(traps)} fail-fast function imports"
)

if arch64:
    # The layout table the game's RPC `field` and `symbol_info` read (pc/src/dev_layout.c): from the DWARF of
    # this very link, beside the executable.
    sys.path.insert(0, str(root / "pc/tools"))
    write_layout(out / "rood_battle_probe")
    # Every pointer word in the saved statics is registered, a codec's or has a named reason (snapshot_pointer_lint.py).
    import snapshot_pointer_lint
    problems = snapshot_pointer_lint.check(out / "rood_battle_probe")
    if problems:
        raise SystemExit("snapshot_pointer_lint:\n  " + "\n  ".join(problems))
    finish(out / "rood_battle_probe", out / "objects.txt", report, out / "report.json", out / "lp64_imports.json",
           str(out / "rood_battle_probe") + ".layout")
    raise SystemExit(0)  # the probes below are 32-bit host programs
if battle:
    run(
        [
            "gcc",
            "-m32",
            "-fno-pie",
            "-no-pie",
            "-Wl,--gc-sections",
            "pc/tests/screff2_warp_probe.c",
            *[
                str(out / (n + ".o"))
                for n in ["screff2_warp", "gte", "libgte", "inline"]
            ],
            "-o",
            str(out / "screff2_warp_probe"),
        ]
    )
    run([str(out / "screff2_warp_probe")])
finish(out / ("rood_battle_probe" if battle else "rood_boot"), out / "objects.txt")
