# Testing faster

How to verify a change without waiting for everything, and what the test
runner does to stay quick and out of a player's way. The suites themselves
are listed in `pc/README.md` (Running the tests) and by `run.py --list`.

## The standard verify: two lanes

```sh
pc/tools/verify.sh                    # QUICK: the change since the last publish (on main) or main
pc/tools/verify.sh --changed my-base  # QUICK, since another base
pc/tools/verify.sh --full             # FULL: every suite on null, Vulkan and OpenGL
pc/tools/verify.sh -- -j 8            # more run.py options for every suite
```

**Policy.** Run the quick lane before each publish. Testing never holds the
work up: the quick lane is cut to a time budget and stopped at a hard limit,
and a long suite runs only when a change touches its own files, after the
publish rather than before it (a failure is fixed at once, or the merge
reverted; publishing is cheap to undo). The full lane runs once a day and
before bigger releases.

**Quick** (the default; at most 15 minutes, enforced: `run.py --budget` cuts
each renderer's selection to fit the last run's times, shortest first, and
names the rest as deferred; a step past 20 minutes is stopped and fails). The 64-bit build
(`build_boot.py --arch 64`; the Windows cross build only with `--windows`), then:

- Vulkan (the supported renderer): the suites the change can affect (`run.py --changed BASE --quick`,
  below) plus `ctest` (its fast part);
- null renderer: the CPU-safe share of them (`NULL_SAFE` in `run.py`) plus
  `null_backend_smoke`; they do not run again on Vulkan;
- OpenGL (retired, contributor-maintained): a sanity subset (`rpc_smoke`, `opening_smoke`,
  `golden_frames`, `title_fade_smoke`), plus what the OpenGL renderer's own
  files select when one of them changed (`[quick] gl_paths`);
- long suites (`[[long]]`: the charge skip, the soaks, `emissive_catalog`,
  the story viewer, the five-time data menu) only when the change touches
  them: their own script or sources, or the paths their entry lists.

A documentation-only change runs no suite. The base on main is the `public`
branch (the last published snapshot); elsewhere it is main. verify.sh prints
the lane first, e.g. `quick: 78 suites (Vulkan 52, null 2, GL sanity 5, GL for
its own files 19), skipped 112 of 165 (full lane)`.

**Full** (`--full`). The builds including Windows (`--no-windows` skips it),
then every suite: null (the CPU-safe ones), Vulkan and OpenGL, long suites
included. The suites that run no game (CTest, lints, unit
tests) run once, on Vulkan; OpenGL gets `run.py --game-only`.

Each step prints one line (result, seconds, the suite's pass count, the log
under `pc/build/verify/`). With `ROOD_HEAVY_LOCK` set, every step holds that
lock (`flock`) for its own duration only, so parallel sessions interleave;
builds hold `ROOD_BUILD_LOCK` when it is set.

## Only the affected suites: `--changed`

```sh
python3 pc/tests/run.py --changed            # what changed since main
python3 pc/tests/run.py --changed=HEAD~3 ui  # since HEAD~3, and only suites matching "ui"
python3 pc/tests/run.py --changed public --quick --renderer vulkan   # the quick lane's Vulkan share
python3 pc/tests/affected.py --files pc/src/emissive.cpp   # what would this run?
python3 pc/tests/affected.py public --quick  # the quick lane per renderer, suite by suite
python3 pc/tests/run.py --changed-files pc/src/emissive.cpp # ... and run it
python3 pc/tests/affected.py --all-files     # tracked files no rule covers
```

The changed files are the tracked ones only: the commits since BASE (from the
merge base; for a published snapshot, which shares no recent history with
main, the tree diff) and uncommitted edits to tracked files. Untracked files
never count, and `[ignore]` drops tool folders (`.kameosa/`, `.claude/`) even
when tracked. They are mapped to suites by the table `pc/tests/affected.toml`:

- `[core]`: code every suite runs through (the runtime, the boot path, the SDK
  shims, the window, save states, the RPC client, the build's generators,
  the shared headers and the main executable). One of
  them selects the broad set (`@broad`: ~20 short suites, one or two per
  subsystem), not every suite: a break there shows in any suite.
- `[[rule]]`: paths to suites (`pc/src/lua/*` to `lua_smoke` and `ctest`,
  `pc/src/ui/*` to the menu suites, `game/battle/*` to the battle suites, the shared renderer to `@render`, `run.py` to `@harness`,
  docs to nothing...). Suites are names, patterns (`ui_*`) or sets (`@broad`,
  `@render`, `@harness`, `@default`, defined in `[sets]`).
- `[baseline]`: `rpc_smoke` and `golden_frames` for any change to what the
  game is built from or loads.
- Derived from the tree: a test script selects the suites that run it or
  import it (transitively; a module more than 30 suites import, such as
  `menu_nav.py`, selects `@broad` instead); a file `pc/CMakeLists.txt` names,
  or a probe, selects `ctest`; suites resuming a checkpoint bring
  `snapshot_equivalence`.
- A file nothing covers selects the default set (`@default`: the null backend,
  a few broad smokes, `ctest`) and prints a warning. Add a rule for it.

Nothing selects every suite; that is `verify.sh --full`. The runner prints
why each suite was chosen. `affected_test.py` checks the selector (scratch
repositories, the rules, the lanes) and that the last 25 merges on main each
select tens of suites, not all.

## What limits the suites, and the lanes

The GPU. A stepped vsync costs a small, fixed amount of GPU time whatever the
internal scale, window size, AA or lighting preset, so throughput is frames
rendered: one game stepping uses a fraction of the GPU, and past three or four
games stepping at once more games only queue behind the frame fence. Booting,
EGL start-up and save-state restore are small next to it (a resumed checkpoint
is up in about a second).

So the runner:

- runs the suites that run the game (`Suite.gpu`) and the rest (CTest,
  lints, scans, build checks) in separate lanes: `--gpu-jobs N` (default
  `-j`) and `--cpu-jobs N` (default 2), so a lint never takes a game slot;
- runs at most `--heavy-jobs` (default 2) of `HEAVY_SUITES` at once (the
  path tracer, probe GI, NRD): with more, the shared GPU made them fail
  (light not settled after N vsyncs). They form a queue of their own, so the
  list stays short (their summed time / `--heavy-jobs` is a floor for the
  wall time), they start first, and a free slot takes the next suite it may
  run, so a capped one never holds a slot;
- leaves the path tracer's automatic budget (`ptgi.c`) on: it times the
  shared GPU, so under load it traces less often. Pinning it for every suite
  (`ROOD_GI_BUDGET=0`) makes the whole run GPU-bound for longer;
  `save_point_glow_smoke`, whose light must settle in a
  fixed number of vsyncs, pins it itself;
- lowers the redraw rate of a paused game nobody is talking to
  (`ROOD_PAUSED_REDRAW_HZ=20`; it still redraws at once after every
  request): paused games cost about a tenth as much GPU at 20 Hz as at 60;
- waits up to `ROOD_LAUNCH_TIMEOUT` (180 s) for a starting game's RPC
  socket instead of 30 s (an exited game fails at once).

## Temperature

`run.py` defaults to `-j 3` (`$ROOD_TEST_JOBS`): past three or four games
the GPU is saturated anyway (above). Before each suite starts it reads the package temperature
(hwmon: coretemp `Package id 0`, k10temp `Tctl`); at `--thermal-pause` (95
C) or more no new suite starts until it is down to `--thermal-resume` (85
C), at most `--thermal-wait` (900 s) at a time; the running suites go on.
The summary line says how long it waited. `run.py --wait-cool` only waits
(`verify.sh` runs it before every step); `--thermal-pause 0` turns it off.

### Play mode

`run.py --play` (or `ROOD_PLAY=1`) is for running tests while someone plays:
the runner and everything it starts are confined to the efficiency cores
(`/sys/devices/cpu_atom/cpus`; 8-19 on a Core Ultra 7 265K) and put in the
idle scheduling class (SCHED_IDLE: they get only CPU time nothing else
wants), one game suite and one other run at a time, and every timeout is
doubled. Anything else runs the same way under
`python3 pc/tools/play_mode.py -- COMMAND...` (builds,
`differ.py`, `verify.sh`); a `run.py` inside keeps the play-mode limits.
`ROOD_PLAY_CPUS=8-15` picks the CPUs, `ROOD_PLAY_IDLE=0` keeps the normal
scheduling class. The field-timing suites never run in the idle class
(`TIMING_SUITES` in `run.py`: `host_pump_stall_smoke`, `present_pacing_smoke`,
`photo_pace_smoke`, `display_rate_smoke`). Their checks are the time fields
and presents take, and in the idle class a busy machine starves the game: a
held field then reads as the test's failure. Under `--play` they keep the
efficiency cores with the normal class (as `ROOD_PLAY_IDLE=0`); every other
suite gets the idle class as it starts. A `run.py` started inside
`play_mode.py` is in the idle class already and cannot leave it, so start
it with `--play` instead. The GPU is shared still: game suites ask for a low GPU
priority (`ROOD_GPU_PRIORITY=low`), and only one runs at a time.

## Waiting in a suite

A suite waits for something the game reports, never for a guessed number of
seconds or vsyncs: the modern menus glide and files are polled on real
time, a loaded machine is slower, and a thermal guard may stop (SIGSTOP) a
test game for 5 s or more while the CPU is hot.

- File edits: `game.wait_polled("files" | "plugins" | "theme")` runs the game
  until that watcher has looked at its files since the edit (RPC `status`
  `polls`: the twice-a-second look at settings.cfg, the room's lighting
  files, emitter assets and fog presets; the plugins' hot reload; the UI
  theme), then the suite checks the exact value. Where an RPC reloads at once
  (`lights reload`, `particles reload_assets`), use that.
- State the game reaches: `game.until(condition)` (or the suite's own
  condition loop), e.g. RPC `ui_menu` `at_rest` for a finished glide, the
  settings page's `dirty` flag for a debounced save; its timing, where it
  matters, from the game's own clock (`system.debounce`: the save came at the
  first tick after 1 s of quiet).
- What remains of a timeout is a hang guard, generous, counted by
  `rood_rpc.Deadline` / `awake()`: wall time less the time the suite's games
  spent stopped (sampled from /proc). A latency a suite measures (a hot
  reload's) uses `awake()` too.

`pc/tests/stall_inject.py` reproduces such a race: it runs a suite with its
game stopped for `--seconds` at a chosen moment (before an RPC request, from
a source line, after a file write or an X11 key), and `run.py --stall
"OPTIONS"` does it for the suites of a run, e.g.

    python3 pc/tests/run.py --stall "--site 'sysv()[\"dirty\"]' --nth 2" ui_system_smoke

## Lower impact on a player

- Every suite runs at `nice 10` (`--nice N`, `0` = as is) in the idle I/O
  class.
- NVIDIA's OpenGL spins a core while it waits for the GPU; the suites set
  `__GL_YIELD=USLEEP`.
- The Vulkan renderer asks for a low-priority queue
  (`ROOD_GPU_PRIORITY=low`, `VK_KHR_global_priority` where the driver has
  it), so a game being played keeps the GPU first.
- Stepped suites run unpaced (`--fast`); only what checks wall time runs
  paced (`skip_charging_smoke`'s wind-ups, compared with the option off in
  the same run).

## Checkpoint save states

`snapshot_equivalence` validates the four checkpoints in parallel
(`save_room`, which most suites need, first), and each suite waits only for
its own checkpoint instead of all of them. A checkpoint validated for this
build (the cache directory is keyed by the game binary and the disc data)
by the same harness (`checkpoints.harness_key()`: `checkpoints.py`,
`snapshot_equivalence.py`, `snapshot_diff.py`) is not validated again;
`snapshot_equivalence.py --again` does.

## The state lane (`build_compare.py --states`)

The routine gate for any change that is not a picture change: the fight (and each room of `--rooms`) and the menu routes played with the
null renderer (no GPU, no pixels), old binary and new, compared as the game's own state. Gated on: the fight's actors, objects, AI and
effects field by field at every sample (RPC `battle_state`); the drawing stream's chain at every sample of every route (the items the game
made); and, when the two builds have the same layout key, the game's statics (RPC `snapshot hash`, `state`) at every sample and at the end.
The heap and the overlays' statics are hashed and reported but gate nothing: a run keeps host pointers in them (a saved stack address, a
socket name) that differ between two runs of one build. The lane makes everything else the same in both runs (`ROOD_NO_ASLR`, the same
output directory and RPC socket path, a stack-guard-free hash). Nothing the renderer does can change what it compares, so a difference
is a logic or draw-data bug; a picture change shows only on the paired frames. About 2 to 3 minutes on two cores at nice 19 (fight and
15 routes). `python3 pc/tools/build_compare.py OLD --states [--rooms 'zone,room;..'] [--menus a,b] [--seconds N]`.

## Paired frames (`pc/tools/paired_frames.py`)

For a change that is meant to move a picture: `paired_frames.py OLD` renders nine views (title, the opening's first bubble, the save room,
the fight in three rooms at two moments) with OLD and the current build, writes a sheet a view (old | new | difference x4) under
`pc/build/paired-frames` and prints the mean luminance and channel means of each view's whole, top, middle and bottom with their ratio;
a ratio beyond 3% is marked DRIFT. `--record` writes the current build's table to `pc/tests/look_reference.json` (numbers, no pictures)
and `--check` compares the current build with it without an old binary. About 15 to 30 s on two cores. The original's values are the
defaults: a look change that moves them is a finding for the user's sheet, not a note.
