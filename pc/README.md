# rood-boi: the native PC port

The detailed reference for the port: renderer, editor, settings, developer
RPC, tests and architecture. Installation, building and playing are covered
in the [root README](../README.md); this file assumes that setup. Later
sections keep the port's development history (checkpoints that were reached
on the way to a playable game), so some of their "not yet" statements
describe the state at that time.

**Legal.** This is an unofficial fan project. It is not affiliated with,
endorsed by or sponsored by Square Enix or Sony Interactive Entertainment.
It ships no game data: no disc image, game executables, models, textures,
audio or movies. To use it you must own *Vagrant Story* and supply your own
disc image. *Vagrant Story*, PlayStation and other
trademarks belong to their respective owners. The project's own code is
released under CC0 (see `LICENSE`); vendored third-party code keeps its own
licence, listed in [`THIRD_PARTY.md`](../THIRD_PARTY.md).

## Build and run

Supply your own NTSC-U SLUS-010.40 disc as `disks/SLUS-01040.bin`. First complete
this repository's normal matching build (see the root README, which also
lists the packages to install). The host build uses its extracted assets,
symbol manifests, and object files. Nothing extracted from the disc belongs
in Git. `pc/run-game.sh --vulkan` (64-bit, Vulkan) is the recommended way to
build and play (`pc/run-game.sh` alone plays the 64-bit build with OpenGL,
`--32` the old 32-bit build); the commands below are the 32-bit build.

Host dependencies: Python 3, GCC/G++ with x86 multilib libc, CMake and (optionally)
Ninja. The window, input, gamepads and audio use SDL 3 (`pc/third_party/SDL3`,
vendored, zlib licence), which the builder compiles as a static 32-bit library
once per machine (the shared build cache, [below](#build-caches-worktrees-and-disk-space));
distributions do not ship 32-bit SDL 3 development packages.
SDL loads its platform libraries at run time, so the build only needs their
headers (on Ubuntu: `libx11-dev libxext-dev libxi-dev libxcursor-dev
libxfixes-dev libxrandr-dev libxss-dev libwayland-dev libxkbcommon-dev
libdecor-0-dev libpulse-dev libasound2-dev libdbus-1-dev libudev-dev`), and
running needs the 32-bit (`:i386`) runtime libraries of the backends used:
`libx11-6 libxext6 libxi6 libxcursor1 libxfixes3 libxrandr2 libxss1` for X11,
`libwayland-client0 libwayland-cursor0 libwayland-egl1 libxkbcommon0` (and
`libdecor-0-0` for title bars on GNOME) for native Wayland, `libpulse0` or
`libasound2` (`libasound2t64` on Ubuntu 24.04) for sound, and the 32-bit OpenGL driver. This is currently a Linux-only
port; see `docs/Platform_Support.md` for other platforms.

From the repository root:

```sh
python3 pc/tools/build_boot.py
pc/run-boot.sh
```

Arrows navigate, Z is Circle (confirm/attack), X is Cross (cancel), A is Square,
S is Triangle, Q/W are L1/R1, 1/2 are L2/R2, Enter is Start and Tab is Select;
Escape or F1 opens the editor (see below), and closing the window quits. Gamepads
are SDL gamepads, mapped through SDL's built-in GameController database, so face
buttons go by position whatever their labels: D-pad or left stick navigates;
Circle/east confirms, Cross/south cancels; face buttons, shoulders, triggers,
Start/Select (Back) and stick clicks map to their PS1 equivalents. Extra mappings
come from `SDL_GAMECONTROLLERCONFIG`, `SDL_GAMECONTROLLERCONFIG_FILE`, or a
community `gamecontrollerdb.txt` in `pc/user/` (or at `ROOD_GAMECONTROLLERDB`).
Input is suppressed while unfocused. Gamepads connect and disconnect at any time;
disconnection clears held buttons and the next connected gamepad takes over. The
game sees a digital PS1 pad (analog pressure and rumble are not yet
implemented); the right stick drives the camera (below). To choose a gamepad, set `ROOD_CONTROLLER` to its device path
(`/dev/input/event*`, or the older `/dev/input/js*` name of the same device) or to
part of its name; set it to `none` to disable gamepad input. Keys and gamepad
elements can be rebound per PS1 button (settings `bind_key_<button>`,
`bind_pad_<button>`; see [Button prompts](#button-prompts)), and the buttons the
game shows follow the device used last and the bindings.
`pc/build/boot/controller_probe --hardware` reports the detected gamepad and its
current buttons. Automated mapping tests (`controller_probe`, also in CTest)
cover positional face buttons, shoulders, Start/Select, stick clicks, the stick
dead zone, overlapping D-pad/stick input, and triggers. Physical button presses
still need hands-on validation. The intro movie plays before the title
(see [Intro movie and XA audio](#intro-movie-and-xa-audio-there-is-no-cd-drive)); `--skip-movies`
skips it. Remaining untranslated routines exit with a named `[UNIMPLEMENTED]`
diagnostic.

Game saves are versioned JSON files, one per position in `pc/save/saves/slot1`
and `slot2`. Set `save_dir` or `ROOD_SAVE_DIR` to select a different root.
Old RSAV files and memory cards are read as migration inputs. `ROOD_CARD1`
and `ROOD_CARD2` select legacy import sources, as do `ROOD_SAVE_IMPORT1`
and `ROOD_SAVE_IMPORT2`. File > Memory cards can add imports or export to a
new emulator card image (`card {slot, export}` in RPC). Export fits the
emulator's container limits. The JSON holds the full resident container.

Card import recognizes raw images (`.mcd`, `.mcr`, `.srm`, `.ddf`),
DexDrive (`.gme`), VGS (`.mem`, `.vgs`), and PSP/Vita (`.vmp`) by size
and signature. Export writes a new raw `.mcd` image.

For a deterministic headless title checkpoint:

```sh
pc/build/boot/rood_boot --window --skip-movies --title-checkpoint
```

It exits successfully only when the original title code reaches its input loop.
`pc/build/boot/loading.ppm` (in `$ROOD_OUT` when set) contains the last captured display (written at exit, at the checkpoints, and every Nth frame with
`ROOD_DISPLAY_PPM_EVERY=N`; including the title screen at this checkpoint). `--loading-checkpoint` is an earlier checkpoint
and does not establish title boot. `--fast` disables window pacing for tests.
Without `--skip-movies`, the intro movie plays first (about 38 seconds of
video before the title; Start skips it).

### Save state slots (optional, off by default)

With **Gameplay > Save states** on (setting `save_states 1`), the game can
be saved whole at any moment and loaded at once, as in an emulator: **F5**
saves the current slot, **F9** loads it, **F6** / **F7** choose the slot
(1 to 10). The keys are bindings (System > Bindings: Save state, Load
state, Previous slot, Next slot; settings `bind_key_state_save`,
`bind_key_state_load`, `bind_key_state_slot_prev`, `bind_key_state_slot_next`
and their `bind_pad_`, no gamepad button by default). The files are
`pc/save/states/slot<N>.snap` (the format below); a load replaces the
running game in place (`pc_snapshot_load_now`, `pc/src/snapshot.c`). A line
at the top of the picture, below HP and MP, says what happened ("Saved to slot 3"): the HUD
element `notice`, which `rood.hud` draws ([docs/Extensions.md](docs/Extensions.md),
the HUD). Game save files are outside a save state, and a state loads only
in the build that made it (on Windows: the same `rood.exe`).
`pc/src/savestate_slots.c`.

### Photo mode

**F12** (on a pad: hold Back / Select and press D-pad up, a chord the game
never sees) in the field or in battle opens the photo mode, the shipped
plugin `pc/plugins/rood.photo`: the game holds (the music plays on: the
Music setting keep / duck / stop), the HUD hides, and a tabbed card changes
the picture live: Camera (orbit or free, field of view with its focal
length, roll, speed, collision), Lens (depth of field, focus mode and
distance, f-stops, bokeh blades, curvature, rotation, anamorphic squeeze,
edge, highlights), Effects (vignette, grain, aberration, bloom, sharpen,
tilt-shift), Colour (filters and their strength, exposure, contrast,
saturation, white balance), Frame (format, bars colour, guides) and Presets
(six slots). L1 / R1 (Q / E) change the tab, the D-pad the rows and values;
the sticks (or I J K L; F H T G turn, C V zoom) move and turn the camera,
L2 / R2 (U O) lower and raise it; Circle saves a PNG in `pc/user/photos`,
Triangle hides the card, Square resets a row, R3 (R) the tab, Select (Tab)
everything; Cross (or Start, Escape, F12 again) leaves and gives everything
back. The camera moves through the renderer's retained scene while the
game remains held. In menus, scenes and loading it says it cannot open. The button is a
binding (System > Bindings: Photo mode; `bind_key_photo`, `bind_pad_photo`);
the Option screen's Photo mode page has its settings. See
[docs/Extensions.md](docs/Extensions.md) "Photo mode".

The camera draws the held room, actors, and effects from the renderer’s
captured scene. Moving the camera takes no game steps or asset reads.

### Back at the same moment after a rebuild (save states)

The engine's edit loop: change something in `pc/`, rebuild, and the running
game continues where it was on the new build within seconds.

```sh
pc/run-game.sh --vulkan          # play; leave it running
# ...edit a renderer, UI or editor file...
pc/tools/dev_loop.sh             # rebuild the 64-bit game, restart it at the same moment
pc/run-game.sh --vulkan --resume # later: continue where the last session quit
```

- **Auto-snapshot.** `pc/run-game.sh` sets `ROOD_AUTOSNAP`
  (`pc/build/resume/last.snap`, ignored by git): closing the window saves it
  at the next vsync, then quits. RPC `snapshot {action:"autosave"}` saves it
  without quitting.
- **`--resume`** (or `ROOD_RESUME=1`; a path also works) resumes it, running,
  when it still fits the build; otherwise the game boots normally and the log
  says why (`[snapshot] cannot resume ...`).
- **`pc/tools/dev_loop.sh`** runs `build_boot.py --arch 64`, then RPC
  `restart` on the running game (`$ROOD_RPC`, default run-game.sh's socket):
  it saves the auto-snapshot, runs the executable again (now the rebuilt one)
  and resumes it. The window closes and reopens; settings, lights and the
  editor start fresh, as at a launch. `--no-build` only restarts. Measured
  (Vulkan): a one-file renderer edit rebuilds in about 6 s and the game runs
  again at the same vsync about 0.5 s after the build ends.

What survives a rebuild (64-bit build): the link pins the game's code,
read-only data and state (`src/` and the `pc/src` units built like it, the
state sections of the host units whose statics are game state) at a fixed
address after the engine (`pc/tools/snapshot_layout.py`), and a snapshot
holds the game's stack only below the vsync boundary, where every frame is
the game's (`pc/src/snapshot.c`). So any change to the rest of `pc/` (the
renderer, UI, editor, Lua host, platform glue, the runtime's code) resumes
exactly. A change to the game's code, or to the layout of the saved state (a
host unit's saved static added or resized), cannot: the snapshot's keys
(`snapshot {action:"hash"}` shows this build's `code_key` and `layout_key`)
differ, and it is refused with the reason. The 32-bit build resumes only
snapshots of the same binary. Save states are Linux-only.

### Build caches, worktrees and disk space

What does not depend on the checkout is built once per machine and shared by
the main checkout and every worktree, under `$ROOD_BUILD_CACHE` (default
`~/.cache/rood-boi`; `python3 pc/tools/shared_cache.py` lists it with sizes):

| Path | What | Key |
| --- | --- | --- |
| `third-party/sdl3-linux32-<key>/`, `sdl3-linux64-<key>/`, `sdl3-windows-<key>/` | `libSDL3.a` for each target (the headers are the vendored ones) | the vendored source (its git tree id plus any uncommitted edits in it), the CMake options, the compilers and CMake |
| `third-party/glslang-<key>/bin/glslang` | the shader compiler of the Vulkan renderer (`pc/tools/vk_shaders.py`) | the same |
| `third-party/nrd-<key>/` | NVIDIA NRD (`pc/tools/nrd.py`): its pruned build tree (DXC deleted, ~40 MB) | the pinned `pc/tools/nrd/CMakeLists.txt`, the compilers and CMake |
| `third-party/nrd_win-<key>/` | NRD's libraries compiled by MinGW-w64 | the NRD entry and MinGW-w64 |
| `objects/` | the object cache: `manifests/` and content-addressed `blobs/` | below |
| `wine/<version>/prefix` | the Wine prefix of `replace_file_test` | the Wine version |

A different key is a different entry: nothing is rebuilt in place, so a
checkout never sees another's half-built or changed entry. An entry is built
under its own lock (`<entry>.lock`, flock: one builder per entry, the others
wait and then use it) into a temporary directory that is renamed into place
when complete; builds only read entries. A failed NRD build is remembered
(`nrd-<key>.failed`, log `nrd-<key>.log`; `--nrd on` retries). Old entries
stay until you delete them (an unused one is never read again). The Wine
prefix holds absolute paths, so it is made in place under its lock and
published by a marker; Wine runs any number of processes in one prefix
(they share its wineserver), so concurrent tests share it.

**Object cache.** Every compile of `build_boot.py` gets
`-ffile-prefix-map=<checkout>=.` (debug information and `__FILE__` name
paths relative to the checkout; `pc/tools/where.sh` resolves crash addresses
by function name and file base name, unaffected), so an object is the same
wherever it is compiled. A compile's key is its command with the checkout's
path replaced by a placeholder, plus the compilers' identities
(`build_cache.tool_identity`: a compiler update misses); its manifest keeps
up to 8 results, each the content hash of every file the compile read
(`-MD`) and the object's hash. A result is reused when every one of those
files has that content in this checkout, so an edit recompiles exactly the
objects that read the edited file, in any worktree, and the variants of
several worktrees live side by side. The build prints `object cache: N
reused, M compiled`. The store is capped at `$ROOD_OBJECT_CACHE_MAX`
(default `10G`): after each build the least recently used objects go until
it is under 90% of the cap (`python3 pc/tools/build_cache.py [--prune]`
shows or prunes it now). `ROOD_OBJECT_CACHE=0` compiles everything and
stores nothing. The deterministic query results (`resultcache/`) and the
no-op stamp stay in each build directory.

**Worktrees.** `pc/tools/new_worktree.sh NAME [BASE]` creates
`.claude/worktrees/NAME` on a new branch NAME from BASE (default `main`),
symlinks `data/` and `disks/` to the main checkout's and copies the tests' memory card. Nothing else is copied: the caches above are shared.
`pc/tools/remove_worktree.sh NAME [--force]` removes it (refusing uncommitted
changes without `--force`; the branch stays).

**Test outputs.** `pc/build/verify` (verify.sh), `pc/build/tests*` (run.py's
outputs) and `pc/build/test-snapshots` (one directory of save states per
configuration, replaced when the binary changes) are the rest of a
checkout's disk use. `python3 pc/tests/run.py --clean` (or
`pc/tools/clean_build.py`, `-n` to list) removes them;
`pc/tools/clean_build.py --legacy` also removes what builds from before the
shared cache left in that checkout (`pc/build/{sdl3,sdl3_64,sdl3_win,glslang,nrd,nrd_win,wineprefix}`,
`pc/build/*/objcache`).

Agents and parallel sessions run every build and test under one lock,
`flock $ROOD_HEAVY_LOCK ...` (`pc/tools/verify.sh` takes it per step when
`ROOD_HEAVY_LOCK` is set), so their builds interleave instead of overlapping;
the cache locks above only serialise two builds of the same entry.

SIZES_TABLE

### Right-stick camera

The right stick turns and zooms the game's own follow camera; the PS1 pad
the game sees stays digital and L1/R1 turn in 45-degree steps as before.
On by default (it does nothing until the stick moves); Graphics > Controls
in the editor, `camera_stick_*` in the settings file, RPC `camera_stick`.

| Input | Keyboard | Does |
| --- | --- | --- |
| Right stick left/right | J / L | turn around Ashley, speed proportional to the deflection (after the dead zone and response curve) |
| Right stick up/down | I / K | zoom in/out (times the game's distance, within the zoom range and the room's size) |
| R3 (right stick click) | O | back to the nearest 45-degree line and the game's distance |
| L1 / R1 | Q / W | the game's 45-degree turns (from between two lines: the nearest line) |
| Select | Tab | the game's near/far distance toggle (the zoom scales it) |
| Start | Enter | the game's first-person view (R3 too when "R3 resets the camera" is off) |

In the first-person view (Start) the right stick (J/L/I/K) looks around,
always: the original reads only an analog pad's stick there, which the PC
pad never is, so the stick did nothing. Right looks right, up looks up
(`qol_fp_invert_y` below turns that over, as it does for the D-pad), with
this camera's dead zone, curve and speed; `camera_stick` and its
inversions are about the follow camera and do not apply. There R3 is the
game's again: it leaves the view, as Start and Cross do.

In menus that leave the scene in view the stick turns and zooms the camera
too (`camera_stick_menus`): the Triangle menu's top level, Magic, Break
Arts and Battle Abilities, the loot after a fight and a chest's, the L2
shortcut cross and a message at something examined; with the modern menus
the shell's Abilities, Magick and Lea Monde tabs. Not the full-screen ones
(Items, Status, Equip, Map, Data, Options, Score, the Quick Manual, an
equipment setup, the storage container): the map and the modern Ashley and
Equipment screens use the stick themselves. The game's menus never see the
stick (the PC pad is a digital one); only the camera's own yaw and zoom
change, placed again by a `ROOD_PC` hook in `vs_battle_exec` (before the
frame's camera is derived), and closing the menu leaves them where the
stick put them. An R3 reset in a menu waits for the field.

| Setting | Default | |
| --- | --- | --- |
| `camera_stick` | 1 | the stick turns and zooms |
| `camera_stick_speed` | 120 | degrees per second at full deflection |
| `camera_stick_deadzone`, `camera_stick_curve` | 0.15, 1.6 | dead zone (share of the travel); response exponent (1 linear) |
| `camera_stick_invert_x`, `camera_stick_invert_y` | 0, 0 | invert turning, zooming |
| `camera_stick_zoom`, `camera_stick_zoom_speed` | 1, 1 | stick up/down zooms; doublings per second |
| `camera_stick_zoom_min`, `camera_stick_zoom_max` | 0.6, 1.5 | zoom range, times the game's distance (out also at most 1 + the room's size / 2304) |
| `camera_stick_zoom_pitch` | 5 | degrees steeper fully out, flatter fully in |
| `camera_stick_collision` | 1 | zoomed out beyond the game's distance, stop 64 units before the first drawn room surface (cutaway walls excepted) |
| `camera_stick_r3_reset` | 1 | R3 resets the camera (off: R3 is the game's) |
| `camera_stick_idle_reset` | 0 | seconds without stick input before the camera resets itself (0 off) |
| `camera_stick_keys` | 1 | the keyboard keys above |
| `cursor_autohide` | 1 | the mouse cursor: 0 always shown, 1 hidden while the gamepad was the last device used (a button, or a stick or trigger past `cursor_pad_axis` of 32767, default 16000); it returns when the mouse moves `cursor_motion_px` pixels (default 4), clicks or scrolls, or a key is pressed, and always while the F1 overlay is open (Options > Controls > Mouse cursor; RPC `system` reply `cursor`) |
| `camera_stick_menus` | `command magic arts abilities loot chest shortcut message` | the menus where the stick turns the camera, space separated (`none`: none); also `items`, `status`, `equip`, `map`, `data`, `options`, `score`, `manual`, `setup`, `storage`, `menu11`, `menu15`; saved only when changed |
| `qol_map_invert` | 0 | the map screen pans the other way on both axes (D-pad, the left stick the game reads as the D-pad, arrow keys) |
| `qol_map_controls` | 0 | the map screen's right stick and triggers: 0 Modern (the right stick turns and tilts, L2 / R2 alone zoom out / in), 1 Original (the PlayStation's: L2 / R2 with the right stick, the right stick pans) |
| `qol_fp_invert_y` | 0 | in the first-person view up looks down and down looks up (D-pad and right stick; left and right unchanged) |
| `analog_move` | 1 | the left stick walks and runs Ashley at any angle (`pc/src/analog_move.c`, BATTLE `vs_actors_updateAshleyMovementInput`); on by default (a gamepad's stick; the keyboard has none); off: the D-pad's eight directions. The D-pad and the keyboard are unchanged either way |
| `analog_pace` | 1 | 1: the stick's pressure is her speed, continuous (`analog_min_speed` of the run at the dead zone's edge, the run at a full push, along `analog_curve`); 0: the original's two paces (`analog_run`) |
| `analog_curve` / `analog_min_speed` | 100 / 10 | the pressure curve's exponent in percent (25..400; 100 straight) / the speed at the dead zone's edge, percent of the run (0..50) |
| `analog_anim_rate` | 100 | percent (0..100): her one stride cycle (the original plays animations 13 and 14 at the walk and the run alike, so the feet slide at the walk) follows her speed, in whole game frames with a carried fraction; 0 the original's fixed rate |
| `anim_blend` | 100 | percent (0..100): her slowed stride (see `analog_anim_rate`) is drawn at the fraction between the animation tick the game holds and the next one (`pc/src/pose_blend.c`: the next tick decoded on a copy, the bones' angles blended as the animation keys them, her bone chain and weapons rebuilt from that for the draw only), so at a light push her feet move on every image, shadows and ray-traced reflections included; game state is the same with it on or off; 0 the original's stepped poses |
| `analog_hysteresis` | 15 | degrees (0..44): chests, doors, blocks and the one-tile step lock take the nearest of four tile directions from her facing; the one chosen holds until the facing is this far past the diagonal (only while the stick was the last input) |
| `enemy_free_angle` | 0 | the enemies' steps carry the fraction the engine truncates, so their free-angle steps go at the true heading (their routes and logic are unchanged) |
| `analog_dead_zone` | 20 | percent of the stick's travel that moves nothing |
| `analog_run` | 70 | percent of the stick's travel from which she runs (the D-pad's pace); below it she walks (the pace R2 held gives; the original has only these two). R2 still walks |
| `rumble_strength` | 100 | percent of the game's actuator bytes sent to the gamepad's motors (0 off); the game's own Vibration option still decides what it asks for |
| `sound_autopan_quirk` | 1 | five tracks (MUSIC047, 147, 159, 169, 172) ask for auto-pan wave types of 16 and up, which the original's table does not have: it plays 36 shorts of its own code (around Sound_Cmd_11_Nop, read from your executable at start-up) as the wave. 1: the same, as the music sounds on the original; 0: a flat wave, no pan movement. Dev tools: Graphics > Controls; RPC `settings {apply: "sound_autopan_quirk 0"}` |
| `save_dir` | default | the native saves' folder (`slot1`, `slot2` inside), relative to the repository root unless absolute; `default` is `pc/save/saves`. `ROOD_SAVE_DIR` overrides it for a run |

Rumble (`boot_sdk.c` `PadSetAct`, `boot_gamepad.c`): the game registers its
actuator buffer and rewrites it each frame in battle and the field
(`vs_main_setVibrateParams`, from the effect and event scripts' vibration
blocks, only with its Vibration option On; the Option screen's On also plays
a test pulse). The host hands byte 0 (the small motor, a DualShock's on/off:
any nonzero byte) to SDL's high-frequency motor and byte 1 (the large motor,
0..255) to the low-frequency one, each field. The pad reports a DualShock-shaped
extended ID so the small motor's byte carries that on/off. RPC `rumble` reads
what was sent (the recording backend without a gamepad).
`pc/tests/analog_move_smoke.py` tests it and the analog movement; `analog_angle_smoke`, `analog_pace_smoke`, `analog_interact_smoke`, `enemy_free_angle_smoke` and `analog_sweep_smoke` the angles, the speed and stride, the interaction side, the enemies and a sweep of rooms.

The two `qol_` options come from eremtsov's QoL mod (CC0) and are off by
default: editor Graphics > Controls, the modern menus' System > Controls,
RPC `camera_options {map_invert, fp_invert_y}`. The game tests them where
it reads the direction (MENU5 `_menuManager`, BATTLE `vs_field_updateFirstPersonCamera`);
the PS1 build keeps the original's directions (`make` still matches).
`pc/tests/camera_options_smoke.py` tests them and the first-person stick.

The stick turns the game's own camera yaw, so the cutaway walls (facing
masks), Ashley's camera-relative movement and room entries follow it; it
works wherever the game lets L1/R1 turn (the field, battle mode, the
targeting sphere) and not during events, combat camera moves, menus or the
first-person view, where the zoom also eases back to the game's distance.
`pc/src/camera_stick.c` explains the game's camera and the design;
`pc/tests/camera_stick_smoke.py` and the CTest `camera_stick_probe` test it.
Hands-on stick feel (speeds, curve, dead zone) still needs a playtest.

### Weapon slots (optional)

A quick weapon swap ported from eremtsov's
[Vagrant Story QoL mod](https://github.com/eremtsov/rood-reverse) (CC0; the
`qol-mod-classic` branch, which adds only this feature). **Off by default**:
settings key `qol_weapon_slots 1`, editor Graphics > Gameplay, RPC
`weapon_slots {enabled}`. With it off the game is unchanged. The mod's other
control changes are separate options (the look inversions under
[Right-stick camera](#right-stick-camera), [Cross confirms](#cross-confirms-optional)).

| Input | Keyboard | Does |
| --- | --- | --- |
| Hold L2 + R2 | 1 + 2 | the L2 shortcut overlay shows the 8 weapon slots by name |
| ... then Circle, Triangle, Square, Cross / Up, Down, Right, Left | Z, S, A, X / arrows | equip that slot's weapon and shield (slots 1-8) |
| ... then Select | Tab | assign mode (orange labels, a prompt): the next slot button stores the equipped weapon there, with the equipped shield if it is one-handed; a weapon in another slot moves, its own slot clears |
| ... then Start | Enter | the equipped shield becomes the shield of every occupied one-handed slot (none equipped: those slots lose theirs) |
| R2 + Select | 2 + Tab | the equipped weapon (and shield) into the first free slot, or out of its slot |

- A slot is an exact loadout: swapping equips its shield or takes the shield
  off; a two-handed weapon always takes it off, and a shield no longer in the
  bag counts as none. With the weapon drawn, Ashley sheathes and draws the new
  one; its name shows in the information bar for about 2.5 s.
- Swaps happen only at safe moments: not in menus, cutscenes or screen
  transitions, not mid-attack or during chain/defense ability timing, not while
  something loads. The D-pad slots react only to the real D-pad (not the left
  stick the game folds into it). L2 alone keeps the normal shortcuts.
- No conflict with the right-stick camera: it uses R3 (reset) and the stick;
  R2 + Select swallows only that Select press (no near/far camera toggle).
- **Save compatibility:** the slots use the mod's format, so memory cards move
  freely between rood-boi, the mod (DuckStation) and the unmodded game. A
  weapon's slot (1-8, 0 none) is the 4th gem byte of its inventory record
  (`weapons[i].gems[3]`, which no grip uses); a shield's 4th gem byte
  (`shields[i].gems[3]`) is a bit mask of the slots it belongs to (bit N =
  slot N+1). The unmodded game leaves both 0 and ignores them. Version 2
  favourites (several weapons marked 1) are moved to slots 1, 2, 3, ...
- **Container fix:** saving the Container's contents remapped all four gem
  bytes of weapons and shields as gem indices, scrambling the slot bytes. As
  in the mod it now remaps three (MENU7 `_copyContainer`, `#ifdef ROOD_PC`).
  This applies whether or not the option is on (a card may come from the mod):
  for the unmodded game's data it changes nothing, because the fourth byte is
  always 0 and the original loop skips zero bytes. Selling a shield or
  combining it in a workshop still drops its slots, as in the mod.

Its look and timing are settings too (Graphics > Gameplay > Weapon slots:
look; RPC `weapon_slots {name_ticks}`, any of them through RPC `settings
{apply}`):

| Key | Default | Meaning |
| --- | --- | --- |
| `qol_weapon_slots_name_ticks` | 150 | how long a swapped weapon's name stays in the information bar, game ticks (60 a second) |
| `qol_weapon_slots_label0` ... `qol_weapon_slots_label7` | `242 99 237 101`, `214 108 213 115`, `252 111 247 113`, `223 126 223 127`, `94 99 89 101`, `71 112 70 115`, `103 117 98 113`, `81 124 80 127` | each overlay label's text x, y and bullet x, y with the overlay slid in (PS1 pixels; 0-3 the button group, 4-7 the D-pad group's up, left, right, down) |
| `qol_weapon_slots_hint` | `160 142` | x, y of the line under the overlay (what Select does) |
| `qol_weapon_slots_text_cap` | `7` | with `ui_text font` the names and the hint are set in the labels style (`ui_text_labels_*`, like the overlay's own words): their capitals' height in PS1 pixels at labels size 1 |
| `qol_weapon_slots_text_dy` | `5` | ... how far below the game's glyph row (PS1 pixels) |
| `qol_weapon_slots_color0` ... `3` | `255 255 255`, `255 255 28`, `255 80 72`, `144 144 168` | ... the lettering's red green blue: white, yellow (equipped), orange (assign mode), dim (the hint) |

`pc/src/weapon_slots.c` documents the details; `pc/tests/weapon_slots_smoke.py`
tests it (option off, swaps, assign mode, shields, saving and reloading).

### Battle charging (optional)

Before a spell, an item or a Break Art takes effect, Ashley (or an enemy)
winds up: the camera moves to the caster, the action's name shows (with the
game's Information option on), the caster holds the cast while the magic
circle builds, then the release begins. The hold alone takes about 2-3 s
(the name window's own 2 s at least, then the cast animation and the
effect's loading). **Off by default**: settings key `qol_skip_charging` (0
Off, 1 Skip; older settings' Fast and Skip both read as Skip),
`qol_skip_charging_who` (0 Mine: Ashley's actions, 1 All: the enemies' spells
and arts too), `qol_skip_charging_name` (seconds the name stays up at
least, 0..2, default 1) and `qol_skip_charging_hold_mine` /
`qol_skip_charging_hold_enemy` (seconds of the hold still shown first, 0..1.5,
defaults 0 and 0.35), System > Gameplay > Battle charging / Skip whose
charging / Skip: name shown / Skip: my wind-up / Skip: enemy wind-up in the
Option pages, editor Graphics > Gameplay, RPC `skip_charging {mode, who, name,
hold_mine, hold_enemy, reset}`.

**Skip** takes the hold out; nothing runs faster. The action is committed
before the wind-up begins (BATTLE `vs_battle_commitSelectedAction`: MP, HP or RISK paid, the
item used, hits, damage and statuses rolled), so the wind-up decides nothing,
and skipping it keeps the outcome. `pc/src/charge_skip.inc` (included in
BATTLE's `146C.c`; `ROOD_PC` hooks where the game runs `_cameraMode` 5, at the
release, once a frame, and in `vs_battle_displaySceneMessage`):

- the camera's move and zoom to the caster (`_cameraMode` 4) run as they
  always do, at their own pace, and the cast starts as the game starts it
  (event flags, the effect's request, the cast animation, the name window
  the game's way, or none with the Information option off);
- the hold itself then plays as it always does, shown and paced, for
  `qol_skip_charging_hold_mine` seconds (Ashley's actions) or
  `qol_skip_charging_hold_enemy` (the others'), counted from the camera's
  arrival; a hold the original ends sooner ends the original's way, never
  longer than Off (once the magic circle has built, its fade then runs as
  Off's, about 40 vsyncs, hidden: some 0.1-0.2 s of the last picture before
  the release);
- then the cast sound stops and the turn toward the target is applied at
  once; the magic circle gets its end cue at once, so it is gone by the
  release;
- the effect's files load back to back (the loader's own steps, each file
  read when asked for: `main.c` `pc_cd_queue_load`), and the release starts
  as soon as they are in;
- the name window, which the game closes at the release, stays up past it
  until it has been shown for `qol_skip_charging_name` seconds, the hold
  shown first included (never longer
  than the original's own 2 s; earlier if the action ends or another
  message opens), then closes the game's way (`vs_menu_closeSceneMessage`, which frees
  its text: the heap is as an unskipped game's).

The few game frames of the hold that still run (4 for a spell or an item, 6
for a Break Art: 8 or 12 vsyncs, 15-35 ms) are not presented and not paced
(`pc/src/charge_skip.c`): the picture holds the camera's last frame until the
release's first, the path-traced GI and NRD history restart after it, and
the audio device drops what it has no room for meanwhile (a fraction of a
second of music). The game cannot take input during the wind-up, and chain
and defence windows open in the release (`_cameraMode` 7), which runs as it
always does.

Why the enemies' hold defaults to 0.35 s: a chain or defence press is judged
only in the release (`vs_battle_updateBattleAbilityTiming`), against a timer that starts there
(`battleAbilityTimer`, zeroed by `vs_battle_startActionAnimation`) and a window that opens
with the hit (`vs_battle_armDefenseAbilityTimingWindow`); a press before it is **FAST!** or **TOO
FAST!** (`vs_battle_drawAbilityTimingResult`'s labels) and spends the action's one attempt. Off,
the hold gives seconds of warning; skipped outright, an enemy's release
follows the camera's arrival at once, so a press meant for after it (Circle
for Ashley's own attack sphere, with a defence ability on Circle) lands in
it. The skipped vsyncs take nothing from the timer or the window: a press at
a given time after the release is judged exactly as Off judges it. 0.35 s
(21 vsyncs) is about what a player needs to see the cast begin and hold back
a press already on its way (a stop-signal reaction, ~0.25 s, plus a frame or
two of display); raise it to read the action's name first. Random numbers are drawn every frame, so with fewer frames the
rolls after an action differ from an unskipped game's (as they would after
any difference in timing); the action itself does not.
`pc/tests/skip_charging_smoke.py` compares a spell, an item, a Break Art and
an item with Information off, off and on (outcomes, the camera's move and the
release's view, the name window's text and time, what is left afterwards,
and with the random numbers pinned at each action's end, the enemies' later
actions and their names), then the holds shown first (paced, their length,
clamped to the original's) and a defence press at fixed delays after an
enemy's release judged as Off judges it; `pc/tests/charge_skip_soak.py` casts every spell,
item and art once.

### Fast travel

The game's own Teleportation between the Circles of Magic, offered from the
first Circle once the prologue is over (**on by default**; the game's own
unlock, from the Lich, applies too, and these settings keep deciding the cost
after it; with fast travel off the learned spell is the stock game's). Stand on a Circle and
press Travel (Select on a gamepad; no key until you bind one: a prompt shows
when it is available), or Magic > TELEPORTATION (Magick > Teleport with the
modern menus). Free by default (also after the game teaches the spell); it
does not count as using magic until the game teaches it. Nothing new reaches the memory card.
[docs/Fast_Travel.md](docs/Fast_Travel.md) has the rules and the tests.

| Setting | Default | Meaning |
| --- | --- | --- |
| `qol_fast_travel` | 1 | offer Teleportation from the first Circle once the prologue is over |
| `qol_fast_travel_cost` | 0 | before and after the game's own unlock: 0 free, 1 flat, 2 scaled, 3 the game's (15 MP plus 4 per Circle between) |
| `qol_fast_travel_flat` | 15 | flat mode's MP |
| `qol_fast_travel_scale` | 0.5 | scaled mode: the game's cost times this |
| `qol_fast_travel_prompt` | 1 | the Travel prompt on a Circle |
| `qol_fast_travel_prompt_anchor` | 2 | where in the game picture the prompt goes: 0-8, top left to bottom right (2 top right; older `qol_fast_travel_prompt_x` / `_y` lines are dropped) |
| `qol_fast_travel_prompt_offset_x`, `qol_fast_travel_prompt_offset_y` | -0.025, 0.035 | moved from the anchor, fractions of the picture (+ right, down) |
| `qol_fast_travel_prompt_scale` | 1 | the prompt's size (x `qol_fast_travel_prompt_size`) |
| `qol_fast_travel_prompt_hold` | 8 | vsyncs the prompt stays after the field last offered travel (a field frame is 2 or 3; more in a heavy room) |

System > Gameplay and System > Bindings in the modern menus, editor Graphics
> Gameplay, RPC `fast_travel {set, press, audit}`.

The prompt (modern UI only; the classic look draws none) is drawn like the
HUD's own words: the Travel binding's icon and TRAVEL in the HUD labels'
typography (settings `ui_text_labels_font`, `ui_text_labels_stretch`), both
outlined, over the picture with no plate. Its look is settings:

| Setting | Default | Meaning |
| --- | --- | --- |
| `qol_fast_travel_prompt_size` | 18 | the verb's size, layout units of 720 (x `qol_fast_travel_prompt_scale`) |
| `qol_fast_travel_prompt_stroke` | 2.5 | the outline around the verb and the icon, layout units (0: none) |
| `qol_fast_travel_prompt_color`, `qol_fast_travel_prompt_stroke_color` | `0.922 0.894 0.839 1`, `0 0 0 0.88` | red, green, blue, alpha (0..1) |
| `qol_fast_travel_prompt_stretch` | 0 | the verb's horizontal scale (0: the HUD labels') |
| `qol_fast_travel_prompt_backdrop` | 0 | 1: on the menus' hint plate again (`_pad_x` 12, `_pad_y` 6, `_border` 1) |
| `ui_prompt_icon`, `ui_prompt_gap`, `ui_prompt_tracking` | 1.6, 9, 0.22 | an icon's height (x the text size), the icon-to-verb gap and the verb's tracking (em); the menus' hint bar shares them |

Editor Graphics > Gameplay has them (Prompt backdrop, text size, outline,
stretch, colours, icon size, gap, tracking), RPC `fast_travel {set:
{prompt_backdrop, prompt_size, prompt_stroke}}`; `fast_travel` reports the
prompt drawn (`prompt_box`, `prompt_font`, `prompt_backdrop`,
`prompt_stroke`).

### Cross confirms (optional)

Two button-role options from the same QoL mod, **both off by default** and
independent of each other; both on are the mod's default controls. Editor
Graphics > Controls, the modern menus' System > Controls, RPC
`button_roles {confirm_cross, field_cross_attack}`.

| Setting | On |
| --- | --- |
| `qol_confirm_cross` | Cross confirms and Circle cancels in menus and their screens, dialogues, the title, saving and loading, shops and workshops, loot, the L2 shortcut lists, the modern menus (the native Data screen and the map included; the map's Modern stick and trigger controls have no Circle or Cross) |
| `qol_field_cross_attack` | in the field Cross draws the weapon and attacks, Circle interacts with the world and sheathes |

Targeting (choosing what an attack, a spell or an item hits) confirms with
Cross when either option is on: it is a menu confirm and the attack's
second press. The buttons stay the game's own where they are not a confirm
or an attack: the chain and defense abilities while an action runs (on
Circle, Triangle and Square as the player put them), the L2 shortcut
overlay, the first-person view (Cross, R3 or Start leave it) and the Battle
Abilities lists (the original's and the modern Abilities tab's, where
Circle, Triangle and Square put the ability on that button).

How: the game's code is untouched. `pc/src/button_roles.c` exchanges the
Circle and Cross bits of the pad word the game reads (keys, gamepad and RPC
input alike, `boot_window.c` `pc_window_buttons`) when the game's own state
says the context calls for it: the field mode `vs_battle_execMode` (1 the field, 2
an action with `_cameraMode` 1-3 targeting, 6 the L2 overlay, 7 first
person), the open menu and its state (`vs_battle_menuState`,
`vs_battle_submenuStates`) and, outside the battle loop, the menus. A
button keeps the role it was pressed with until it is released. The modern
menus read the same pad word, and their prompt icons follow through
`pc_prompt_glyph`. The game's own ○ / × follow too, before anything draws
them (so the original pictures, `ui_text` font and the button prompts' icons
alike): its 16 x 16 button sprites (the GPU walker samples the other cell of
the field UI page) and the font's ○ / × in its text (the printers' glyph
hook moves the sprite or the fixed font's quad one cell over). Text that
names buttons the roles never move keeps them: Battle Abilities ("Assign
Abilities to the ○, △, and □ buttons") and the Quick Manual's pages (the L2
shortcut's buttons; its page pictures are the original controls too), which
are the only ○ / × in the English text; the manual's ○ MENU key follows.
RPC `button_roles` reports the ○ / × drawn (`drawn`). Tests:
`pc/tests/button_roles_smoke.py`, `pc/tests/button_roles_symbols_smoke.py`.

### PC options in the game's Option screen

The game's own Option screen (Triangle > Option) lists the PC settings' pages
below its nine rows: Gameplay, Display, Graphics, Audio, Interface, Controls
(Bindings is a page under Controls), then any plugin's pages. A page looks and
works like the game's own lists (its windows, cursor hand, font and paging;
with `ui_text font` the modern typography): Up/Down move, Left/Right change a
value, Circle opens a choice's list (the game's flyout), flips a switch, runs
an action or opens a sub-page, Cross goes back, Triangle closes the menu. The
focused row's help shows in the information box (a long one in turns). The
same pages, from the same data (`pc/plugins/rood.options`, `docs/Extensions.md`
"Option pages"), are the modern menus' System tab. Changes apply at once and
save to settings.cfg; the game's own nine options stay in the game save.

A new exclusive Fullscreen mode (resolution and refresh rate) asks "Keep these
settings?": it applies at once and goes back by itself after 10 seconds unless
kept (Circle on KEEP; the countdown is rood.options' `confirm.seconds`); until
then settings.cfg keeps the old value. Window (windowed, borderless,
fullscreen) and Display apply and save at once without asking. Tests list
exclusive modes of their own with `ROOD_TEST_FULLSCREEN_MODES=1920x1080@60,...`
(a headless display has none). The display settings:

| Key | Values | |
|---|---|---|
| `window_mode` | `windowed`, `borderless`, `fullscreen` | exclusive fullscreen uses `fullscreen_mode` |
| `display` | `<index> <name>`, `primary` | the screen the window (centred) and fullscreen go on: matched by name, then index, then the primary |
| `fullscreen_mode` | `WxH@Hz`, `desktop` | exclusive fullscreen's mode; one the display lacks: the closest it has |
| `vsync` | `0` (default), `1` | images wait for the display's refresh (OpenGL swap interval, Vulkan FIFO) |
| `remember_window` | `0` (default), `1` | the window opens where and as large as it was last left (`window_rect x y w h`, written as it moves; `ROOD_WINDOW` wins) |
| `pause_unfocused` | `0`, `1` (default) | a window that has lost the keyboard focus holds the game (no vsync work, play time, timers or battle frames; its sound stopped; the last picture stays up and the window, RPC and dev tools keep running); it runs on from the same vsync when the focus returns, with nothing held from before (keys and pad buttons held across the loss count only after they are let go). Never for a test window (`ROOD_WINDOW_NOFOCUS`) or a display that sends no focus events (a bare Xvfb). Dev tools: Pause when unfocused; RPC `status` reports `focus_hold`, RPC `focus {focused}` stands in for the compositor in tests. Input from a gamepad needs the focus like the keys |
| `watch_files` | `0` (Windows default), `1` (default elsewhere) | files edited outside the game reload live: the room's lighting files, prefabs, fixtures, emitters, fog presets, materials and the material graph, the emissive catalog, Lua plugins, the UI theme. With 0 they are read when first needed and again only while the developer overlay (F1) or the editor is open, or on their own Reload: each look is a slow call on Windows and the watchers look many times a second. `ROOD_WATCH_FILES=1` / `0` forces it (the test launcher sets 1). Dev tools: Reload edited files |
| `title_menu_panel` | `0`, `1` (default) | behind the title menu's labels: `1` (soft) the original disc's darker panel, so the ring's lines and text dim where the labels sit, its edges feathered into the backdrop; `0` (clear) the plain backdrop, the ring's text running under the labels. Read when the menu comes in. Dev tools: Title menu: dim panel; RPC `settings {apply}` |
| `title_menu_feather` | `0` to `64` (default 24) | game pixels over which the soft panel's edges fade into the backdrop (0: a hard edge). Dev tools: Title menu: panel feather; RPC `settings {apply}` |
| `internal_resolution` | `1`..`8`, `auto` | Render quality; `auto` is "Match window": one 3D pixel per window pixel or finer |
| `internal_resolution_hold` | presents (default 240; 0: at once) | How long a lower need of `auto` / supersampling must hold before the targets shrink (they grow at once): the display's height changes within a scene, and following it rebuilt the 8x targets each time |
| `aa_device_lost` | an `aa` value | Written by the game when the graphics device was lost with that value in use; the next start runs the previous working `aa`, says so once and removes the line |
| `present_rate` | `1`..`8`, `0` | Frame rate with frame interpolation: 60, 120, 180, 240 fps, or `0` the display's refresh; with vsync never above it. The game itself runs at 59.94 Hz |

RPC `options` reports the classic screen (page, rows, focus, the question) and
answers it (`{keep: true}`, `{revert: true}`); RPC `system` sets the display
keys directly (`display`, `fullscreen_mode`, `vsync`, `remember_window`).

### Modern menus (in progress)

`ui_menus 1` (settings, RPC `ui_menu {modern}`) replaces the game's top-level
command list with a tabbed shell drawn by the PC runtime (`pc/src/ui`, design
in `pc/docs/Modern_Menus.md`): L1/R1 switch tabs (Ashley, Equipment, Items,
Abilities, Magick, Leá Monde, System; tabs with nothing unlocked yet are
skipped), Up/Down move, Circle opens, Cross or Triangle close. Every row still
opens the game's own screen for now (native screens replace them one by one),
and the game keeps deciding what is allowed: a greyed row (e.g. Break arts
with the weapon sheathed, Magick at 0 MP) says why in the card and still
opens, as in the original, where the game's screen greys what is off. Only
the Triangle menu is replaced: L2 shortcuts, loot, containers, the save
point and ability-learned messages stay the game's own. System > Menus
switches back to the original menus from the next open (the current menu
session keeps the shell). Without the Dear ImGui overlay (backend init
failed) the original menus are used. With the option off (the default) the
game is unchanged.
System > Interface > Menu opacity (`ui_menu_opacity`) sets how much of the
game shows through, and Menu tint (`ui_menu_tint`) recolours the backdrop and
panels: Leá Monde (the default warm brown), Classic (a deep RPG-window blue),
Slate, Crimson, Verdant, or Custom from Red / Green / Blue sliders (0..31,
as the PlayStation's 5-bit colours; moving one makes the tint Custom).
Interface size (`ui_scale`, 100 to 175 %) makes the modern menus, the HUD
the plugins draw (rood.hud's words, chains, buffs, notices) and the battle
pop-ups larger, for play at a distance (a TV). The menus' layout keeps at
least the theme's 720 x 405 units (`layout_min_w`, `layout_min_h`), so 4:3
stops at 133 %; screens shorter than they were designed scroll to keep the
focus in view, and the narrow ones give way (lists, cards, tab strips). The
Map keeps its size. Smallest text (`ui_text_min`, a percentage of the
picture's height, 0 off) raises any modern menu text below it.

The Equipment tab is native: Gear lists the eight slots (Circle opens a list
of what fits with a STR / INT / AGL / DP and class / affinity compare against
what is worn, Square takes off), Quick swap (L2 / R2) shows the eight field
swap buttons as two diamonds and assigns any weapon in the bag plus a shield.
The mouse works in the shell: hover focuses, a click opens or confirms (tabs,
sub-tabs and hints too), the wheel moves through lists, a right click is
Cross.

The Ashley tab is native too: a summary (HP / MP / RISK, the weapon and
shield, STR / INT / AGL, the condition of each limb, status effects with the
time they have left, the area, room and play time) beside Ashley's live 3D
model. The right stick (with the camera stick's settings; J / L with
`camera_stick_keys`) or a mouse drag over the model turns it; it never turns
on its own. Circle on the weapon or
shield opens it on Equipment; Square opens the game's original Status screen.
The model needs room in the game's heap and stays hidden while the editor's
free camera is on (the screen says so).

The Abilities tab is native: sub-tabs Chain, Defense and Break Arts (L2 / R2).
Chain and Defense show the three button slots and the learned abilities with
their RISK cost and description; Circle on a slot picks one for it, and
Circle / Triangle / Square on a listed ability put it on that button
(pressing its own button again takes it off), as the original menu does.
Break Arts lists the weapon categories (the equipped one first) with their
arts: learned ones with HP cost and description, the rest as "???" with the
kills still to go. Circle on a usable art of the equipped weapon closes the
menu and casts it through the game's own targeting; a greyed art says why
(weapon sheathed, not enough HP, another weapon type). Cancelling the target
returns to the menu, on the same art (Square opens the original Break Arts
list, whose own casts return there, as in the game).

The Magick tab is native: a sub-tab per school with a spell learned (L2 /
R2), each listing its spells with MP cost and description. Levelled spells
show their LV1-LV4 picker (Left / Right or a click; the level is the game's
own, so it carries over to the original screen and the next open). Circle
closes the menu and casts through the game's targeting; a greyed spell says
why (not enough MP, silenced, carrying a cube). Cancelling the target
returns to the menu on the same spell. Once the game has Teleport it is a
sub-tab too: the Circles of Magic found, each with its MP cost, the one
Ashley stands on first; Circle teleports (only while standing on a circle,
and not past the spirit paling). Square opens the game's original Magick
screen.

The Items tab is native: the categories (L2 / R2) with their capacity, the
list with quantities and equipped / part-of-a-set marks, Square for an
item's details. Circle opens the item's actions as the original offers them:
Use (misc: closes the menu and uses it through the game's targeting;
cancelling the target returns to the menu on the item), Search (a blade,
grip or gem in a set: its weapon or shield), Discard (a stack of two or more
through the quantity picker: Up / Down the count, Left / Right the step 1 /
10 / 100, past 100 all), Discard all, Sort (by the original's stats for the
category), plus Move (swap two rows; misc stacks of the same item merge, up
to 100) and the original Items screen. The Yes / No opens on No, as the
original's; greyed actions say why (equipped, part of a set, keys and
sigils, not enough MP). Every change, its sounds and the menu's cursor
memories are the original menu's own, checked against it.

Leá Monde > Map opens the game's own map screen with the shell around it:
the 3D map, its markers and labels stay the game's, in a cut-out between
the tabs, a header (area, room, rooms seen, JAMMED behind a paling), a rail
(compass, map completion, the visited areas with the shown area's rooms, a
legend) and clickable prompts. The pad is the original's (L1 / R1 rooms,
L2 rotate, R2 zoom, the D-pad pans, Start resets, Select hides the chrome,
Circle the area list, Cross back to the shell, Triangle closes); the area
list is drawn by the shell (L1 / R1 there switch tabs). The mouse drags to
rotate, wheels to zoom, middle-drags to pan and clicks areas, rooms, prompts
and tabs; the game applies them at its own input point with its own limits.

System > Data is the game's own save / load screen drawn natively: Save |
Load (Save says why it is off: not at a save point, in battle, after a Room
Browser warp), the two memory cards (checked, how many saves, no card), this
journey (what a save now records), the card's five saves (location, map %,
saves, clear count, play time, HP / MP; Current, Newest, Temporary, Empty or
New save), the game's message as a status line, its Yes / No prompts as a
dialog (an overwrite shows this journey against the save it replaces), its
progress sweep and the load's fade. The game's screen still makes every
decision and does every card access: the pad is its own (Circle confirm,
Cross back, Triangle closes from the Save / Load choice, L1 / R1 tabs
there), and a click is turned into the presses the game would get (a save
card: walk there and confirm; an overwrite still asks). The bytes a save
writes and everything a load sets are the original screen's.

The save room's container is native too: the game's own container screen
(MENU7) asks, reads and saves as before, its prompts and save list drawn
natively; the transfer screen (MENUD) is ported: Remove / Store / End, the
eight tabs, the second pick (merge or swap), actions with the original's
reasons, the amount picker, sorts and details, by pad (the original's
controls exactly) or by mouse. The bag, the container and the saved card
are the original screen's byte for byte (`ui_container_smoke`).

System > Quick manual reads the game's own manual natively: the 14 topics in
a rail, the focused topic's page in a card (its title, its line, the page:
the text in the menus' fonts with each column where the game placed it, the
face-button pictographs as your device's prompts, the game's illustrations
and rules, read from the disc's `SMALL/HELPnn` files at run time), a page
row and a scroll bar. Up / Down scroll a line, Left / Right (or Square held
with Up / Down) a page, both wrapping on a press as the original does;
Start goes to the top; Circle reads, Cross steps back, Triangle closes;
Square opens the original screen. The mouse clicks topics, pages (the
chevrons) and the scroll bar and wheels a line a notch. The last topic and
each topic's line, the list's cursor memories, the world freeze and the
sounds played are the original's (`ui_manual_smoke`). Off a PlayStation pad
the illustrations' PlayStation buttons are drawn as your device's prompts
too.

System > Score is native too: your score and Risk Breaker rank, a summary of
the journey (clears, map and chests now and at best, the longest chain,
titles), then Titles, Records, Time Attack and the Bestiary (L1 / R1 switch
between them; the Bestiary's foes from the disc's `SMALL/MON.BIN`, read at
run time). The score, rank, titles and every write the original screen makes
on open come from the game's own code (MENU9's `_calculateProgress`, run
once per open); the cursor memories and sounds are the original's. Square
opens the original screen (its enemy model viewer included). Layout, sizes
and rows are `pc/assets/ui/theme.json`'s "score" group (`ui_score_smoke`).

- `pc/src/ui/menu_bridge.c` (battle builds) takes over `vs_menu_frameworkUpdateMainMenuSelection`, the
  top level, from one `#ifdef ROOD_PC` hook; `ui_shell.cpp` is the navigation
  state (ctest `ui_shell_probe`), `ui_draw.cpp` draws it on Dear ImGui's
  background draw list inside the game picture with the open fonts and the
  button prompt icons.
- Theme: `pc/assets/ui/theme.json` (colours, sizes, timings, font files;
  reloaded live; `ROOD_UI_THEME` overrides the path).
- `pc/tests/ui_menus_smoke.py`: off = the game's menu; the shell's tabs, an
  original screen (Status) and back, System > Menus (from the next open), an
  L2 shortcut (stays original), a greyed Break arts opening, closing, 16:9.
- `pc/tests/ui_ashley_smoke.py`: the Ashley summary against RAM, the live
  model (shown, turned by the stick and a drag, rebuilt after an equip, the
  heap check, the free camera), the original Status and back, the world's
  camera and freeze state given back, 16:9, a soft reset.
- `pc/tests/ui_abilities_smoke.py`: Chain / Defense assignments byte-for-byte
  equal to the original menu's, the lists and Break Arts against RAM, greyed
  arts with their reason, casting (confirm; cancel: the shell on the same
  art, while a cast from the original list returns to that list), no cast
  while the menu is still loading.
- `pc/tests/ui_magick_smoke.py`: a spell's hand-off byte-for-byte equal to
  the original Magick screen's, the schools and spells against RAM, the LV
  picker (its level kept across opens and clamped as the original's), greyed
  spells (MP, MP 0 at the open, silence) refused, cancel back to the shell
  (and to the original screen for its own casts), Teleport costs, packing
  and the teleport itself against MENU0's code.
- `pc/tests/ui_items_smoke.py`: discards (a weapon with its parts, quantity,
  discard all), every sort, moves and merges byte-for-byte equal to the
  original Items screen's, with its cursor memories (cursor memory off and
  on), Use's hand-off and completion, a cancelled target back on the item,
  keys and sigils refused, the discarded weapon's quick-swap slot cleared,
  the mouse.
- `pc/tests/ui_map_smoke.py`: persistent state (map status, cursor
  memories, HUD, scene buffer, field camera, VRAM) after the open, an area
  switch and the close, and MENU5's own statics (scene, room, camera, pan)
  after the switch and after rooms and a turn, equal to the original path's
  (by pad and by pointer); the frame's model against RAM (areas, completion
  without its write), pad and pointer limits, the area list's window, wait
  and cursor memories, paling, close (HUD, scene buffer, heap, VRAM), soft
  resets, a lost frame (MENU5's own help and list), 16:9.
- `pc/tests/ui_score_smoke.py`: the Score screen (card-safe): scoredata,
  roomFlags, the cursor memories, score and rank as the original MENU9 on
  three opens and a pad story through every section (the sounds too) and the
  close state; boundaries against a port of the rules; Square idempotent;
  every string against MENU9's statics; the Bestiary against `_monBinData`;
  the pointer at 4:3 and 16:9 (one real SDL click); theme reload and the RPC
  override.
- `pc/tests/ui_container_smoke.py`: the Container (card-safe): the bag, the
  storage, containerEmpty, the menu state and the cursor memories at
  MENUD's exit equal to the original's by pad (sorts, discard, merge /
  swap, staging, Remove / Store, the cancel warning and its revert, no
  card; each operation checked to have happened in the original), and by
  mouse for Remove, the prompts, the cancel warning and the save list (not
  its cursor memories); the saved cards byte-identical, the close, soft
  resets, presentation.
- `pc/tests/ui_data_smoke.py`: the Data screen's saves byte-for-byte equal to
  the original screen's by pad and by mouse (real SDL events), one write, the
  overwrite's No and Yes, a load's blocks equal to the original's by pad and
  by mouse (and the file read, by its play time), the error
  paths (slot 2 absent, corrupt imports, a full foreign card, an empty bank,
  writes refused, and the unformatted simulation), exits and cursor memories. Every test that
  can save runs inside `pc/tests/card_fixtures.py`'s `card_guard` (also
  `save_menu_smoke`, `ui_map_smoke`, `ui_ashley_backdrop_smoke`,
  `hud_label_solid_smoke`): the player's `pc/save` cards are hashed before
  and after (a change in another checkout's card names the games running
  there: a save made while the test ran), `ROOD_CARD1` / `ROOD_CARD2` are
  temp copies; the fixture cards are built there.

## Intro movie and XA audio (there is no CD drive)

The title's code (`pc/src/game/TITLE/TITLE.PRG/22C.c`) plays MOV/TITLE.STR (320x224 frames at 15 fps with interleaved 37.8 kHz stereo XA
audio) through one host call, `pc_movie_play`, and keeps its own timing words (the display limit, Start to skip, the stop at 4401 vsyncs):

- `pc/src/movie.c` is the host stream player. It reads the stream from the asset catalog, runs the sector clock (150 sectors a second at
  double speed, from the vsync tick), plays the audio sectors through `xa_audio.c` with the game's CD attenuation, assembles the video
  sectors into whole frames, and decodes them into a 320x224 RGB picture. The picture is shown through the presenters' 24-bit packing of a
  host surface (`pc_movie_surface`), not the game's VRAM: the game no longer loads strips or enters the 24-bit display mode. Its state
  (stream position, frames waiting, pictures) is saved with a save state, so a state taken during the movie resumes at the same frame
  with sound.
- The presenters sample the picture as an RGB texture of their own: setting `movie_filter 0 | 1` (nearest, the default, or bilinear; dev tools Graphics panel).
- `movie_scale fit` keeps the full movie in view at its original 4:3 aspect. `movie_scale fill` crops the centre to fill the game view. Both are available in the dev tools Graphics panel.
- `pc/src/str_decode.c` is the picture decoder: `DecDCTvlc2` is a label-by-label translation of Sony's MIPS (`libpress/VLC_C.s`, BS v2 and
  v3) over the table from the game's own `DecDCTvlcBuild` (`libpress/BUILD.c`, compiled natively), and `pc_str_decode_picture` is the
  MDEC chip's arithmetic (dequantisation, integer IDCT, YCbCr to 24-bit RGB; psx-spx).
- There is no emulated CD drive (`cd_drive.c`, the libds commands and ready callbacks were removed 2026-12-05). Ordinary file loads are
  synchronous (`pc_asset_read`); a stream asset's sectors are `pc_asset_stream_sector(asset, index, out)` (2336 bytes: subheader, data).
- `pc/src/xa_audio.c` plays the ending's music itself (`pc_xa_stream_start/stop`, a 75-sectors-a-second clock from the vsync tick;
  `vs_main_streamXa(VS_ENDING_XA_ASSET, volume)` keeps the game's own timing words around it), decodes XA-ADPCM sectors (file 1, channel 0),
  applies the CdMix attenuators, resamples to 44.1 kHz and feeds the software SPU's CD-audio input, which applies the CD volume and enable bits the game
  sets. The movie's audio track keeps playing under the title menu until the game stops the stream, as on the PS1. The decoder matches
  ffmpeg's `adpcm_xa` sample for sample, and the frames matched ffmpeg's `psxstr` decoding at about 49-50 dB PSNR (rounding).
`python3 pc/tests/movie_smoke.py` plays the movie headless: 24-bit frames
advancing at 15 fps, XA audio in the recorded output, Start to the title and
New Game after the stream stops. `Game.launch(movies=True)` (or `rood_rpc.py
launch --movies`) plays it; the other tests skip it.

## Renderer and developer overlay

The platform layer is SDL 3 (`pc/src/boot_window.c`, `boot_gamepad.c`,
`audio_output.c`, `gl_present.c`, `dev_overlay.cpp`). SDL uses native Wayland
where the compositor supports it well (it needs the fifo-v1 protocol for
dependable presentation, e.g. GNOME 48 and later) and X11 otherwise, including
XWayland; `SDL_VIDEO_DRIVER=wayland` or `x11` chooses explicitly. If OpenGL is
not available on Wayland (the 32-bit NVIDIA driver cannot create EGL window
surfaces there), the game reopens on XWayland rather than a software surface,
which Wayland cannot show without OpenGL either. Installing the `:i386` Wayland
libraries alongside an amd64 `libdecor-0-0` from a PPA can make apt remove
desktop packages (multiarch versions must match): check apt's removal list. Window and mouse
coordinates are pixels on both. The window opens at the largest 4:3 size within
two thirds of the primary display's height (1440 x 1080 on a 4K screen, at least
960 x 720); `ROOD_WINDOW=WIDTHxHEIGHT` sets it, and `ROOD_UI_SCALE` sizes the
overlay (by default the desktop's content scale). Closing the window exits.
The frame loop paces itself to 59.94 Hz deadlines (`--fast` runs unpaced), with
swap interval 0. Sound goes to SDL's audio output (PipeWire, PulseAudio or ALSA)
at 44.1 kHz stereo, run by an audio thread of its own that keeps `audio_latency_ms`
(default 50) of sound queued ahead of the device, whatever the game's frames do;
`ROOD_AUDIO=none` is silent and `ROOD_AUDIO=wav:PATH` records instead, and those
(and a machine without an audio device) clock the sound by the game's fields on
the game thread, so a headless run stays deterministic.
The game's sound driver writes the SPU's registers itself (`pc/src/audio_spu.cpp`
mirrors them into the software SPU); key on/off writes apply at once, as they do
on the chip. The host feeder (`pc/src/sound_stream.c`) uploads item and effect
sounds into two alternating SPU RAM buffers. The ADPCM decoder reports a
buffer read and the feeder services it after that render slice. RPC `spu`
reports the voices keyed and sounding, reverb, and the feeder's next block
and remaining bytes. `pc/tests/heal_audio_smoke.py` checks that a Cure Root
stream refills and terminates without leaving a repeating phrase.
`pc/tests/sound_stream_smoke.py` checks PCM after rewind and process restart
and exercises the driver's explicit stream stop command.

The window uses an OpenGL 4.6 core context, or 3.3 core where 4.6 is not
offered (`pc/src/gl_present.c`; SDL loads libGL or libEGL at run time and
resolves the entry points in `gl_api.h`). There is no software presenter
(the CPU rasterizer and its 640 x 480 surface were retired in T5-6, `pc/docs/plans/2026-11-17-vram.md`):
without Vulkan or OpenGL the game does not start (`ROOD_RENDERER=null` runs it without pixels). The
renderer (`pc/src/gpu_hw.c`) draws every primitive, fill, VRAM
copy and upload into a VRAM render target at `ROOD_SCALE` times native
resolution (1-8, default 4; 0 is 1). The game's VRAM array holds what transfers wrote, plus what the target's
picture was read back into it where a game read needs it (StoreImage of a drawn area, a sprite sampling the frame, screenshots);
textures are decoded from the renderer's own VRAM copy in the shader and re-uploaded
per 64x256 tile only when it changed. Colors keep
8-bit precision, the four semi-transparency modes map to GL blending (opaque
and translucent texels in separate passes), and the window is resizable with
4:3, stretch or integer-scale presentation and nearest or bilinear filtering.
Not yet mirrored: mask-bit testing (reported once if a game path uses it).
24-bit display mode (the intro movie) is presented from native VRAM.

Widescreen (`ROOD_WIDESCREEN=1`, the overlay checkbox or RPC `graphics`) is
16:9 Hor+: the GTE compresses projected X by 3/4 about the screen centre, so the
game's own screen-bounds culling admits the wider view, and the frame is shown
at 16:9. 2D primitives keep their 4:3 shape: the GTE logs every screen position
it projects, and the hardware rasterizer compresses primitives whose vertices
were not projected (HUD, menus, sprites) about the drawing area's centre. 2D
elements therefore sit within the central 4:3 area. 2D that stands for the
whole screen draws over the full 16:9 view instead (`pc_hw_set_bounds` in
`gpu_hw.c`): primitives spanning the screen's width (fades, flashes, the
battle-mode message bar), untextured shapes reaching well past its top or
bottom (wipes), full-height sprites at its edges (the map's background picture)
and screen copies (textures sampling the frame buffer where they draw: the
map's rippling transition, menu backgrounds). In widescreen the frame buffers
are read back from the hardware target when the game samples or reads them, so
such copies hold the widescreen picture. `ROOD_WIDESCREEN_DEBUG=1` logs them;
`ROOD_WIDESCREEN_COVER=0` compresses them as before (comparisons;
`pc/tests/widescreen_smoke.py`).

The layout of the rest (`ROOD_WIDESCREEN_LAYOUT=0` or RPC `graphics
widescreen_layout` turns it off for comparisons): menus stay laid out for
the 4:3 middle, but untextured shapes reaching one edge of the screen (menu
rows, title bars such as COMMAND or MAP / Wine Cellar, the RISK bar)
stretch to that edge of the view; compressed 2D is clipped to the
compressed drawing area, so what the game parks beyond the screen's edges
stays hidden; 2D whose vertices the GTE projected this frame (the map
screen's rooms, effects drawn as packets) is not compressed a second time
(the GTE keeps logging projections in widescreen for this). That log only
knows pixels, so screen furniture never counts as projected: the battle
code links its menus and HUD in the ordering table's slots in front of the
scene's (the scratchpad's OT pointer, `ot + 18`), and a primitive there is
2D however its vertices fall (`boot_runtime.c` `ot_front`; with the menu's
Ashley on screen, menu lines and bars landing on his vertices were drawn
uncompressed: stat bars came apart and header bands left slivers beside the
screen; a battle number's digit landing on an enemy's vertices jumped about
180 pixels aside for that frame). RPC `render_stats` `narrowed_triangles` counts what was drawn as
projected (`pc/tests/narrowed_2d_smoke.py`). 2D the game
places at a projected point (damage numbers, ability and timing labels over
characters, target lines, icons over actors, the map screen's room icons)
uses the original projection scale, so after compression it sits on
the narrowed 3D. The map converts marker positions with `pc_view_overlay_x`. 2D the game computes from narrowed projections itself (the
area-targeting floor fill around a spell's target, one semi-transparent line
per scanline, `pc/src/map_view.c`) is marked so (`PC_ANCHOR_PROJECTED`) and
drawn where it is: by the log alone only the rows whose ends happened to land
on a projected point stayed narrowed, the rest were compressed, so the fill
was squeezed and its narrowed rows stuck out as bands to the view's sides.
Screen furniture at the edges is anchored by packet ranges
from the game code (`PC_ANCHOR_PACKETS`): the status display and the
timing/chain labels beside it at the left, BATTLE MODE at the right, the map
screen's controls help and compass at the left. A still that covers the
screen (the idle cutscene's VKP Headquarters) is magnified to fill the view
in its proportions (`PC_ANCHOR_FILL`; its top and bottom eighths fall
outside). What a menu screen slides in from the screen's edges (its picture's
label, tabs and rows, drawn between the framework's `vs_mainMenu_exec` and each
row's `vs_battle_renderMenuItem` while it slides) is `PC_ANCHOR_SLIDE`: compressed
like the other 2D but clipped to the whole view, so it travels in from the view's
own edge to its place in the 4:3 screen, where the original's clip made it appear
from nothing a fifth of the view in (setting `menu_slide`, on; 0 is the original's
clipped slide; `pc/tests/menu_open_slide_smoke.py`). The fade of a menu list's top and bottom rows
(the rows that show the list goes on) is the game's twelve one-pixel lines, each a step darker, and
at a higher internal resolution each line is a band of one colour with the background showing
through. With the setting `menu_end_fade` (0..1, default 1; `menu_end_fade_length`, the lines the
fade takes, default 12) the row is drawn whole, as a plain row, and its opacity runs down it, from
whole at the list's side to `1 - strength` at its outer edge: `pc_frame_fade_extent` marks the
row's items, `PC_ITEM_FADE`, and the hardware path (gpu_hw.c `edge_fade_at`) gives each vertex its
own opacity (a smooth varying, `v_fade`). 0 draws the game's own lines. The dev panel's sliders; RPC
`settings {apply: "menu_end_fade 0.5"}`; `pc/tests/menu_end_fade_smoke.py`.
A picture the game loads straight into the frame buffer (the title
screen and its copyright, submitted with their picture roles)
is drawn compressed like the 2D over it; StoreImage
reads back only what native VRAM lacks (native 3D), so the CPU's own 2D
round trips stay 4:3; a texture sampling the frame being drawn (the
memory-card screens' text box) reads the target back first. Movie frames
(24-bit) are pillarboxed. RPC `graphics widescreen_trace` (N ordering
tables) logs every 2D primitive and how it was placed.

What the sides show. Nothing the game projects is culled to the 4:3 frame:
the room renderer tests polygons against the screen in narrowed X (the whole
16:9 view) and otherwise only by depth (the near clip, which is a depth, not
a side test), and characters and effects only by depth; a census of every
room polygon in the opening's and the town's cutscenes found none left out
for lying beyond the 4:3 sides. Where a 16:9 side shows a set that stops
(a wall or the water ending in a diagonal edge, black or sky beyond), the
modelled room ends there: the PS1 camera simply never looked that way.
Some of the 3D view is 2D, though, placed by the game in 4:3 screen space:
the sky panorama of outdoor scenes (32x32 tiles of a 1024-wide picture
scrolled with the camera, BATTLE `vs_field_drawRoomBackgroundTiles`; the opening's view of the
manor) and the weather particles (Snowfly Forest's floating motes, snow and
falling glints, `146C.c` `vs_effects_drawRisingEmberParticles`..`vs_effects_drawScreenWeatherParticles`). These were
compressed into the 4:3 middle and clipped there; now the panorama and the
snow draw compressed like the narrowed 3D but clipped to the whole view
(`PC_ANCHOR_SCENE`), the game draws the panorama's tiles and accepts the
particles as far past the 4:3 sides as the view reaches
(`PC_WIDESCREEN_MARGIN`, `SKY_LEFT`/`SKY_RIGHT`, `WEATHER_LEFT`/`WEATHER_RIGHT`,
all `ROOD_PC` and widescreen only), and the screen-space motes are drawn over
the whole view (`PC_ANCHOR_COVER`). (The rain is projected lines and already
covered the view. Particles past the 4:3 sides now count as on screen, so in
widescreen their motion and the random numbers they draw follow the wider
view, as the rain's always did; 4:3 is unchanged.) `ROOD_WIDESCREEN_SCENE=0` or RPC `graphics
widescreen_scene` turns this off for comparisons
(`pc/tests/widescreen_scene_smoke.py`).

The fill rule for the sides: they show what the game draws there and nothing
else. Where no geometry reaches, that is the game's own background: the
sky it draws behind outdoor scenes (the panorama, or the gradient sky dome
of the town's cutscenes, both the game's) and otherwise the frame's clear
colour (black, or a room's fog colour such as Snowfly Forest's grey), as on
the PS1 wherever its set ends inside the 4:3 frame. The renderer's own sky
radiance (Sun and sky, below) lights surfaces and the haze; it never paints
pixels where nothing is drawn, so the sides are never filled with it.

The field never clears its frame buffer (`PutDrawEnv` with `isbg` 0): its
clear is the background sphere (a `PC_ITEM_SKY` item that the renderer builds into the
dome's 64 triangles, a flat backdrop or the panorama's tiles: `pc/src/sky_native.inc`; tunable with `sky_dome_scale` and `sky_dome_lift`), a gradient about the camera
(black indoors, a room's fog or sky colours elsewhere) drawn as 2D behind the
set, radius about 410 screen pixels, so it covers any view. In widescreen
its triangles are kept as far past the 4:3 sides as the view reaches and
drawn as `PC_ANCHOR_SCENE` 2D (a polygon in a scene range never counts as
screen-covering; a screen-wide rectangle there, the black tile behind the
panorama, still does). Before, it was culled at the 4:3 sides and drawn
compressed into the middle, its triangles reaching past the top or bottom
uncompressed: where no set reached, mostly in the 16:9 sides, pixels were
never drawn and kept the picture drawn there two frames before, so rain
streaks piled up and edges smeared as the camera moved ("trails"; also with
interpolation, which starts from that frame). Diagnostic:
`ROOD_UNDRAWN_DEBUG=1` or RPC `graphics undrawn_debug` fills each new drawing
area magenta in the hardware target first, so any pixel a frame does not
draw shows magenta (the field draws everything; menus over a held picture
show magenta by design). `pc/tests/widescreen_undrawn_smoke.py` checks the
opening at 16:9 with it; `graphics widescreen_scene` off is its control.

`SetDispMask(0)` shows black until `SetDispMask(1)`, as on the PS1 (it
blanks the display while the game loads, e.g. skipping the idle cutscene);
`ROOD_DISPLAY_MASK=0` ignores it, RPC `status` reports `display_masked`.

The same log stores each projected vertex's GTE view depth (SZ), so 3D
primitives carry depth into the hardware path: the target has a depth buffer
written in the game's draw order (never tested; the PS1 sorts back to front),
with 2D/UI at depth 0 and cleared areas at far. This is the input for post
effects (depth of field, fog, ambient occlusion, lighting). With depth known,
textures can also be mapped perspective-correct instead of the PS1's affine
mapping (on by default; `ROOD_PERSPECTIVE=0` turns it off). The overlay and RPC `graphics` (`perspective`,
`show_depth`) toggle both; the depth view shows far as black, UI as magenta
and 3D as grey (near is brighter).

Native room geometry (on by default; `ROOD_NATIVE_ROOM=0`, the editor's Graphics
checkbox or RPC `graphics native_room` switch it) draws the room from meshes built once per room
(`pc/src/room_native.c` through the render API in `pc/src/render.h`) instead of
reconstructing it from packets: exact per-pixel depth and normals, real
near-plane clipping, the PS1's per-polygon rules (back faces, ordering-table
range, distance UV halving) and the game's group visibility and cutaways.
The PS1's distance UV halving (far polygons use the half-size texture on the
page before) is off by default so textures stay crisp at any distance;
settings key `room_texture_lod 1` (or the Graphics checkbox "PS1 half-size
textures in the distance") restores it. Native lists
place vertices smoothly by default (sub-unit positions end to end, the camera built without the game's whole-unit
arithmetic, room groups at their exact positions): characters, rooms and the camera no longer wobble by whole view
units as they move. Settings key `vertex_snap 1` (env `ROOD_VERTEX_SNAP=1`, RPC `graphics vertex_snap`, Diagnostics
checkbox "PS1 vertex snapping") restores the PS1's snapped positions. The
list is drawn at its place in the ordering table and hides the packets drawn
after it where they are behind it. Semi-transparent room polygons stay
packets; `2` also stops building the opaque room packets for the CPU's
reference VRAM (less CPU, but StoreImage readers then miss the room). RPC
`render_stats` and the Diagnostics tab count native and packet submissions.
Design notes: `pc/docs/Native_Rendering.md`.

### Post-processing

An Unreal-style post stack works on the 3D picture before the 2D/UI and the
overlay: depth of field (focus on the camera's subject: Ashley in the field,
the actor a battle action's camera turns to, such as an enemy casting across
the room, and the target while targeting; never the depth under a wall in
front; a softer foreground so walls in front become a veil), tilt-shift,
depth fog, and in
a grade pass sharpen, chromatic aberration, exposure (manual or auto),
bloom (Gaussian on both renderers, an FFT convolution with our own lens
kernel on Vulkan), white balance, colour grading (Unreal's ColorCorrect per
shadows / midtones / highlights), vignette, tonemappers (none, ACES, AgX,
filmic, Reinhard, neutral), a `.cube` LUT and film grain. **Everything is
off by default** (the picture is the original, bit for bit); the 2D/UI and
movies are never touched. Depth of field and tilt-shift run only in field
play with Ashley present: never on the title, in attract demos, in menus or
in cutscenes (an event script running), unless a cutscene profile asks.
Room transitions fade the finished, lit picture (the game's full-screen
fade quad is applied after lighting and post-processing, not as 2D over an
unlit picture).

Settings are layered profiles (Unreal's per-field overrides): presets
(`pc/assets/post`: cinematic, film, clean modern; yours in `pc/user/post`),
your gameplay and cutscene values, and per room the lighting packs' `post
room` / `post cutscene` / `post event.<id>` items; they blend on room and
context changes. Details > Post-processing edits every layer; RPC `post`
drives it; RPC `graphics` `post` (bit 0 DoF, 1 tilt-shift, 2 fog) still sets
the gameplay values. Fields, order, the data model (including per-cutscene
profiles later) and costs: [docs/Post_Processing.md](docs/Post_Processing.md).

Depth of field's focus (`post_dof_focus`): `subject` (the default, "Camera
subject"), `ashley`, `centre`, `manual`, `cursor`. The camera subject is read
from the game's own state: in the field the camera follows Ashley, so it is
exactly `ashley`; from a battle action's wind-up (`_cameraMode` 4 to 10) the
subject is the action's performer, the actor the game's action camera turns
to (an enemy's wind-up and cast, Ashley's chain, a counter), until the
camera's return; while targeting it is the targeted actor (the body part the
camera turns to). Which situation follows whom is data, the post fields
`dof_subject_others` (an enemy's action: `actor`, `target`, `look_at`,
`ashley`), `dof_subject_ashley` (Ashley's action, the same choices),
`dof_subject_keep_ashley` (an enemy's action aimed at Ashley keeps him; off), `dof_subject_hold_ashley` (a handover to a zone that holds him keeps him sharp on the way; on)
and `dof_subject_targeting` (`target`, `ashley`), so presets, rooms and the
user can change them (`post_dof_subject_*` in the settings). The focus eases
to a new subject over `dof_subject_speed` seconds (0.4), and falls back to
Ashley whenever the subject is unknown. RPC `post` reports it: `subject`
{`kind`, `why`, `actor`, `depth` (GTE SZ), `fallback`, `pulling`, `state`,
`mode`, `performer`, `action_target`}, `focus` the focal depth used.

| Key | Default | Meaning |
| --- | --- | --- |
| `post_stack` | 1 | master switch (0: every post effect off whatever the profiles say) |
| `post_preset`, `post_cutscene_preset` | none | the gameplay / cutscene preset (`cinematic`, `film`, `clean_modern`, or yours) |
| `post_<field>`, `post_cutscene_<field>` | (unset) | your gameplay / cutscene values (`post_exposure 0.5`, `post_tonemapper agx`, ...; fields in docs/Post_Processing.md) |
| `post_blend_time` | 1 | seconds profiles blend over on room and gameplay/cutscene changes |
| `post_bloom_fft_size` | 512 | the convolution bloom's FFT size (256 or 512) |

### Anti-aliasing

Graphics > Lighting quality > Display (not part of the lighting presets),
the settings key `aa` and RPC `graphics` `aa` choose the methods, written as
one value joined by `+` (`pc/src/antialias.c`); every one works on Vulkan and
OpenGL. None of them filters textures: the PS1's texels stay one nearest
texel per pixel (TAA is not implemented yet).

| `aa` word | What it does |
| --- | --- |
| `off` | nothing |
| `fxaa` | FXAA on the lit image (the default, as before): cheap, but it smooths any contrast, texel steps and the HUD included |
| `smaa` | SMAA 1x (the reference shader, `pc/third_party/smaa`) on the lit image, with its colour edges kept only where the geometry breaks (`aa_geometry_edges`, on): texels inside a surface and 2D/UI pixels never blend |
| `msaa2`, `msaa4`, `msaa8` | multisampled 3D: rooms, characters, effects meshes (and 3D packets) get coverage anti-aliasing; still one shading sample per pixel |
| `ssaa`, `ssaa1.5` ... `ssaa4` | supersampling: the internal resolution raised to factor x the view (up to 8x), the lit image drawn at that resolution and filtered down (`aa_downsample`) |

A post-process filter combines with MSAA and supersampling, e.g. `msaa4+smaa`.
Old settings files' `antialiasing 1/0` still load (FXAA/off); RPC `aa`
true/false still means FXAA/off.

**MSAA** (`gpu_hw.c` "MSAA", `vk_hw.c`, `ms_resolve.glsl`): the VRAM target
stays single-sampled, so everything that reads VRAM (StoreImage, screen
copies, the replay copy for interpolation, picking, the path tracer) is
unchanged. The 3D is drawn into multisampled twins of the target over one
drawing area at a time: the first native list in an area loads the target
there into every sample; native lists, their translucent markers, and the
fills and packets inside the area then draw into the twins, 2D with every
sample at the pixel centre (`VK_EXT_sample_locations`; OpenGL:
`GL_MULTISAMPLE` off), so the HUD and text are bit-identical; anything else
that touches the area (VRAM copies and uploads, readers, the replay copy,
presenting) first resolves it. Sample shading is off and the 3D varyings are
`centroid`: coverage is multisampled, texels are not. The resolve averages
the colour (the anti-aliased picture with the game's baked light) and keeps
one representative surface per pixel for the G-buffer the present pass
lights from (the surface most samples agree on, among lit ones; albedo
summed over the lit samples, so dynamic light fades with their coverage):
lighting stays at pixel rate and is right on interior pixels and on
silhouettes against the void or the HUD; where two lit surfaces share a
pixel, its dynamic light is the main surface's (the averaged colour and
albedo still blend). The native surfaces' depth that shaders read
(occlusion, object lists' second pass) stays single-sampled (sample 0).
Interpolated frames are drawn the same way into the replay target. The
twins cover the target from (0, 0) past the drawing area (about 2560 x 1024
at 4x: 0.25 GB at 4 samples); at most 1 GiB, fewer samples past that. RPC
`graphics` reports `msaa_active` (samples the 3D was last drawn with) and
`msaa_max`. Polygon seams inside a surface are edges to MSAA too: where two
polygons' textures meet, the seam's pixels blend them.

**SMAA** runs on the lit image before the depth of field (as does FXAA now;
alpha, the blur radius, passes through), at the view's size or, with
supersampling, the internal resolution.

**Supersampling**: `pc_hw_supersample` raises the internal resolution to
`ceil(factor x view height / display height)`, at most 8 (the setting
`internal_resolution` stays as chosen; `scale_setting` in RPC `graphics`),
and the present pass then lights the display area at the internal
resolution and filters it to the view (`downsample.glsl`): `aa_downsample`
`area` (default: an exact box over the destination pixel's footprint),
`lanczos` (Lanczos-3, clamped to the pixels underneath against ringing) or
`bilinear`. The 8x cap limits it: at 1440 x 1080 `ssaa2` gets 1.78x per
axis, at 4K (2160 lines) the cap is below the view and supersampling does
nothing. The older Graphics `Filter` (Box) only averages the target's colour
under each window pixel, lighting one texel.

Cost and pictures per method: `pc/tools/aa_bench.py` (RPC `perf` with Vulkan
GPU sections, and the same frame redrawn under each mode, RPC `redraw`);
`pc/tests/aa_smoke.py` checks every method.

GPU time each method adds (ms per frame, Vulkan GPU sections, save room with
a light, internal resolution 4x; "4K" is a 3840 x 2160 window, a 2880 x
2160 view):

| Method | RTX PRO 6000, 1440 x 1080 | RTX PRO 6000, 4K | Intel Arc iGPU (ARL), 1440 x 1080 | Intel, 4K |
| --- | --- | --- | --- | --- |
| `fxaa` | 0.035 | 0.10 | 1.3 | 6.0 |
| `smaa` | 0.036 | 0.09 | 1.6 | 9.7 |
| `msaa2` | 0.10 | 0.11 | 5.2 | 8.0 |
| `msaa4` | 0.12 | 0.10 | 9.1 | 10.4 |
| `msaa8` | 0.13 | 0.13 | 19 | 16 |
| `msaa4+smaa` | 0.15 | 0.18 | 10.6 | 14 |
| `ssaa1.5`, `ssaa2` (8x: 1.78x per axis) | 0.27 | - (the 8x cap is below 4K) | 21 | - |

MSAA's share on the RTX: loading the twins 0.025, copies of the surfaces'
depth 0.05, their single-sampled copy 0.012, the resolve 0.027 (8x: 0.046);
on the iGPU each is 1-2 ms at 4x (it pays for multisampled bandwidth). On
OpenGL (RTX) the methods cost about the same as on Vulkan; OpenGL on the
Intel iGPU, which also keeps the single-sampled surfaces in step after each
object list, takes 25-40 ms for MSAA (not recommended there).

Defaults: the built-in value (and tests) stay `fxaa`. A first run with a
settings file (`pc/run-game.sh`) picks for the GPU: `msaa4+smaa` on a
discrete GPU (edges smooth, texels and HUD exact, ~0.15 ms on the RTX),
`smaa` on an integrated one (FXAA's cost, but texels stay crisp); a
settings file that has `aa` (or the older `antialiasing`) keeps it.
`ROOD_AA=...` overrides both. These are Display settings, independent of
the lighting presets; per preset the sensible picks are: Original/Low
`smaa`, Medium `smaa` (iGPU) or `msaa4+smaa`, High/Ultra `msaa4+smaa`
(`msaa8+smaa` on fast GPUs, `ssaa2` only for screenshots below 4K).

| Key | Default | Meaning |
| --- | --- | --- |
| `aa` | `fxaa` (first run: per GPU) | the methods (above) |
| `aa_downsample` | `area` | supersampling's filter: `area`, `lanczos`, `bilinear` |
| `aa_geometry_edges` (RPC only) | true | SMAA's edges only where the geometry breaks |

Escape (or F1) toggles the editor (`pc/src/dev_overlay.cpp`, Dear ImGui
vendored under `pc/third_party/imgui`, MIT), laid out like Unreal's: a menu
bar (File: Save / Reload area and settings; Edit: Undo, Redo, Delete, Undo
history; View; Help > Keyboard shortcuts; Play/Pause, Step), a one-row
toolbar over the viewport (undo and redo arrows, Move/Rotate, snapping,
view mode, Show, See into rooms, Lighting quality, Inspect, `?` for the shortcuts),
and an Outliner and a Details panel docked on the right; the game image fits
the space left. While it is open the keyboard and mouse belong to the editor (a
gamepad still plays; Dear ImGui's own SDL 3 backend, `imgui_impl_sdl3`, feeds
it). Right-drag in the view flies a free camera (WASD/QE, Shift faster; the
pointer is hidden and held in relative mouse mode meanwhile, and returns where
the drag began) that drives the game's own live rendering: vs_render_buildCameraViewMatrix builds
the view from it (RPC `editor_camera` sets or reads it); Play returns to the
game camera. The Outliner lists the room's lights and the game's glows (the
path tracer's emitters) by name ("Save point glow", "Flame (candle) #2",
"Embers #3"), with mute and solo; both show in the view (a glow's diamond sits
at its smoothed centre) and can be selected there. Each glow is one source
(a fixture's room polygons, a particle system, an object) with an id that
stays for the room visit; its position, colour and size are smoothed, so
flickering sprites no longer make it jump ([docs/Glows.md](docs/Glows.md)).
Glows come in three kinds: fixtures (candles, torches, lanterns, room
flames), magic (the save point) and transient effects (attacks, spells, hit
sparks, particles), which never cast shadows, are not listed one by one
(an "Effect glows (N active)" row) and are controlled as a kind. Per kind:
enabled, intensity, reach, cast shadows, smoothing (Details > Lighting >
Game glows by kind; room settings `glow_<fixtures|magic|effects>_<enabled|
intensity|reach|shadows|smoothing>` with project defaults; RPC `graphics`
takes the same keys). A fixture's or magic glow's overrides (enabled,
intensity, tint, size, reach) are saved with the room, by the glow's key.
**Emissive texels** (window panes, the floating blocks' magic circle, forge
coals; [docs/Emissive.md](docs/Emissive.md)): a curated catalog
(`pc/assets/emissive/catalog.json`) and your own entries (`emissive.json` in
the user lighting directory) mark parts of textures, matched by content,
that are never darkened, feed bloom and, as lights, become glows; setting
`emissive` (0..2, 0 off), Graphics > *Glowing surfaces*, Details > Emissive
(pick a texture in the view, mask, tint, strength, light; save; copy JSON for
the catalog), RPC `emissive` and `graphics emissive`. W/E pick the gizmo, I inspects, Ctrl+S saves the area;
Help > Keyboard shortcuts (or the toolbar's `?`) lists every binding, with a
search field.

**Undo and redo** (`pc/src/editor_undo.cpp`): Ctrl+Z undoes, Ctrl+Y or
Ctrl+Shift+Z redoes; Edit names the action ("Undo Move Candle 2") and lists
the history (click an entry to go back or forward to it); the toolbar has
arrows. Every editor edit is a transaction: lights and light actors (add,
place, delete, duplicate, Alt+drag copies, move, rotate, every Details
value including prefab parameter overrides, fixtures, Light fixture / Light
all fixtures, Break into lights), glow overrides and mutes, the room's
Lighting, Glows-by-kind and Atmosphere values, texture effect overrides,
room group visibility, and graphics and lighting quality settings changed
in the editor (a preset with the keys it set). A gizmo, slider or drag
field held from press to release is one transaction, a typed value one on
Enter; Escape leaves nothing. Undo puts back only what the action changed,
with the selection it had. Changes are found by comparing snapshots of the
editor's data each frame, so no edit path has to register itself. The
history is per room visit, up to 200 steps: entering another room, Reload
area or the room file changing on disk clears it (its states belong to the
room file as loaded, and Unreal likewise clears it on loading a map);
saving keeps it. Not undoable: the editor's view preferences (overlays,
snapping, See into rooms: the `editor_*` settings), prefab files (Apply to
prefab, Save as prefab, the prefab editor) and Use as the project default.
**Delete** (or Backspace) deletes the selected light(s) or light actor.

**Typing values**: a number field takes a click (without dragging; a drag
scrubs it) to type a value, a slider a double-click (or Ctrl+click); Enter
commits, Tab commits and moves to the next field, Escape cancels the edit
(the editor stays open). While a field has the keyboard no editor shortcut
fires (W/E, I, L, C, F, Delete, Ctrl+S, Ctrl+Z, RMB+WASD/QE flight) and no
key reaches the game: the overlay hands every key to the field, and the
shortcuts check Dear ImGui's `WantTextInput` (and a held item).

The viewport draws overlays over the lit picture (`pc/src/editor_overlays.cpp`;
toolbar Show, or the View menu): the room's edges (wireframe; a quad's
diagonal is not an edge) and points, and the characters' wireframes. They
follow what the view draws (groups hidden in the Outliner, black shells, the
cutaway walls and the cut to focus leave theirs out) and are depth-aware:
edges and points behind other room surfaces, or only on back faces, are
drawn dimmed (Show > Hidden lines sets how much; 0 hides them). The hidden
test casts rays against a BVH of the shown room polygons a few milliseconds
per frame, so a still view costs nothing; the overlays only draw while the
editor is open.

Moving a light snaps like Houdini or Unreal: **Grid** (the step next to it;
rotations use the rotation step), **Point** (the room point nearest the
cursor within a search radius, visible points first, the nearest to the
camera on ties), **Edge** (the nearest point on an edge; with Edge midpoints
on, its middle when near), **Surface** (the surface under the cursor, held
off it along its normal by an offset). A point or edge target wins over the
surface, which wins over the grid; holding **V** while dragging toggles point
snapping (and, without a drag, shows where a drag would snap), Ctrl inverts
grid snapping. While snapping to a point the target lights up with the
points and edges around it, brighter the nearer they are (falloff over the
highlight radius), with the snapped coordinate next to it; points and edges
appear during point/edge snap drags even with the overlays off. Shift+click
and Ctrl+click (move or add a light) land on the snapped point or edge, else
off the surface by the same offset. The snap settings (the arrow after the
toggles) hold the steps, midpoints, search and highlight radii and offset.

These switches persist with File > Save settings:

| Key | Default | Meaning |
| --- | --- | --- |
| `editor_show_lights` | 1 | light and glow icons in the view |
| `editor_wireframe`, `editor_points` | 0 | room edges / points |
| `editor_character_wireframe` | 0 | characters, weapons and props |
| `editor_occluded_opacity` | 0.25 | opacity of hidden edges and points |
| `editor_snap_show` | 1 | points and edges appear during point/edge snap drags |
| `editor_snap_grid`, `editor_snap_move`, `editor_snap_angle` | 0, 8, 15 | grid snapping and its steps (units, degrees; the snap settings offer 1-128 and 1-90) |
| `editor_snap_point`, `editor_snap_edge`, `editor_snap_midpoint`, `editor_snap_surface` | 0 | snap modes |
| `editor_snap_radius` | 14 | search radius around the cursor (pixels at UI scale 1) |
| `editor_snap_highlight` | 128 | highlight radius around a snapped point (world units) |
| `editor_snap_offset` | 64 | surface snapping's distance off the surface |
| `light_animation` | 1 | light actors' flicker and pulse (0 holds them still) |
| `environment` | 1 | the rooms' sun and sky (0: off in every room, for comparison; per room: Details > Atmosphere, "Sun and sky" below) |
| `fog` | 1 | the rooms' ground fog and fog volumes (0: off in every room, for comparison; per room: Details > Atmosphere, "Haze, ground fog, fog volumes and sun shafts" below) |
| `fog_disturb_player`, `fog_disturb_actors` | 1, 1 | interactive fog: how much Ashley and the other characters (enemies, NPCs) part interactive fog volumes (0 off; a volume's own `disturb_*` wins; "Interactive fog" below) |
| `fog_disturb_attacks`, `fog_disturb_spells` | 0, 0 | the same for weapon swings (any actor's, chain steps too) and spells/items (casting and where they land); off until tried |
| `fog_sim_budget` | 4 | the most interactive (simulated) fog volumes per room (0-4; the first ones in the room's order) |
| `fog_volume_render` | 1 | the fog volumes' own renderer (0: inside the haze as before; "Fog volumes' own renderer" below) |
| `fog_volume_resolution`, `fog_volume_steps`, `fog_volume_steps_gl` | 0.5, 48, 20 | its march image per internal pixel (Vulkan), samples per ray (Vulkan, OpenGL) |
| `fog_volume_history` | 0.06 | the least weight of a new frame in its temporal accumulation (lower: steadier, slower) |
| `fog_volume_ambient`, `fog_volume_glow`, `fog_volume_scattering`, `fog_volume_halo` | 1, 0.6, 0.5, 2 | its ambient light, the glows' light, the multiple-scattering octave, extra light near a light |
| `fog_volume_shadows` | 1 | the scene shadows the volumes' lights (Vulkan ray queries) |
| `fog_detail_wind`, `fog_detail_rise` | 1.3, 0.01 | the fog's detail noise (ground fog and volumes) drifts this many times the room's wind, and evolves in place this many noise periods a second (Details > Atmosphere > Interactive fog: all rooms; RPC `environment {detail_wind, detail_rise}`) |
| `fog_flow_cycle` | 2.5 | seconds of each cycle the interactive fog carries its detail along its flow over, cross-faded (RPC `environment {flow_cycle}`) |
| `dust` | 0 | dust motes in rooms that have them (pc/docs/Particles.md): 0 Off (the picture as before), 1 Low, 2 High; Graphics > Dust |
| `dust_low` | 0.4 | the share of each dust emitter's particles Low draws |
| `particles_glow`, `particles_lights`, `particles_glow_shadows` | 1, 2, 1 | the glows' light on particles; the strongest sources each is lit by (with a shadow ray each, and the sun); glows' light shadowed too |
| `particles_cpu_rays` | 1536 | OpenGL: the particles' shadow rays a frame (their light refreshed round-robin) |
| `editor_cutaway`, `editor_cutaway_radius` | 1, 320 | See into rooms > Cut to focus (key C) and its radius at the focus |
| `editor_cutaway_opacity` | 0.3 | share of a cut surface still drawn as a ghost, with its edges (0: a hole) |
| `editor_cutaway_auto` | 1 | cut only while room surfaces hide the focus from the camera |

### Battle range disk (the targeting sphere's floor circle)

The filled disk in the battle targeting sphere (an area spell's target, a range, the sphere at its plane) was drawn by the game from one translucent line per scanline, cut by the
collision map's 9 x 9 tiles (`vs_battle_cacheSphereTerrainRow`, `drawAreaMapScreen` in `game/battle/pc/draw_area_map_screen.zig`): wherever neighbouring tiles differ in height or flags the fill
had hard, tile-shaped holes and notches. `range_disk classic | decal` (default `decal`; Dev tools panel, Graphics: "Range disk"; settings RPC `settings` with `apply`) draws it as the circle
itself: the game hands over the circle (centre, its axes, per game frame; `pc/src/range_disk.c`) and makes no lines, and the Vulkan presenter (`scaled.frag` `range_disk_add`) paints the sheet
of the circle at the plane's height, clipped by the scene's own depth, and the floor a little above the plane (`range_disk_above` world units, fading over `range_disk_soft`, and the sheet gives way over a drop deeper than `range_disk_below`; only where it faces
up, `range_disk_up`), so a step or a kerb takes the disk too and a wall or a character's side does not. No void (nothing drawn, the black shells) is painted. The edge is coverage over
`range_disk_rim` game pixels. The strength is the game's: green, rising down the picture from `range_disk_top` (0) to `range_disk_bottom` (112 / 255) times `range_disk_color` (0 1 0). Between two
game frames the circle follows the sphere's own interpolation. OpenGL keeps the game's lines (`classic`). Test: `pc/tests/range_disk_smoke.py`.

### Cutaway walls in gameplay

Vagrant Story hides every wall that faces the camera's side of the room (a
facing mask per wall group, one bit per 45 degrees of camera yaw), whether
or not it stands in the way. In rooms that are not a simple box that leaves
black void where a far wall belongs and walls Ashley walks into without
seeing them. Graphics > Display and rendering > Cutaway walls (settings
keys below, RPC `graphics`) chooses:

| Key | Default | Meaning |
| --- | --- | --- |
| `gameplay_walls` | `original` | `original`: the game's mask, exactly as on the PS1. `smart`: a wall group the mask hides is drawn unless it stands between the camera and Ashley (or the battle target) or would be seen in front of the play area; walls fade in and out over a few frames. Black wall shells stay hidden; cutscenes and the editor's free camera keep the original |
| `gameplay_walls_ghost` | 0 | smart: walls in the way are drawn as dithered ghosts with their edges instead of left out |
| `gameplay_walls_opacity` | 0.3 | a ghost's share of pixels |
| `gameplay_walls_radius` | 64 | world units around Ashley's body a wall must keep clear of |
| `gameplay_walls_fade_out`, `gameplay_walls_fade_in` | 4, 7 | game frames a wall takes to fade out when it gets in the way, and to come back |
| `gameplay_walls_clear` | 10 | game frames a wall must stay clear of a slightly wider region before it stops counting as in the way (no flicker) |
| `occlusion` | `fade` | see-through walls (Option page Graphics, "See-through walls"; `pc/docs/Native_Rendering.md` "Occlusion"): `off`; `fade`: what stands between the camera and a subject (Ashley; in battle the target, the action's actors, enemies near him) and hides it is dithered away in a soft ellipse around the subject, eased; `fade_silhouette`: also the subject's still hidden pixels as a faint tinted silhouette; `silhouette`: silhouettes only. Both looks (it is the 3D view's); cutscenes and the editor's free camera keep the original |
| `occlusion_visibility` | 0.35 | share of a faded occluder's pixels kept at the ellipse's middle |
| `occlusion_radius`, `occlusion_aspect`, `occlusion_softness` | 96, 1.3, 0.45 | the ellipse: half width at the subject (world units, scaled with an enemy's size), height / width, share of the radius the falloff to solid takes |
| `occlusion_ease`, `occlusion_hold` | 0.2, 0.25 | seconds a fade takes in or out; seconds a subject still counts as hidden after its rays clear (no flicker at an edge) |
| `occlusion_dither` | 0 | 0: Bayer 8 x 8; 1: interleaved gradient noise (both fixed to the screen's pixels) |
| `occlusion_subjects` | 15 | bits: 1 Ashley, 2 the battle target, 4 the action's performer and target, 8 enemies within `occlusion_enemy_range` (640 world units) of Ashley in battle |
| `occlusion_props`, `occlusion_cutscenes` | 1, 0 | also fade props (object meshes that are no character; characters never fade); also during event scripts |
| `occlusion_silhouette_ashley`, `occlusion_silhouette_enemy`, `occlusion_silhouette_rim` | 0.3, 0.45, 0.6 | silhouette strength (share of the hidden pixels tinted), how much it favours the rim |
| `occlusion_tint_ashley`, `occlusion_tint_enemy` | 0.42 0.50 0.60, 0.58 0.26 0.22 | silhouette colours (cool neutral; muted rust) |

Ray tracing and lighting always use the whole room either way.
pc/docs/Native_Rendering.md "Smart walls" has the details; RPC `room_groups`
reports each group's decision (`shown`, `occluding`, `cells`).

### Battle HUD figure (Ashley's body-part figure as his model)

The figure in the battle HUD's lower left shows Ashley's five limbs (the arm on the viewer's left, the other arm, head, body, legs) tinted by each limb's condition. `hud_figure sprite | model | auto`
(default `auto`: the model when the modern menus are on, the sprites otherwise; Dev tools panel, Graphics: "HUD figure"; the in-game Options, Interface: "Battle figure"; settings RPC `settings` with
`apply`) chooses between the game's five sprites and Ashley's own model, untextured and lit by a soft key, a cool fill and a rim, each part in its condition's colour. It switches live, no restart. When it
shows, where, and each limb's condition stay the game's (`hud_bridge.c` `pc_hud_figure`); the model is drawn in place of the sprites' items, at their place in the frame, so it fades with the screen as they
do. Vulkan only (OpenGL keeps the sprites, as the range disk keeps its lines). With `sprite` the game's own drawing runs untouched.

The colours are the game's condition table (`vs_battle_limbStatusColors`, so Excellent is teal, Good green, Wounded yellow, Damaged orange, Critical crimson), with `hud_figure_saturation` and
`hud_figure_brightness`; `hud_figure_color_critical` .. `_excellent` (r g b, 0..1) override one. The model is built natively once on the game thread (`pc/src/hud_figure.c`, from his shape file and the
animation tables of the disc through `native_model`: bare body, no equipment, no actor or heap block, nothing of the world touched) in the pose `hud_figure_pose <animation> <frame>` (168 1: his
battle stance). Each bone's limb is data, `hud_figure_bones` (24 numbers for his skeleton, -1 body). `hud_figure_view` (turn and tilt in degrees, size, 1 the sprites' height), `hud_figure_offset` (game
pixels), `hud_figure_key` / `hud_figure_fill` (azimuth, elevation, strength), `hud_figure_fill_color`, `hud_figure_rim` (strength, sharpness), `hud_figure_ambient`, `hud_figure_wrap` set the look. The
triangles are lit on the CPU each frame (a few hundred) and drawn as untextured Gouraud triangles in the UI pass at the internal resolution (the window's with `internal_resolution auto`), with a
coverage edge `hud_figure_edge` pixels wide along the outline for anti-aliasing; the GPU cost is below the measurement's noise (0.05 ms at 4K). `hud_figure_outline` (game pixels, 1 by default, 0 off) draws a black outline round the silhouette like the sprites' dark one, and `hud_figure_outline_color` (r g b, 0..1) sets its colour: each outer edge is swept by a disc of that width (a quad and round end caps, with a soft rim of the coverage edge's width), drawn first under the figure so the figure's interior is untouched, and it fades with the screen exactly as the figure does (and goes with it). It scales with the HUD at any resolution; the cost is a few hundred more small triangles, below the measurement's noise. The skirt is skinned to the hips, thighs and shins together, so `hud_figure_hem` (a fraction of the model's height from the top) splits it level: the body above, the legs below. The figure takes the screen fade as the sprites do (the fade quad subtracts its amount from each channel; the model's brightest is capped at the sprites' 207 of 255, and it is not drawn at all once the fade has taken it to black): over a room change it is never lighter than the sprites by more than one fade step, and nothing of it shows on the black. Known and existing: a faint ring (at most 24/255) a few pixels outside the silhouettes, also in sprite mode on main. Tests: `pc/tests/hud_figure_smoke.py`.

### 2D / UI: MMPX and sub-pixel text

Graphics > 2D / UI (RPC `graphics`, settings keys below) chooses how 2D
textures (HUD, menus, text, talk bubbles, icons; every textured primitive
the GTE did not project and no native draw covers) reach the internal
resolution. 3D textures always keep nearest sampling. Whatever the scale,
a 2D primitive samples only the texels the PS1 does: its texels are clamped
to its UV range, and flipped sprites drawn as polygons (U or V decreasing,
such as the enemies' emote bubbles facing left) take their texels at the
pixel's corner as the PS1 does, not one past the image (`pc_hw_set_flipped_uv`).

| Key | Default | Meaning |
| --- | --- | --- |
| `ui_upscale` | `nearest` | `nearest`: the PS1's blocks (original). `mmpx`: MMPX (McGuire & Gagiu 2021), the style-preserving pixel-art magnifier: curves, diagonals and corners reconstructed, palette, transparency and one-pixel details kept exactly |
| `ui_subpixel` | 0 | text glyphs drawn where the game places them in 16.16 fixed point instead of whole pixels (even spacing while talk bubbles zoom open and shut) |
| `ui_text` | `original` | `original`: the PS1's glyphs. `font`: the game's text drawn anti-aliased from open-licensed fonts (below), at any internal resolution |
| `ui_text_overlay` | `auto` | `auto`: while the window is finer than the internal resolution, text and button icons from fonts are drawn at the window's own resolution over the picture (below); `off`: into the picture at the internal resolution |
| `ui_text_field` | `msdf` | the glyphs' distance fields: `msdf`: three channels from [msdfgen](https://github.com/Chlumsky/msdfgen) (core, `pc/third_party/msdfgen`; `pc/src/ui_msdf.cpp` turns stb_truetype's outlines into its shapes), the channels interpolated and their median taken as the distance, so a corner stays a corner at any magnification; `sdf`: one channel (stb_truetype's, a corner rounded to the field's resolution). Coverage, the CLUT ramp, the outline and the translucency are the same either way; settings key, dev tools (Text outlines), settings RPC, `ROOD_UI_TEXT_FIELD` for comparisons |
| `ui_text_layout` | `line` | with `ui_text font`: `line` sets each string the game prints (talk bubbles, menus, the information box, the memory card screens) with the font's own spacing and kerning (below); `glyph`: each glyph in the original's 12-pixel cell at the game's advance, its descenders drawn whole below the cell |
| `ui_text_bubble_align` | `centre` | with `ui_text_layout line`, talk bubbles only (menus and the information box stay left): `centre` centres each line within the original line's extent, `left` starts it where the game does |
| `ui_text_<style>_<field>` | the chosen fonts | per style (`dialogue`, `menu`, `info`, `digits`, `status`, `labels`; HUD typography below): `font` a TrueType file (relative to the repository root), `stretch` horizontal scale, `slant` added shear, `embolden` distance-field offset in em (bolder > 0), `aspect` for `digits` the least share of the font's own width/height a digit size may be condensed to (0.78; 0: any), `small_caps`, `outline` (the original is outlined), `size` (`status`, `labels`: cap height x the original's), `stroke` (outlined styles: the outline's width in PS1 pixels, 1), `tracking` (`status`, `labels`: letter spacing in em); saved only when they differ from the defaults |
| `ui_text_word_space`, `ui_text_edge_margin`, `ui_text_popup_scale` | 1.5, 0.15, 1 | line layout's space (x the font's), the PS1 pixels an outline's anti-aliased edge keeps from the box the game draws it in, the battle number popups' size |
| `ui_text_word_gap` | 3 | with `ui_text font`, line layout: the PS1 pixels of blank ink a space the game left keeps at least, whatever the words before it did (the font's capitals are wider than the game's: a long word used to eat the space after it, WEAPONQUICK SLOTS); the line is condensed after, where that runs it out of its room (`ui_text_line_slack`) |
| `ui_text_line_slack`, `ui_text_min_gap`, `ui_text_box_margin`, `ui_text_unboxed_room`, `ui_text_align_tolerance`, `ui_text_align_edge` | -1, 0.5, 1, 4, 1.5, 8 | with `ui_text font`, line layout, PS1 pixels: `line_slack` -1 lets a string end anywhere inside its own box (condensed only where it would leave it); 0 and up is the old bound, ink ending at most that far after the game's (every string left-aligned); `min_gap` the blank ink kept between neighbouring letters on every row; `box_margin` what a string's ink keeps from the edge of its window or bar; `unboxed_room` how far past the game's ink (each side) a string may reach where no box was drawn under it (talk bubbles); `align_tolerance` how far apart the gaps either side of a string in its box may be for it to count as centred; `align_edge` a string this near its box's right edge and at least as far again from the left is right-aligned |
| `ui_text_info_words`, `ui_text_info_slack`, `ui_text_info_tracking` | 1, 0.5, 0.75 | with `ui_text font`: the menus' small-capital labels (WEAPON, UNDEAD, ATTACK/STR) set as words with the font's own spacing (0: letter by letter in the game's boxes), the PS1 pixels such a word may run past the game's before it is condensed, the most PS1 pixels a gap is opened towards the game's width (below) |
| `ui_text_descender_lift` | 1 | 0..1: the HUD digits (old-style figures: 3 4 5 7 9 descend) rise together by this much of the room their deepest descender lacks below the baseline, into the room above them, so the figures keep their shape; what is still lacking is squeezed (0: squeezed only, a 5's bowl flattened) |
| `gim_text`, `gim_text_size`, `gim_text_caps` | 1, 1, 0.8 | with `ui_text font`, the pictures of text the game stores as images (GIM: the intro quote, the briefing pages, the staff cards) drawn as real text from the player's text pack (below): on/off, the words' width against the picture's line (1: as wide), the small capitals' height against the capitals' (0: none). The font, weight and spacing are the `pictures` style (`ui_text_pictures_font`, `_embolden`, `_stretch`, ...; Graphics > 2D / UI > HUD typography). A picture with no pack is drawn as the game draws it, and `ui_text original` always is |
| `gim_text_gradient` | 1 | 0..1: how much of the fill's colour variation is used (0: the fill's average colour everywhere, 1: as the fill says) |
| `gim_text_glow` | 1 | 0..5: how much of a fill's glow (below) shows: its strength times this (0: none). Also RPC key and the Graphics panel's "Glow" |
| `gim_text_fill`, `gim_text_fill_force` | none, 0 | a fill (below) for pictures, set globally: `[NAME-or-glob=]fill; ...` (an entry with no `NAME=` is for every picture; `STAFF*=` for the staff cards); used where the picture's pack has no fill, or over the pack's too with `gim_text_fill_force 1`. Also settings RPC keys, and the Graphics panel's "Pictures of text (GIM)" (Fill, "Fill wins over the pack's"); live, no restart |
| `ui_lines` | `joined` | 2D lines (GP0 0x40-0x5F: the map, the minimap, the targeting sphere, talk bubble outlines) at the internal resolution. `joined`: one PS1 pixel thick at any scale, joins closed, no light dots along outlines (below). `legacy`: the earlier one-pixel quads, for comparison |
| `ui_outline_boost` | 0 | 2D lines (and vector bubble outlines) 0-3 output pixels thicker: a bolder inked look |
| `ui_bubbles` | `original` | `original`: talk bubbles drawn from the game's packets. `vector`: each bubble the game builds drawn as one smooth shape, the emote bubbles over actors too (below) |
| `hud_figure` | `auto` | `sprite`: the battle HUD's five limb sprites; `model`: Ashley's shaded model tinted by each limb's condition (Vulkan; OpenGL keeps the sprites); `auto`: the model with `ui_menus 1`. Live. The look: `hud_figure_pose`, `_bones`, `_view`, `_offset`, `_key`, `_fill`, `_fill_color`, `_rim`, `_ambient`, `_wrap`, `_saturation`, `_brightness`, `_edge`, `_outline`, `_outline_color`, `_color_critical` .. `_color_excellent` (section "Battle HUD figure") |
| `ui_bubble_outline` | 1 | `vector`: the outline's thickness in PS1 pixels (0.25-8; the overlay offers 0.5-4) |
| `ui_scale` | 100 | Interface size: the modern menus, the claimed HUD and the battle pop-ups (percent, 100..175; the menus' layout keeps the theme's `layout_min_w` x `layout_min_h`, 720 x 405) |
| `ui_text_min` | 0 | modern menus: the smallest text, a percentage of the picture's height (0 off, up to 3; 2.2 suits a TV across the room) |
| `ui_menu_opacity` | 0.94 | modern menus: the backdrop's opacity over the game (0..1; panels scale with it); 0.94 is the theme's own |
| `ui_menu_tint` | `lea_monde` | modern menus: the backdrop and panel colour: `lea_monde` (the theme file's own colours), `classic`, `slate`, `crimson`, `verdant` or `custom` (or 0..5) |
| `ui_menu_tint_custom` | `8 7 7` | red, green and blue, 0..31 each (clamped), used when `ui_menu_tint` is `custom` |

#### Pictures of text (GIM): the text pack and the fill

The game stores some of its text as pictures (`data/GIM/*.GIM`: the intro quote JO, the briefing pages DEMO_*, the staff cards STAFF*). With `ui_text font`
and a text pack for a picture, the game leaves out the picture's words (only the pixels inside the pack's line boxes: ornaments such as the staff cards'
rule stay) and draws them as real text at the same places, whatever the resolution. The pack is the player's own and stays out of the repository
(`pc/user/gim_text/<NAME>.txt`, or the directory `ROOD_GIM_TEXT` names): it holds the game's text.

For the opening quote (`JO`) and the loading screen's NOW LOADING there is nothing to do: the build (`build_boot.py`) runs `gim_text_pack.py --generate`, which writes their
packs from your disc files into `pc/build/gim_text`, and the game reads those for any file `pc/user/gim_text` (or `ROOD_GIM_TEXT`) has no pack of, so a pack of your
own always wins, file by file. The generator writes a picture only when every line's words are checked: NOWLOADING's are the executable's own; the quote's are read by
tesseract (needed for it: the quote is left as the picture without it) and kept only if they match the checked list in `pc/tools/gim_text_verified.json` (hashes, not
the text), which also settles the letters a reading mistakes (an i for an l) and the small capitals' case. `ROOD_GIM_TEXT_GENERATED` names another directory for the
generated packs (empty: none). The other pictures (DEMO_*, STAFF*) are not generated: their words are not checked; make a pack as below.

`python3 pc/tools/gim_text_pack.py [--ocr auto|off] NAME ...` (`JO DEMO_001 STAFF*`) writes it from the player's own disc files: per image the boxes
of its lines of ink, their words (tesseract's guess when it is installed: yours to correct), and a default fill. Whatever you edit by hand wins and survives
re-runs: a line's words are kept while its box is the same, a `fill` line without `measured` is kept as written. The pack is re-read as it changes (about once
a second), so edits show without a restart.

    [1]                                       the image of the file (0: the first)
    fill linear angle=0 scope=block strength=1 measured | 0:3b1c05 0.46:72380c 0.52:d16a14 0.6:803f0e 1:542908
    line 56 23 270 33 | The body is but a vessel for the soul,      the box in the image's pixels, its words (a leading ~: ordinary case, not small capitals)

Everything in a pack is in the picture's own pixels, once: the boxes and, from them, the fills' extents. The words are drawn where the game draws the picture, through the
mapping it draws the picture with (the 320 x 240 screen compressed into the view's 4:3 area, centred, as the picture's own tiles are), so 4:3 and 16:9 differ only in that
transform and the words' size follows the picture's scale on screen; there is no per-aspect data. The words are items in the game's draw order (a one-pixel carrier sprite per line
in the ordering table, replaced by the line's glyph image as the game's own text is, with `ui_text_overlay` choosing the window's resolution or the internal one): the game's
brightness, its scanline wipes and the fades and veils it draws over a picture apply to them, with no case for any screen.

A **fill** says how the words are coloured; it is data, and the renderer has no cases for particular pictures. `type [angle=N] [scope=S] [strength=X] | stops`:
`type` is `flat` (the first stop's colour) or `linear` (a gradient; room is left for `radial`), `angle` is in degrees (0: left to right, 90: top to bottom;
default 0), `scope` is `block` (the gradient runs across all of the picture's lines together; default) or `line` (each line on its own), `strength` 0..1 is
how much of the stops' variation is used (0: their average; multiplied by `gim_text_gradient`), and the stops are `position:rrggbb` (position 0..1) in any
number, or a lone `rrggbb` for a flat fill. The measuring tool writes a flat fill when the ink's colour hardly varies across the block (the quote) and otherwise
a left-to-right `linear` one fitted (up to five stops) to the median ink colour of each column (the staff cards: a bright band through the middle), and marks it
`measured`. `gim_text_fill` (settings, RPC `gim_text_fill`, the Graphics panel) sets one for all pictures or per name or glob, below the pack's own fill or,
with `gim_text_fill_force`, over it.

A fill may carry a **glow**, a soft halo behind the words that any pack can use: `glow=rrggbb` (its colour; this alone gives radius 4), `glow_radius=N` (how far it
reaches, in the picture's pixels; the halo is the words blurred by a Gaussian whose reach, three sigma, is this) and `glow_strength=X` (0..: how bright; the halo's
alpha is `1 - exp(-4 X b)` of the colour, b the blurred coverage: a thin stroke still glows and a thick one saturates), e.g.
`fill flat glow=628cf8 glow_radius=5.5 glow_strength=0.6 | bdded5`. It is drawn as a carrier of its own below the words (the same fades and wipes apply to it) and
scaled by `gim_text_glow`; with no `glow` there is none. The measuring tool fits all three to the halo of a picture that has one.

**The loading screen** ("NOW LOADING...") is a picture in the executable, uploaded into the frame buffers with no packet to key on. `python3 pc/tools/gim_text_pack.py
NOWLOADING` measures it from `data/SLUS_010.40` (the ink's box and colour, and a glow fitted to the halo around it) into the pack `NOWLOADING.txt` (its words, "NOW
LOADING...", are written there for you); with `ui_text font` and that pack the game leaves the upload out and draws the line as carriers at the picture's place on the
screen (its centred 126 x 20 box), the halo below the words. At 16:9 the original upload is stretched across the window by the port's display of the frame buffer;
the words are not (they are drawn in the picture's own 4:3 place, in the font's proportions). Original text, or no pack, loads the picture as before.
The picture's own lettering is thin, wide capitals of a flared humanist sans (like Optima); the pack names the font that sets it: `font=FILE font_stretch=X font_embolden=EM`
in its `fill` line (the file, its sideways stretch, its weight in ems; with none the `pictures` style's font), which the tool measures for `--font FILE` (default: Marcellus,
`pc/third_party/fonts/Marcellus`, for the loading screen and the opening quote JO; the stretch makes the capitals as tall as the picture's, the weight as thick as its strokes). Any pack's fill may carry these keys.

Nothing is shipped: each region a 2D primitive samples (texture page, CLUT,
texel rectangle) is decoded from the game's own VRAM when drawn and
magnified once into an atlas (`pc/src/ui_upscale.c`): 2x per MMPX pass, so
2x, 4x or 8x for internal resolution 2, 3-4 or 5-8 (3x samples the 4x atlas),
on the GPU (Vulkan or OpenGL 4.3 compute, `pc/shaders/vulkan/ui_mmpx.comp`) or
on the CPU without compute (`ROOD_UI_UPSCALE_CPU=1` forces it). The texels are
PS1 colours (5:5:5 + semi-transparency bit, 0 transparent), and MMPX only
copies input texels, so the opaque/translucent passes and the colour key work
unchanged. Regions are cached by content; a region whose VRAM tiles nothing
wrote since is a hit without hashing, new content (a texture page rewritten,
text drawn) is magnified again. Each region is magnified clamped to its own
rectangle (sprites packed next to each other never bleed); strips a few
texels high (the title menu's waving labels) take three texels of the page
around them as context. Not magnified: regions inside a drawing area in use
(the framebuffer used as a texture) and regions whose content changes on
most frames. `ROOD_UI_DEBUG=1` reports atlas resets and bypassed regions, 2
every new region, 3 sub-pixel text. RPC `ui_upscale` reports the cache (`verify: true` reads
the atlas back and checks it against the CPU reference). The MMPX kernel is
ported from the authors' MIT-licensed reference ([THIRD_PARTY.md](../THIRD_PARTY.md)).

**Text in modern fonts (`ui_text font`).** The game keeps drawing its text
exactly as on the PS1 (which characters, where, colours, brightness
gradients, translucency, when a bubble types out or zooms); only the texels
of each glyph's box are drawn again from a font (`pc/src/ui_text.c`),
through the same 2D atlas as MMPX, whatever `ui_upscale` is (at least four
atlas texels a PS1 pixel while text or icons come from fonts, at internal
resolution 1 too). A 2D region is a glyph by its page, CLUT and texel
rectangle:

| Style | Where the game draws it | Font (`pc/third_party/fonts`) |
| --- | --- | --- |
| `dialogue` | talk bubbles: italic hand-lettered capitals, small capitals for lower case (font page (832, 0), glyphs 189-377, 12 x 12 cells, proportional advances) | Permanent Marker (Apache 2.0), slanted 0.12 |
| `menu` | menus, item and ability names, the information box (glyphs 0-188 of that page, 6-pixel fixed advance; menu rows come as 12 x 1 strips with a brightness gradient) | Asap Condensed Bold |
| `info` | wide outlined capitals: RISK ZERO, NEXT, the map screen's BACK / ROTATION / ZOOM (field UI page (768, 0) rows 76-95, found through the game's own width and position tables, kept from when the field's overlay holds them so the map screen's overlay does not lose them; also digits, : / % + - in PLAY TIME, NEXT, map percentages) | Chakra Petch Bold |
| `digits` | HUD numbers (HP, MP; old-style figures in two sizes and the small slash, row 0 of that page); the dot between current and maximum HP / MP is drawn as a disc of the original's size and place, outlined like the digits | Alegreya |
| `status` | the battle's timing and chain words (`BATTLE.PRG` `vs_battle_drawAbilityTimingResult`: TOO FAST!, FAST!, SLOW!, TOO SLOW!, COOL!, GOOD!, ...; `vs_battle_drawChainCount`: 3 CHAINS): the info style's capitals, set as whole words (below) | Chakra Petch Bold, as the labels |
| `labels` | words the game draws as images (below): HP, MP, COMMAND, MENU, INFORMATION, CAUTION, BATTLE MODE, ... | Chakra Petch Bold |

Each glyph is a signed distance field (64 pixels per em) made with stb_truetype
(from Dear ImGui), a few each frame ahead of use once the option is on (about
2 s for every style; text shown before then makes its own, a few ms each), placed on
the original glyph: the original's baseline and
cap height (measured from the game's VRAM on its H; digits on 0; small
capitals on its x), centred on the original glyph's ink, a per-style
horizontal scale. Dialogue and menu glyphs are drawn whole, their
descenders below the 12-pixel cell (up to six rows; `ui_text_layout glyph`
too: each glyph laid out in its own cell, below); the other styles' (no
descenders but the label words') stay in their boxes. The HUD's digit boxes are narrow (five texels of ink between
outlines) and old-style figures are round: fitted to the original's height
the large size (7 x 12) would be condensed to about 0.6 of the font's own
proportions (stretched tall), so each size shares one scale at which its
widest digit keeps at least `ui_text_digits_aspect` (0.78) of them; the
small size (0.9) is unchanged, the large one is drawn a little shorter.
Ink stays a pixel inside the box's edges, so neighbours at the game's
advances (5 and 6) never touch. Its coverage is mapped through the original glyph's own CLUT ramp
(index 1 up to the highest index the glyph uses; inside a one-pixel outline
of index 1 for the outlined styles), so palettes and the colour key are the
game's. Characters a font lacks and the pictographs (button symbols,
arrows, notes, stars) stay original.

**HUD typography as settings.** Every style's fields and the tunables
above are settings keys (`ui_text_status_size 1.5`,
`ui_text_labels_stroke 1`, `ui_text_edge_margin 0.2`), read from the
settings file and re-read when it changes on disk (about twice a second), so
an edit shows on the next frames without a restart; saved only where they
differ from the built-in values (`ui_text.c` `STYLE_DEFAULTS`, the
tunables' defaults). Graphics > 2D / UI > Modern fonts > HUD typography
edits any style live (a style picker, font file, size, stretch, tracking,
embolden, stroke, slant, aspect, small capitals, outlined; word space, edge
margin, popup scale). RPC `ui_text {style, <field>: value}` and
`{word_space, edge_margin, popup_scale}` set them as the settings do; the
reply reports `styles` (with `size`, `stroke`, `tracking`) and `tunables`.

**Status words.** BATTLE.PRG prints its timing words and the chain count
with `vs_battle_renderTextRawColor`: one sprite per glyph of the info style's
capitals, centred on a point, in the game's colour. Two `ROOD_PC` hooks in
`vs_battle_drawAbilityTimingResult` and `vs_battle_drawChainCount` (`PC_TEXT_STATUS`, `pc_text_status`)
hand over each call's packets; with `ui_text font` the string is set as one
word in the `status` style (the font's advances and kerning, `tracking`,
`size` grown about the cap height's middle, `stretch`, `embolden`, a `stroke`
wide outline), centred on the original glyphs' ink, and each glyph's sprite
draws its glyph's image there (`gpu_hw.c` `status_rect`), above and below
its 10-row box as the size needs. The defaults are the HUD labels' (HP, MP,
RISK): Chakra Petch Bold at stretch 1.26 with the one-pixel outline, rather
than each letter squeezed into its own narrow cell. The game pads two-word
phrases with narrow blanks (three between WELL and TIMED!): a run of them is
one space of the font's (`ui_text_word_space`), so RIGHT ON! reads as one
phrase; a phrase wider than the game's, centred on it, is moved only as far
as it takes to stay on the 320-pixel screen with its outline (WELL TIMED!
starts at x 5; 16:9 anchors the HUD at the window's edges, so the same
holds there; rood.hud's modern drawing does the same, `look.words.margin`).
Colours, brightness, places, timing and the slide in and out stay the
game's. RPC `ui_text`
reports `status` (each word laid out lately: its text, the first glyph's
place, the laid-out and original ink extents) and `status_glyphs`.

**Small-capital words.** The same printer sets the menus' small-capital
labels and headings (the equip screen's WEAPON ... ACCESSORY, the weapon
list's HUMAN ... EVIL, RANGE, ATTACK/STR, ORG/EQP) at the original font's
own widths, so the font's letters, each centred in its own narrow box,
spaced unevenly (UN DEAD, DR AGON, ACCESSO RY). With `ui_text font` and
`ui_text_info_words 1` (the default, either `ui_text_layout`) each call's
string is set as one word in the `info` style, as the status words are:
found from any of its sprites through its packets in guest RAM (a texture
page packet, then one linked 5-word sprite per character: no hook), set
with the font's advances and kerning, condensed where it would run more
than `ui_text_info_slack` (0.5 PS1 pixels) past the game's ink, opened by
up to `ui_text_info_tracking` (0.75) a gap where it is narrower, and
centred on the game's ink, so the word keeps the game's place and width.
Strings another printer draws stay glyph by glyph. RPC `ui_text {lines}`
adds `words` (each letter's laid-out ink across, the font's own and glyph
by glyph's) and `ui_text` reports `word_glyphs`.

**Nothing cut at a box's edges.** The 2D path replaces only the texels of
the box the game draws (a label's word, a glyph's cell, a popup's quad), so
outlined text (labels, the info style, digits, the buff and stat popups:
STR -up, Paralysis, STR +1, WEAPON HUMAN +1) is fitted with its outline and
that outline's anti-aliased edge inside it: the ink keeps `stroke` +
`ui_text_edge_margin` (0.15 PS1 pixels; + the embolden's growth) from the
box's edges, condensed (or, at the top, smaller) where the room is less; a
label's room is its box within the texels drawn, a popup digit's the
8-pixel quad it is drawn in. `ui_text_smoke.py` renders every popup region
alone and requires no ink in its outermost columns and rows.

**Anti-aliased at any resolution.** The atlas does not hold a glyph's
colours but its *distance texels* (`pc/src/ui_text.h`): the signed distance
to the glyph's edge in PS1 pixels and how to colour it (the original's CLUT
ramp, the outlined styles' index 1 outline, a label's two colours, a button
icon's own colour). The 2D shaders (`pc/shaders/vulkan/text_dist.glsl`,
shared by OpenGL and Vulkan) sample the distance bilinearly and draw the
edge one pixel wide wherever it lands, coverage blended over what is behind
(an opaque texel "over", a translucent one by its PS1 mode scaled by the
coverage; the mask bit kept): text batches (`gpu_hw.c` `BLEND_TEXT`) draw
their solid pixels' G-buffer and depth as UI as 2D does, then their colour.
Talk bubbles zooming, laid-out lines between pixels and the 1x picture all
stay smooth.

**Battle popups.** The numbers that pop up over Ashley and enemies (damage
white, heal green, MP magenta and cyan: `BATTLE.PRG` `vs_battle_drawActorValueLabel`) draw
the HUD's large digits as 8 x 12 quads, a column wider than the HUD's
sprites; `ui_text font` recognises those quads as the same digits (a stat
change's `-`, drawn 8 wide beside its word, as the info style's), so they
come from the digits font with the HUD's outline, in the popup's own colour,
with the game's bounce, rise, places and timing (only the glyphs change).
`MISS` is the info style's letters already. RPC `ui_text` reports
`popups_drawn` (the characters popups took from the font), `popup_glyphs`
(how many primitives asked) and `popups` (the digits the newest frame drew
and where, whichever `ui_text`); `forget_signs` starts them again
(`pc/tests/damage_numbers_smoke.py`). **UI text scale:** one factor,
`pc_ui_text_scale()` in `ui_text.c` (1: the original size), is where a
future text-size setting goes; RPC `ui_text {scale}` (0.25-4, not saved)
sets it for tests. With `ui_text font` it draws the popups (numbers with a
stat change's sign and word, and `MISS`) that much larger about their
middle: the popup's pieces follow one another in the ordering table, so
where its first piece is drawn the rest give its extent (`boot_gpu_polygons.inc`,
`pc_ui_text_popup_place`).

**At the window's resolution (`ui_text_overlay auto`).** Drawn into the
picture, text is as fine as the internal resolution, and a window larger than
that scales the picture up again (4x internal in a window six times the
PS1's: each pixel a pixel and a half, nearest). So while the window is finer
than the target, text and icon batches are held back and the presenters
draw them at the window's own resolution over the finished picture, before
the brightness curve (`pc_hw_text_overlay`, GL and Vulkan, `pc/shaders/vulkan/text_overlay.*`).
The game's drawing order is kept: a held-back triangle is drawn into the
picture ("baked", recorded with the frame where it is drawn) as soon as
anything else would draw where it is (a primitive, a fill, an upload or
copy, a native draw list) or read that area (a copy's source, a readback);
one nothing came near is still on top of the picture at the end of the
frame, so drawing it last, finer, is the same picture. Fades and anything
the game draws over text therefore show the text at the internal resolution
for those frames. Interpolated images draw the held-back text of the frame
they show; redraws of a recorded frame (RPC `ui_upscale redraw`) and dumps
of the target (`gpu_dump`) include it. RPC `ui_text` reports `overlay`
(triangles held now, -1 when not holding; baked and presented counts; the
presented view).

**Text fading out (text boxes without a bubble).** Narration and other text
with no box (text box type 0) fades out when it closes, and type 6 boxes
draw their text that way all the time: the PS1 reads the box's rectangle of
the frame buffer back, blends the glyphs into it on the CPU at the fading
alpha and uploads it again (BATTLE `_renderTextImmediate`). With the
hardware renderers that frame buffer is the PS1-resolution copy, so the
upload put a pixelated rectangle of an older picture over the scene with
the old text faintly inside in the PS1 font. Instead the text is drawn as
the box's glyph sprites (so `ui_text font` and line layout restyle it as
they did while it was open) at the fading opacity: 5BF94.c marks the packet
range (`pc_hw_opacity_packets`) and those primitives are drawn "over" at
that opacity (`FLAG_FADE`, in the text passes; the window-resolution overlay
too). The software renderer keeps the game's own path, and
The setting `opacity_2d 0` (or `ROOD_OPACITY_2D=0`, which wins when set) brings it back on the hardware ones (for comparisons).
Test: `pc/tests/text_fade_smoke.py`.

**Menu fade (`menu_fade plain | original`, default plain).** A menu screen's
background fades over eight game frames (MAINMENU `_renderBackground`): the
game adds the menu's picture to a half blend of the *previous screen* (a
sprite sampling the other frame buffer), so the field never goes dark, the
picture's blue is added to its hue and, on the hardware renderers, the previous
screen is a PS1-resolution copy of the frame (the HUD's text in it is blocky,
under the live text: doubled). `plain` is a normal fade by brightness alone,
over the same frames: the field dims to black under a black tile drawn at an
opacity (2D at an opacity, `opacity_2d`), then the menu's picture comes in from
black at an opacity; `menu_fade_dip` (0.05..0.95, default 0.5) is where in the
fade the field is black. Both the game's own drawing (the fallback) and
rood.classic's Lua (`menu_background`, with `d.opacity`) draw it, from the same
levels (`pc_menu_fade_levels`; the classic record carries them: `e.dim`,
`e.open`, 0..256, -1 for the original). `original` is the game's cross-fade as
it was. Without 2D at an opacity (the null renderer, `opacity_2d 0`) the
original runs. Dev tools panel (Graphics), settings RPC (`menu_fade`,
`menu_fade_dip`). Test: `pc/tests/menu_fade_smoke.py`.

**NOW LOADING (`load_screen auto | always`, default auto; `load_screen_delay` seconds, default 0.5).** The three loads the
original covers with its NOW LOADING picture (start-up, the restart from play, title into the game with New Game, Continue and
the idle cutscenes) were almost all waiting: the files are read at once on the PC, but the game then sat through its file
queue's frame countdowns, the `VSync(2)` / `VSync(3)` / `VSync(10)` calls and the per-vblank loops of the battle overlay's start
(about 4, 14 and 48 vblanks: 0.07, 0.23 and 0.8 s at the display's pace). `auto`: a wait for the next vblank during one of
those loads takes none (the loops run as often as before, so the game's own counters and the queue's order are the same), the
screen is black (the title's fade ends there; the restart has blanked the display) until the game's first frame, and the
picture appears only if the load is still going after `load_screen_delay` seconds, with the window presenting meanwhile.
`always` is the original: the picture, the fixed waits. `load_frames N` (default 2) is the file queue's latency in vsyncs: 2 is the
original (read at the file's first pass, loaded at the next; one file a pass, first come first served), 1 loads in the pass it is read, 0 at the
request: every menu and room load wait follows it. Dev tools panel (Graphics), settings RPC (`load_screen`, `load_frames`,
`load_screen_delay`), `ROOD_LOAD_TRACE=1` logs the marks and the vblanks that took over 40 ms. Test:
`pc/tests/load_screen_smoke.py`. A room change (a door, the Room Browser's warp) is the same load: after the screen transition has
covered the screen and the two cover frames are shown, its waits (the zone and room files, the sound slots, the object-data queue's
drain: 15 to 30 vblanks, 0.3 to 0.6 s) are not slept in auto and it ends at the new room's first frame; past `load_screen_delay`
the waits are real vblanks again (no picture over a room change). Each skipped wait runs the field's sound, so a recording of a room change is the same bytes as the original's waits; with an audio device (its own thread, by the clock) the waits under the old music's fade-out stay real vblanks (none on the disc's rooms: the zone file is ready at once). Test: `pc/tests/room_load_smoke.py`.

**Text boxes' band and header (`info_box_*`).** The battle's text boxes (the scene message "No target in
range!" / "This command cannot be used when Silenced." with its CAUTION header, the other bands across the top
or bottom of the screen: the name window's, a talk box's, and a menu's INFORMATION box) are one box layout,
made by `pc_info_box_emit` (`pc/src/battle_helpers.c`) from the game's record of the box (which edge, how far it
has grown, its lines, its header): the band is black over the picture, solid past a feather of 4 to 16 game lines
whose opacity runs from the near stop to the far stop as one ramp (`pc_frame_fade`, now at a fraction of a line:
the renderer gives each vertex its own line's opacity, so the ramp is smooth in the pixels it is drawn in), at the
fractional edge the box has at the image (the classic Lua's phase lists, `M.at.text_band`, no longer round it);
it covers the view (`PC_ANCHOR_COVER`), `info_box_cover` game pixels past the screen's sides, not a 320-wide screen
copy in two texture pages. The header is a sprite at the viewport's left edge plus `info_box_inset`, its top
`info_box_header_dy` from the box's settled top, the text's first line `info_box_body_dy` from the same top, and a menu's
information text starts `info_box_body_indent` past the inset (the box is given back as the game had it); the
horizontal offsets are the same in output pixels in every aspect mode (a stretched window's game pixel is not square:
`pc_info_box_pixel_ratio`). Game pixels are the viewport's height / 240, whatever its
shape. Look values (settings, Dev tools panel Graphics, RPC): `info_box_feather_min`, `info_box_feather_max`,
`info_box_alpha_near`, `info_box_alpha_far`, `info_box_cover`, `info_box_inset`, `info_box_body_indent`,
`info_box_header_dy`, `info_box_body_dy`. The game's scanline band, the screen-copy ramp and `menu_gradient` are gone. Needs 2D at an
opacity (`opacity_2d`, the hardware renderer): without it the band is solid. Test: `pc/tests/info_box_smoke.py`.

**Menu edges (always on, at any aspect; no setting).** In 4:3 every piece of a classic menu is pinned to a
screen edge: the rows of the right-hand column end at the right edge, the pointing hand sits beside
them, the HP strip, the Items icon row, the STATUS strip and the information box start at the left.
In 16:9 the game's 2D is compressed about the screen's centre and the bars that touch an edge are
stretched out to the new one, which strands a row's label and count in the middle of its bar. Each
piece is scaled about the edge it holds in 4:3 (`PC_ANCHOR_LEFT_EDGE` /
`PC_ANCHOR_RIGHT_EDGE`), so it keeps its 4:3 distance to that edge, and a panel and the rows that
belong to it move together; 4:3 is unchanged.
A row's edge comes from its resting extent (`pc/src/menu_edges.h`: within 20 pixels of an edge holds
it, within 20 of both is a bar across the screen and stays the game's, a piece between holds the
nearer edge unless it is centred; a row sliding in is placed by where it is going, one sliding out
by where it rested, and the hand by the row it points at); the other pieces name their edge
(`PC_MENU_EDGE`, `PC_CLASSIC_EDGE`). Both drawing paths place alike: rood.classic's `place.anchor`
(`"edge_left"`, `"edge_right"`, `"edges"` for a record's own `edge`: a row's, the hand's, the
information box's text) and the game's own drawing. A menu's information box (its header and text)
holds the left edge, its band still spans the view; dialogue and speech boxes and the field's
scene message do not move. The file menu (MENU7: Data's SAVE and LOAD; the title's copy of it: LOAD)
draws at once (`DrawPrim`, no ordering table), so there a piece is drawn held to its edge
(`PC_MENU_EDGE_NOW`, the classic look's `d.edge`): the card and command bars that slide in from the
right edge, the Yes / No bars from the left edge and the caution and message hold their edge, a
file's panel and its picture span the screen and stay the game's. The rename grid holds the left
edge for its commands and the right for the name and the table (the hand in the table as well), and
MENUF's time attack results the left for the rating and time, the right for the stored times
(the PRESS BUTTON prompt of its screens slides in from the right edge); the other MENUF screens are
centred compositions and stay the game's. A leftover `menu_edges` line in a settings file is ignored. Tests: `pc/tests/menu_edges_smoke.py`, `pc/tests/menu_edges_screens_smoke.py`, and `pc/tests/menu_edges_tour_smoke.py` (every classic menu screen at 16:9, 21:9 and a view_aspect_max-limited 21:9 window against 4:3: each piece keeps its distance to the edge it holds). The MENU title, the OK mark, the Data screens' header bars and PLAY TIME block hold the right edge like the rows; a file's panel and its picture, the 3D figure and centred tables (the container's counts) are the game's own.

**Classic UI at the display's rate (`interp_ui 0 | 1` default 1, `interp_ui_hud 0 | 1` default 1, `ui_phases 0 | 2..16` default 0, auto: four for each image a vsync can show).** The classic
UI advances once per game frame (normally 30 a second). With frame interpolation on, the menus and other pieces with phase lists draw through
rood.classic's `M.draw.*` and `M.at.*`. The presenter picks the phase list nearest each image's time (T2,
`pc/docs/plans/2026-12-01-t2-display-rate.md`, "phase lists"). The battle HUD presenters are described below. With `interp_ui_menus 0 | 1`
(default 1), the classic menus' pointing hand (`M.at.menu_cursor`: it glides from the cell it pointed at to the one the game moved it to, an ease-out over
the game frame it moved in, so it arrives with the game's picture; `ui_glide_curve` is the ease's exponent, 1 linear, default 2, and `ui_glide_max` the farthest
it glides in game pixels, default 48: a longer move, or one between two rows of different edges in 16:9, jumps; the pulse and colour stay the game frame's). The
field's command list's hand is claimed too (its rows stay the game's). The rows of the MAINMENU screens slide in and out at the display's rate too (`M.at.menu_row`: x, y and width a straight line between two game frames' places; the row's pieces draw in the order the game's slots give them, `pc_frame_variant_take_placed`). A list that scrolls slides from the list's own state (`row.scroll`, its top row's index, with the window's first row id and size: MAINMENU's `_subMenuPage` and `_itemActionListOffset` in the row record): when it went one place, each row is drawn with its own record from its slot's place a row away to its slot (the hand's ease-out), and the row that comes in at the window's end is clear outside the window (`d.fade`), so it appears as it crosses the edge; a jump of more than a place (the list wraps) is not slid. With `interp_ui_text 0 | 1` (default 1) the text boxes' frames and bands grow at the display's rate (`M.at.text_frame`, `M.at.text_band`: a talk bubble's zoom, a window's growth; the box's place and size a straight line between two game frames' values, drawn by the game's own frame routine on a copy of the box; the typewriter and page timers stay the game's; the vector talk bubbles, `ui_bubbles vector`, keep the game frame's). With `interp_ui_map 0 | 1` (default 1) the field's area map (the minimap in the corner: its rooms turn with the camera's yaw between two game frames, `M.at.minimap`; its frame is the game's; `pc/tests/minimap_present_smoke.py`) and the classic map screen's rooms (MENU5) turn, zoom and scroll at the display's rate (`M.at.map_rooms`: the camera's yaw, pitch, distance and pan, and the centring's shift, a straight line between two game frames', the rooms drawn by the game's own room draw from it; a jump to a room or the scale is not interpolated; `pc/tests/map_present_smoke.py`). The frame itself,
and the image that shows a game frame as drawn, are the game's picture, pixel for pixel; `interp_ui_hud 0` (or the master `interp_ui 0`) leaves
the pieces stepping once per game frame as they did. The battle targeting sphere is drawn by the renderer, not a presenter (`native_sphere 0 | 1`, default 1; Dev tools panel, Graphics: "Targeting sphere"; settings RPC `native_sphere`):
the game's wire (`drawMenuTargetShape`) hands the renderer each shape's state per game frame (the model points, the matrix that turns them, where the shape is, its colour and
the depth rule of its brightness: `draw_items.h` `pc_sphere_begin`), the game's line items still go into the frame as they did (the game's memory is the same on and off) and each carries
which segment of which shape it is. In an image between two game frames the renderer draws such a line again from the world: the segment's two points of the two frames' shapes lerped
(the shape's own opening and turning), put in the world by the matrix and the place, projected by the image's camera (so the sphere also follows a moving camera), the line's corners
hanging off its ends as drawn, its brightness following the depths by the game's own rule (`gpu_hw.c` `sphere_wire`). At a game frame the picture is the game's; a sphere that is new, of another
kind or size, or has moved 256 units follows the camera only. Needs the hardware renderer's wire (`ui_wire_width` above 0, an internal resolution above 1x); otherwise, and with
interpolation off, the lines step as the game's. Test: `pc/tests/sphere_present_smoke.py`. With `interp_ui_fades 0 | 1` (default 1) the fades are continuous ramps at the display's
rate: each image shows the fade at its own moment between two game frames. The renderer evaluates it (`gpu_hw.c` `hw_target`; the grade pass takes the image's value, `pc_hw_present_fade_now`, not the one the
frame header took once per game frame): a screen fade over a picture that is replayed between (a door) lerps the quad's level; a frame that draws nothing but the fade (the title's 64 tiles
over a picture it no longer redraws, which accumulates in the target) takes `t` of the tile's amount in the grade pass; two frames the picture cannot be replayed between with a fade going on
lerp the level alone. The Items screen's (the menu background's) fade is the claim's own (`M.at.menu_background`: the fade step lerped, and the brightness, the frame behind and the plain
fade's two opacities, `menu_fade_dip`'s, are the same functions of it). At a game frame the picture is the game's; a fade that starts (the first frame has no frame before it) or ends
(the element is gone the frame its step reaches 0), and the fades that are not a full-screen quad the renderer recognises (measured stepping: the field's brightness coming back after the Items screen closes, the field command menu's
dimming) step as the game's. A screen of 2D alone with a fade (the credits' skip: no camera) is replayed between game frames with its fade quads at the image's level (`screen_fade.h`, `replay_frame`; `pc/tests/screen_fade_smoke.py`: 0.42 to 0.97 of the image pairs change at 144 Hz). Test: `pc/tests/fade_present_smoke.py`. The modern look's claims are not drawn this way (out of scope of T2). Dev tools panel
(Graphics), settings RPC (`interp_ui`, `interp_ui_hud`, `interp_ui_menus`, `interp_ui_text`, `interp_ui_map`, `interp_ui_fades`, `ui_glide_curve`, `ui_glide_max`, `ui_phases`, `native_sphere`). Tests: `pc/tests/gauge_present_smoke.py`, `pc/tests/menu_present_smoke.py`, `pc/tests/text_present_smoke.py`, `pc/tests/ui_present_smoke.py`, `pc/tests/fade_present_smoke.py`,
the `display_rate_smoke.py` rows.

**Modern menus at the display's rate (`interp_ui_modern 0 | 1`, default 1; `ui_modern_phases 0 | 2..8`, default 0).** The overlay is built once per game field on the game thread (`pc_overlay_build`), so the modern menus' glides (the focus bar, a list's scroll, the tab ink) moved 60 times a second on any display. With this on (Vulkan, frame interpolation on, a display faster than 60 Hz), the menus draw in a list of their own (`pc_ui_draw_attach`: after the background list, where they drew before) and, after the full build, are drawn again `ui_modern_phases` times a field (0: two for each image a vsync can show, at most 8) at even steps of the field (`pc_ui_draw_phase`). Those passes are visual only: they read no input (the full build's pointer, its clicks, moves and wheel spent), send nothing to the shell or the game, run no settings tick and no plugin frame; the glides simply run on. The presenter shows each image the picture nearest its phase (`vk_overlay.cpp` `pc_vk_overlay_render`; the fades and the list scroll it moves itself stay per picture). The Map frame is drawn again too (its drags, clicks and wheel, sent from inside its draw, only in the full build; the native map's in-between clock and marker pulse read `uidraw::phase_ahead`, the pass's time past the build); the HUD claims stay at one picture a field. Off, at 60 Hz or with interpolation off, the overlay is the single build as before. Developer panel: Graphics > 2D / UI, Modern UI at the display's rate. Test: `pc/tests/modern_present_smoke.py`.

**Native damage numbers (`interp_ui_damage 0 | 1`, default 1).** Each battle tick publishes the number, style, age and actor anchor. The renderer evaluates the
bounce and draws the classic digit sprites over the image selected for display. The sprite cells, colours and layout come from
`pc/assets/ui/classic_damage.json`. The Graphics panel's Damage numbers checkbox and the settings RPC control the pass under `interp_ui`.
Test: `pc/tests/damage_present_smoke.py`.

**Native combat words (`interp_ui_actor_word 0 | 1`, default 1).** The same pass draws MISS and status words from their
age and actor anchor. `interp_ui_hud` gates combat words and battle gauges. The squash, slide and fade curves are in `pc/assets/ui/classic_actor_word.json`. Test: `pc/tests/actor_word_present_smoke.py`.

**Native battle gauges (`interp_ui_gauges 0 | 1`, default 1).** Each tick publishes HP, MP, risk, the limits and the HUD slide offset.
The renderer draws the fills between adjacent samples and places the labels and digits at the image's slide position.
Gauge art and placement are in `pc/assets/ui/classic_gauges.json`. Test: `pc/tests/gauge_native_present_smoke.py`.

**Screen copies (`screen_copy native | ps1`, default native).** A sprite that samples a
frame buffer as a 16-bit texture (the menus' blend with the previous screen, the feathers
and rows the menus and the battle text bands darken from the frame, the map's darkening and
ripples, the afterimage) read a PS1-resolution copy of VRAM made from the target by a point
sample: smooth text aliased into blocks, drawn under the live text. `native` (Vulkan)
samples the render-target capture at the target's own resolution
(`pc_vk_hw_capture`, `pc/docs/PS1_Ties.md` T5; OpenGL averages each PS1 pixel's block of
the target); `ps1` is the PS1-resolution copy as it was (for comparisons: `ROOD_SCREEN_COPY`
overrides). `ROOD_CAPTURE_LOG=1` logs each capture triangle (`pc/tools/capture_mask.py`
checks that the frames that differ differ only inside them).

**Lines (`ui_text_layout line`, the default).** The game sets its text a
glyph at a time in 12 x 12 cells at its own advances (about 6 pixels a
letter in menus and the information box, proportional in talk bubbles). A
font's letters in those slots space unevenly (an i floats in a wide slot,
wide letters collide, a period lands on the letter before it). So dialogue
and menu text is set again a string at a time (`pc/src/ui_text.c`,
"string-level layout"). The game's text printers report each character they
set (hooks under `ROOD_PC`: `vs_battle_printVariableWidthFontChar` for text
boxes and most menus, `vs_mainMenu_renderRowLabel` for menu rows, MENU7's and
TITLE's own `_printCharacter` for the memory card screens, with their own
advances, `pc/src/fixed_font.c` for zooming bubbles): characters set one
after another on one line, each where the previous one left the pen (or a
few spaces on), are one string, and the printer's own advance tells its
spaces from its letters. The glyph sprites the game draws one after another
(a text box's glyphs, a menu row's 12 one-pixel strips per glyph, a zooming
bubble's scaled glyph quads) are held back by the hardware path until
something else is drawn and grouped into lines (one style, one cell top, one
drawing area); a string's glyphs on a line (a gap of more than three spaces
or an overlap still starts a new segment) are set from where the game's
first letter's ink starts with the font's advances and kerning, its spaces
(each 6-pixel space the game left) the font's space widened by half. A glyph
no printer reported is laid out glyph by glyph instead (as `ui_text_layout
glyph`); RPC `ui_text {lines}` counts them (`unexplained`, none on the
screens the test visits: the title's file list included, drawn by the classic
claim, which reports each character as a printer does, so no table of
BATTLE.PRG's advances is needed where it is not loaded). A string is set as
typography, not on the game's glyph grid: it ends where the font's advances
put it (not where the game's string ended), and on every row a letter's ink
stays half a pixel (`ui_text_min_gap`) from its neighbour's. It is condensed
only where it would leave its box: the window or bar drawn under it
(`pc_ui_text_box_note`: the bounds of the 2D primitives gpu_hw.c draws, the
smallest holding the game's ink and the cell's height), less
`ui_text_box_margin`, and the strings beside it on its line; where no box is
known it may reach `ui_text_unboxed_room` past the game's ink. The game's
alignment holds on the new width: a string whose gaps to its box's sides are
equal (within `ui_text_align_tolerance`, and alone on its line in the box) stays
centred, one at the box's right edge (`ui_text_align_edge`) ends where the game's
ended, the rest start where the game's first ink starts. `ui_text_line_slack`
at 0 or more is the old bound instead (letters end at most that far after the
game's). Each glyph is drawn whole, its
descenders below the cell, in the original sprite's colour, brightness and
blending (a strip-drawn menu glyph row by row with each strip's brightness, the
rows below the cell with the last strip's). A letter's place depends only on
the letters before it, so text the game types out never moves: each letter
appears where it stays, when the game draws it. Line breaks, colours,
timing and the menu cursor are the game's; windows, bars and rows stay where
the game puts them and the strings in them where their alignment says.
Talk bubbles are centred instead (`ui_text_bubble_align centre`, the
default; `left` keeps the start): each line centred on the centre of the
game's own line. While a bubble types out only the start of a line is drawn,
so the whole line comes from the game's text box (`pc/src/text_lines.c`
walks the box's page as the game's printer does, every character counted):
it is set in full and the drawn letters take their places in it, so they
still never move as more appear. A line no box explains (a zooming bubble
draws whole lines) is centred as drawn. The
original glyph sprites and both layouts' quads are recorded for each
frame, so a redraw of the same frame can show any (RPC `ui_upscale
redraw` after `graphics {ui_text, ui_text_layout}`). RPC `ui_text {lines: PATH}` writes
the lines laid out in the newest frame (each glyph's original place, advance
and ink, its string's alignment, box (zeros: none) and room, its laid-out pen
and ink row by row) for tests.

**Labels.** Words the game draws as pictures rather than glyphs are known
by place (`pc/src/ui_labels.h`: the texture page, the word's box in it and
a hash of its CLUT indices; only coordinates, hashes and the words): 47 on
the field UI page (768, 0): HP, MP, RISK, WT, NO., WAITING for COMMAND!,
TIME, SAVE, COMMAND, MENU, NUM., WARNING, HELP, INFO., CLEAR, MAP, CAUTION,
EXIT, FACTORY, Locked, Container, CHECK, INFORMATION, Open, is,
Unlockable, the equipment slots and enemy classes (WEAPON ... LEGS, HUMAN
... EVIL), the affinities (PHYSICS ... DARKNESS) and WORKSHOP; 41 on the
battle page (448, 256): BATTLE MODE, MOVE, 200%, 50%, RISK ATTACK Parry,
STR INT AGL, the status changes (Quicken ... Regenerate, -up, -down), the
spell schools (WARLOCK ... ENCHANTER), MP, ITEMS BREAK ARTS CHAIN DEFENSE
(the L2 shortcut cross's labels), and that cross's connector dot (the 6 x 6
sprite beside each label), drawn as a disc of the original dot's size and
place in its lettering colour with the labels' outline (the HUD's HP / MP
dot is drawn the same way).
A 2D region is drawn from the font when every word it touches still has its
hash and all of its ink belongs to those words; the word is then set in the
`labels` style (its font with its kerning and `tracking`), at the original's
cap height (times `size`) and baseline (the commonest bottom of its letters,
so descenders hang below), centred on its ink and condensed only where it
(with its outline) would leave the room the original word has, in the
original's colours: the outline's CLUT colour (indices 1-3) and the
lettering's (the brightest colour the word uses often; the PS1 bevel and
banding are not kept: a font's letters do not fall on the original's rows),
with the `labels` style's outline (`stroke`, one pixel). Left original:
pictographs and icons (button symbols, SET / EQP on its button, the lock
and key icons, the compass letters N S E W, drawn as rotated strips), the
Japanese line on the field UI page, the + between status words, the save
screen's NEW DATA / USED / ERROR / NO DATA (8-bit pictures with a soft glow
that a font outline would lose), the save slots (the game draws them into
VRAM and shows the result as a 16-bit picture) and the location captions
of cutscenes. `ROOD_UI_DEBUG=3` prints each label drawn, `4` also 2D
regions on the glyph pages that are neither glyphs nor labels. RPC
`ui_text` reports the styles and counters (`labels`, `labels_drawn`),
takes style overrides and draws a single region (`render`, tests).

The fonts were chosen with `pc/tools/font_match.py`, which never ships
anything of the game: `capture` reads the glyphs from your running game's
VRAM (a save on `pc/save/card1.mcd`), `fetch` downloads OFL/Apache
candidates from the Google Fonts repository and `rank` places each candidate
exactly as `ui_text.c` does and scores it against the original glyphs (soft
IoU and chamfer distance of the ink at 1x, stroke weight, distortion), with
contact sheets and `report.txt`, all in the ignored `pc/build/font_match`.
Its runner-up fonts can be tried without rebuilding through the
`ui_text_<style>_font` settings. `digits` compares `ui_text_digits_aspect`
values per digit size (proportions kept, height against the original's,
score, the narrowest gap between neighbours; `digits.txt`, `digits.png`),
and `labels` finds each label word's exact box in the captured VRAM from
the approximate ones in the script and checks (or with `--write`
regenerates) `pc/src/ui_labels.h`.

### Button prompts

The game names PS1 buttons in its text (the font's triangle, square, circle
and cross pictographs: the information box, the quick manual) and with
16 x 16 button sprites (the four face buttons and L1, R1, L2, R2: the quick
manual's page keys, the name entry screen, the item menus' L1/R1, PRESS
BUTTON). With `button_prompts` other than `original` each one is drawn as the
key or gamepad button **bound** to that PS1 button, from Kenney's
[Input Prompts](https://kenney.nl/assets/input-prompts) icon fonts (CC0,
`pc/third_party/fonts/KenneyInputPrompts`); Graphics > 2D / UI > Button
prompts in the editor, RPC `button_prompts`.

| Key | Default | Meaning |
| --- | --- | --- |
| `button_prompts` | `auto` | `auto`: the device used last: key caps after a bound key, the gamepad's own labels after a gamepad button or stick (a gamepad connecting counts; disconnecting the last one goes back to the keyboard). `playstation`, `xbox`, `nintendo`, `keyboard`: always that family. `original`: the PS1's glyphs, exactly as before (nothing goes through the 2D atlas for them) |
| `button_prompts_style` | `color_outline` | how the icons look (no backing behind any): `solid` (a filled cap, the symbol knocked out), `outline` (ring and symbol, no fill), `color_solid`, `color_outline` (the same in the family's colours: PlayStation's teal triangle, red circle, blue cross, pink square; Xbox's green A, red B, blue X, yellow Y; Nintendo, key caps and other buttons neutral). Outline styles use each glyph's `_outline` variant; text pictographs keep the text's colour |
| `button_prompts_dpad` | `dim` | the L2 shortcut cross's D-pad (below): `cross` the family's whole D-pad in the style; `dim` the same with the arms that have no usable action beside them dimmed (no label, or the game's dimmed label: a locked Break Arts, items while unusable; weapon slots: an empty slot); `lit` the arms with a usable action filled and the others hollow in the outline styles (Kenney's `_<dir>_outline` glyphs joined), in the solid styles bright with the others' insides dim |
| `button_prompts_scale` | `0.7` | 0.4-1: each 16 x 16 button sprite's icon fits in a circle this fraction of its cell across, centred on the original's (the shortcut cross's face-button diamond has diagonal neighbours 9 PS1 pixels apart: at 0.7 they keep about 1.5 pixels apart; key caps and wide shoulder tabs come out smaller than round buttons) |
| `button_prompts_color_<name>` | see Meaning | the icons' colours, `#rrggbb` (saved only when changed): `neutral` `#eeeee8` (every icon outside the colour styles, and the families and buttons without colours of their own), `playstation_triangle` `#40d8a8`, `playstation_circle` `#f06070`, `playstation_cross` `#80b0f0`, `playstation_square` `#e098d8`, `xbox_a` `#70c840`, `xbox_b` `#f04840`, `xbox_x` `#4890f0`, `xbox_y` `#f8c830`, `dim` `#101014` (what a dimmed D-pad arm's colour mixes toward); Graphics > 2D / UI > Prompt colours, RPC `button_prompts {colors}` |
| `button_prompts_dim_mix` | 0.62 | 0-1: how far a dimmed D-pad arm's colour goes toward `dim` (saved only when changed; RPC `button_prompts {dim_mix}`) |
| `bind_key_<button>` | see Controls | the key(s) for a PS1 button (`circle`, `cross`, `triangle`, `square`, `l1`, `r1`, `l2`, `r2`, `start`, `select`, `l3`, `r3`, `up`, `down`, `left`, `right`) or for `travel` (fast travel's Travel button: no key by default; it may share a PS1 button's key) or a save state action (`state_save` F5, `state_load` F9, `state_slot_prev` F6, `state_slot_next` F7) or `photo` (the photo mode, F12): one or two names separated by a comma (`a`-`z`, `0`-`9`, `return`, `tab`, `space`, `escape`, `backspace`, arrows `up`..., `lshift`, `lctrl`, `lalt`, ..., `f1`-`f12`, `minus`, `comma`, `period`, `slash`, ...) or `none`; saved only when changed |
| `bind_pad_<button>` | positional | the gamepad element for a PS1 button, `travel` (`back` by default, shared with Select) or `photo` (`back+dpup`: a chord, Back held then D-pad up; any port action may be `modifier+element`): `south`, `east`, `west`, `north`, `leftshoulder`, `rightshoulder`, `lefttrigger`, `righttrigger`, `back`, `start`, `guide`, `leftstick`, `rightstick`, `dpup`, `dpdown`, `dpleft`, `dpright`, `misc1`, `paddle1`-`4`, `touchpad` or `none`; saved only when changed |

The gamepad family comes from SDL (`SDL_GetGamepadType`): PS3/PS4/PS5 show
PlayStation icons (Start/Select as the PS3's, Options/Share on a PS4,
Options/Create on a PS5), Xbox 360/One/Series show Xbox icons (360: Start and
Back), Switch Pro and Joy-Cons show Nintendo icons; generic, Steam and
GameCube pads get the Xbox labels SDL's standard layout uses. Because SDL
reads face buttons by position, the icon is always the physical button that
presses the PS1 button: on a Nintendo pad Circle (east) shows **A** and Cross
(south) **B**, on an Xbox pad B and A. Rebinding changes the icon with it
(`bind_key_circle c` shows a C key cap).

How: a 2D region the game draws is a prompt by its page, CLUT and cell (font
page (832, 0), CLUT row 222, glyphs 0xAE-0xB1 of either table; field UI page
(768, 0), CLUT (944, 223), the 16 x 16 cells at (0, 128), and the L2
shortcut cross's D-pad, 30 x 30 at (184, 160), drawn as the family's D-pad
when the directions are bound to one: the arrow keys on a keyboard, solid or
outline arms by the style, its arms lit by `button_prompts_dpad` from what
the game reports as it draws each label: `pc_weapon_slots_label`, ids 4-7 =
up, left, right, down); it goes
through the 2D atlas like `ui_text` glyphs, and its texels are drawn from the
icon's signed distance field (ui_text.c's stb_truetype path, 128 pixels per
em) at the internal resolution: text in the original's ink box (one pixel
larger, inside its 12 x 12 cell), sprites inside a circle
`button_prompts_scale` of the cell across centred on the original's ink (so
neighbours never touch), the D-pad in its arms' box. Text icons take the
original glyph's CLUT ramp (the text's colour, brightness and translucency);
sprites are the icon alone in white or the family's colour
(`button_prompts_style`), its anti-aliased edge darkening (texels are opaque
or not). The game still decides which button, where and when. At internal
resolution 1 the icons are drawn one texel per pixel (blocks of a 2x atlas).
A button bound to nothing, or to a key without an icon, keeps the original.
Not replaced: the D-pad arrows of the font (also used as plain arrows),
button names spelled in letters, art baked into images. `pc/tests/button_prompts_smoke.py`
covers it. The native (Dear ImGui) menus get the same icons as images in one
ImGui texture: `pc_prompt_glyph`, `pc_prompt_device`, `pc_prompt_generation`
in `pc/src/button_prompts.h`.

**Lines (`ui_lines joined`).** The PS1 draws a line one pixel per step of
its major axis, end pixels included (the retired CPU rasterizer's rule, last in the build tagged `t5-last-cpu-frame`). Upscaled, a line is a band one PS1 pixel across its minor axis
through the pixel centres, so 1x gives exactly the PS1's pixels
(halves round away from the start, as it does) and 4x is the same line 4
pixels thick; each end pixel is drawn whole, so the segments of a polyline,
or separate lines that share an end, meet without notches at any angle
(not for semi-transparent lines, which would blend twice there). The game
outlines filled shapes edge by edge (talk bubbles: one line per outline
edge over the fill polygons). A polygon's edge runs through the pixels'
corners, half a pixel from the line's centre: at 1x those pixels are the
line's, upscaled the fill showed beside the line as a sliver, light dots
along a bubble's dark outline (`legacy`). A joined line along an edge of a
2D polygon drawn earlier in the same ordering table therefore also reaches
that edge (up to half a pixel wider on that side); other lines keep their
width. `ui_outline_boost` widens every 2D line by whole output pixels.
A fill the game draws as one horizontal line per scanline (the
area-targeting floor fill) is drawn row by row as the shape the rows trace:
its builder tells each row how its ends meet the rows above and below
(`pc_hw_span_shape`), so upscaled its slanted edges run straight between the
rows' middles instead of stepping a whole PS1 row (4 pixels and more) at a
time; rows meet exactly (it is semi-transparent), and 1x and `legacy` draw
the lines.

**Vector talk bubbles (`ui_bubbles vector`).** A talk bubble's frame is
built each frame by BATTLE.PRG `vs_menu_drawTextBoxFrame` from one of nine shapes
(rectangle, rough, jagged, shout, oval ...; mirrored by two flip bits, one
of several tails): outline vertices placed in the box's rectangle, then a
drop shadow (the fill polygons at +2, +2 in black, each outlined), the fill
polygons with a screen-anchored 64 x 64 paper texture at the box's
brightness, and one dark line per outline edge; the text comes after. The
routine reports its packets (`ROOD_PC` hook, with the box's unrounded
rectangle from `vs_menu_updateTextBoxes`); `pc/src/ui_bubbles.c` places the shape's
vertices exactly as the routine does, checks them against every line and
polygon packet (a bubble that does not match is drawn as the original;
RPC `ui_bubbles` counts them) and draws, in the packets' place in the
ordering table, the shadow, the fill (the game's polygons, texture page,
CLUT, window and brightness, nearest) and one closed anti-aliased stroke
along the outline through the game's vertices (the fill's edges run along
its centre: no seams, nothing light outside it; round at turns, one output
pixel of edge). The zoom, its overshoot, size changes, tails and mirroring
are the game's frame by frame; with `ui_subpixel` the vertices come from the
unrounded 16.16 rectangle (smooth zoom). `ROOD_UI_DEBUG=5` prints each bubble's
points, outline and polygons.

**Emote bubbles.** The small bubbles over actors (NPCs in scenes, enemies)
are images: BATTLE.PRG `vs_battle_drawActorMarker` draws a balloon (the speech balloon,
a spiky shout balloon, or surprise strokes; a quad mirrored by the side the
actor stands on) from the battle page (448, 256), CLUT (992, 220), with one
to three dots, a '!' or a heart in it, or a '?' alone. Each of those images
(by its place and a hash of its CLUT indices, so a page holding something
else stays as it is) is drawn again through the 2D atlas as distance texels
(`pc/src/ui_emotes.c`): with `ui_bubbles vector` the balloons and strokes as
smooth shapes like the talk bubbles (the image's silhouette smoothed, its
pixel steps rounded off, an anti-aliased outline a PS1 pixel wide in the
image's own outline colour, the inside the image's light fill, its paper
texture nearest); with `ui_text font` the dots as discs (the dark ink's area,
centre and colour) and the '!' and '?' from the dialogue font (the talk
bubbles' lettering) fitted to the original's ink box (the '?' inside its dark
outline). The heart is a pictograph and stays the game's. RPC `ui_bubbles`
counts the images drawn again (`emotes`); `ROOD_UI_DEBUG=5` prints each
image's CLUT indices and hash.

### Lighting the room's fixtures, light actors and Place Actors

Lanterns, torches and candles are usually room geometry (a bracket and
cage with a flame texture, a candle in a niche). **Light fixture** (toolbar;
**L** lights the one under the cursor; a glow's Details has *Light this
fixture*) gives one a light in one click: the flame is the nearest game glow
within 128 units (linked), else the brightest, warmest texels of the room
polygons within 80 units of the click (`ptgi.c` `pc_gi_flame_near`). The
actor's prefab comes from the glow's colour and size or the flame's strength
(the prefabs' `glow.suggest` rules: a candle, lantern, torch or magic glow),
and its first light sits on the flame. The fixture is recorded with the
actor (`fixture=x,y,z fixture_radius=r`): its polygons near the flame cast
no shadow from that light (shadow rays stop `fixture_radius` short of the
light, UE's "ignore owner"; Details > *Fixture casts shadow* turns that off,
e.g. for an open cage whose bars should shadow the wall). Selecting the
actor outlines the fixture's polygons; the Outliner marks it `[fixture]`.
**Light fixture > Light all fixtures in room** (or Glows > *Light all
fixtures in room*) lists an actor for every unlit glow (ticked) and every
small flame polygon (unticked: less certain), drawn as ghosts, to review
and add. Flames painted into larger textures are only found by clicking
them (a room-wide brightness test caught patterned sandstone).

Light actors are prefab instances (`pc/src/light_prefabs.h`, editor in
`light_actors.cpp`): a prefab is a JSON file of lights placed relative to a
pivot plus exposed parameters (colour temperature, tint, intensity, radius,
flame height, flicker, sway, shadows, light size, the linked glow's
treatment) that the lights' fields use in small expressions. Built-in
prefabs (Candle, Candelabra, Lantern, Wall torch, Brazier, Fireplace, Window
light, Magic glow) are in `pc/assets/prefabs` (format:
`pc/assets/prefabs/README.md`); yours go to `pc/user/prefabs` (`ROOD_PREFABS`)
and override a built-in with the same file name. Both reload live. An
instance stores its prefab, transform, seed and only the parameters it
overrides (`actor` lines in the room file, beside the old `light` lines,
which still load), so editing a prefab changes every instance; Details
shows the parameters with overridden ones highlighted and a reset arrow,
*Apply to prefab*, *Save as prefab...*, *Edit prefab* (a live editor of the
JSON), *Break into lights*. *Create prefab...* on a light (Ctrl+click more
lights in the Outliner) makes a prefab of them. Flicker and pulse are
deterministic functions of time and the actor's seed, sampled once per
presented frame, and reach every lighting path (present shader, GL PTGI,
Vulkan RT). A glow linked to an actor is driven by its flicker (or
suppressed). Vulkan with ray tracing takes every light (a storage buffer;
the shadow rays go to lights picked per pixel, so a hall of 67 candles costs
about what 16 lights did: [pc/docs/Vulkan_Renderer.md](docs/Vulkan_Renderer.md),
*Many lights*). The other paths have a budget: OpenGL's present 64 lights
(16 with its path-traced shadows), shadow maps for the 4 most important
casters. Past a budget the most important lights are kept (brightness x
reach / distance from the camera, in view first, with hysteresis so the
choice does not flicker), and the Outliner says how many were left out.
RPC `actors` reports `lights_wanted` and `dropped`; `actors {budget: N}`
caps the Vulkan list (comparisons; 0: every light).

**Place Actors** (the tab beside the Outliner, Window > Place Actors,
Shift+1, or the toolbar's **+ Place** menu) lists the light types and the
prefabs with icons and colour swatches, a search field and categories. Drag
one into the view: a lit ghost follows the cursor, placed by the snapping
rules (point / edge snap with the neighbour highlight, else the surface: a
light off it by the snap offset, an actor's pivot on it, facing the normal
for wall prefabs); release to place it (selected, gizmo ready); Esc or a
drop off the view cancels. Double-click places it at the surface under the
view's centre; Ctrl+click in the view adds the panel's current item.

Lighting and atmosphere settings are per room (`pc/src/room_settings.cpp`):
each has a project default (built in, a pack's `lighting/<pack>/defaults.txt`,
or yours in `pc/user/lighting/defaults.txt`), and changing it overrides it for
the current room (highlighted, with a reset button; right-click to make a
value the project default). A room's lights, actors and overrides come from
its lighting layers (next section); Save area writes your user layer
`pc/user/lighting/zoneZZ_roomRR.txt`. Settings not tied to a room (graphics,
post effects, path tracer quality, shared lighting, `lighting_packs`) are
saved from the editor (File > Save settings, Ctrl+Shift+S) to the file named
by `ROOD_SETTINGS` (`pc/run-game.sh` uses `pc/user/settings.cfg`; tests leave
it unset) and loaded at startup; a save writes `<file>.tmp` and puts it in
place, so the file is never half-written. Environment variables that
override a saved key for one run (`ROOD_WIDESCREEN`, `ROOD_PERSPECTIVE`,
`ROOD_SCALE`, `ROOD_AA`, `ROOD_LIGHTING_PRESET`, `ROOD_GI=0`,
`ROOD_PRESENT_RATE`, `ROOD_NATIVE_*`, `ROOD_RECONSTRUCT`) are not saved as
yours: a save keeps that key as the file had it, unless you changed the
setting since (`ROOD_GI=0`'s keys: unless changed in the System tab). Both
kinds of file are data: edits made
outside the game (by hand, by a script, by `git pull`) take effect live
within half a second. `pc/user` is user content and git-ignored. The RPC
`graphics` method sets the renderer options and `gpu_dump` writes the scaled
target.

### Lighting packs: layers, ids, Promote

Lighting is data under source control, in layers merged by stable ids
(`pc/src/lighting_layers.cpp`; format, ids and workflow:
[lighting/README.md](../lighting/README.md)):

1. `lighting/<pack>/generated/zoneZZ_roomRR.txt`: generator output
   (tracked, regenerated wholesale, never edited by hand; generated items
   take deterministic ids from their source);
2. `lighting/<pack>/rooms/zoneZZ_roomRR.txt`: hand-authored lighting and
   overrides of generated items by id (`override <id> key=value`,
   `delete <id>`), tracked, what pull requests change;
3. `pc/user/lighting/zoneZZ_roomRR.txt`: your own changes (untracked).

Packs stack in the order of the settings key `lighting_packs` (default
`default`; `lighting_active_pack` picks the one Promote writes, else the
highest). Files are one item per line, sorted by id, numbers at fixed
precision, comments allowed, with a `rood-lighting 2` header. The old
`pc/lights/zoneZZ_roomRR.txt` files still load (as the user layer, when
`pc/user/lighting` has no file for the room) and are migrated when saved.

- **Save area** (Ctrl+S) writes only what differs from the packs: new items,
  `override` lines with the changed fields of a pack's lights and actors,
  `delete` for removed ones.
- The Outliner shows each light's and actor's layers as a badge (`[G]`
  generated, `[P]` pack, `[U]` yours, `[G>P>U]` changed on the way up).
  Right-click a row: **Revert to the layers below** (an undoable edit),
  **Promote to pack**, Copy id. Outliner > Layers lists the room's files,
  items you deleted (Restore) and problems: an override or delete whose id
  no lower layer defines (it was deleted or regenerated under it) is
  reported, kept in its file and never silently dropped.
- **File > Promote room to pack** / **Promote selection to pack**: saves,
  then moves your user-layer entries for the room (or the selection) into
  the active pack's authored file, keeping its other lines and comments.
- Every layer reloads live. When a pack file changes under unsaved edits (a
  pull, a regeneration), the edits are kept on top of the new packs; when
  your own user file changes under them, the editor says so (Reload area
  takes the file).

`ROOD_LIGHTS` names the user layer's directory (tests: a scratch one; then
no packs load unless `ROOD_LIGHTING` names a packs directory, so tests stay
isolated); `ROOD_LIGHTING` names the packs' directory (`none`: no packs).
RPC `lighting` reports the layers, the effective items with badges, problems
and the user layer as it would be saved, and saves, reverts, promotes and
switches packs. `pc/tools/lighting_lint.py` checks the packs (run.py runs it).

### Room Browser: go to any room

**Window > Room Browser** (toolbar **Rooms**, Ctrl+R) lists every zone and
room of the game, with the game's own room and area names, searchable, the
current room highlighted, Previous/Next and Go (or double-click). Nothing is
shipped: the list is read from your disc at run time (`pc/src/room_catalog.c`,
a few milliseconds): the executable's location table, the zone files' room
lists, each room's door table (where doors lead and where Ashley arrives)
and the names the map screen uses (`MENU5.PRG`, `SCENnnn.ARM`).

Go makes the game itself change rooms: the field loop takes the request
where it checks doors (`src/BATTLE/BATTLE.PRG/146C.c`, a hook under
`ROOD_PC`; game side `pc/src/room_warp.c`) and starts the game's own door
transition (`vs_field_beginRoomTransition` within a zone, `vs_field_beginZoneTransition` across zones,
which loads the other zone file first) with a door record taken from a real
door into the target room, so Ashley arrives where that door puts him, from
any room. The editor stays open; the free camera and the pause come back
after the fade-in. While the room loads (a second hook in `vs_field_finishRoomLoad`)
the warp leaves its enemies out and its scripts unrun by default (toggles:
Enemies, Room scripts): no cutscene, no story flag set by entering; the map
screen's "rooms seen" bits are put back afterwards. The rooms' own temporary
flags reset as on any room or zone change. Rooms you then walk into through
doors behave as in play (their events may run). Rooms only reached by an event or
a fall (no door leads in; 55 of 419) are listed greyed and cannot be warped
to.

Saving after a warp would record a location the story never reached:
**while warped the memory card refuses writes** (Refuse saves, on by
default: opening a card file for writing, renaming and erasing fail in
`pc/src/memory_card.c`, so the save cannot complete; how the game's save
screen words that has not been checked by hand). **Return** goes back to
the room the warps started from (through one of its doors) and ends the
warped state; **Stay (allow saving)** accepts the current room. RPC `rooms`
lists the rooms (and the warp's state), `room_goto {zone, room}` warps
(`{action: "return" | "clear" | "cancel" | "status"}`, `enemies`, `scripts`,
`block_saves`); `pc/tests/room_browser_smoke.py` covers both with the
lighting layers.

### Fixture catalog and generated lighting

Fixtures are lit per **type**, not per instance
([pc/docs/Fixture_Catalog.md](docs/Fixture_Catalog.md)). The catalog
`pc/assets/fixtures/catalog.json` (tracked, hashes and numbers only) lists
every fixture model of the game's rooms. That is 239 types: candles,
torches, lanterns, braziers, the save point and windows, but also cobwebs,
floor arrows, glow decals and fake light shafts. Each type has a match rule
(emitter texture content hashes, polygon count, size range, holder
signature) and its treatment: a prefab with parameters, a light offset from
the flame, a fixture radius (no self-shadow), and its game glow (drive,
suppress or leave). Inferred fill lights (the save point, windows) are off
by default. `pc/tools/fixture_scan.py` builds and checks the catalog from
your disc. `pc/tools/generate_lighting.py --zone N` writes the generated
layer: one actor per flame (`actor:gen.<type>.<hash>`, stable ids, naming
`fixture_type`) and a typed entry for each game glow of a catalogued
fixture. Cobwebs', shafts' and decals' glows are then suppressed by their
type. Every zone is generated (338 rooms, 1152 actors);
`pc/tools/lighting_gallery.py --all --out DIR` captures the whole game
before/after as JPEG pages (local only) for review.

The game reads the type's parameters, offset, radius and glow treatment
from the catalog, live (`pc/src/fixture_catalog.cpp`). Details >
**Edit type T00x** changes every instance at once. **Save catalog** writes
the file, and **Regenerate room/zone** reruns the generator. Per-instance
tweaks are ordinary overrides by id in the authored or user layer.
`pc/tools/lighting_gallery.py` (or `generate_lighting.py --gallery DIR`)
captures a zone's rooms before and after, with close-ups and per-type
contact sheets. These are game images: keep them local. Zone 9 is
generated and committed so far.

### Sun and sky (outdoor rooms)

Rooms open to the sky (the town's streets, Snowfly Forest, the Keep's
courtyard, the cathedral's roofs) have a **sun** (here mostly a moon) and a
**sky**: `env sun` and `env sky` items of the room's lighting layers
(`pc/src/environment.cpp`; format: [lighting/README.md](../lighting/README.md),
"Environment"). The sun is a directional light (azimuth, elevation, colour,
intensity, angular size for soft shadows, casts shadows); the sky is the
radiance a ray brings back when it leaves the room (a zenith -> horizon ->
ground gradient, optionally tinted around the sun). Roofed rooms have
neither, so they look exactly as before.

- **Ray tracing** (Vulkan ray queries, OpenGL compute; High/Ultra): the sun's
  shadows are traced with its own rays every pixel (it never competes with
  the room's lights in their sampling), and it lights every bounce of the
  path tracer and every probe; GI rays that escape bring the sky, so sky
  occlusion under arches and trees falls out of the trace (NRD keeps its
  energy, the probes carry it).
- **No traced shadows** (Low/Medium, Vulkan without ray queries): the sun gets
  a shadow map (an orthographic 1024 x 1024 map of the room and characters,
  `shadows.c` / `vk_shadows.c`, 8 rotated taps widened by its size); without
  GI the sky becomes a subtle hemisphere ambient term (upward faces see more
  of it; the screen-space AO darkens it).

`pc/tools/generate_lighting.py` writes them into the generated layer for
every room `pc/tools/outdoor.py` finds open to the sky (82 rooms): its floor's
upward rays escape (>= 40 %), it has little modelled ceiling (< 0.3 x the
floor) and its floor has baked vertex light, plus the decisions in
`pc/assets/environment/outdoor.json` (the Undercity's unmodelled vaults
are roofed). Defaults are moody: a low, cool, soft moon (intensity 0.7,
35 degrees up, 2 degrees wide) and a dim overcast night sky, both leaning
toward the hue of the room's own vertex light. Editor: Details >
**Atmosphere** > "Sun and sky": every value live, Save area (Ctrl+S) writes
the user layer (`override env:sun elevation=...`), and a sun gizmo in the
view (drag the disc: horizontal turns it, vertical raises it). Settings key
`environment` (0) switches every room's sun and sky off for comparison. RPC
`environment`. Test: `pc/tests/sky_smoke.py`. Details and costs:
[pc/docs/Vulkan_Renderer.md](docs/Vulkan_Renderer.md), "Sun and sky".

### Haze, ground fog, fog volumes and sun shafts

The room's air is one **medium** (`pc/src/atmosphere.cpp`,
`pc/shaders/vulkan/medium.glsl`): the uniform **haze** (room settings
`haze_density`, `haze_anisotropy`, `haze_glow`), a **ground fog** (`env fog`:
thickest at its base on the floor under each point (the room's lowest
up-facing level face there, a top-down grid: the streets, not the roofs),
thinning upward with a scale height, animated by drifting noise wisps
carried by a wind) and **fog
volumes** (`fog <id>` items: boxes or spheres with soft edges, their own
density, colour, fill light and wisps) for local mist. Format:
[lighting/README.md](../lighting/README.md), "Environment" and "Fog volumes".

- **Lit by every light and the sun** with a Henyey-Greenstein phase
  (`haze_anisotropy`: forward scattering). High (traced) haze: each cell of
  the haze's froxel volume (Vulkan) or each march step (OpenGL) traces one
  shadow ray to a picked light, one to the sun's disc and one to the sky, so
  moonlight **streams through arches, branches and gaps** (shafts), the air
  under a canopy or arch loses the sky, characters cast volumetric shadows.
  Low haze (Medium; no ray tracing): the same medium marched per pixel in the
  present pass, unshadowed lights, the sun through its shadow map.
- **Soft, slow, wispy**: three octaves of domain-warped gradient noise (no
  blotches, no lattice), drifting with the wind in world units per game
  second (slow by default: mist creeps; it stops with the game); each
  froxel holds the medium's average over its cell, so thin layers and
  volume edges never show slices or steps.
- **Stable**: blue-noise jitter per froxel stratified over frames, every
  random choice of a froxel (its point, the light it picks, the point on it,
  the sun's and the sky's rays) cycling through 16 frames, so a still
  picture converges and stays still; a reprojected temporal blend with a
  long history while the camera is still (each new frame 4 %) and a short
  one while it moves; a 3 x 3 x 3 filter over the cells (depth too); a
  low-resolution volume (`haze_cell` display pixels per cell: Ultra 2, High
  3) upsampled by depth (each pixel reads the volume at its own depth, so
  PS1 texels stay sharp: nothing is blurred across the image).
- **Never hides the scene**: whatever the densities, along any ray the
  atmosphere hides at most `haze_max_opacity` (0.55) of the scene, adds at
  most `haze_max_light` (0.15, soft knee) of light, forward scattering
  toward the moon peaks at `haze_max_forward` (3) and the sun shafts keep a
  limited contrast (`haze_shafts` 0.5); room settings, so a mood may change
  them. `pc/tools/atmosphere_sweep.py` warps to every room with a haze or a
  ground fog and checks, from the game camera and the free camera at 8
  angles and toward the moon, that the picture keeps its detail (Weber
  contrast with vs without the atmosphere) and is never veiled; a quick
  subset is the `atmosphere_sweep` suite.
- **Generated moods** (`pc/assets/environment/atmosphere.json`, written by
  `generate_lighting.py`): Snowfly Forest low ground mist, the Undercity damp
  haze and floor mist, the town, walls and Keep at night a faint moonlit
  haze, a thin mist on the streets and faint shafts, any other open room a
  faint haze; roofed rooms keep
  the project's faint default haze (unchanged).
- **Editor**: Details > **Atmosphere** > "Ground fog" (every value live) and
  "Fog volumes" (Add volume on the surface under the view's centre; Move /
  Size / Turn gizmo in the view; Show the haze alone). Save area writes
  `env fog` / `fog <id>` lines. Settings key `fog` (0) switches every room's
  ground fog and volumes off. RPC `environment` {`haze`, `fog`, `volumes`,
  `remove_fog`, `fog_time`, `fog_global`, `floor_grid` (0: the main floor
  alone, as before; comparisons)}, `graphics` {`haze_debug`,
  `haze_cell`}. Test: `pc/tests/atmosphere_smoke.py`. Costs:
  [pc/docs/Vulkan_Renderer.md](docs/Vulkan_Renderer.md), "Haze, ground fog
  and sun shafts".

#### Fog volumes' own renderer

Hand-placed fog volumes (the first 8 of a room) are not part of the haze's
coarse froxel volume: their own renderer marches each of them per pixel,
lights them with the lights that matter to them and gives them their own
limits (`pc/shaders/vulkan/fog_volume.glsl`, Vulkan `pc/src/vk_fogvol.inc`,
OpenGL `gl_present.c`; design and numbers:
[pc/docs/plans/2026-10-14-fog-volume-renderer.md](docs/plans/2026-10-14-fog-volume-renderer.md)).
Dense, billowing smoke lit and coloured by the fire in it is the target.

- **Density**: the volume's shape (boxes with rounded corners, spheres)
  and height profile (`taper`) times the interactive fog's field times the
  baked Perlin-Worley detail noise, two octaves carried along by the
  field's flow (`detail`, `detail_size`), sampled at every step of the march.
- **Lighting**: per sample, its six most important lights (lights, glows:
  fires, torches, the save point's column; `fog_volume_glow`) and the sun or
  moon with a forward-scattering phase function (`phase`) and a cheap
  multiple-scattering octave (`fog_volume_scattering`), a halo near each
  light (`fog_volume_halo`: a fire glows in its smoke), an ambient term
  from the room's baked light around it and the sky (`ambient`,
  `fog_volume_ambient`: fog in a dark room is dim grey, not black), its fill
  and its own glow (`glow`, `glow_core`: smoke lit from within). Shadows:
  Vulkan keeps a 32^3 grid per volume of the transmittance toward each of
  its lights, the sun and the ambient term (its own density: dark cores,
  lit rims; with ray queries the scene's too: Ashley's shadow in the fog of
  a fire behind her), half of it updated a frame; OpenGL estimates each
  shadow from the volume's mean density over its depth toward the light.
- **Sampling**: Vulkan marches at `fog_volume_resolution` (0.5) of the
  internal resolution, `fog_volume_steps` (48) samples over the parts of
  the ray inside volumes (empty space skipped), up to the scene's depth
  (fog in front of geometry hides it, behind it is hidden); blue-noise
  offsets on a 16-frame cycle; reprojected temporal accumulation (rejected
  where the scene behind changed: disocclusion, a character moving across),
  clamped to the neighbourhood, down to `fog_volume_history` (0.06) a frame;
  a depth-aware 3 x 3 filter; a joint bilateral upsample in the present, in
  linear light before the haze, the post effects and the UI. OpenGL marches
  per pixel in the present (`fog_volume_steps_gl` 20), its offsets fixed per
  pixel.
- **Limits**: exempt from the room's haze limits (`haze_max_opacity`,
  `haze_max_light`: they stay for the generated haze and ground fog); per
  volume `opacity` (the most it hides along a ray, 1) and `brightness`.
- **Cost** (Vulkan RT, 1440 x 1080, Ultra): about 0.5 ms a frame with one
  large volume (grid 0.07, march 0.38, temporal 0.02), 0.7 ms with two.
- **Settings**: `fog_volume_render` (1; 0 puts the volumes back in the haze,
  as before), `fog_volume_resolution`, `fog_volume_steps`,
  `fog_volume_steps_gl`, `fog_volume_history`, `fog_volume_ambient`,
  `fog_volume_glow`, `fog_volume_scattering`, `fog_volume_halo`,
  `fog_volume_shadows` (the scene's shadows with ray queries). Editor:
  Atmosphere > a volume > "Look (its own renderer)", and "Volume renderer"
  below the list (with a debug view). RPC `environment` {`fog_volumes`:
  {`render`, `resolution`, `steps`, `steps_gl`, `history`, `ambient`,
  `glow`, `scattering`, `halo`, `shadows`, `debug` (1 their light alone, 2
  their transmittance)}}; the reply's `fog_volumes` adds `drawn` (per volume
  its lights and ambient). Test: `pc/tests/fog_volume_smoke.py`.

#### Interactive fog

A fog volume with `sim=1` responds to what happens in it
(`pc/src/fog_sim.cpp`; design: [pc/docs/plans/2026-10-13-interactive-fog.md](docs/plans/2026-10-13-interactive-fog.md)):
a top-down field over its footprint that Ashley and the enemies part
around their feet (each its own size: its drop shadow's radius), leaving a
soft wake that drifts with the room's fog wind and settles back; weapon
swings swirl an arc in front of the swinger, spells and items burst it
where they land and casting pushes a ring around the caster. The
restrained presets only part it softly (it only removes fog, a thin pile at
most 1.5 x at a hole's rim); the rich ones (Rolling fog, Thick smoke) curl
into eddies (vorticity on an incompressible flow), billow (a baked 3D noise
carried along by the flow) and shade themselves (dark cores, lit rims).
Everything stays under the medium's limits: for fog that reads as solid,
raise the room's `haze_max_opacity` / `haze_max_light` (room settings).

- **Weights per source**: settings `fog_disturb_player`,
  `fog_disturb_actors` (1, 1), `fog_disturb_attacks`, `fog_disturb_spells`
  (0, 0: off until tried); a volume's `disturb_player`, `disturb_actors`,
  `disturb_attacks`, `disturb_spells` (-1: the global one) override them
  both ways. 0 switches a source off.
- **Per volume**: `sim_strength` (how much a source clears), `sim_recover`
  (seconds to settle), `sim_footprint` (scale on every source's size),
  `sim_trail` (how much motion the fog takes and keeps: the wake),
  `sim_wind` (scale on the room's fog wind for it), `sim_swirl` (0: a plain
  wake; up to 4: vorticity confinement and a pressure solve, so pushes curl
  into eddies, and a pair of eddies is shed at a walker's sides), `detail`
  (billows and fine wisps from the baked noise, flow-mapped along the fog's
  own velocity; 0 smooth), `shadow` (self-shadowing toward the sun or moon,
  else from above: four density steps per sample toward the light inside
  the volume; 0 evenly lit), and `preset=<name>`: the fields not written
  come from `pc/assets/environment/fog_presets.json` (Ankle mist, Knee fog,
  Forest floor, Rolling fog, Thick smoke, Sewer steam, Still pool, Doorway
  draft), so a preset edit updates every volume using it. Emitters (vents,
  a pour or rise direction) are not built yet.
- **Several per room**: the first `fog_sim_budget` (4) interactive volumes
  of a room simulate (64 x 64 cells each, on the CPU, once per game vsync:
  the same at any frame rate and deterministic under the RPC's stepping); a
  volume only ticks while a source is in or near it or its field has not
  settled (within 1 %), so idle volumes cost nothing (a step: about
  0.05 ms, 0.1 ms with swirls, 64-bit; RPC `sims[].ms`). Their fields
  (density, velocity) and the detail noise are one small 3D texture
  (65 x 65 x 69, RGBA8) every pass that
  samples the medium binds (Vulkan traced haze and Low haze, OpenGL traced
  and Low haze); the noise is a tileable Perlin-Worley generated by our own
  code at the first frame (about 0.16 s; nothing is shipped).
- **Save states** carry the fields (a resumed snapshot continues the same
  wake); unsaved volumes and other unsaved lighting edits of a room are
  kept for the session when you walk out of it and back.
- **Editor** (Details > Atmosphere, a volume selected): *Drop to floor*
  (button or **End**, as in Unreal: its bottom face rests on the highest
  floor under its centre and footprint corners; corners over a pit are
  left out), *Fit to floor area* (its footprint becomes the level floor
  around it, from the room's floor grid), and while moving it with the
  gizmo the editor's snapping (point, edge, midpoint, surface: the lights'
  modes and keys) puts its bottom face's centre on the target; *Preset* (pick,
  Reset to preset, Save as preset..., Reload presets), *Interaction*:
  "Characters, attacks and spells part it", Strength, Recovery time,
  Footprint, Trail, Wind, Swirl, Detail, Self-shadow, a weight row per source (tick: this
  volume's own weight, else the global one shown greyed), *Show the field*
  (red cleared, blue piled, on the volume's floor in the view), *Ghost at
  the mouse* (the surface under the mouse parts the fog like a character),
  stamp buttons at Ashley (Burst, Ring, Swing, Vortex: whatever the
  weights), Settle now; "Interactive fog: all rooms" holds the global
  weights and the budget. While the game is paused in the editor the fog
  keeps stepping on the wall clock, so every change previews live.
- **RPC** `environment`: volumes take `preset`, `sim_*`, `detail`,
  `shadow`, `disturb_*`; `drop_volume` / `fit_volume` (an id); `disturb` {`player`, `actors`, `attacks`, `spells`},
  `sim_budget`, `stamp` {`shape` burst|ring|swing|vortex, `source`
  attack|spell|ghost, `pos`, `dir`, `radius`, `strength`, `frames`}, `ghost`
  ([x, y, z] or false), `sim_reset`, `sim_field`, `presets_reload`; the
  reply adds `sims` (per simulated volume: `layer`, `least`, `mean`,
  `at_player`, `actors`, `awake`, `steps`), `disturb`, `sim_budget`,
  `events` (attacks and spells seen, the current battle action) and
  `presets`. Test: `pc/tests/fog_sim_smoke.py`.

#### Dust and particles

Motes of dust that glint where light crosses a room's air and vanish in
shadow: square motes of one or two game pixels, nearest like the PS1's
texels, drifting slowly with a little turbulence. They are the first use
of a small data-driven particle system (pc/docs/Particles.md): emitters
are lighting items (`emitter <id>`, lighting/README.md "Emitters") placed
in Details > Atmosphere > Dust and particles (Add emitter), each taking
its look from an asset in `pc/assets/emitters` (dust_motes.json). The
graphics setting **Dust** (System > Graphics, Details > Graphics, settings
key `dust`, RPC `graphics {dust}` or `particles {level}`) is Off by
default: Off draws nothing (the picture as before), Low `dust_low` of each
emitter's particles, High all. The motes are lit by their strongest
`particles_lights` lights and glows and the sun, each with a shadow ray
(Vulkan ray queries; OpenGL the path tracer's scene within
`particles_cpu_rays` rays a frame). Test: `pc/tests/particles_smoke.py`.

### Lighting quality presets

Lighting has quality presets so lower-spec PCs run it (`pc/src/lighting_quality.cpp`):
the toolbar's **Lighting** dropdown picks one, and Details > Graphics >
**Lighting quality** shows every setting by group (like Unreal's scalability
settings). A preset sets its keys; changing any of them afterwards (editor,
RPC, settings file) makes the preset **Custom**. Per-room values (light
intensity, light size, haze density: the Lighting and Atmosphere tabs) still
apply on top.

| Preset | Shadows | Indirect light | Haze | AO | For |
| --- | --- | --- | --- | --- | --- |
| Original | none (the PS1's baked light only; dynamic lights off) | baked vertex colours | off | off | any |
| Low | shadow maps, soft PCF | baked | off | on | integrated GPUs, no ray tracing |
| Medium | shadow maps, contact-hardening PCSS | probe GI (else off) | low (unshadowed) | on | mid-range GPUs, no ray tracing needed |
| High | ray-traced soft shadows, glows/candles cast shadows, characters shadow the baked light | probe GI (else off) | high (volumetric shadows) | on (traced) | entry ray tracing |
| Ultra | ray-traced soft shadows (2 rays), glow and character shadows | per-pixel path tracing, NVIDIA NRD | high | off (the path tracer) | discrete ray-tracing GPUs |

Each preset value is a list of choices in order of preference, and applying a
preset takes the first one this backend can run: on Vulkan without ray
queries (or `ROOD_VK_RT=0`) and on OpenGL without 4.3 compute shaders,
ray-traced shadows become shadow maps (PCSS), high haze becomes low, path
tracing becomes off; OpenGL with compute runs the GL path tracer (NRD is
Vulkan only: the filter there). What runs is decided again every frame, so a
Custom "traced" on a machine without a tracer draws shadow maps, and the
editor greys out what cannot run with the reason for this backend. GI
resolution is capped at 1.5 on integrated GPUs. Probe GI (`gi_method
probes`) comes from the probe GI work; until a build has it (a
`pc_probe_gi_available()` that returns 1), Medium and High fall back to the
next lower choice (off) and the editor lists "Probes (not available)".
Screen-space GI is reserved (not implemented).

What the tiers add: **AO** darkens the baked and indirect light in creases
and under props: traced with two short rays per GI pixel (accumulated with the
baked-light visibility) where Vulkan ray queries exist, else screen-space AO
from the depth buffer in the present pass (12 samples, no extra pass).
**Shadow map filters**: hard (one tap), PCF (8 taps, `shadow_map_softness`)
and PCSS (a blocker search over the light's size, then a penumbra as wide as
the blockers' distance gives: sharp at contact, softer further away; slope
scaled biases), the same on GL cube maps and Vulkan's atlas
(`vk_shadows.c`). **Haze** Low is unshadowed in-scattering of every light
and the sun (through its shadow map) in the present pass (8 jittered steps
through the room's medium: haze, ground fog, fog volumes; the traced haze's
phase function and densities); High is the traced haze (Vulkan froxel
volume, GL per-pixel march) with the lights', the sun's and the sky's
shadows. Haze off also switches the ground fog and the volumes off. **Original** is the PS1's look exactly: no
dynamic lights, the baked light at its own scale (the room's `baked_lighting`
only applies with dynamic lights), the game's drop shadows.

First run: with no settings file yet, the preset is detected (a settings file
from before presets, without `lighting_preset`, loads as Custom so its tuned
lighting keys are kept): Vulkan ray queries -> Ultra on a discrete GPU,
High on an integrated one; no ray queries (OpenGL, or Vulkan without them)
-> Medium on a discrete GPU, Low on an integrated (or software) one.
`ROOD_GPU_CLASS=integrated|discrete` overrides the GPU class,
`ROOD_LIGHTING_PRESET=name|auto` the preset. Detection is not saved by
itself (it repeats until the settings are saved); a short benchmark could
refine it later. Without `ROOD_SETTINGS` (tests) the built-in values stay and
the preset shown is whichever matches them.

Keys (settings file; RPC `graphics` reads and writes the same names, with
`lighting_preset` applied first):

| Key | Values | Preset key |
| --- | --- | --- |
| `lighting_preset` | `original`, `low`, `medium`, `high`, `ultra`, `custom` | |
| `dynamic_lights` | 0/1 | yes |
| `gi_method` | `off`, `screen` (reserved), `probes`, `path` | yes |
| `gi_resolution` | GI pixels per native pixel (0.25-4) | yes |
| `bounces`, `rays_per_pixel` | path tracer | yes |
| `gi_denoiser` | `raw`, `filter`, `nrd` (numbers 0-2 still load) | yes |
| `shadows` | `off`, `maps`, `traced` | yes |
| `shadow_map_filter` | `hard`, `pcf`, `pcss` | yes |
| `shadow_map_softness` | PCF cone (and PCSS's least penumbra) | yes |
| `shadow_rays` | traced shadow rays per light per pixel | yes |
| `glow_shadows` | glows (candles, torches) shadow their light | yes |
| `characters_shadow_baked` | characters' contact and glow shadows on the baked light | yes |
| `haze` | `off`, `low`, `high` | yes |
| `haze_cell` | the traced haze's froxel size in display pixels (Vulkan; 2-8: smaller gives sharper shafts) | yes |
| `ao`, `ao_radius` | ambient occlusion and its reach (world units) | yes |
| `ao_strength` | 0-1 | no |

The older keys `path_traced_light` and `traced_shadows`, and RPC `gi` /
`rt_shadows`, still work (they set `gi_method` and `shadows`). The section's
Display part (anti-aliasing, frame pacing) is not part of the presets. Measured GPU
time per preset (save room, a test light, RTX PRO 6000, RPC `perf`):
`pc/tests/lighting_presets_smoke.py` prints it for each backend.

A GPU too slow for the path tracer (OpenGL): at most two presented frames
are queued on the GPU (`gl_present.c`; `ROOD_FRAMES_IN_FLIGHT` 1-8), so the
CPU waits for the GPU instead of queueing frames without bound (that grew
to seconds of latency and, ~20 s deep, the NVIDIA driver dropped the work:
a black frame). When the tracer alone takes longer than its budget (RPC
`graphics` `gi_budget`, `ROOD_GI_BUDGET`; auto 16 ms, 50 ms in fast mode,
0 traces every present) it runs on every n-th present and the presents
between show its last result. `ROOD_GI_SLOW=n` (testing) slows the tracer
n-fold; `pc/tests/gi_lag_smoke.py` covers both.

## Plugins and Lua (Milestone 0)

Plugins are folders with a manifest and Lua 5.4 code: shipped ones in
`pc/plugins` (the example `rood.example` is off), yours in
`pc/user/plugins`. Each runs in its own sandbox with time and memory
budgets; a plugin that keeps failing is disabled, never the game. Elevated
capabilities (files beyond its folder, later network or memory access)
need the "Allow plugins to request elevated permissions" switch and a
grant per plugin. F1 > Window > Lua console evaluates Lua and lists the
plugins; RPC `lua` drives it in tests. See `docs/Extensions.md`.

## Developer control interface (JSON-RPC)

Set `ROOD_RPC=/path/to/socket` and the game listens on that Unix socket (mode
0600) for JSON-RPC 2.0, one object per line. Requests are serviced on the game
thread once per vsync, so each method runs at a frame boundary; while the game
is paused a request is served as soon as it arrives (the paused window still
redraws at about 60 Hz, and after each request):

| Method | Params | Result |
| --- | --- | --- |
| `status` | | vsync and battle-frame counters, pause state, injected buttons, `display_masked` (SetDispMask(0)), `presents` (images presented) |
| `wait` | `timeout_ms` (default 1000, at most 60000) | the `status` reply, sent once the game is paused with no step left (or at the timeout): a step's end without polling |
| `pause` | `paused` (default true) | stop or resume at vsync boundaries |
| `step` | `vsyncs` | run exactly N vsyncs, then pause |
| `rumble` | `reset` | the game's actuator bytes (`small`, `large`) and the SDL motor values last sent (`low`, `high`, 0..65535) with the number of rumble calls (`pc/src/boot_gamepad.c`) |
| `input` | `buttons` (name or list), `right_stick` (`[x, y]`, -1..1, down +y), `left_stick` (the same: analog movement), `triggers` (`[l2, r2]`, 0..1 past the press point), `vsyncs` | hold PS1 buttons and/or the right stick (the camera) and/or the triggers' analog travel (the map's zoom; the L2 / R2 bits come from `buttons`); works unfocused |
| `camera_stick` | the settings without `camera_stick_` (`enabled`, `speed`, ..., `r3_reset`, `idle_reset`, `keys`), `action` (`reset`) | the right-stick camera: settings and state (zoom, distances, collision hit, yaw; the first-person look: `first_person`, `fp_looks`, `fp_step`) |
| `camera_options` | `map_invert`, `map_controls`, `fp_invert_y` | the optional map panning and first-person up/down inversions and the map's stick controls (settings `qol_map_invert`, `qol_map_controls` 0 Modern / 1 Original, `qol_fp_invert_y`) |
| `skip_charging` | `mode` (0/1 or `off`/`skip`), `who` (0/1 or `mine`/`all`), `name`, `hold_mine`, `hold_enemy` (seconds), `kinds`, `pump`, `pin`, `reset` | battle charging skip (settings `qol_skip_charging`, `qol_skip_charging_who`; pc/src/dev_rpc.c has the fields): whether this vsync is in a wind-up and skipped or hidden, the counters since the last reset (wind-ups, their vsyncs per phase, skipped, hidden, presented, wall `ms`), the view at the last release, the actions that ended; tests: `kinds` (a mask of spells, enemy arts, Break Arts, items), `pump` (the effect's files a step a frame when false), `pin` (seed the random numbers at each action's end) |
| `fast_travel` | `set` (`enabled`, `cost` 0..3 or `free`/`flat`/`scaled`/`game`, `flat`, `scale`, `prompt`), `press`, `audit` | fast travel (battle builds; [docs/Fast_Travel.md](docs/Fast_Travel.md)): the settings, whose unlock is in effect (`whose`: `off`/`port`/`game`, `unlock` as MENU0 reads it), the state the rules read, `blocked` and `why` (the Travel button's reason, "" when it opens the list), each point's `state`, `raw` and applied `cost`, `current`, `refused`, the press counters, the `last` trip checked on arrival; `press` presses the Travel button once; `audit` adds each destination's Circle object read from the disc |
| `button_roles` | `confirm_cross`, `field_cross_attack`, `symbol_exceptions` | the optional button roles (battle builds; settings `qol_confirm_cross`, `qol_field_cross_attack`): both options, the game's context now (`menus`, `field`, `targeting`, `game`), whether Circle and Cross are exchanged there (`swap`) and each role's button (`confirm`, `cancel`, `attack`, `interact`, `target`), the game's own ○ / × drawn since start (`drawn`: for `text` and `sprite` how many of each as shown and how many were exchanged, `swapped`); `symbol_exceptions` false (tests) exchanges the ○ / × that name buttons the roles never move too |
| `weapon_slots` | `enabled`, `name_ticks` | the optional weapon slots (battle builds): the option, overlay/assign/swap state, field mode, each weapon's slot and each shield's slot bits, what Ashley's battle record has equipped, `name_ticks` and the name's ticks left (`msg`), the labels' and hint's places |
| `ui_menu` | `modern`, `pointer` | the modern menus (`pc/src/ui`, battle builds): sets `ui_menus`; `model_heap_extra` (bytes, tests: the Ashley model's heap check asks for that much more); `pointer {x, y, click, right, wheel, down, middle}` is the next drawn frame's mouse in layout units (1280 or 960 x 720; hit tests as a moved pointer; down / middle: that button held, drags); the shell: visible, holding (closed, a result held during a model load, still drawn), menus, tab, tabs, rows (id, label, enabled, reason when greyed, value), focused row, the Equipment screen; `theme` (the colours shown: `tint` id, `tint_rgb` 0..31, `ground`, `panel`, `stage` as #rrggbbaa, `rule`, `rule2`, `dim`, `ash`); `system.rows[].swatch` (#rrggbb: Menu tint's colour chip); `map` (the Map frame: state, MENU5's published scene / room / camera, areas, rooms, completion, the list's cursor, request counters, the drawn pointer targets `hits`, or null) and `map_heap_free`; `system.manual` (the Quick manual: mode topics / reading, topic, label, desc, row, page_top, line, lines, line_count, page, pages, loaded, square, k, size, overflow, unknown, the page's ten `page_lines`, sprites, rules, hidden, `art` (button-art sprites) and `art_prompts` (drawn as the device's prompts), the `sfx` counters, the drawn `hits`, or null; `system.manual_sfx`: the manual's requested sounds, on or off); `container` (the native Container screen while its MENU7 run is latched, else null: phase, m7_state, session, mode, tab, rows, cursor, menu, card, counts, prompt state, counters, the drawn `hits`; `pc/docs/Modern_Menus.md` "Container"); `data` (the native Data screen while armed or framed, else null; `container` 1 for the Container's save list: run, phase ops / card / files / prompt / wait / busy, state, op, save_ok, at_point, in_battle, warp_blocked, cursor, card, file, page, cancelled, ops_row, msg, msg_text, prompt, progress, fade, files_valid, files[] (state, generation, time, saves, hp, mp, location, clear, map, current, newest, name), cards (per card: -1 not checked, -2 no card, else its saves), card_sel, journey, goal {kind, a, auto}, seq, presses, busy_drops, rejected, expired, menu7_gated, settling, hover, the drawn `hits`); `backdrop_kept` (0 / 1: the presenter holds a picture of the world for the Ashley tab's model) and `backdrop_built` ([keep count, count the wait asked for] when the Ashley model was last built; [-1, 0] none yet) |
| `container` | `location` | tests (battle builds): the save room's container opened as the field opens it (BATTLE `vs_menu_frameworkOpenChestStorageMenu`, then the field's menu mode; `location` the container's number, default the room's save point), only with Ashley free to act; answers `opened`. `chest` `open=` also opens a container object (flag >= 64) |
| `card` | `fail_writes`, `unformatted` | tests that save (battle builds): `fail_writes` refuses the card's writes, `unformatted` makes the cards read as unformatted until one is formatted; answers `writes` (data writes so far), `fail_writes`, `unformatted` |
| `release` | | drop injected buttons |
| `state` | | zone, room, start state, music, HP/MP, risk, Ashley's position |
| `read` / `write` | `address`, `length` / `hex` | guest RAM and scratchpad (read also host data) |
| `game_state` | `parts` (a list of `inventory`, `weapons`, `shields`, `armour`, `accessories`, `equipment`, `workshop`, `labels`, `craftable`; default all but `craftable`) | the player state as Lua's `rood.game` queries give it, one member per part (null: no player, no workshop), field by field in [docs/Extensions.md](docs/Extensions.md) "Player state": the bag (counts, items, keys, sigils, blades, grips, gems), each weapon with its blade, grip and gems, shields, armour, accessories, the equipment slots, the workshop and its materials, every combination it allows with results; read only (the state hash is unchanged); computed fresh for each request, also while paused |
| `combine_preview` | `kind` (`blade`, `shield`, `armor`), `a`, `b` (records, from 1), or `a`, `b` as `{kind, record}` | the game's own combine (MENUC's) of the two on copies: `kind`, `first`, `second` (`record`, `name`), `allowed` and `why` (the current workshop), `result` (a part), `raw` (hex: the record the Combine screen would store in the first's place); changes nothing; an error when the game would not combine them |
| `screenshot` | `path` | displayed frame (native resolution) as a PPM |
| `present_dump` | `path`, `count` | the next presented window image (as seen, after scaling and post-processing) as a PPM; with `count`, that many consecutive images to `<path>.0000.ppm`, ... (written a few presents later on the game thread). While a burst is armed, a paused game does not redraw, so a burst holds stepped presents only |
| `gpu_dump` | `path` | the whole scaled hardware VRAM target as a PPM |
| `gi_probe` | `u`, `v` (display area, 0-1), or `x`, `y`, `z` (a world point: where it is on screen) | the game view's last GI result there (GL and Vulkan): `indirect`, shadow `visibility`, `baked_visibility` (characters' contact and glow shadows on the baked light), `extra` (Vulkan: glow light; GL: haze), and the `u`, `v` it read |
| `gpu_draw` | `packet` (GP0 words, hex), `texture` (hex texels) with `texture_x/y/w/h`, `area_x/y/w/h`, `offset_x/y` | tests: load texels, set the drawing area, draw the commands on both rasterizers (`flipped_sprite_smoke.py`) |
| `occlusion` | any `occlusion*` settings key (`occlusion`: `off`/`fade`/`fade_silhouette`/`silhouette`; tints as [r, g, b]) | get/set occlusion in play; the reply has every setting and this game frame's `subjects` (slot, enemy, center, ellipse half axes, fade, hidden, rays blocked of 5) |
| `graphics` | `scale`, `filter`, `aspect`, `widescreen` (16:9 / 4:3: the old switch), `view_aspect` (`4:3`, `16:9`, `auto`, `21:9`, a ratio), `view_aspect_min`, `view_aspect_max` (the reply's `view`: aspect, n, margin, mode) (with `widescreen_cover`, `widescreen_layout`, `widescreen_scene`, `widescreen_trace` N, `undrawn_debug`), `perspective`, `show_depth`, `native_room`, `gameplay_walls` (`original`/`smart`), `gameplay_walls_ghost`, `ui_upscale`, `ui_subpixel`, `ui_text` (`original`/`font`), `ui_text_layout` (`line`/`glyph`), `ui_text_bubble_align` (`centre`/`left`), `ui_text_overlay` (`auto`/`off`), `ui_lines` (`joined`/`legacy`), `ui_outline_boost`, `ui_bubbles` (`original`/`vector`), `ui_bubble_outline`, `lighting_preset` and the lighting quality keys, ..., `aa` (`off`/`fxaa`/`smaa`/`msaa2`/`msaa4`/`msaa8`/`ssaa`[factor], joined with `+`), `aa_downsample`, `menu_studio` (0/1: the menu model's own studio light), `menu_light` (its rig, `pc/docs/Modern_Menus.md`: `{field: value}` sets fields live (`key_intensity`, `key_color` [r,g,b], `key_direction` [x,y,z], `key_azimuth`/`key_elevation` degrees, likewise `fill_*`, `rim_*` with `rim_power`, `rim_lift`, `ambient_sky`/`ambient_ground`/`ambient_intensity`, `exposure`, `saturation`; clamped), `"reset"` the shipped rig, `"save"` into the theme file ($ROOD_UI_THEME), `true` reads; the reply's `menu_light` has every field and `edited`) | get/set renderer options; the reply adds `lighting_caps` (backend, ray tracing, GPU class), `lighting_autodetect` and `lighting_unavailable` (why a choice cannot run here) |
| `ui_upscale` | `verify`, `reset`, `redraw` (path), `mask` (path), `poke` (`[x, y, w, h, value]`), `regions` (N) | the 2D magnification cache: backend, factor, hits/misses, CPU ms per frame, display area; `verify` checks the atlas against the CPU MMPX (`mismatches`, `foreign`: texels not in their source); `redraw` draws the newest frame again as recorded with the current options and dumps the scaled target (compare options on the same frame), `mask` writes where magnified 2D was drawn since the last mask (1024 x 512 PGM), `poke` rewrites a VRAM rectangle as LoadImage would, `regions` lists the cached regions drawn lately (tests) |
| `button_prompts` | `button_prompts` (mode), `device` (`playstation`/`xbox`/`nintendo`/`keyboard`, as a device used last would set it) with `variant` (3/4/5 PlayStation, 360 Xbox), `bind` (`{"bind_key_circle": "c", "bind_pad_circle": "south"}`), `icon` (a button name) with `size`, `clear_shown`, `style`, `scale`, `dpad` (`cross`/`dim`/`lit`), `cross_actions` (0-15: the shortcut cross's usable arms, bits up, left, right, down, whatever the game reports; -1 the game's), `mask` | the mode, the family drawn, the device, `generation`, the glyph each PS1 button shows, the bindings, `shown` (the icon each prompt on screen was drawn with since `clear_shown`, `text` and `sprite`, the shortcut cross's `dpad` and its lit `dpad_arms`), `style`, `scale`, `dpad_mode`, `cross_actions`, regions drawn from icons (`regions`) and fallen back (`failed`); `icon` adds the native menus' image (`pc_prompt_glyph`: size, uv) |
| `ui_bubbles` | `path` (N) | vector talk bubbles: frames reported, verified, fallen back (`mismatched`), drawn; line segments the hardware path drew (`lines_drawn`); native pixels per output pixel; the recent bubbles (shape, flip, tail, outline bounds drawn and the game's whole-pixel points, thickness); `path`: bubble N's outline points |
| `ui_text` | `ui_text` (`original`/`font`), `layout` (`line`/`glyph`), `bubble_align` (`centre`/`left`), `lines` (path: the newest frame's laid-out lines as JSON), `style` with `font`, `stretch`, `slant`, `embolden`, `aspect`; `render` ([tpage, clut, u0, v0, u1, v1]) with `factor`, `path`; `scale` (the UI text scale, tests); `forget_signs` | the text fonts: option, each style (font, placement, `loaded`), fonts loaded, glyph fields made, glyph regions drawn from fonts (`regions`, of them `labels`) and fallen back (`failed`), the labels drawn (`labels_drawn`), signs and battle popups drawn from fonts (`signs_drawn`, `popups_drawn`, `popup_glyphs`), the newest frame's popup digits (`popups`: digit, x, y) and `scale`; a `style` with values changes it as the `ui_text_<style>_*` settings do; `render` draws that region from the font into `path` (little-endian PS1 colours) and adds its size |
| `redraw` | | the newest frame drawn again as recorded with the current options (MSAA, ...) and presented until the game draws another: pause first, then compare options on one frame (`aa_smoke.py`) |
| `settings` | `action` (`save`, `load`), `apply` (a settings line or a list of them, applied now, not saved), `get` (a key) | the `ROOD_SETTINGS` file (a loaded preset applies at once); `line`: the key's line as a save would write it (null: none) |
| `sfx` | `reset` | the sounds played through `vs_main_playSfxDefault` since the last reset (a `ROOD_PC` count in `main.c`): bank 0x7E's `change`, `select`, `leave`, `invalid`, every id of it (`menu`), the other banks' total (`other`) |
| `perf` | `reset` | GPU time per presented frame since the last reset (`ROOD_PERF=1`; Vulkan timestamps, GL timer queries; Vulkan adds `sections`: ms per frame of `draw`, `present`, `aa`, `downsample`, the GI passes); GL adds `presents`, `gpu_wait_ms` (CPU waits for frames in flight), `gi_traced`/`gi_reused`, `gi_gpu_ms`, `gi_budget_ms`, `gi_interval` (path tracer cadence); with `ROOD_PERF=1` also the game thread per vsync (`pc/src/frame_cost.h`): `cpu_vsyncs`, `cpu_sections` (ms: `vsync` = `game` + `host`, `draw`, `raster`, `emissive`, `upload`, `readback`, `gpu_copy`, `fence_wait`, `present`, `debug_ppm`, and the Vulkan present path's calls `acquire`, `submit`, `queue_present`, `gpu_alloc`, `pipeline`, `idle`, `pool_reset`, `swapchain`; see Vulkan_Renderer.md "ROOD_PERF") and `cpu_counts` (`upload_kb`, `uploads`, `readbacks`, `gpu_copies`, `hashed_texels`, `passes`, `barriers`, `raster_px`, `skipped_px`); `pc/tools/frame_cost_bench.py` measures a few game moments with them |
| `lighting_autodetect` | `ray_query`, `integrated` | the first-run preset for those capabilities |
| `render_stats` | | native lists/instances/triangles and room triangles drawn from packets in the last frame; running counts: `afterimages_skipped` (triangles of the game's frame-buffer afterimage left out of free-camera views), `rain_drops` / `rain_drops_hidden` (the game's rain drops and splashes asked about, of them left out of the picture behind or beneath room geometry) |
| `editor_ui` | `visible`, `help`, `tab`, `details`, `lighting_menu`, `rooms` | open or close the editor and its Keyboard shortcuts window (`rooms`: the Room Browser); `tab` `outliner` or `place`; `details` a Details tab (`lighting`, `inspector`, `atmosphere`, `post`, `graphics`, `diagnostics`); `lighting_menu` opens the toolbar's quality dropdown |
| `editor_overlay` | `points`, `edges`, `update` | overlay state (points and edges shown, hidden-line test, cost) and N shown points/edges with window pixels |
| `editor_snap` | `x`, `y` (or `u`, `v`), `modes`, `apply`, `highlight`, `clear` | the snap target a light drag would find there, with the lit neighbours and their weights; `apply` moves the selected light |
| `actors` | `action` (`list`, `add`, `set`, `remove`, `select`, `sample`, `suggest`, `light_fixture`, `attach`, `fixture_triangles`, `save`, `save_prefab`, `apply_prefab`, `from_lights`), `prefab`, `position` or `x`/`y` (`u`/`v`), `modes`, `params`, `reset`, `index`, `time`, `animate`, `glows` | light actors in the room (see `pc/src/dev_rpc.c`); `time` fixes the animation clock (null: live) |
| `glows` | `action` (`list`, `select`, `set`, `reset`, `solo`), `id`, `enabled`, `intensity`, `tint`, `size`, `reach`, `shape` (`auto`, `sphere`, `column`), `smoothing`, `shapes` (0 every glow a sphere, 1 enclosing glows as columns, 2 solid columns: comparisons), `shadow_core`, `shadow_clear` (a column's shadow core and clear middle, fractions of its radius: 0.25, 0.4), `column_baked` (a column's weight in the baked light's shadows, 3; 0: its colour's), `fragments` | the room's glows (`pc/src/glows.c`): id, key, name, category (fixture, magic, effect), casts_shadows, smoothed and raw position/colour, presence, traced, `shape` (`kind` sphere/column/solid, `centre`, `half_axis`, `radius`, `shadow_core`: what the tracers sample, [Glows.md](docs/Glows.md) "Enclosing glows"); the tracers' light `energy` (and `raw_energy` unsmoothed), per category (`categories`), `casts` (bit i: traced emitter i may cast shadows); select/set/reset/solo take fixtures and magic glows only; `smoothing` sets every kind's; `fragments: true` adds this update's glowing triangles and their glows |
| `lights` | `action` (`suggest`, `save`, `reload`, `add` {`position`}), `select`, `baked` | the room's lights (zone, room, `dirty`, `loads`: layer loads so far, status); `reload` reads every lighting layer of the current room from disk at once (unsaved edits are dropped) instead of waiting for the editor's file poll (twice a second of wall-clock time, which fast stepping outpaces): scripts write a room file, call `reload`, then count frames. The poll keeps the files' times as read, so it does not load them again, and the renderers' history resets (path tracer, NRD, probes) follow a hash of the lights, so a changed light resets them once |
| `prefabs` | `reload` | the prefab library (built-in and user), parameters and problems |
| `editor_place` | `item` / `prefab` / `light`, `phase` (`begin`, `move`, `drop`, `cancel`, `double_click`, `state`), `x`/`y` or `u`/`v` | a drag from Place Actors, as the mouse would do it |
| `post` | `layer` (`gameplay`, `cutscene`, `room`, `room_cutscene`), `set` {field: value}, `clear` ([fields] or `all`), `preset`, `context` (`auto`, `gameplay`, `cutscene`: preview), `stack`, `blend_time`, `fft_size`, `save_preset`, `snap` | post-processing profiles (docs/Post_Processing.md): `context`, `detected`, `event`, `lens_blur_off` (`title`, `attract`, `menu`, `no_player` or ""), `grade`, `bloom`, `ev`, `focus`, `flags`, `blend`, `target` and `shown` values, every layer, `presets` |
| `environment` | `sun` {`enabled`, `azimuth`, `elevation`, `color`, `intensity`, `angle`, `shadows`}, `sky` {`enabled`, `zenith`, `horizon`, `ground`, `intensity`, `sun_tint`, `ambient`}, `remove` (`sun`, `sky`, `all`), `global` | the room's sun and sky (`defined`: the room has the item; setting a field of one it lacks adds it), `active`, `global` (settings key `environment`), the renderers' packed record (`gpu`) and its `hash`; an edit marks the room dirty (save with `lighting` `save`) and is one undo transaction; `raining` (the room's weather, scripts included); with `rain_probe` [x, y, z], `rain_hidden`: whether a rain drop there is left out of the picture (room geometry above it or between the frame's camera and it) |
| `environment` (fog) | `haze` {`density`, `anisotropy`, `glow`, `max_opacity`, `max_light`, `shafts`, `max_forward`} (room settings), `floor_grid`, `fog` {`enabled`, `density`, `height`, `offset`, `noise`, `scale`, `wind`, `color`, `fill`, `sky`}, `remove_fog`, `volumes` [{`id`, `remove`, `enabled`, `shape`, `name`, `pos`, `size`, `yaw`, `density`, `edge`, `color`, `fill`, `noise`, `sim`, `sim_strength`, `sim_recover`, `sim_footprint`, `sim_trail`, `sim_wind`, `detail`, `opacity`, `brightness`, `phase`, `ambient`, `glow`, `glow_core`, `taper`, `detail_size`, `disturb_player`, `disturb_actors`, `disturb_attacks`, `disturb_spells`, `preset`}], `fog_time` (seconds, -1 live), `fog_global`; the interactive fog: `disturb`, `sim_budget`, `stamp`, `ghost`, `sim_reset`, `sim_field`, `presets_reload` ("Interactive fog"); `fog_volumes` {`render`, `resolution`, `steps`, `steps_gl`, `history`, `ambient`, `glow`, `scattering`, `halo`, `shadows`, `debug`} ("Fog volumes' own renderer") | the same reply plus `haze`, `fog` (with the room's main `floor` and its `floor_grid` {`n`, `corner`, `cell`, `heights`}), `bounds`, `volumes`, `fog_volumes` (with `drawn`), `fog_global`, `fog_time`, `sim`, `sims`, `disturb`, `sim_budget`, `events`, `presets` |
| `particles` | `level` (Dust 0-2), `low`, `time` (seconds, -1 live), `debug`, `untraced`, `show`, `settings` {`glow`, `lights`, `glow_shadows`, `cpu_rays`}, `reload_assets`, `emitters` [{`id`, `remove`, `name`, `asset`, `pos`, `yaw`, `enabled`, `seed`, any asset field}], `add` {`asset`, `pos`} or {`asset`, `here`}, `select`, `motes` {`emitter`, `offset`, `max`}; checked whole before anything changes | the settings, `renderer`, `path` (`traced`, `untraced`, `off`), `scene` (`gi`, `own`, `cpu`, `none`), `motes`, `cpu_ms`, `display`, `view`, `assets`, `emitters` (with their resolved `fields` and `drawn`), `mote_list` (each mote's `pos`, `cell`, `size`, `sz`, `colour`, `light`, `open`, `won`) |
| `lighting` | `action` (`layers`, `save`, `revert` {`id`}, `promote` {`ids`}, `reload` (as `lights` `reload`), `packs` {`packs`, `active`}, `discard_dangling`, `poll` (the live reload's check, now)) | the room's lighting layers (files, entries, version), the effective items with their layer badges, deleted ids, problems (dangling overrides), the user layer as it would be saved |
| `fixtures` | `action` (`list`, `set` {`type`, `params`, `offset`, `fixture_radius`, `glow`, `enabled`, `review`}, `save`, `revert`, `regenerate` {`scope`}), `type`, `all` | the fixture catalog's types in the room (or one, or all), the room's typed actors and glows (`muted` 4: suppressed by the type); type edits apply live to every instance (`pc/docs/Fixture_Catalog.md`) |
| `rooms` | | every zone and room read from the disc (zone, room, location, scene, entries, `floor` [width, depth] in cells, name, area), the current room, whether warped, the warp's phase |
| `room_goto` | `zone`, `room`, `entry`, `cell` [x, y, z, facing], `enemies`, `scripts`, `block_saves`, or `action` (`return`, `clear`, `cancel`, `status`) | ask the game to load a room (taken in the field loop); phase 0 idle, 1 requested, 2 loading, 3 arrived, 4 done; `cell` arrives on that floor cell through a made-up door (an error when it is off the room's floor: x, z within `rooms`' `floor`, y 0-1) |
| `material_review` | `action` (`status`, `open`, `load` {`path`}, `list` {`status`, `preset`, `confidence`, `zone`, `offset`, `limit`}, `select` {`id`, `stable`, `index`, `next`, `previous`, `undecided`}, `preview` {`on`, `highlight`}, `preset`, `tune`, `go` {`room`}, `decide` {`decision`: `accept`/`reject`/`clear`}, `settings`) | the in-game Material review of the rollout's proposals ([docs/Materials.md](docs/Materials.md) "Reviewing in the game"): a proposal's preset previewed in place, before/after, a pulsing highlight of its surfaces, Go to its rooms (also rooms no door leads into); accept writes one user-layer entry scoped to its rooms; decisions in `review_state.json` beside `proposals.json` |
| `ending` | | developer jump: the field's next frame plays the ending (ENDING.PRG: credits, score and rank) and returns to the title, which offers the clear-data save; battle build |
| `editor_undo` | `action` (`list`, `undo`, `redo`, `begin`, `end`, `jump`), `steps`, `name`, `done` | the undo history (`done`, names, `undo`/`redo` names, `open`); each editing request (`actors`, `glows`, `lights`, `environment`, `editor_place`, `room_groups`, `uv_effects`, `editor_snap` with `apply`) is one transaction, `begin`/`end` hold one open across requests (a drag) |
| `editor_input` | `keys` (`delete`, `backspace`, `escape`, `enter`, `tab`, `f2`, a letter or digit), `text`, `ctrl`, `shift`, `focus` (`search`, `none`) | keys and text through SDL's event queue (the keyboard's path); replies `visible`, `want_text_input`, `item_active`, `gizmo` |
| `editor_view` | `focus` | the cutaway's focus (`[x, y, z]` fixes it, null: automatic), whether it is `hidden` and how far the cut has faded in (`amount`) |
| `snapshot` | `action` (`save` {`path`}, `autosave`, `hash`, `available`) | save states (`pc/src/snapshot.c`, Linux): `save` writes the whole game state at this vsync to `path` (reply once written); `autosave` to the auto-snapshot (`ROOD_AUTOSNAP`, default `pc/build/resume/last.snap`); `hash` gives FNV-1a hashes of guest RAM, scratchpad, I/O page, native game statics, overlay statics and VRAM, and this build's `code_key` and `layout_key`. `ROOD_SNAPSHOT=path` at launch resumes such a file, paused, or exits with the reason; `ROOD_RESUME=path` resumes it running, or boots when it does not fit ([save states](#back-at-the-same-moment-after-a-rebuild-save-states)) |
| `restart` | `paused` | autosave, then run the executable again (a rebuilt one) resuming it at this vsync, running unless `paused` (`pc/tools/dev_loop.sh`); replies `saved`, `vsync` before the restart |
| `quit` | | exit (with `ROOD_AUTOSNAP` set, after saving the auto-snapshot at the next vsync) |

Button names: `up down left right cross circle square triangle l1 r1 l2 r2 l3 r3
start select`.

`pc/tools/rood_rpc.py` is the client: a Python API (`Game.launch()`, `run`,
`press`, `state`, `screenshot`, `read_symbol`), a CLI (`launch`, `call`,
`symbol`) and `--rpc`, a stdin/stdout JSON-RPC bridge that adds `symbol` and
`read_symbol` (resolved with `nm`, since the build is not position independent).
`Game.launch()` runs headless unless `window=True` (see "Running the tests"
for the EGL and Xvfb modes), and uses a scratch memory card unless `card=` is
given; `fast=True` drops the 59.94 Hz pacing, which RPC stepping does not
need. `run(n)` waits as long as the game keeps advancing (a loaded machine
path tracing on OpenGL can take seconds per vsync) and fails when no vsync
passes for `Game.STALL` seconds (a hang). `reload_lights()` is RPC `lights`
`reload`: tests that write room lighting files call it right after writing. `rood_rpc.py headless` prints the mode and GPU this machine gets.
`wait_presents(n)` waits for n more presented images (after a graphics change,
instead of a sleep); `present_dump` images appear under their name only when
complete. `Game.launch(snapshot=path)` resumes a save state.
`ROOD_RPC_PROFILE=path` logs every call's time (`run.py --profile`).
RPC `card {fail_writes, unformatted}` is for tests that save: `fail_writes`
refuses the card's writes (as a Room Browser warp does), `unformatted` makes
the cards read as unformatted until one is formatted; it answers the number
of data writes made so far (`writes`) and both flags. Tests that can save use temp copies of
a card (`card_fixtures.card_guard`), never `pc/save`.
`pc/tests/rpc_smoke.py` covers it.

Crashes print `[crash]` and a `[stack]` line; `kill -USR1 <pid>` prints the
stack of a running game. `pc/tools/where.sh resolve` turns those lines into
function names. `ROOD_SNAP_EVERY=N` saves every Nth displayed frame.

## Contributing lighting

Lighting contributions arrive as pull requests that change only
`lighting/` (format: [lighting/README.md](../lighting/README.md)):

1. Light rooms in the editor (`pc/run-game.sh`, Escape; Ctrl+R jumps to any
   room). Save area keeps your work in `pc/user/lighting` (untracked).
2. When a room is ready, **File > Promote room to pack** (or Promote
   selection) moves it into `lighting/default/rooms/zoneZZ_roomRR.txt`.
   Override generated items by id rather than copying them; never edit
   `generated/` files.
3. Run `python3 pc/tools/lighting_lint.py` (syntax, known keys and prefab
   parameters, duplicate ids, dangling overrides, rooms that exist; `--fix`
   canonicalizes number formatting) and commit only `lighting/`: no game
   data, screenshots of game imagery, `pc/user` or `pc/lights` files.
4. One room per file keeps conflicts rare; ids are unique per item, so two
   people adding lights to one room merge cleanly (entries are sorted by id).
   Describe in the pull request which rooms changed and with which lighting
   quality preset you judged them.

Prefabs used by contributed actors must be built-in (`pc/assets/prefabs`) or
contributed with them.

## Validation

Every successful boot build compiles and runs the software GTE probe: original
register defaults, identity transform, perspective projection, NCLIP, AVSZ3, and
axis/diagonal vector normalization. The battle build also checks the translated
zero-fill spans and all 65,536 combinations of the actor flag helper.
These focused cases do not establish full GTE fidelity.

### Running the tests

`pc/tests/run.py` runs every suite, several at once, and prints one table:

```sh
python3 pc/tests/run.py              # all suites, -j CPUs/4 (at most 6)
python3 pc/tests/run.py -j 2 input   # suites whose names contain "input"
python3 pc/tests/run.py --list
python3 pc/tests/run.py --changed    # only the suites a change since main can affect
pc/tools/verify.sh                   # QUICK: builds + the change's suites (Vulkan, null, GL sanity)
pc/tools/verify.sh --full            # FULL: builds + every suite on null, Vulkan and OpenGL
python3 pc/tests/run.py --clean      # remove this checkout's test outputs (pc/tools/clean_build.py)
```

Policy: the quick lane before each publish (under 10 minutes); the full lane
once a day and before bigger releases; when the daily run finds a break, fix
it or revert the merge that made it.

`docs/Testing.md` has the details: the two lanes, what `--changed` picks
(`pc/tests/affected.toml`), the game and CPU lanes (`--gpu-jobs`,
`--cpu-jobs`, `--heavy-jobs`), the lower priority the suites run at, and
what limits a full run.

| Suite | Covers |
| --- | --- |
| `ctest` | the CMake probes in `pc/build` (configure it once, below); `fixture_catalog` keeps the whole-disc scan and generation result for identical inputs in `pc/build/fixture-check/` (the determinism re-run always runs; `ROOD_FIXTURE_CHECK_CACHE=0` recomputes) |
| `affected_test`, `verify_args_test` | the `--changed` selector and the quick lane (`affected.py`, `affected.toml`); `verify.sh`'s lanes and steps |
| `snapshot_equivalence` | save states resume exactly at every test checkpoint (below; first job) |
| `snapshot_resume_smoke` | 64-bit: the engine relinked elsewhere resumes a snapshot through RPC `restart` at the same moment and state, and 60 vsyncs on matches the original build; a snapshot of other game code is refused |
| `rpc_smoke`, `gi_smoke`, `movie_smoke` | RPC control, path tracer, intro movie |
| `lua_smoke` | plugins in one game: every Lua test (`rood.test`), runaway and failing scripts stopped within their budgets, memory cap, sandbox, capabilities, hot reload, settings from Lua (`docs/Extensions.md`) |
| `opening_smoke`, `scene_smoke` | checkpoint frames without a window |
| `window_smoke` | real X11 key and close events (always on Xvfb) |
| `input:*` | each case in `start_button_smoke.sh` (`input_smoke.py`) |
| `editor_cutaway_smoke`, `editor_snap_smoke` | the free camera's view into the save room; the viewport overlays and snapping there (both need `pc/save/card1.mcd`) |
| `golden_frames` | fixed scenes and camera poses against reference frames |
| `transition_fade_smoke` | room transitions (a door in the card's zone, another zone): the fade darkens the lit picture monotonically to black and back, lit until black, the 3D keeping its depth (needs `pc/save/card1.mcd`) |
| `title_fade_smoke` | the title's fade after Continue (New Game without a card) against the software rasteriser frame by frame: in 4:3 no black box over the menu and the backdrop fades; in 16:9 the brightness follows the original's |
| `dof_subject_smoke` | depth of field on the camera subject (the default): Ashley in the field (identical to On Ashley), in zone 48 room 10 an enemy's caster from its wind-up (the focus eased there, its chest depth during the cast, its pixels sharper than with focus on Ashley), Ashley again after; `dof_subject_keep_ashley` keeps him; the targeted actor while targeting (zone 9 room 18); needs the test card |
| `dof_handover_smoke` | depth of field handovers keep Ashley sharp: on every image of his attack (zone 9 room 18, from the action's first image to 1.5 s after the camera's return) and of an enemy's action returning to him (zone 48 room 10, single plane on the caster) his chest depth is inside the in-focus zone (blur on him under 0.1 px); `dof_subject_hold_ashley` off brings the soft return back |
| `post_smoke` | the post stack: each effect changes the 3D as it should and leaves the 2D/UI exact, defaults neutral, presets, profile save/load, a room item, blending, auto exposure, the convolution bloom (Vulkan); depth of field stays off on the title, in the attract demo, the opening (a cutscene) and a field menu (field play needs `pc/save/card1.mcd`) |
| `camera_stick_smoke` | the right-stick camera in the save room: continuous yaw proportional to the stick, facing masks, L1/R1, zoom limits, no camera behind drawn walls, R3, idle reset, first-person view and targeting sphere, the RT camera (Vulkan); the opening's scripted camera unchanged (needs `pc/save/card1.mcd`) |
| `fixture_lighting_smoke` | generated fixture lights in zone 9: types, lit, shadow exclusion, glow links, suppressed glows, live type edits, catalog save, regenerate (needs `pc/save/card1.mcd`); the catalog's schema, round trip and generator determinism are the CTest `fixture_catalog` |
| `soak`, `soak:save` | `soak.py` for `--soak-frames` vsyncs (default 3000) from New Game, and from a copy of `pc/save/card1.mcd` (`--save`) when it exists; a Game Over is an event (Continue, or New Game from the title), not a finding |

Each suite gets its own process group, output directory
`pc/build/tests/<suite>/` (`output.log`, the game log, frames, scratch memory
cards: `ROOD_OUT`), RPC socket, X display and an empty lights directory
(`ROOD_LIGHTS`), so parallel suites cannot collide (no more "Cannot open X11
display") and your settings, lights and saves never leak in. The table lists
each suite's result, time and log; the exit status is nonzero when any suite
failed (`SKIP` does not count). The runner does not build the game: rebuild
with `pc/tools/build_boot.py --battle` (and without `--battle` for
`window_smoke`'s `rood_boot`) first; it warns about stale binaries. Suites
start longest first by the last run's times (`<out>/durations.json`), so the
lanes finish together; `--profile` logs each suite's RPC calls and Python
time (`pc/tests/profile_report.py <out>` shows where the time went).

**Save states for the test checkpoints.** Most suites start from one of a
few game states (`pc/tests/checkpoints.py`): the card's save room after
Continue (`save_room`), New Game after the opening pan (`opening`), the
opening's first talk bubble (`first_bubble`), the title menu. They call
`checkpoints.launch_at(name, ...)`, which resumes a save state of the
checkpoint (`pc/src/snapshot.c`: guest memory, the native game statics, the
SPU, the game's stack; the renderer and every other host system start fresh
and rebuild from the game state) and runs a 16-vsync warm-up into it, or
boots and plays the checkpoint's input when there is no valid save state.
The first job, `snapshot_equivalence`, makes them for this build in
`pc/build/test-snapshots/<arch>-<renderer>-<mode>-<hash of the binary and
disc>/` and proves each exact: it boots to the checkpoint (deterministic
scanlines; interpolation off), saves, plays on, then
resumes the save state in a new process and requires identical guest RAM,
scratchpad, I/O page, VRAM and overlay statics at the checkpoint and every
vsync of the next 40, the same presented frames, and byte-identical end
states (native game statics and SPU too; `pc/tests/snapshot_diff.py`) after
a field menu open and close. A checkpoint that fails stays unused: its suites
boot. Suites whose subject is the boot path itself keep booting (`input:*`,
`soak`, `soak:save`, `window_smoke`, `movie_smoke`, `opening_smoke`,
`scene_smoke`, `interpolation_smoke`, `golden_frames`, `rpc_smoke`,
`gi_smoke`, `widescreen_smoke`: title, idle cutscene and Continue), and so do
run-ups no other suite shares (`aa_smoke`'s opening card, the attract scene of
`coplanar_order_smoke`, `ui_upscale_smoke`'s title, the prologue fight of
`glow_stability_smoke`, `camera_stick_smoke`'s opening, `widescreen_scene_smoke`
(launched in 16:9), `ui_system_smoke`'s relaunch, `system_settings_smoke`). Host settings a suite
used to set before its run-up are set at the checkpoint. `--no-snapshots`
(or `ROOD_TEST_SNAPSHOTS=0`) boots every suite: the same suites must pass
both ways. Run on their own (without `run.py`), suites boot.

**Headless rendering** (`ROOD_HEADLESS`, or `run.py --headless`):

- `egl` (the default when it works): SDL's offscreen video driver with an EGL
  context on a GPU device (`EGL_EXT_device_enumeration`/`EGL_EXT_platform_device`),
  no X server. SDL takes the first device that initialises (NVIDIA, then Mesa
  GPUs, then llvmpipe); `ROOD_EGL_DEVICE=N` picks one (`pc/tests/egl_probe.c N`
  prints each device's renderer). Tests run at the real 4x scale with path
  tracing as played. Input goes through the RPC `input` method: `input_smoke.py
  --input rpc` maps its X11 key names to pad buttons.
- `xvfb`: a private Xvfb display with software GL (llvmpipe), for machines
  without a usable EGL device and for X11 input (`send_key.c`, `send_mouse.c`;
  `input_smoke.py --input x11`). `rood_rpc.start_xvfb()` picks a display
  number that no concurrent run can take.

**Golden frames** (`pc/tests/golden_frames.py`): New Game with vsync-exact
RPC stepping reaches the opening card and the first room, which is captured
from the game's camera and from fixed `editor_camera` poses, with the depth
view, 1x nearest scaling and path tracing. Frames are compared with a
tolerance against references in `pc/build/golden/<gpu>/`. The references are
game imagery: they are generated locally and must never be committed.

```sh
python3 pc/tests/golden_frames.py --update   # after an intended visual change
python3 pc/tests/golden_frames.py            # compare; diffs in pc/build/tests/
```

The CMake probes on their own:

```sh
cmake -S pc -B pc/build -G Ninja
cmake --build pc/build
ctest --test-dir pc/build --output-on-failure
cmake -S pc -B pc/build32 -G Ninja -DCMAKE_C_FLAGS=-m32
cmake --build pc/build32
ctest --test-dir pc/build32 --output-on-failure
python3 pc/tests/window_smoke.py
```

For convenience, CMake targets `boot`, `check-boot` (build plus window test), and
`battle-probe` wrap the same commands. They are opt-in and require the disc assets.

The last test requires Xvfb and the X11 development library. It starts an
isolated display, reaches the real title menu, injects Up, verifies that Sound
(item 3) was selected and that Escape does not quit, then closes the window as a
window manager would and expects a clean exit. It does not touch your desktop.
Tests on Xvfb run SDL's X11 backend on their private display
(`SDL_VIDEO_DRIVER=x11`, even from a Wayland session). `pc/tests/send_key.c` sends X11 key events to the window by name, which
SDL reads as ordinary key presses; `pc/tests/send_mouse.c` moves the display's
pointer with XTest, since SDL reads the mouse through XInput2.

The independent memory probe checks 32/64-bit guest addressing, aliases,
scratchpad, rejected MMIO/out-of-range spans, unsigned char and packed OT links.
That small memory API is a portability experiment; the boot diagnostic currently
uses fixed mappings instead, as described below.

## Architecture and limits

- Game C uses a 32-bit ABI, original SDK structures, unsigned char, and original
  packed four-byte GPU tags. This proves a vertical slice, not a final ABI choice.
- Original main/overlay binary **data** is loaded privately into mapped RAM at
  `0x80000000`. Scratchpad is mapped at `0x1f800000`. These mappings are writable
  but non-executable: MIPS instructions are not run by the host.
- Ordering-table links are 24-bit guest addresses (every packet lives in guest
  RAM). The 32-bit build also decodes native links below 16 MB; the 64-bit build
  (`build_boot.py --arch 64`, `pc/build/boot64`) links only guest memory, keeps
  native code and data below 4 GB (non-PIE) and runs the game on a stack below
  2 GB, so any address the game stores in a 4-byte field fits. Native definitions override imports; unresolved original
  data symbols are mapped using reference ELF symbol tables. Full relocation of
  pointers stored in original data and coherent native/guest globals across
  overlays remain important unfinished work.
- The CPU renderer supports VRAM transfers/copies, CLUT and direct-color textures,
  sprites/tiles, flat/Gouraud textured triangles and quads, blend modes, texture
  windows, masks, and draw-area/offset packets. It is not a full PS1 GPU:
  polygon interpolation/dithering are not hardware-exact, and unsupported packet
  types still stop explicitly.
- PsyCross's MIT software GTE subset is vendored with attribution under
  `third_party/psycross/`. Its normal extended GPU structures are deliberately
  not used because this game's code writes packed packet words directly.
- File reads are synchronous through the asset catalog (the extracted tree or the user's image); the intro movie
  and the ending's XA audio run in time from the vsync tick (see above). Debug font output
  and absent hardware have explicitly documented diagnostic behavior. These
  shortcuts are isolated behind `ROOD_PC_BOOT_DIAGNOSTIC` or the host SDK layer.
- Overlay C keeps its statics in host memory, but on the PS1 they live in the
  overlay image and restart whenever the file is reloaded (MAINMENU.PRG at every
  menu open). The build puts each overlay's `.data`/`.bss` in its own sections
  and writes the table of overlay files with each file's first sector (the
  game's own `VS_<NAME>_LBA`); `pc/src/overlay_modules.c` snapshots the statics
  at startup and restores them when the game's loader finishes reading the file.
- Unsupported function imports log `[UNIMPLEMENTED] name` and exit 2. This keeps
  missing behavior visible. Successful title boot must not be described as
  complete engine support.

## Battle probe and next work

```sh
python3 pc/tools/build_boot.py --battle
pc/build/boot/rood_battle_probe --skip-movies --fast
```

This optional executable also links the available BATTLE and INITBTL C sources.
It follows the title's idle transition, loads BATTLE, INITBTL, and SYSTEM.DAT,
and loads Ashley, equipment, ZONE020.ZND, and MAP213.MPD. It now reaches the
battle frame loop after actor setup and collision/navigation initialization.
Normal boot now passes actor/navigation frame preparation and reaches entry-script
execution and shared effect setup. It renders the original VKP Headquarters
opening card and caption. Continuing stops at scene transform `vs_render_buildScaleCompensatedRoomView`.
No room is playable yet.
Actor route paths still have unported callees; passing the current inactive-route
case does not establish complete AI support. VSync query mode now matches the
original API; elapsed scanlines are estimated from monotonic host time, not PS1
hardware precision. Animated-texture MoveImage uses the tested VRAM-copy decoder.

Host-only actor preparation/commands, scene submission, and object shadows reuse
retained near-matching C candidates, with provenance in their source files.
Their rare branches are not yet validated. Two room-effect callback tables now
use typed native wrappers; the builder verifies their original targets against
the private overlay. Other embedded guest callbacks remain to be relocated.

Room submission translates group matrices, packed vertices, culling, depth
ordering, texture LOD and adaptive polygon subdivision (recursive midpoint
triangles/quads plus the original's degenerate edge triangles, in submission order).
Navigation also traps an edge case that depends on an original stack address.

Dear ImGui is planned for a developer overlay after window/backend integration:
controller state, frame timing, and renderer diagnostics. Keep original game UI
and suppress game input while the overlay captures it.

Next priorities: follow the opening through its scene transitions and reach
controllable gameplay; finish remaining actor polygon routes; implement
missing GPU commands; validate a complete, controllable
scene. Then continue audio/save support.

The matching PS1 build (`make commit-check`) is no longer part of this repository (T11 P6): nothing compares the sources with the original binaries.

Regenerate `ASSEMBLY_INVENTORY.md` with `python3 pc/tools/inventory.py`. Its count
is raw source macro occurrences, not a preprocessed count of remaining functions.

### Entry-script and effect dispatch

The native build generates bounded callback tables from the private reference
BATTLE overlay, validates the targets against existing C handler signatures, and
uses typed adapters for handlers with fewer arguments. This covers the 256 event
opcodes, 49 shared effect commands, and the built-in trail renderer. The original
alternate event skip table is already native and retains its distinct handlers.
The EFFPURGE setup C now loads entry effect 229's texture and parameter files.
Effect-specific PLG callbacks remain an explicit trap: their guest addresses are
shared across different plugins and cannot be resolved by address alone.

The particle packet routine now uses portable GTE calls and an explicit native
argument, adapting the retained `gte-macros/s5.c` candidate. Its packet layout,
projection, clipping, UVs, blend flag, sprite commands, and color curves have
synthetic tests; this is not a matching-source or all-effects correctness claim.
The four GIM renderer callbacks are native and their original targets are checked.
Sound-bank loading, music start, and sound-effect volume commands follow the
existing explicit no-audio diagnostic policy. `RotMatrix_gte` preserves the original GPF stages;
rotation-order fixtures pass, but exhaustive trig-table equivalence is not claimed.
Run `python3 pc/tests/event_callbacks_test.py` for callback generation/call tests.

### Original opening-script checkpoint

```sh
python3 pc/tools/build_boot.py --battle
pc/build/boot/rood_battle_probe --window --skip-movies --fast --opening-checkpoint
python3 pc/tests/opening_smoke.py
```

The title, opening and battle-frame checkpoints dump the picture the renderer draws, so they need `--window` (headless: `ROOD_HEADLESS=egl` or `xvfb`); without it the game says so and exits.

This follows the title's idle/demo route and captures
`pc/build/boot/opening-checkpoint.ppm` after the original GIM 26 background reaches
full brightness and 60 normal battle frames allow the caption to appear. It
changes no script, room visibility, camera, or game timing state to get there.
The capture is the **VKP Headquarters — Valnain, 0:24 A.M.** opening card, with
background, caption, and shared effect rendering. It is a scripted 2D opening,
not a complete or controllable 3D room. Movies and audio remain disabled.
The smoke test requires the background and bright caption region; visual review
also confirmed the actual text. `cmake --build pc/build/probes --target check-opening`
is the equivalent build-and-test target. Without the checkpoint flag, the next
native loop now continues into the later VKP dialogue scene (see below).

### Actor geometry checkpoint

The native renderer now translates the far-clip-scaled scene transform, grouped
bone vertex projection, weapon FT3/FT4 packets (including split quads), and the
terrain-conforming actor shadow. Synthetic fixtures cover matrix/projection
rounding, packet UVs and blend flags, culling, ordering-table links, both split
quad diagonals, and shadow slope/fade/ring behavior. The builder runs these tests.
These are behavioral translations of the original assembly, not matching C.

The PC actor texture-cache scan skips null slots; the original PS1 path is
unchanged. Stop-sound commands follow the existing no-audio diagnostic policy.
The normal opening runs beyond these routines, but complete visible character
rendering remains unvalidated and other actor packet paths remain fail-fast.

### Sustained native scene checkpoint

```sh
python3 pc/tools/build_boot.py --battle
python3 pc/tests/scene_smoke.py
# Or choose another observational frame count:
pc/build/boot/rood_battle_probe --window --skip-movies --fast --battle-frame-checkpoint 4000
```

The original title idle/demo route now runs 4,000 battle frames and renders the
VKP interior, changing camera shots, animated actors and dialogue. The 4,000-frame
capture shows the woman discussing the manor map. No room visibility, script,
camera, or timing state is forced by this checkpoint. The image is saved as
`pc/build/boot/battle-checkpoint.ppm`; `check-scene` is the CMake equivalent.
The runtime logs each 300 completed battle frames and reports the frame of a trap.
This is sustained cutscene rendering, **not yet controllable gameplay** or a
pixel-exact emulator comparison. Movies and all sound remain disabled.

Native additions include GTE animation blending (including its original retained
IR3 edge case), fixed-width glyph quads, and flat/Gouraud lines and polylines.
Tests cover blend wrap/rounding and fast paths, font atlas/CLUT/layout/advances,
and line colors, clipping, draw offsets and command termination. The initial line
rasterizer does not claim hardware-exact dithering or edge rules. Sound-parameter
commands consistently use the explicit diagnostic no-audio policy.

### New Game input checkpoint

```sh
python3 pc/tests/new_game_smoke.py
python3 pc/tests/new_game_smoke.py --frames 5000
pc/build/boot/rood_battle_probe --window --skip-movies
```

The test opens an isolated Xvfb window and presses Enter on the real title menu.
It requires the original menu to report start mode 0 (New Game), then observes
300 completed battle frames by default. Exploratory 5,000- and 10,000-frame runs also passed, but wait at the first
dialogue prompt without further input; these are stability checks, not equivalent
amounts of story progression.
This follows ZONE001 rather than the title's ZONE020 idle cutscene. The capture is
`pc/build/boot/new-game-checkpoint.ppm`; the transcript is `new-game-test.log` in
the same ignored build directory. `check-new-game` runs the default check.
The opening remains a cutscene; player control and later transitions are not
claimed to work yet.

New Game exposed a zero-particle emission that read an uninitialized node pointer.
The PC guard retains setup side effects while avoiding that unused read. Native
room-light interpolation now handles triangle colors, signed bounds and fallback
colors; its wrapper explicitly forwards the output pointer that the PS1 ABI kept
in a register. Focused interpolation tests and the real input path cover these
fixes. Music volume commands still use the explicit no-audio diagnostic policy.

The per-vertex-colored character GT3/GT4 packet path is also native. Its focused
fixtures cover normal and special triangles/quads, vertex colors, UVs, blend and
depth flags, culling and OT links. Broader live-scene coverage and the blended
actor/weapon variants remain outstanding.


### Dialogue and scene-transition work

```sh
pc/run-game.sh
# Automated real-input exercise (later unported paths may still trap):
python3 pc/tests/new_game_smoke.py --frames 4000 --advance-dialogue
```

The launcher builds the battle-capable diagnostic (`--no-build` skips that;
the build does nothing when nothing changed, `pc/tools/build_cache.py`)
and opens the original title, on the NVIDIA GPU when there is one (PRIME
offload; `ROOD_GPU=integrated` keeps the default GPU) with path-traced
lighting on (`ROOD_GI=0` turns it off).
Enter selects New Game; `z` is Circle/confirm and `x` is Cross. The launcher
plays the intro movie (pass `--skip-movies` to skip it; the `skip_intro 1`
setting, System > Gameplay > Skip intro, also skips the publisher and
developer logos before the first title). The smoke-test option sends ordinary confirm input after each
300-frame marker, allowing dialogue to advance without rewriting script state.

SCREFF2 now has overlay-specific native function names, its original C tile and
border effects, and a native translation of the radial polygon distortion.
Focused tests cover packet layouts, radial scale recurrence and OT restoration;
visual equivalence to a PS1 remains unverified. Scene unload keeps its sound-data
cleanup while omitting device commands under the explicit no-audio diagnostic.
Actor disposition packing has a native translation with exhaustive round-trip
coverage against the existing option unpacker.

Actor unload also translates reference removal, occupancy clearing, effect stop
callbacks, actor counters and heap release. A focused fixture checks these state
changes independently. The dialogue-driven route completes cleanup near frame 2,745 and loads ZONE002
room and actor assets. Its next music entry follows the same logged no-audio
policy. Rendering the complete second scene and player control remain unverified.
The PC actor-removal loop skips empty slots: GDB confirmed the original loop
dereferenced a null slot while removing actor 2. The PS1 build is unchanged.


Input-driven checkpoint: `--frames 6000 --advance-dialogue` **passes**. It
renders the ZONE002 gateway close-up through adaptive room subdivision (frame
2,883 onward) and continues to the next courtyard dialogue scene at frame 6,000
(actors, room and speech bubble). This is still cutscene progress, not verified
player control. The second-zone room and actor loads, first-room teardown, and
subsequent music restart are reached through the original scripts and ordinary
confirm input.

Room subdivision (`pc/src/room_geometry.c`) translates `BATTLE/2EA3C.s`
`vs_render_subdivideRoomTriangle`/`CF0`/`F70`: 0x14-byte vertex records, byte UV/colour averages,
arithmetic-shift XYZ midpoints, GTE re-projection, signed 16-bit leaf depths,
the triangle-code conversion (`& 0xF7000000`) and the exact recursive order,
including degenerate depth-zero edge triangles. `gte_probe` checks a level-1
triangle's packets, UV/clut/tpage words and ordering-table links.

The enemy-AI candidate evaluation that starts after the gateway scene is
hand-written assembly. Native translations with focused fixtures now cover
`vs_battle_aiSetActorVerticalMovementSteps`, `vs_battle_aiRefreshAiActionUsability`, `vs_battle_aiRefreshAiResourceRestrictions`, `vs_battle_aiCanAiActionAffectActor` (7C4F4/7E05C),
`vs_battle_aiApplyActionRelationshipChanges`, `vs_battle_aiIsActionHarmfulToActor`/`48C`, `vs_battle_aiCacheFallbackActionCandidate` (73C84), `vs_battle_aiCaptureActorConditionTable`
(73C24), `vs_battle_aiCopyPlanningActorStats`/`344`/`3CC` (73B0C, including the K&R candidate
quicksort from 7E05C), `vs_battle_aiCopyActionCandidate` (73AE0), `vs_battle_aiSelectActionMovementMode` (70D4C) and the
MVMVA weighted sum `vs_battle_aiScoreActorCondition` (7399C, `pc/src/battle_gte.c`). Remaining
routines in those files (`72B70.s`, `vs_battle_aiApplySimulatedStatDelta`, `vs_battle_aiPromoteRandomizedActionCandidate`,
`vs_battle_aiMakeTargetHostile`, `vs_battle_aiEndAshleyAlliance`/`210`, the rest of `7E05C.s`)
still trap explicitly when reached. The per-frame AI driver `vs_battle_aiRunActorAiUpdateStages`
(fixed table `D_800F16BC`, called directly, scratchpad stack switch omitted),
`vs_battle_aiSetActorAwarenessIndicator`/`826C`/`8280`, `vs_battle_aiTickActorDecisionTimers`, `vs_core_mathSquaredDistanceWithHeightOffsets`,
`vs_field_isPositionAboveGround`/`44E8` (floor and line of sight) and `vs_battle_aiTargetFacingCosine` (facing
cosine) followed. `--frames 7200 --advance-dialogue` passes (Ashley: "Here we
go..."); `--frames 9000` stops at frame 7,286 on `vs_battle_aiDispatchMovementBehavior` (`72B70.s`).
Two more no-audio guards skip sound-effect
playback (`vs_audio_playBankSfx`) and the sound stop command (`vs_audio_stopAllSfxPlayback`).


A shorter `--frames 2850 --advance-dialogue` run **passes** and captures the
ZONE002 exterior: rooftops, lit gateway and rain. The inspected enlarged image
is retained locally as `pc/build/boot/new-game-zone2-2850.png` (ignored game data).
This is a visible second-scene checkpoint, not proof of controllable gameplay.

Subdivision investigation notes: `vs_render_interpolateRoomVertexMidpoint` averages signed 16-bit XYZ with
arithmetic shifts (negative odd sums round down), and averages unsigned byte UV
and RGB channels independently. `vs_render_subdivideRoomTriangle` makes four recursive triangle
calls followed by three depth-zero triangle calls; preserve that submission order
rather than assuming a generic four-triangle tessellator. Leaf packets use signed
16-bit depth samples. These details need independent fixtures before replacing
the current trap.
