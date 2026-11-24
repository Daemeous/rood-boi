# rood-boi

**rood-boi** is a native PC port of *Vagrant Story* for Linux (and Windows,
built from Linux or WSL). It is built on
the [rood-reverse](https://github.com/ser-pounce/rood-reverse) decompilation:
the game's original logic is the decompiled C, compiled for x86-64 and run
directly (there is no emulator and no MIPS interpreter), with a host layer that
stands in for the PlayStation's GPU, GTE, SPU and pad. The game reads its files
by name from your own disc image, and saves are plain JSON files, so there is no
emulated CD drive or memory card. On top of that sits a modern renderer: the
world is drawn from native meshes on Vulkan, lit with hardware ray-traced
shadows, path-traced or probe-based global illumination denoised with NVIDIA
NRD, and volumetric haze, while the PS1 look (nearest-filtered textures,
original geometry and 2D) is kept.
A live, Unreal-style editor lets you fly a free camera and place and tune lights
while the game runs.

**Disclaimer.** This is an unofficial fan project. It is not affiliated with,
endorsed by or sponsored by Square Enix or Sony Interactive Entertainment. It
ships no game data (no disc image, game executables, models, textures, audio
or movies); you must own *Vagrant Story* and supply your own disc image. (The
menu string tables under `assets/` come from the upstream rood-reverse
decompilation.) *Vagrant
Story*, PlayStation and all other trademarks belong to their respective owners.

## Contents

1. [Features](#features)
2. [Status](#status)
3. [Requirements](#requirements)
   - [Packages (Ubuntu 24.04)](#packages-ubuntu-2404)
   - [Arch Linux (including Omarchy)](#arch-linux-including-omarchy)
4. [Getting the game data](#getting-the-game-data)
5. [Build](#build)
6. [Run](#run)
7. [Tests](#tests)
8. [Platform support](#platform-support)
   - [Windows](#windows)
   - [macOS](#macos)
9. [Licence and credits](#licence-and-credits)
   - [Thank you](#thank-you)
10. [The decompilation (upstream rood-reverse)](#the-decompilation-upstream-rood-reverse)

The detailed reference for the port (renderer, editor, settings keys,
developer RPC, test suites, architecture) is [`pc/README.md`](pc/README.md),
with design notes in [`pc/docs/`](pc/docs).

## This fork

This fork's `callo` branch adds the Merlose companion mod ("Two's A Riot: Tying Up Merlose Ends")
and its optional extras; the [player builders](https://github.com/Daemeous/rood-boi/releases/latest)
build them from your own disc.

rood-boi is noprompt's native port, built on rood-reverse by
[ser-pounce](https://github.com/ser-pounce), who started it and did most of the work,
and its other contributors.

## Features

- **The original game code, natively.** Main executable, title, menus and
  effects are the decompiled C (plus translations of the remaining
  hand-written assembly) built for the host; the battle engine is Zig (see
  below).
- **Renderers.** Vulkan 1.3 with ray queries is the supported renderer. An
  OpenGL renderer and a 32-bit build still exist but are retired: not tested,
  no new features, left for contributors to maintain.
  Rooms, characters, weapons, drop shadows and particles are drawn from
  native meshes with real depth, at up to 8x internal resolution, with
  perspective-correct texturing, a choice of anti-aliasing (FXAA, SMAA, MSAA,
  supersampling with a choice of downsample filter), and frame interpolation
  for smooth motion above the game's 30/15 fps. Screen fades and a growing
  part of the classic UI are drawn at the display's rate rather than the
  game's; some menu windows and icons still step at the game's rate.
- **Lighting.** Ray-traced soft shadows, per-pixel path-traced indirect light
  (Ultra, denoised with NVIDIA NRD), DDGI probe GI (Medium/High), shadow maps
  where there is no ray tracing, ambient occlusion and volumetric haze. Quality
  presets from *Original* (exactly the PS1's baked lighting) to *Ultra*, picked
  automatically on first run.
- **PS1 look preserved.** Nearest-filtered textures, the original 2D, menus,
  fonts and 4:3 framing by default; post effects (depth of field, tilt-shift,
  fog), other aspect ratios and modern typography (`ui_text font`) are opt-in.
  Classic menus hold the screen edges at any aspect ratio.
- **Live editor** (Escape): free camera, an Outliner of the room's lights and
  glows, light actors from JSON prefabs (candles, torches, lanterns...),
  one-click lighting of the room's fixtures, Houdini-style point/edge/surface
  snapping, undo/redo, and a **Room Browser** that warps to any room of the
  game for lighting work (saves are blocked while warped).
- **Lighting as data.** Room lighting lives in layered, diff-friendly text
  packs under `lighting/` (generated, hand-authored, personal), so lighting
  can be reviewed and contributed as pull requests. A **fixture catalog**
  classifies every candle, torch, lantern and brazier type in the game once
  (hashes and numbers, no game data), and a generator lights every instance
  from it; tuning a type updates all of its instances.
- **Optional weapon slots.** A quick weapon and shield swap on L2 + R2,
  ported from eremtsov's QoL mod; off by default.
- **Camera and view options.** The right stick turns and zooms the game's own
  follow camera; optional *smart* cutaway walls hide only the walls actually
  between the camera and Ashley; optional MMPX upscaling for 2D/UI.
- **Room texture animations** (scrolling sigils and the like) run as GPU
  material effects driven by the game's own animation state.
- **Audio and video.** The original sound driver on a software SPU (music,
  effects, reverb); the intro movie (PS1 STR video and XA audio) is decoded by
  the host.
- **Saves.** JSON files with a picture of the room (`pc/save/saves/`). Saves
  on an existing memory card image (`pc/save/card1.mcd`) are imported once
  and the card file is left as it was; a slot's saves can be exported to a
  card image (File > Memory cards).
- **Input.** Keyboard and SDL 3 gamepads (Xbox, PlayStation, Switch and
  others), hot-plugged. The left stick walks and runs Ashley at any angle and
  speed, and the right stick drives the camera; rumble is supported.
- **Options in the game's own menu.** Gameplay, Display, Graphics, Audio,
  Interface, Controls (with Bindings) and Plugins pages sit below the
  original rows of the Option screen, drawn in the game's style: view aspect,
  window mode, display, fullscreen mode (asks "Keep these settings?"), vsync,
  presentation rate, lighting and anti-aliasing, key and pad bindings.
  Plugins can add pages of their own.
- **Lua plugins.** Look, feel and quality-of-life changes live in Lua with hot
  reload (`pc/docs/Extensions.md`). Core plugins: `rood.options` (the Option
  pages), `rood.hud` (the battle's words and numbers and the Travel prompt)
  and `rood.classic` (the classic HUD: timing words, chain count, HP/MP/RISK
  gauges, drawn from the game's own pieces; the game's own drawing stays the
  fallback). Optional ones, switched on under Options > Plugins:
  `rood.storage` (send to storage from Items and loot), `rood.crafting`
  (plan and craft a route of several combines at a workshop) and
  `rood.fps_camera` (a first-person
  view from Ashley's eyes, his body visible: its button, System > Bindings >
  First-person camera, switches it; walking goes where you look; attacks
  stay at his eyes; menus and photo mode get their usual camera). `rood.photo` is
  a photo mode (F12): pause, free camera, effects and PNG photos.
- **Save state slots** (optional, off by default): System > Gameplay > Save
  states, then F5 saves, F9 loads, F6/F7 pick the slot (bindable).
- **Cutscene player** (developer tool, Window > Cutscene): reach a cutscene
  (New Game's opening, room events by warp, the ending), pause, step, go
  back to an earlier frame and replay it, slow motion, clean PNG captures
  and repro files; an optional instant replay can be frozen with F8
  (`pc/docs/Cutscene_Player.md`).
- **Developer tooling.** A JSON-RPC control socket and Python client
  (`pc/tools/rood_rpc.py`) for scripted play, screenshots and memory
  inspection; a Lua REPL into the running game (`pc/tools/rood_repl.py`);
  the engine as a library reloaded in place (`pc/run-game.sh --reload`, below);
  save-state resume across rebuilds (`--resume`); headless GPU and CPU-only
  test suites.
- **Game logic in Zig** (in progress). The battle engine's functions
  (about 1,800, under `game/battle/`) are Zig, exported under the original
  names so the remaining C calls them directly; their C originals are gone.
  Title, menus, effects and the main executable are still C under `pc/src/game/`.
  Zig edits hot-swap into the running game (`pc/tools/dev_loop.sh --zig`). See
  `pc/docs/porting/`.

## Status

The port is **playable but unfinished**. It boots, plays the intro movie, and
runs New Game (the opening cutscenes, then control of Ashley) and Continue
from a save; exploration, battles, menus, saving and loading work in
the areas played so far. The automated suites cover the boot, the opening,
the first rooms, a save room and long unattended soak runs. It has **not**
been played through to the end. Known gaps:

- **The ending is ported but only reached by a jump.** `ENDING.PRG` runs
  natively (credits, the MISSION COMPLETE score and rank screen, the return
  to the title and its clear-data save; `ending_smoke`, from RPC `ending`),
  but no one has yet reached it by playing the final events.
- Code paths that have not been translated yet stop the game with a named
  `[UNIMPLEMENTED]` message (and a stack trace) rather than misbehaving.
  Rarely reached branches (some spells, effects and enemy AI routines) are
  less tested than the rooms the tests visit.
- The game still reads a PS1 pad. Walking follows the left stick's angle and
  travel, but menus and targeting are digital, and there is no button
  pressure or touchpad/motion input.
- The picture is 4:3 by default; other aspect ratios (`view_aspect`: 16:9,
  auto, or any ratio) are opt-in, and classic menus hold their edges at any
  ratio. HDR output is not implemented.
- The 32-bit build and the OpenGL renderer are retired (see
  Features); the Ultra preset needs Vulkan ray queries.
- Linux, and Windows through a build made on Linux or WSL (see
  [Platform support](#platform-support)).

## Requirements

- **OS:** Linux on x86-64. Developed and tested on **Ubuntu 24.04 LTS** (X11
  and Wayland/XWayland sessions). Other current distributions should work
  with the equivalent packages but are untested. Windows 10/11 x64 runs a
  build made on Linux or WSL2 (see [Windows](#windows)); running the game
  under WSL2 itself is not supported (its GPU Vulkan driver, Dozen, lacks
  Vulkan 1.3 and `VK_KHR_push_descriptor`); macOS is not supported.
- **GPU and driver:**
  - **Vulkan 1.3** with dynamic rendering, synchronization2 and geometry
    shaders for the Vulkan renderer. With `VK_KHR_ray_query` (NVIDIA RTX,
    AMD RDNA2 and later, Intel Arc, on current drivers) you get ray-traced
    shadows and the Ultra/High presets; tested on NVIDIA (proprietary driver)
    and Intel integrated graphics (Mesa).
  - Without ray queries Vulkan still runs, with shadow maps and the Low /
    Medium presets. Without usable Vulkan the game falls back to the retired
    **OpenGL** renderer (4.3+ for its path tracer and probe GI, 3.3 core for
    the basic renderer), which is not tested.
- **CPU/RAM:** any recent x86-64 CPU; 8 GB RAM is plenty for playing (building
  uses about 1-2 GB per compiler job).
- **Disk:** a few GB for a checkout with your disc image, the extracted
  data and the build, plus about 2 GB free temporarily during the first
  build (the NRD shader compiler is unpacked and then deleted).
- **Network for the first build:** the first build downloads NVIDIA NRD with its dependencies, including
  the DirectX Shader Compiler: about **500 MB**, which is deleted again after
  NRD is built (about 40 MB stays in `pc/build/nrd`). Later builds work offline.

### Packages (Ubuntu 24.04)

Build tools, the SDL 3 platform headers (SDL is vendored and built from
source; its backends load their libraries at run time), Vulkan and the test
helpers:

```sh
sudo apt install git build-essential ninja-build pkg-config python3 python3-venv \
    gdb libvulkan-dev mesa-vulkan-drivers vulkan-tools \
    libx11-dev libxext-dev libxi-dev libxcursor-dev libxfixes-dev libxrandr-dev \
    libxrender-dev libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev \
    libdecor-0-dev libpipewire-0.3-dev libpulse-dev libasound2-dev \
    libdbus-1-dev libudev-dev python3-numpy python3-pil xvfb
```

- **A recent CMake.** The repository's own files need 3.22; NRD's
  dependencies may ask for 3.30 or newer, and Ubuntu 24.04's `cmake` package is 3.28. If NRD cannot be built (an older
  CMake, or no network) the build still succeeds without it: it warns once and
  the Vulkan path tracer uses its own denoiser. A current CMake, for example
  `sudo snap install cmake --classic` (or Kitware's APT repository, or
  `pipx install cmake`), avoids that.
- **Zig 0.17.0**, pinned in `pc/tools/zig_toolchain.py`, for the game code under
  `game/`. The build does not download it: run
  `python3 pc/tools/zig_toolchain.py --fetch` once (about 55 MB from
  ziglang.org, kept outside the repository), or point `ROOD_ZIG` at an
  existing 0.17.0 install.
- **A graphics driver.** On NVIDIA, the proprietary driver
  (`nvidia-driver-*`, which includes Vulkan); on AMD and Intel, Mesa
  (`mesa-vulkan-drivers`, above). `vulkaninfo --summary` (from
  `vulkan-tools`) should list your GPU with apiVersion 1.3 or later.
- **Sound** goes through SDL to PipeWire, PulseAudio or ALSA, whichever is
  running (Ubuntu's desktop has PipeWire).

The retired 32-bit build (see [Build](#build)) needs `gcc-multilib` and the
i386 multiarch libraries of the backends you use; those packages are not
listed here, because the build is not tested.

### Arch Linux (including Omarchy)

The same requirements as above, from the official repositories (Arch ships
headers inside the library packages, so there are no `-dev` packages). This
includes the MinGW-w64 cross compiler for the [Windows build](#windows),
which contributors need, and Wine and Xvfb for the tests:

```sh
sudo pacman -S --needed base-devel git cmake ninja python python-numpy \
    python-pillow gdb zig mingw-w64-gcc wine xorg-server-xvfb \
    vulkan-icd-loader vulkan-headers vulkan-tools mesa \
    libx11 libxext libxi libxcursor libxfixes libxrandr libxrender libxss \
    libxtst wayland libxkbcommon libdecor pipewire libpulse alsa-lib dbus \
    clang unzip wget
```

- **Vulkan driver:** add `vulkan-intel` (Intel), `vulkan-radeon` (AMD) or
  `nvidia-utils` (NVIDIA, proprietary driver). `vulkaninfo --summary` should list your GPU.
- **Zig** is pinned to 0.17.0 (`pc/tools/zig_toolchain.py`). The `zig`
  package may be that version: check `zig version`, and build with
  `ROOD_ZIG=/usr/bin/zig` (the build accepts an existing install of exactly
  the pinned version). Otherwise use
  `python3 pc/tools/zig_toolchain.py --fetch` instead.
- `wine` is only used by the Windows tests (`replace_file_test`, `windows_smoke`); leave it
  out if you do not run them.
- **Hyprland and Wayland:** nothing to set. SDL picks native Wayland when the
  compositor supports it and X11 (XWayland) otherwise; set
  `SDL_VIDEO_DRIVER=wayland` or `x11` to force one. Sound goes to PipeWire.

## Getting the game data

You need your own copy of ***Vagrant Story* (USA), SLUS-01040** and a dump of
it made from your own disc: a raw (2352 bytes per sector) single-track BIN
image, as made by a disc-ripping tool's BIN/CUE mode. Other releases (Europe,
Japan) and other formats (ISO, CHD, PBP, ECM) are not supported.

**Start the game** (the executable, with no arguments). The first time, a setup
screen asks for your image: choose the `.bin` file, or the `.cue` beside it.
It checks that it is the right disc, copies the game's files out of it (about
250 MB, each compared with the original), and asks how the game should look:
Original, Enhanced or Custom. After that the image is not needed. Setup is
also in Options > Display, to check the files again or to choose another look.

The files go to `data/` in the game's folder, or to your user folder when that
cannot be written.

### For developers

A checkout also plays straight from the image, and the build's and tests' checks
want the files extracted:

1. Place the image at **`disks/SLUS-01040.bin`** in the repository (create
   `disks/`; it is git-ignored, as is everything extracted from it). A
   symbolic link to an image stored elsewhere also works.
2. `python3 pc/tools/extract_disc.py` (build step 3) extracts the disc's files
   into `data/`, from the committed table of where they lie
   (`pc/names/disc_files.tsv`). It reads only your image and fails on a
   sector that is not a data sector; `--verify` compares an extracted tree
   with the image. The built game carries none of the original's bytes: it
   reads your disc (or this tree) at start-up and stops with an error that
   names the file when one is missing or different.
   `python3 pc/tools/check_disc.py` checks an image before that, writing
   nothing: it reads the files the game checks at start-up
   (`pc/names/import_files.tsv`) from the image and compares their sizes
   and SHA-256 digests, so a patched or wrong image is found in seconds.

Never commit anything from `disks/`, `data/`, `build/` or `pc/build/`.

## Build

The port builds from this repository's C, Zig and symbolic tables under
`pc/names/`. The game reads its starting data, text and assets from your
disc image at runtime. `pc/tools/export_ps1_symbols.py` can export symbol
metadata from a decompilation checkout (`--decomp DIR`).

**1. Clone** the repository:

```sh
git clone https://github.com/noprompt/rood-boi.git
cd rood-boi
```

**2. Add your disc image** as `disks/SLUS-01040.bin` (see above).

**3. Optional.** Extract the disc files to run checks that compare against them:

```sh
python3 pc/tools/extract_disc.py
```

**4. Build and play** (the 64-bit build with Vulkan):

```sh
pc/run-game.sh --vulkan
```

`pc/run-game.sh` builds the port (unless `--no-build`), then starts the game
in a window from the repository root, with settings in `pc/user/settings.cfg`.
On a hybrid-graphics NVIDIA machine it renders on the NVIDIA GPU (PRIME
offload; `ROOD_GPU=integrated` keeps the default GPU).

| Option | Effect |
| --- | --- |
| *(none)*, `--64` or `--vulkan` | 64-bit build, Vulkan renderer (`ROOD_RENDERER=vulkan`). Falls back to OpenGL if Vulkan 1.3 is not available. |
| `--gl` | 64-bit build with the retired OpenGL renderer (frozen, not tested) |
| `--32` | the retired 32-bit build (`build_boot.py --arch 32 --battle`) with OpenGL: not tested, no Vulkan or NRD; contributors maintain it |
| `--reload` | 64-bit development split: the engine is a library the running game reloads in place (below) |
| `--no-build` | skip the build step and run the existing binary |
| `--skip-movies` | (passed to the game) skip the intro movie |

To start at the title every time (no publisher and developer logos, no intro
movie), turn on System > Gameplay > Skip intro, or put `skip_intro 1` in
`pc/user/settings.cfg`. It is off by default: the original start.

To shorten the wind-up before spells, items and Break Arts take effect in
battle, set System > Gameplay > Battle charging to Fast (4x) or Skip (full
speed), or put `qol_skip_charging 1` (or `2`) in `pc/user/settings.cfg`. Off
by default; the battle itself plays exactly the same, only faster to watch.

The build goes to `pc/build/boot64/rood_battle_probe` (the retired 32-bit one
to `pc/build/boot/`). To build without running:
`python3 pc/tools/build_boot.py --arch 64` (add `--nrd off` to skip NRD and its
download).

**Build times** (measured on a 20-thread desktop with a fast connection):
step 3 takes under a minute; the first build about 3 minutes (building the
vendored SDL 3 and glslang, and fetching and compiling NRD). A later build with nothing changed does nothing (well under a
second: `pc/build/<tree>/build-stamp.json` records every input of the last
complete build), and after a change only the units it touches recompile
(a few seconds; `pc/tools/build_cache.py`). `build_boot.py --check` says
whether a build would do anything. `--no-build` skips even the check.

**Engine edits without a restart** (Linux). `pc/run-game.sh --reload`
(with `--vulkan` for Vulkan) builds `pc/build/dev64`: `rood_host`, the
game and its state, and `librood_engine.so`, the rest of `pc/` (renderers, UI,
editor, Lua, RPC). While it runs, `pc/tools/dev_loop.sh --watch` rebuilds only
the library after each save under `pc/src` or `pc/shaders` and the game swaps it
at its next vsync: no restart, the window, audio, settings and game state stay
(about 2.5 s from the save to the new engine on screen for a renderer edit;
`dev_loop.sh --reload` does it once). A change to the game itself or to what
the host is built from falls back to a rebuild and an RPC restart at the same
moment. See `pc/docs/plans/2026-10-19-engine-reload.md`.

## Run

`pc/run-game.sh --vulkan --no-build` starts the game without rebuilding. The
intro movie plays first (Start skips it), then the title: New Game, or
Continue to load a save.

**Keyboard**

| Key | PS1 button |
| --- | --- |
| Arrow keys | D-pad |
| Z | Circle (confirm, attack) |
| X | Cross (cancel) |
| A | Square |
| S | Triangle |
| Q / W | L1 / R1 |
| 1 / 2 | L2 / R2 |
| Enter | Start |
| Tab | Select |
| J / L, I / K, O | camera: turn, zoom, reset (the right stick and R3 on a gamepad) |
| Escape or F1 | open/close the editor |
| F2 | free camera (opens the editor) |
| ` (backtick) | fast-forward while held (both stick clicks, L3 + R3, on a gamepad) |

**Gamepads** are SDL 3 gamepads (SDL's controller database; extra mappings
from `SDL_GAMECONTROLLERCONFIG` or a `gamecontrollerdb.txt` in `pc/user/`).
Buttons map by position, so the east face button is Circle (confirm) and the
south one Cross (cancel) on any pad; the D-pad or the left stick moves (the
stick at any angle and speed in the field, with `analog_move` on, the default); shoulders,
triggers, Start/Select (Back) and the left stick click map to their PS1
equivalents. The **right stick** turns the camera around Ashley (left/right,
faster the further it is pushed) and zooms (up/down); **R3** turns it back to
the game's 45-degree view and distance. L1/R1 still turn in 45-degree steps;
Start (or R3 with the reset turned off) is the first-person view. Settings:
the editor's Graphics > Controls (speed, dead zone, curve, invert, zoom
range, idle reset; see `pc/README.md`, "Right-stick camera").
PlayStation controllers, including the **DualSense** and DualShock 4 over USB
or Bluetooth, work as ordinary gamepads; their touchpad, motion sensors,
lightbar and adaptive triggers are not used. Rumble follows the game's own
Vibration option (strength: `rumble_strength`). Gamepads can be plugged
in at any time; `ROOD_CONTROLLER=none` disables them. While the editor is
open the keyboard and mouse belong to the editor, but a gamepad still plays.

**Saves** are JSON files, one per save, in `pc/save/saves/slot1` (and `slot2`,
used only if the folder exists; the `save_dir` setting moves them). Save at a
save point and load with Continue on the title screen. A memory card image at
`pc/save/card1.mcd` (or `card2.mcd`) is imported once, and the card file is
left as it was; File > Memory cards in the editor exports a slot's saves to a
card image for emulators.

**Settings.** Graphics and lighting settings are changed in the editor and
saved with File > Save settings (Ctrl+Shift+S) to `pc/user/settings.cfg`, a
plain text file (edits made outside the game apply live). The same settings are
on the game's own Option screen. Per-room lighting changes are saved with
Ctrl+S to your personal layer in `pc/user/lighting` (the shared packs are
under `lighting/`). `pc/save` and `pc/user` are yours and git-ignored.

**Lighting quality.** The editor toolbar's *Lighting* dropdown picks a preset:

| Preset | Shadows | Indirect light | Needs |
| --- | --- | --- | --- |
| Original | none: the PS1's own baked lighting | baked | anything |
| Low | shadow maps | baked | integrated GPUs |
| Medium | soft shadow maps | probe GI | no ray tracing needed |
| High | ray-traced soft shadows | probe GI | ray queries (entry RT) |
| Ultra | ray-traced (2 rays) | path tracing + NVIDIA NRD | discrete RT GPU, Vulkan |

On first run, before any settings are saved, the preset is detected: Ultra
on a discrete GPU with Vulkan ray queries, High on an integrated one with
them; without ray queries Medium on a discrete GPU, Low otherwise.
`ROOD_LIGHTING_PRESET=low` (any preset name, or `auto`) overrides it.
Choices a backend cannot run fall back to the next one (the editor shows
why). `ROOD_GI=0` turns the dynamic lighting off entirely.

**The editor** (Escape or F1) is laid out like Unreal's: a toolbar,
an Outliner of the room's lights and glows, a Details panel (lighting,
atmosphere, post effects, graphics, diagnostics), Place Actors for light
prefabs, and Help > Keyboard shortcuts. Right-drag in the view flies a free
camera (WASD/QE); Play returns to the game camera. See
[`pc/README.md`](pc/README.md) ("Renderer and developer overlay") for
everything it does.

Useful environment variables (more in `pc/README.md`): `ROOD_WINDOW=WxH`
(window size), `ROOD_SCALE=1..8` (internal resolution, default 4),
`ROOD_WIDESCREEN=1` (16:9; or `view_aspect` in the settings), `ROOD_AUDIO=none`, `SDL_VIDEO_DRIVER=x11|wayland`.

**If something goes wrong**, the terminal shows the log. A crash prints
`[crash]` and `[stack]` lines (`pc/tools/where.sh resolve` turns them into
function names); `[UNIMPLEMENTED] name` means the game reached code that is
not ported yet. Please include those lines, your GPU and driver, and what you
were doing when you report a problem.

## Tests

The test runner starts the game headless (on the GPU through EGL, no X
server, or on a private Xvfb display with software rendering) with scratch
memory cards and settings, so your saves and settings are never touched:

```sh
python3 pc/tests/run.py --list             # the suites
python3 pc/tests/run.py                    # everything, on the 64-bit Vulkan build
python3 pc/tests/run.py rpc                # suites matching "rpc"
python3 pc/tests/run.py --quick            # the quick selection
```

The runner prefers rendering on the GPU through EGL (`python3
pc/tools/rood_rpc.py headless` shows which mode and GPU it gets) and falls
back to Xvfb with software rendering, which is several times slower. It
prints one table with each suite's result and log
(`pc/build/tests/<suite>/`), and exits non-zero if any failed. It does not
build the game: build first (it does set up the CMake probe build itself). Some suites need a card image saved at the
first save room (a copy of `pc/save/card1.mcd`, or `ROOD_TEST_CARD`) and are skipped
without one; golden-frame references are generated locally
(`pc/tests/golden_frames.py --update`) and never committed. A quick boot
check without the runner:

```sh
pc/build/boot64/rood_battle_probe --skip-movies --title-checkpoint
```

exits with status 0 once the original title code reaches its input loop.

## Platform support

| Platform | Status |
| --- | --- |
| Linux x86-64 | Supported (Ubuntu 24.04 tested; X11, Wayland via XWayland or natively) |
| Windows 10/11 x64 | Native 64-bit build, cross-compiled from Linux or WSL with MinGW-w64 (tested on Windows 11 with an NVIDIA RTX GPU: Vulkan with ray queries and NRD) |
| macOS | Not supported, not tested |
| Linux on ARM | Not supported, not tested (the build targets x86-64) |

### Windows

The 64-bit build runs natively on Windows as `rood.exe` (Vulkan or OpenGL,
ray-traced lighting and NRD, WASAPI audio, XInput/HID gamepads). It is
built on Linux, or in **WSL2** on the Windows machine itself. The cross-build
compiles every unit for Linux (symbol analysis) and with MinGW-w64 (the
executable). How it works and its limits are in
[`pc/docs/Platform_Support.md`](pc/docs/Platform_Support.md).

1. In Linux or WSL2 (Ubuntu), clone the repository and put your disc image
   in `disks/SLUS-01040.bin` to use `--disc` when packaging. Keep the WSL
   checkout in the Linux file system. Install MinGW-w64: `sudo apt install mingw-w64` (Arch:
   `sudo pacman -S --needed mingw-w64-gcc`).
2. Build: `python3 pc/tools/build_boot.py --target windows` (it also builds
   the Linux 64-bit objects it analyses; NRD's Windows library is compiled
   from the Linux NRD build's sources and shaders).
3. Make a folder to play from (on WSL, a Windows drive):
   `python3 pc/tools/windows_dist.py /mnt/c/Games/rood-boi --disc`.
4. On Windows, run `play.bat` in that folder. The log is `rood.log`; saves
   and settings stay in the folder's `pc\save` and `pc\user` across updates.

The developer RPC takes `ROOD_RPC=tcp:PORT` on Windows (a loopback TCP port:
Windows' Python has no Unix sockets); `pc/tools/rood_rpc.py` connects to it
from Windows or WSL. Every TCP connection must authenticate first, including
Lua eval/grant requests. Supply `ROOD_RPC=tcp:PORT:TOKEN`, or let the server
generate a secret in `$ROOD_OUT/rpc.token` (default `pc/build/boot/rpc.token`,
next to the default Unix socket). `ROOD_RPC_TOKEN_FILE` overrides this path;
`rood_rpc.py` reads it when the address has no token. The file is mode 0600
on Unix and owner-only on Windows; Windows refuses existing token files, so
remove the old file before restarting. Only `ROOD_RPC_PRINT_TOKEN=1` prints
the generated secret to stdout. Generation/storage failure disables TCP RPC;
Unix socket behavior is unchanged. The Linux-only test harness (`pc/tests`,
Xvfb/EGL headless runs) does not run on Windows.

### macOS

Not supported. Besides needing a Mach-O equivalent of the Windows work
([`pc/docs/Platform_Support.md`](pc/docs/Platform_Support.md)), macOS has no native Vulkan
(MoltenVK lacks the geometry shaders and ray queries the Vulkan renderer
uses) and caps OpenGL at 4.1 without compute shaders.

## Licence and credits

The project's own code (the decompilation inherited from rood-reverse and the
port under `pc/`) is dedicated to the public domain under **CC0 1.0** (see
[`LICENSE`](LICENSE)). Vendored third-party code under `pc/third_party/`
(SDL 3, Dear ImGui, ImGuizmo, glslang, PsyCross) keeps its own licence, and
NVIDIA NRD and its dependencies are downloaded at build time under their own
terms and never committed; see [`THIRD_PARTY.md`](THIRD_PARTY.md).

### Thank you

rood-boi exists because of the [rood-reverse](https://github.com/ser-pounce/rood-reverse)
decompilation.

- **[ser-pounce](https://github.com/ser-pounce)** started rood-reverse and has
  done the overwhelming majority of the work on it. Turning Vagrant Story back
  into readable C that rebuilds the original game byte for byte is what made a
  native port like this possible at all. None of this would exist without it.
- **[Lil' Sassy](https://github.com/lil-sassy)** is one of the decompilation's
  most prolific contributors; their work is part of the game code this port
  compiles and runs.
- **[eremtsov](https://github.com/eremtsov)** made the
  [Vagrant Story QoL mod](https://github.com/eremtsov/rood-reverse) (CC0); its
  optional weapon slots quick swap (L2 + R2) is ported from it
  ([`pc/README.md`](pc/README.md#weapon-slots-optional)).
- **[Kenney](https://kenney.nl)** made the
  [Input Prompts](https://kenney.nl/assets/input-prompts) icons (CC0) that the
  button prompts draw for keyboards and PlayStation, Xbox and Nintendo
  controllers ([`pc/README.md`](pc/README.md#button-prompts)).
- **[Andrew Kuhar](https://andrewkuhar.com)** designed the
  [Vagrant Story UI Remaster](https://andrewkuhar.com/blog/the-phantom-pain/)
  ([Figma prototype](https://www.figma.com/proto/roPMrnFqsqd8lths3rJG6n/The-Phantom-Pain?node-id=429-804&starting-point-node-id=429%3A804)),
  the inspiration for the optional modern menus and HUD
  ([`pc/docs/Modern_Menus.md`](pc/docs/Modern_Menus.md)). Our layouts are our
  own implementation; no assets from the prototype are used.
- Thanks also to every other rood-reverse contributor, and to the projects and
  people credited in the upstream section below.

## The decompilation (upstream rood-reverse)

The rest of this README is the upstream project's, lightly adapted. rood-reverse is
a decompilation project for Vagrant Story for PlayStation 1, with a goal of
enabling interoperability with modern hardware and fixing bugs in the original
game. It does not contain any of the original files from the game disk; you
must own a copy of the game.

Many thanks to the [Chrono Cross Decompilation](https://github.com/jdperos/chrono-cross-decomp) for much of the sound library code.

Heavily inspired by and indebted to the incredible work of the [sotn-decomp](https://github.com/Xeeynamo/sotn-decomp) team and the [PS1/PS2 decompilation](https://discord.gg/hKx3FJJgrV) Discord server.

Grateful to the authors of Data Crystal’s [Vagrant Story](https://datacrystal.tcrf.net/wiki/Vagrant_Story) page for their excellent work and insights.

Thanks also to the following amazing projects (and their dependencies):
- [splat](https://github.com/ethteck/splat)
- [maspsx](https://github.com/mkst/maspsx)
- [decomp.me](https://github.com/decompme/decomp.me)
- [Decomp permuter](https://github.com/simonlindholm/decomp-permuter)
- [Old GCC](https://github.com/decompals/old-gcc)
- [mkpsxiso](https://github.com/Lameguy64/mkpsxiso)
- [objdiff](https://github.com/encounter/objdiff)
- [decomp.dev](https://decomp.dev/)

### Decompilation progress (upstream)

These badges track the upstream repository (ser-pounce/rood-reverse), not this fork's additions.

![Overall progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&label=Overall+progress)

#### Core libraries
![SLUS_010.40 progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=lib.SLUS_010.40)

#### Main game engine
![BATTLE.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=battle.BATTLE.PRG)
![INITBTL.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=battle.INITBTL.PRG&color=%2332a934)
![SCREFF2.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=battle.SCREFF2.PRG)

#### Effects
![Total effects progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects)

<details><summary>Per file</summary>

![EFFPURGE.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.EFFPURGE.BIN&color=%2332a934)
![PLG005.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG005.BIN)
![PLG044.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG044.BIN)
![PLG045.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG045.BIN)
![PLG047.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG047.BIN)
![PLG049.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG049.BIN)
![PLG050.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG050.BIN)
![PLG051.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG051.BIN)
![PLG053.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG053.BIN)
![PLG057.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG057.BIN)
![PLG061.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG061.BIN)
![PLG065.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG065.BIN)
![PLG065.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG069.BIN)
![PLG073.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG073.BIN)
![PLG077.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG077.BIN)
![PLG081.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG081.BIN)
![PLG082.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG082.BIN)
![PLG085.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG085.BIN)
![PLG086.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG086.BIN)
![PLG087.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG087.BIN)
![PLG114.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG114.BIN)
![PLG128.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG128.BIN)
![PLG129.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG129.BIN)
![PLG134.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG134.BIN)
![PLG135.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG135.BIN)
![PLG137.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG137.BIN)
![PLG138.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG138.BIN)
![PLG139.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG139.BIN)
![PLG141.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG141.BIN)
![PLG142.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG142.BIN)
![PLG143.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG143.BIN)
![PLG146.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG146.BIN)
![PLG147.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG147.BIN)
![PLG148.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG148.BIN)
![PLG149.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG149.BIN)
![PLG150.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG150.BIN)
![PLG152.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG152.BIN)
![PLG153.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG153.BIN)
![PLG154.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG154.BIN)
![PLG156.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG156.BIN)
![PLG158.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG158.BIN)
![PLG160.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG160.BIN)
![PLG161.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG161.BIN)
![PLG162.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG162.BIN)
![PLG165.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG165.BIN)
![PLG166.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG166.BIN)
![PLG167.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG167.BIN)
![PLG168.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG168.BIN)
![PLG169.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG169.BIN)
![PLG198.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG198.BIN)
![PLG224.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG224.BIN)
![PLG232.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG232.BIN)
![PLG232.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG236.BIN)
![PLG242.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG242.BIN)
![PLG246.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG246.BIN)
![PLG250.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG250.BIN)
![PLG255.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG255.BIN)
![PLG260.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG260.BIN)
![PLG263.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG263.BIN)
![PLG265.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG265.BIN)
![PLG265.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG266.BIN)
![PLG272.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG272.BIN)
![PLG273.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG273.BIN)
![PLG291.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG291.BIN)
![PLG297.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG297.BIN)
![PLG300.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG300.BIN)
![PLG300.BIN progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=effects.PLG301.BIN)

</details>

#### Menus
![Total menu progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus&color=%2332a934)

<details><summary>Per file</summary>

![MAINMENU.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MAINMENU.PRG&color=%2332a934)
![MENU0.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU0.PRG&color=%2332a934)
![MENU1.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU1.PRG&color=%2332a934)
![MENU2.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU2.PRG&color=%2332a934)
![MENU3.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU3.PRG&color=%2332a934)
![MENU4.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU4.PRG&color=%2332a934)
![MENU5.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU5.PRG&color=%2332a934)
![MENU7.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU7.PRG&color=%2332a934)
![MENU8.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU8.PRG&color=%2332a934)
![MENU9.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENU9.PRG&color=%2332a934)
![MENUB.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENUB.PRG&color=%2332a934)
![MENUC.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENUC.PRG&color=%2332a934)
![MENUD.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENUD.PRG&color=%2332a934)
![MENUE.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENUE.PRG&color=%2332a934)
![MENUF.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=menus.MENUF.PRG&color=%2332a934)

</details>

#### Title and Ending Sequence
![TITLE.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=title.TITLE.PRG&color=%2332a934)
![ENDING.PRG progress](https://decomp.dev/ser-pounce/rood-reverse.svg?mode=shield&category=ending.ENDING.PRG)

### Editable content
The entirety of the game's menu code and data is decompiled, including all files in `MENU` and `SMALL`, with the exceptions of `MENU/MCDATA.BIN`, `MENU/OPMCIMG1.BIN` and `MENU/OPMCIMG2.BIN`.

Much of the menu code has been refactored and is readable, and the menu executables are completely relocatable. It should be possible to rewrite the menu code arbitrarily, the method and data addresses in other modules will be relinked appropriately.

Due to the presence of a large number of empty sectors at the start of each directory on the disk, it should also be possible to rebuild the disk without affecting sector-based data loading in `BATTLE.PRG`, as long as the number of dummy sectors is adjusted accordingly.

### Decompilation work

The decompilation's own pipeline (its Makefile, splat configs, Docker toolchain,
permuter) is no longer in this repository. Decompilation work belongs upstream, at
[rood-reverse](https://github.com/ser-pounce/rood-reverse); the port keeps its
names and tables as committed files under `pc/names/` and regenerates them with
`pc/tools/export_ps1_symbols.py --decomp <a checkout of the decompilation>`.
