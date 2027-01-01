# Extensions: plugins and Lua

rood-boi runs plugins written in Lua 5.4 (vendored in `pc/third_party/lua`). The runtime has safety nets
(budgets, a sandbox, grants) and a core API; on top of it are the HUD layer (drawing the game's HUD elements, their
events and read-only game queries), the Option screens' pages (`rood.menu`) and the photo mode foundation. Vanilla
stays vanilla. The shipped plugins in `pc/plugins`:

- `rood.hud` (on) draws the HUD's words with the modern look; off, the game draws them.
- `rood.classic` (on) draws the classic look's timing words, chain counts and HP / MP / RISK gauges with the game's own
  pieces, packet for packet as the game does (the parity gate); its typography and 16:9 placement are a hot-reloaded
  table; off, the game draws them.
- `rood.options` (on) defines the core Option pages, which the C++ fallback builds identically without it.
- `rood.photo` (on) is the photo mode, opened by its own button (F12), doing nothing until then.
- `rood.material_review` (on) is the Material review window in Lua, replacing the C++ one while on; `rood.materials`
  (off) is Window > Materials in Lua, replacing the C++ one while on; `rood.material_graph` (on) is Window > Material
  graph.
- `rood.crafting`, `rood.storage` and `rood.targeting` (optional, off) change gameplay, so the player turns them on in
  Options > Plugins.
- `rood.dev_example` and `rood.example` (off) are a developer tool window in Lua ("Developer tool windows") and the
  layout of a plugin.

Editor setup: `pc/docs/lua/` is a type stub for `rood` (and the sandbox's base library) and the `.luarc.json` at the
repository root points a LuaLS language server at it, so a plugin opened from the repo (Neovim, VS Code, any LuaLS editor) has no
undefined `rood`, completes the API and flags what the sandbox lacks (`io`, `os`, `debug`, `package`, `dofile`, `loadfile`,
`warn`); `pc/tests/lua_stub_test.py` holds the stub against the running game's own `rood`, so a new binding needs its stub line.

## Where Lua runs

On the game thread, but for the plugins' ticks, which run on the plugin thread
`rood-plugin` (below); `rl::run` refuses any other thread, and lets one thread
at a time into a plugin's state:

| Entry | From | When |
|---|---|---|
| `pc_lua_init` | `main()` (`boot_runtime.c`), after `settings.cfg` loads | once |
| `pc_lua_tick` | `pc_tick()`, after the RPC | every game vsync while the game runs (not while the RPC has it paused): the cut. It waits for the last cut's tick, applies its writes, publishes the views and hands this cut's tick to the plugin thread |
| `pc_lua_frame` | `pc_overlay_frame()`, the ImGui frame open | every presented image (interpolated in-betweens, paused redraws) |
| `pc_lua_rpc` | RPC method `lua` (`dev_rpc.c`) | between frames |
| `pc_hud_classic_draw` | the game's HUD hooks (`PC_CLASSIC`, `hud_bridge.c`), inside its frame | a claim in the classic flavour, per element drawn (in the parity mode `pc_hud_classic_parity_draw`, into a shadow slot) |
| `pc_lua_shutdown` | `atexit` | writes stores and plugin settings; runs no Lua |

Never on the audio callback thread or other helper threads. Save states
(`snapshot.c`) do not include Lua: plugins keep their state across a resume
(a restart, RPC `restart` or `rood.dev.bench.load`, loads them again).

Ticks run on the plugin thread. The `tick` event's handlers and game-time
timers of a cut run on `rood-plugin` while the game runs its next field (T1 W4,
`pc/docs/plans/2026-12-20-t1-host-off-the-game-thread.md`;
`lua_pipeline.cpp`). The pipeline is fixed: the next cut waits for the tick if
it has not finished, so where a tick's writes land never depends on how long it
took. Up to a field of plugin work a field costs the game nothing; a tick longer
than that makes the game wait, and the plugin is named for it: RPC
`lua {action "plugins"}` `tick` (`ms`, `max_ms`, `total_ms`, `ticks`; `waits`,
`wait_ms`, `wait_max_ms`, `wait_total_ms`: the cuts at which the game waited for
it; `game_calls`; `held`, `held_ms`: the game thread's calls into it that waited
for its tick), the console's plugin list (Tick) and a log warning (a wait of
`plugin_wait_warn_ms` or more, once in 10 s). A call of the game thread's into a
plugin (an event, a frame, a menu action, an eval) waits for that plugin's tick
of the last cut, so it never sees half a tick; other plugins' calls go on. On
the plugin thread a tick runs its own Lua, reads from its view, queues its
writes, logs and reads the clocks; anything else (a `game` function, a read not
in its view, another `immediate` function such as `rood.on`, a timer or
storage, a call into another plugin) is a game call: the tick waits for the next
cut, where the game thread runs it in the plugin's state (its queue applied
first), and goes on with the results. The budget clock in a tick is the plugin
thread's CPU time. Each rood function
has a class (`lua_api_table.cpp`; RPC `lua {action "api"}` lists them):
`immediate` (the plugin's own state, the Lua host's own lists, nothing),
`read` (what the game thread writes), `write` (what the game thread reads,
the result only its arguments checked) or `game` (the game thread only: draws,
the game's work now, other plugins' code, registrations the game reads during
its field). A `read` in a tick is served from the plugin's view
(`lua_view.cpp`): each read a tick made is run again at every cut, before the
tick's handlers, and the tick gets its results; a read first made in a tick
is a game call (it runs at the next cut) and is in the view from then; one no tick asked for in
`plugin_view_keep` cuts (60) is let go. A `write` in a tick is queued (with a
copy of its arguments) and returns `true`; the queue is applied at the next
cut, before that cut's view, in the order the plugin made it, so a tick's write
changes the game a field later than it did. A refusal (a value out of range, an
owner's lock) is the plugin's fault at that cut, logged as `rood.x (queued in a
tick)`. Read-your-writes: a read that a pending write changes (each write names
them: `settings.set` every read, `follow_camera.eye` `follow_camera.*`,
`camera.*`, `post.*`, `ui.*`, `input.*`, `game.pause` `game.paused`,
`data.patch` `data.*`; `effects.*` none) or a `game` function first applies the
plugin's queue so far, and it and the rest of that tick read at once (game
calls, at the next cut); so does a
change or such a read made outside a tick before the cut (a frame handler, an
event). Another plugin's change in the same tick is seen at the next cut.
Everything else (handlers of other events, draws, menu actions, evals) reads
and writes at once, as before.

## Plugins

A plugin is a folder named after its id, with a manifest and a main chunk:

```
pc/plugins/rood.example/      shipped (committed; rood.hud, rood.classic, rood.options too); ROOD_PLUGINS_SHIPPED overrides, "" for none
pc/user/plugins/<id>/         yours (not committed); ROOD_PLUGINS overrides
pc/user/plugin_data/<id>/     its storage, its settings.json; ROOD_PLUGIN_DATA overrides
```

`plugin.lua` (`return { ... }`, evaluated with no libraries) or `plugin.json`:

| Field | | |
|---|---|---|
| `id` | required | lowercase words joined by dots, at least two (`author.plugin`); `rood.*` is for shipped plugins |
| `api_version` | required | the API it was written for; this build has 1 |
| `name`, `version` (`x.y.z`), `description`, `author` | | |
| `entry` | `main.lua` | its main chunk |
| `tests` | `tests` | the folder of its Lua tests |
| `default_enabled` | `true` | on until the player turns it off |
| `depends` | | ids, or `{ id = "a.b", version = ">=1.2.0" }`; they load first |
| `optional` | shipped: `false`; yours: `true` | the player may switch it on and off on Options > Plugins (below); `false` keeps a core plugin (rood.classic, rood.options, rood.hud, ...) off that page |
| `capabilities` | | what it asks for beyond the sandbox (below) |

A main chunk may `return` a table: the plugin's module. The host keeps it
for the REPL (its `M`, and the exports `lua repl` lists); nothing else reads
it. `rood.hud` returns `{draw, look, style, refresh}` and its claims call
`M.draw[kind]`, so a draw function replaced there draws from the next frame.

Load order: dependencies first, then `plugin_order`, shipped before yours,
then by id. A plugin whose dependency is missing, off or failed waits and
loads when it can.

Hot reload: every `plugin_watch_vsyncs` ticks (and every 0.5 s of frames,
so also while paused) the code files' times and sizes are compared; a
changed plugin and what depends on it lose everything they registered
(handlers, timers, registry entries, settings) and run again in a fresh
state. This is off while files are not watched (setting `watch_files`, off by
default on Windows) unless the developer overlay (F1) or the editor is open.
Editing a file in `tests/` does not reload (the next run reads it).

## The sandbox

Each plugin has its own Lua state: the base, coroutine, table, string,
math and utf8 libraries; no `io`, `os`, `debug`, `package` (not even
linked), `dofile`, `loadfile`, `warn` or `string.dump`. `load` takes text
only. `require("a.b")` loads `a/b.lua` from the plugin's own folder (no
hidden files, at most 8 folders deep). `print` writes to the log.
`collectgarbage` only counts, collects and steps. `setmetatable` refuses a
`__gc` field: Lua runs finalizers with the debug hooks off, outside any
budget (use the `unload` event or a `<close>` variable). No link (symlink)
leads a read, a `require`, the entry or a write out of the plugin's folder
or its data folder (checked on Linux and macOS; Windows links need
privileges and are not checked).
`getmetatable("")` and `getmetatable(rood)` give `"locked"`; `rood` and its
tables are read-only. Values that go to another plugin (events, registry
entries) are copies (at most 32 MB, 100000 parts, 32 levels); functions in
them run in their own plugin. What the host keeps for a plugin is bounded
too: log lines and error messages are cut at 16 KB, its registry entries
hold at most `plugin_memory_mb` (4096 entries, 32 ids per `after` /
`before`), a setting's spec 64 KB (256 per plugin). Paths never name a
Windows device (`CON`, `COM1`, ...) and only regular files are read.

## Budgets and faults

| Setting (`settings.cfg`) | RPC `budget` | Default | |
|---|---|---|---|
| `plugin_budget_ms` | `budget_ms` | 4 | one handler, timer or call between plugins: the plugin's own Lua, on the game thread's CPU clock (below) |
| `plugin_host_budget_ms` | `host_budget_ms` | 100 | the host's work inside `rood` calls a handler may make on top, uncounted |
| `plugin_budget_instructions` | `budget_instructions` | 2000000 | |
| `plugin_load_budget_ms` | `load_budget_ms` | 250 | a main chunk, an eval, a test step |
| `plugin_load_budget_instructions` | `load_budget_instructions` | 50000000 | |
| `plugin_memory_mb` | `memory_mb` | 32 | each plugin's allocator refuses past it |
| `plugin_gc_budget_ms`, `plugin_gc_step_log2`, `plugin_gc_pause`, `plugin_gc_full_fraction` | `gc_budget_ms`, `gc_step_log2`, `gc_pause`, `gc_full_fraction` | 1, 10, 2, 0.75 | the collector never runs inside a handler; the host collects each plugin's heap once a frame (up to that many ms, in steps of 2^`gc_step_log2` bytes' work each, small enough that a step stays inside those ms on a big heap, when the heap has grown by that factor, or has reached 0.8 of the full collection's threshold), and in full at once past that fraction of the memory cap |
| `plugin_fault_limit`, `plugin_fault_window` | `fault_limit`, `fault_window_s` | 5, 10 | that many faults in that many seconds disable a plugin |
| `plugin_fault_cooldown`, `plugin_fault_revivals` | `fault_cooldown_s`, `fault_revivals` | 20, 3 | a shipped plugin disabled by faults loads again after that many seconds; at most that many revivals (cool-down or button) in 10 minutes |
| `plugin_view_keep` | `view_keep` | 60 | a read no tick asked for in this many cuts leaves the tick's view ("Where Lua runs") |
| `plugin_wait_warn_ms` | `wait_warn_ms` | 2 | a tick that made the game wait this long at a cut is logged, once in 10 s a plugin ("Where Lua runs") |
| `plugin_watch_vsyncs` | `watch_vsyncs` | 30 | hot reload checks |

What counts is the plugin's own time: the budget clock is the calling
thread's CPU time (the game thread's; a tick's, the plugin thread's). Waiting for a core or for the GPU doesn't count.
On Windows it is the thread's cycle count, checked at the start against the processor's time stamp counter; where that
fails (Wine has no such count) it is the monotonic clock. RPC `budget` says which: `clock` is `thread` or `wall`.
The host's work inside every `rood` function (drawing, queries, a font
baked, the renderer asked) is excluded, up to `plugin_host_budget_ms` a call
(past that it counts, so a loop of costly calls still stops). RPC `budget
{slow_call = {name, ms, plugin}}` makes a `rood` function that slow on the
host's side (tests); `ROOD_LUA_SLOW_MS=N` logs every `rood` call slower than
N ms (wall clock), with its name. The over-budget message gives the plugin's
time and the host work excluded.
With the monotonic clock a time-only cutoff interrupts and logs the call,
but only instruction overruns and script errors count toward disabling the
plugin: the time could be another process's.

Once a call is over budget, every following instruction fails until the
call returns, so `pcall` cannot keep a runaway alive. The C loops a
plugin can make long check the clock too (string patterns, plain `find`,
`table.insert/remove/move/sort`: `pc/third_party/lua/ROOD-NOTES.md`), and
every `rood` function checks it on entry, so a loop of costly calls stops
at the first one past the budget. Errors are caught with a traceback (the
log, the console, stderr `[lua] ...`). Disabled plugins come back when
their files change or with a reload; one disabled by faults comes back by
itself too, so a run of slow frames never leaves a dead button: a plugin
that listened to `input.action` loads again when that action's button is
pressed (before the event reaches it: the photo mode opens on the same
press), a shipped plugin after `plugin_fault_cooldown` seconds, at most
`plugin_fault_revivals` times in 10 minutes (then it stays off until its
files change). After such a load it gets `plugin.recovered {reason, by}`
(`by`: `action`, `cooldown`). A panel draw over its budget is drawn again
next frame (one that raises an error stays off until the plugin sets it
again or reloads). Known limits: one C call without Lua
instructions (a large `table.concat`, a `..` or `<` of two 16 MB strings)
overruns by its own length, and up to 1000 of them between two checks of
the hook; memory is capped, which bounds them (about a second at worst).

## Capabilities

Declared in the manifest, granted by the player per plugin and per
capability, only while "Allow plugins to request elevated permissions"
(`plugins_elevated`) is on, and only for the code they were granted for
(`plugin_grant <id> <sha256 of its code> <capability>`): a changed plugin
is asked again. The hash covers every file code can be loaded from:
`*.lua`, `*.fnl` and `plugin.json` in any case, at most 8 folders deep,
hidden ones never (they cannot be loaded); a plugin with more than 2000
code files is refused. It does not cover data: a plugin that `load`s text
it reads (its storage, `rood.storage.read`) can change what it does
without a new hash, which a reviewer of its code can see. Revoking takes the functions away at once (the plugin
reloads). Every elevated call is logged (`<plugin_data>/audit.log`).

| Capability | Available | Functions |
|---|---|---|
| `fs.read`, `fs.read:<folder>` | yes | `rood.fs.read`, `exists`, `list`: the plugin's folder and the granted folders |
| `fs.write`, `fs.write:<folder>` | yes | `rood.fs.write`, `remove` |
| `net:<host>`, `exec`, `memory.read`, `memory.write`, `flags.write`, `native` | declared only | exist when granted and refuse: "not available in this version" |
| `game.pause`, `camera`, `post`, `ui.hide`, `capture`, `input.capture` | yes | below ("Photo mode foundation"); not elevated |
| `dev.tools` | yes | `rood.plugins.list()`, `rood.plugins.set_enabled(id, on)` | every plugin found (`id name description optional enabled state`), and the switch (shipped plugins only; the target must be `optional`): settings.cfg's `plugin_enabled`, applied at the next safe point without a restart |
| `rood.game.effect.check/run(name, args)` | the core's named effects a menu action may request ("Menu extensions") |
| `rood.game.workshop_screen.*` | the game's own pieces a workshop screen drives ("Menu extensions", `menu.workshop_screen`): `open`, `stats(kind, raw)`, `category(kind)`, `panels(on)`, `sort_open`, `sort_poll`, `sorting`, `sort_value`, `sort_criteria`, `frame`, `prompts` |
| `rood.imgui`, `rood.dev.window`, `rood.dev.rpc` (below, "Developer tool windows"); not elevated; in dev mode declared is granted |

The photo mode's capabilities are not elevated: they need their grant (tied
to the code's hash, as every grant) but not `plugins_elevated`, and a shipped
plugin (`pc/plugins`) has the ones it declares. `rood.plugin.elevated` is
true only for an elevated grant.

There is no grant dialog; grants are made with RPC
`lua {action "grant"}` (dev mode) or by editing `settings.cfg`.
Write grants refuse folders containing the active settings file (or the default
`pc/user/settings.cfg`), shipped/user plugin roots, or the plugin-data root,
including their ancestors. Existing symlinks and existing prefixes of new
folders are resolved before checking; unresolvable paths fail closed. Settings
`plugin_grant` entries follow the same policy, and write scopes are rechecked
when used. Grants within an individual plugin directory remain possible.
Grants outside the recipient's own plugin and data directories emit a warning
and appear in `lua plugins` as `external_filesystem_grants` (an array of grants).
This warns about cross-plugin scopes too; it does not make them safe. Path
checks are not a defense against another process racing filesystem changes.

## API (api_version 1)

| | |
|---|---|
| `rood.log/warn/error(...)` | to the log and the console |
| `rood.version`, `rood.api_version` | |
| `rood.plugin` | `id, name, version, dir, data_dir, shipped, capabilities, granted, missing, elevated` |
| `rood.on(event, fn) -> handle`, `rood.off(handle)`, `rood.emit(event, payload) -> count` | `fn(payload, sender)`: sender is the emitting plugin's id (nil for the core's events), since a plugin may emit in another's namespace (a request); plugins emit namespaced events (`my.plugin/changed`); core events: `tick {vsync, game_time}`, `frame {dt, real_time}`, `plugin.loaded/unloaded {id}`, `registry.changed {kind, id, action}`, `unload` (to the plugin itself), `battle.targets {count, action, hidden, direct}` (the battle's target list is ready: "Battle targeting"), `room.clear {zone, room, cause}` (no enemy is left in the room: cause `cleared`, the last one fell; `entered`, none was there as its entry ended; `loaded`, the same after a save was loaded), `save.written {file}` and `save.failed` (an autosave ended: `save.auto`), `input.action {name, device}` (a port action's button pressed, whatever captures the input: `photo`, bind_key_photo F12 / bind_pad_photo back+dpup; `fps_camera`, bind_key_fps_camera / bind_pad_fps_camera, none by default; device `keyboard` or `pad`), `plugin.recovered {reason, by}` (to a plugin loaded again after a fault disable), `photo.released {what, reason}` (to its owner: below) |
| `rood.timer.after/every(seconds, fn[, {clock = "real"}]) -> id`, `rood.timer.cancel(id)` | game time by default (stops while paused) |
| `rood.clock.game()`, `rood.clock.real()` | seconds |
| `rood.clock.seconds(fields)` | the game seconds a count of game fields lasts (a HUD element's `age` and `life` are in fields) |
| `rood.clock.budget()` | seconds left of the running call's budget, on the budget's clock (the thread's CPU time, or the monotonic clock without one), the host's work excluded; nil outside a budgeted call: a handler working in pieces stops before a piece would not fit |
| `rood.registry.register(kind, id, data[, {after, before, group}])`, `get`, `list(kind[, {group}])`, `remove`, `kinds()` | ids in the plugin's namespace (`<plugin id>/<name>`); `after`/`before`: ids or `group:<name>` |
| `rood.storage.get/set/remove/keys/flush`, `read(path)`, `read_data/write_data/list_data` | plain data, 1 MB; `read` reads the plugin's folder |
| `rood.settings.get/set/reset/run/list([{page}])/pages()/define(name, spec)/on_change(id, fn)/off_change` | System rows (`"skip_intro"`), schema kinds (`"<kind>/<field>"`), the plugin's own (`"plugin:<id>/<name>"`; another plugin's are read and watched, never changed), each validated by its registry; settings.cfg keys without a row are read and watched, never set: the plain numeric ones (`"qol_fast_travel_prompt_size"`; several numbers, a colour: a table) and ui_text's (`"ui_text_status_size"`, a font's path as text) |
| `rood.test.case(name, fn)`, `eq`, `ok`, `near`, `raises`, `skip`, `wait(ticks)` | in `tests/*.lua` |
| `rood.menu.page{...}`, `action`, `remove`, `pages`, `rows`, `actions`, `generation` | the Option screens' pages (below) |
| `rood.game.pause/resume/paused`, `rood.camera`, `rood.post`, `rood.ui`, `rood.capture`, `rood.input` | the photo mode foundation (below), each with its grant |
| `rood.imgui`, `rood.dev.window/window_open/remove_window/rpc` | developer tool windows (below), the dev.tools grant |
| `rood.battle.targets/state/select/attack/begin_attack/action_mode` | the battle's target list ("Battle targeting", below) |

## HUD: claims and drawing

The visible layer (plan `pc/docs/plans/2026-10-18-lua-visible-layer.md`;
`pc/src/hud`, `pc/src/lua/lua_api_hud.cpp`). The game decides when and what
(its HUD elements, copied each frame into a fixed pool); a plugin's claim
decides how it looks. The kinds:

| Kind | What | Fields beyond the common ones |
|---|---|---|
| `status` | the battle's timing word (TOO FAST!, FAST!, SLOW!, TOO SLOW!, COOL!, ...) | `timing` (`too_fast`, `fast`, `success`, `slow`, `too_slow`), `variant` (the success word) |
| `chain` | 3 CHAINS | `value` (the count) |
| `buff` | an equipment's class or affinity change: WEAPON HUMAN +1 | `slot` (`WEAPON`, `SHIELD`, `R.ARM`, `L.ARM`, `HEAD`, `BODY`, `LEGS`), `stat` (`HUMAN` .. `EVIL`, `PHYSICS` .. `DARKNESS`), `sign` (+1, -1), `value`, `parts`: the two words', the sign's and the digits' boxes |
| `damage` | a number over an actor: damage, healing, a stat's change | `value`, `sign` (-1 damage, +1 healing), `pool` (`hp`, `mp`, `stat`), `bounce` (the digits' rise this frame, the rightmost's; each to its left half the one before), `stat` (0..5 with `pool` `stat`), `parts`: the digits' box (a stat's: its icon's word STR, INT, ..., the sign, the digits) |
| `travel` | the Travel prompt on a Circle of Magic (the modern look) | `glyph` (the button: `travel`), `corner` (0..8: which of its corners goes on `x, y`, top left .. bottom right), `unit` (game pixels per layout unit of the menus, 720 high) |
| `notice` | a line of the port's own news: the save state slots' ("Saved to slot 3", `pc/src/savestate_notice.cpp`; never the classic flavour) | `slot` (the save state slot, 0 none), `corner` (which of its corners goes on `x, y`: 1, its top middle), `unit` (game pixels per layout unit of the menus, 720 high) |
| `name_window` | the action's name in text box 7 (vs_battle_displaySceneMessage: a band across the bottom); an event, never claimed: the game draws it | `index` (the action, `vs_main_actions`), `message` (the scene message: 11 a technique's name, 12 a spell mastered, ...) |
| `gauges` | the classic look's only (claimed with `{flavour = "classic"}`; the modern look hides the status display): the status display's HP / MP / RISK gauges, their digits and labels, or RISK ZERO (5BF94.c vs_battle_drawBattleHud's `_renderStatBar` calls); up whenever the field is (no show) | `hp`, `max_hp`, `mp`, `max_mp`, `risk` (Ashley's HUD record), `slide` (vs_battle_hudSlideOffset: the display sliding up, 0x80000 a step of 8 pixels in its high half) |
| `actor_word` | the classic look's only (the modern look: the game's own): a word over an actor in the label loop (2842C.c): MISS (vs_battle_drawLockedFloatingLabel) or a combat label, the ailments' and buffs' words (vs_battle_drawActorStatusLabel, with a lowered stat's arrow); the game decides which and when (no show) | `word` (`miss`, `label`), `label` (the combat label: vs_battle_statusLabelLayouts's index), `lowered` (a lowered stat's word: no slide, the arrow), `age`, `call_x`, `call_y` (where the loop placed it) |
| `timer` | the classic look's only: the time attack's timer (5BF94.c `_renderTimer`, while `vs_battle_lowerScreenUiState` is 1: the game decides; no show) | `text` (the game's string, mm:ss:hh: 59:59:99 at most), `minutes`, `seconds`, `hundredths` (as it shows them), `call_x`, `call_y` (128, 200) |
| `emote` | the classic look's only: an emote over an actor (2842C.c vs_battle_drawActorMarker: the balloon with one to three dots, the shout's '!', the heart, the surprise strokes, '?' alone; an off-screen actor's arrow, vs_battle_drawDirectionalGroundMarker); the game decides which, where and when (no show; a far actor's sprite stays the game's) | `draw` (`balloon`, `arrow`), `emote` (the kind, 1..7), `side` (0..5: the balloon and the way it faces), `z` (its depth: the slot `unk4 + z` words, the kind's own layer), `direction` (the arrow: 1 left, 2 right, 4 up, 8 down and pairs), `actor`, `call_x`, `call_y` (the actor's place on the screen; the arrow's clamped) |
| `text_frame` | the classic look's only: a text box's frame, the talk bubbles' and the information box's shapes (5BF94.c vs_menu_drawTextBoxFrame, in vs_menu_updateTextBoxes), the box's entries of the text boxes' own ordering table; the game opens, sizes and closes it (no show) | `box` (0..7), `box_x`, `box_y`, `box_w`, `box_h` (its place and size this frame, the zoom included), `shape` (the frames' table), `flip`, `tail` (the speaker's part) |
| `text_band` | the classic look's only: a text box's band across the screen, the name window's (5BF94.c vs_menu_drawInformationBoxBackdrop, laid out by the renderer's one box record pc_info_box_emit from the real viewport: a feather of opacity to black from the picture, black past it across the whole view, the action's header once settled; the look's numbers are the `info_box_*` settings); the game opens and closes it (`rood.dev.show("name_window")` shows one) | `box`, `top` (grown from the top), `edge` (the rows grown), `lines`, `settled`, `icon` (the box's icon field) |
| `box_text` | the classic look's only: a text box's text as the game's printer sets it this frame (5BF94.c `_printVariableWidthFont`: its glyphs, recorded as it sets them; the typewriter, pages, the continuation arrow, sounds and button reads stay the game's) | `box`, `glyphs` (7 integers a glyph, in the order set: code, font table, colour style, x, y, brightness, align: how the printer set its line; one table, reused), `value` (the glyphs' count) |
| `image` | the classic look's only: a portrait or still (5BF94.c vs_render_drawGimLayer: New Game's opening cards; its tiled drawer, vs_render_gimLayerDrawRoutines[0]: the other drawers, the credits' wipes and such, stay the game's until a scene the gate plays shows them); the game decides (no show) | `image` (0..2), `drawer`, `clut` (its CLUT word) |
| `target_row` | the classic look's only: a row of the targeting list (58578.c vs_battle_drawSphereTargetLabel: a part's name by the raw printer on its plate, a gradient with a black shadow), in the slot the game linked it into (`vs_scratch.frontOt + 8`, the selected `+ 4`); the targeting decides which rows, their slide and the plate's fade (no show) | `text` (the name as the game's string: `#` right-aligns), `call_x`, `call_y` (the row's place, the list's offset in y), `selected`, `fade` (the plate's step 0..8, before the game steps it), `bank` (its colours: 0, 1) |
| `target_line` | the classic look's only: the selected row's leader lines (58578.c vs_battle_drawSphereTargetLabel's vs_battle_drawRightTargetLabelLink, on the left half vs_battle_drawLeftTargetLabelLink: from the part's point to the row, swept in by their age; from age 18 a second behind), in `vs_scratch.frontOt`; the targeting decides (no show) | `call_x`, `call_y` (the line's start: the part's point projected), `row_x`, `row_y` (the row's place), `age` (the sweep: the row's unk3) |
| `target_marker` | the classic look's only: the area target's marker (58578.c vs_battle_drawSpherePositionCursor: three sprites of the field UI page, one pulsing; with the pitch free, the brackets' two quads), slot -4; the targeting decides (no show) | `call_x`, `call_y` (the point projected), `lock` (the call's arg1: the pitch locked, no brackets, the other sprites), `step` (the pulse's brightness step, 0..15) |
| `menu_row` | the classic look's only, and only in the screens the gate tours (Items, MENU3, and the Option screen, MENU8; every other menu screen keeps the game's drawing, no element, until its tour is green; the same for `menu_cursor`, `menu_command`, `menu_tabs`, `menu_background`): a row of MAINMENU's shared frame (58EC.c `_renderMenuItems`' emit, every menu screen's: its window, label, counts, icons, scroll arrow; its slide stepped by the game first), in `vs_scratch.frontOt - 4 .. + 12` (the row icon at `+ 4`); one element per row (0..39) | `row` (a copy of the record before the emit: `id, state, x, y, w, background, gradient, scrollable, selected, unselectable, button, icon, color, invert, material, outset, page, count, max`), `call_x`, `call_y` (its place) |
| `menu_cursor` | the classic look's only: the menus' pointing hand (`vs_mainMenu_renderCursor`), in `vs_scratch.frontOt`; also BATTLE's hand (5BF94.c `vs_battle_drawCursor`: the same packets, colour 0, at x 180) on Setup's and Loot's Yes / No and row menus (MENUC, MENUB; hud_bridge.c `BATTLE_CURSOR_SCREENS`: not Battle Abilities, Data, the rename grid or the battle command list yet) | `call_x`, `call_y`, `step` (its pulse, 0..15), `color` (0, 1: its CLUT) |
| `menu_command` | the classic look's only: the command title's sprite (`_renderMenuCommand`: OPTIONS and the others), in `vs_scratch.frontOt` | `action` (1..6), `call_y` (its slide) |
| `option_value` | the classic look's only: a row's value in our Option pages (`pc/src/ui/classic_options.c` draw_values, the game's menu font and gauge: ON / OFF, a choice between arrows, a slider, a binding's or an info's text, a link's arrow, a note), in `vs_scratch.frontOt - 4` and `+ 8`; one element per visible row; `classic_options.c` stays its fallback | `option` (`row, kind, enabled, focused, index, right, lit, other, gap, bar_colour, bar_width, fill, link, upper, window_x, value, on, off, label`: what the page draws it from, its numbers rood.options' `M.style`), `call_x` (the value column), `call_y` |
| `menu_tabs`, `menu_background` | the classic look's only (toured in Items): the tab arrows and L1 / R1 (`vs_mainMenu_renderTabNavigation`); the menu background (`_renderBackground`), its own slot | tabs: `mode`, `step`, `lit`; background: `fade` (0..16), `brightness`, `ot_slot`, `buffer` |
| `items_category`, `items_status_button` | the classic look's only, on the Items screen (MENU3, currentMenu 4) and Loot's Organize inventory (MENUB, 12: items0.h, and its own copy of the strip, 260.c, hooked the same); the icons on Storage too (MENUD, 14: its own copy, 234.c `vs_menu_containerDrawCategoryIcons`, the dim icons in `unk4 - 12`): its eight category icons (items0.h `_renderItemCategory`'s loop: the others in `vs_scratch.depthOt`, the selected one raised in `unk8` while highlighted, or handed to row 31 to draw; the tab arrows it calls are `menu_tabs`) and the STATUS strip (16C.c: the button's window, `vs_mainmenu_renderButtonBackground`, in `unk4 - 12`; the Square button and the word in `unk8`) | `items`: icons `step` (the loop's y: `animationStep * 8 - 16`), `slot` (the dim icons' layer: 0, MENUD's -12), `highlight`, `selected` (0..7, 7 the Manage page), `on_row` (the icon row 31 draws instead, -1 none); strip `row` (its slide), `state` (1 lit) |
| `equip_stats`, `dp_pp_bars`, `gem_slots` | the classic look's only, on the screens whose tours cover them (hud_bridge.c `PANEL_SCREENS`): the stats panel and the bars on Items (its status views and Equip menus), Status (MENU4: a piece's detail, a part's stats), Setup (MENUC), Storage (MENUD's status views) and Loot (MENUB's Organize inventory); the gem slots on Items, Loot and Storage (MENUD's own copy, 234.c `_gripNavigation`, hooked the same): MAINMENU's stats panel (C48.c `vs_mainMenu_renderEquipStats` after its slide is stepped: ORG/EQP, RANGE and RISK, STR / INT / AGI or their ATTACK / DEFENSE names, each value and its equipped total, coloured by its threshold; `vs_scratch.depthOt - 24`) and DP / PP bars (`vs_mainMenu_renderDpPpBars` after its step: the words, maximum, slash and current value, the gauges; `unk4 - 12`); a grip's gem slots (items1.h `_gripStatusView`: the gem icon in `unk8 + 4`, `X     n` in `unk8`) | `equip` (`x, y` the panel's place, `known`, `range_risk` (shown), `range, risk, range_delta, subtype`, and per stat (1..3) `stat, threshold, base, total, accessory`: the values as the panel reads them), `bars` (`step, target` (1 DP, 2 PP), `dp, max_dp` (hundreds), `pp, max_pp`), `gems` (`count`) |
| `stat_page` | the classic look's only, where the stats panel is (above): the class / affinity / type table of a status view, an Equip menu, Status's details, Setup's lists (C48.c `_renderStatPage` as `vs_mainMenu_drawClassAffinityType` calls it, sliding in: each row's name, value (comparing: the difference and `+` / `*`), its gauge of four shaded lines, frame and shading, the draw modes and shaded lines between, in `vs_scratch.depthOt - 12`; the Square button and the header CLASS / AFFINITY / TYPE in the text boxes' font, `unk4 - 16`) | `page` (`x_offset` (its slide, 0 or less), `page` (0 class, 1 affinity, 2 type), `enabled` (the pages' bits), `subtype`, `stats` (a copy of `vs_mainMenu_equipmentStats`, 0..63, as the game indexes it)) |
| `ok_mark`, `storage_buttons`, `storage_counts`, `loot_capacities`, `discard_count` | the classic look's only, each on its screen (hud_bridge.c `PANEL_SCREENS`): the pulsing OK beside a menu's last choice (MENUC 168.c `_drawOk`: Setup's Assemble, Gems, Combine; MENUD 234.c `vs_menu_containerUpdateTransferDirection`: Storage's top menu; `vs_scratch.depthOt - 12`); Storage's button strip (MENUD `vs_menuD_exec`: two button windows in `unk4 - 12`, Square / Triangle / Cross and STATUS / CANCEL / END in `unk8`) and its counts (`vs_menu_containerDrawCapacityCount`'s `capacity / count` per category, in `unk8`: the strip's, below the bag's or the container's name, the last row the transfer list's; or the top menu's, `vs_menu_containerDrawStorageCapacities`: GADGET BAG and CONTAINER side by side); Loot's capacities strip (MENUB 260.c `_displayInventoryCapacities`: GADGET BAG, each category's name, `/`, capacity and count, coloured by the row looked at; the GET / ALL / END windows, buttons and words); a misc item's discard amount (items1.h `_discardMenu`'s picker on Items, MENUD's copy on Storage: three digits in the text boxes' font, style 5, `unk8`) | `ok` (`x, y`, `level`: the pulse's grey, `(rsin(step * 8) >> 5) + 64`); `storage` (buttons: `x` the slide, `state` (bits 0..1 light STATUS, bit 2 dims END); counts: `layout` 0 the strip, 1 the top menu, `x` the strip's slide, `container` (0 the bag, 1 the container), `capacity[col][i]`, `count[col][i]` (col 1, 2: the bag's, the container's; i 1..7)); `loot` (`x` the slide, `controls`, `looking` (0 none, 1 the leave row, 2 an item), `all` (ALL lit), per category (1..7) `capacity`, `count`, `incoming` (what the item looked at adds)); `discard` (`count`, `x, y` the units' place) |
| `file_menu`, `file_element` | the classic look's only, on the file menu: MENU7's (260.c `_drawFileMenu`, currentMenu 7: Data's SAVE / LOAD, the save list after Storage, the game over's LOAD) and the title's copy (TITLE 22C.c: the title's LOAD, the clear-data save after the ending), which draws **at once** (`DrawPrim` and `LoadImage`, no ordering table: `PC_CLASSIC_IMMEDIATE`, below): its frame in parts (`part` 0: the bottom band's two sprites, under the panels; 1: the band's three shaded rows and the message's tile; 3: the hand (its own part: published as a menu hand, which glides between its places as the other menus' hands do, `pc_ui_hand_now_begin`); 4: the message and the screen's fade; 2: the background's two sprites, before the frame, on the title's screens and the game over's: `_drawFileMenuBg`) and each panel (`_drawFileMenuElement`: a card's or a file's: its shaded gradient and shadow tile, its words, and for a file the location picture with its CLUT swapped in and back, No. and the slot, the slot's words or the location's name, MAP %, SAVE, CLEAR, the clear badge, TIME, the HP / MP gauges and digits, the progress animations of a save or load). `d.anchor` and `d.layer` do nothing here (`d.edge` does: the piece is drawn held to that screen edge): the packets are drawn where the game's would have been, in the game's order | `file_menu` (`part`, `x` (the frame buffer's, 0 or 320: the band's rows read it), `cursor_xy` (packed, 0 none), `cursor_color` (its saturation step, before the game steps it), `fade`, `arrow` (the printer's blink step before), `hand_edge` (`"game"`, `"left"`, `"right"`: the edge the hand holds), `message` (its codes to 0xE7, nil none)); `file` (`id` 0..9, `x, y, w, h`, `selected`, `unavailable`, `outer`, `inner` (the blend steps as the draw uses them), `slot` (0..4 a file, 255 a card), `location`, `saving`, `arrow`; a file's `slot_state` (0 in use, 1 empty, 2 temporary, 3 saved), `map`, `saves`, `clears`, `hours, minutes, seconds`, `hp, hp_max, mp, mp_max`; `progress` (0 none, 1 processing at `progress_x`, 2 complete in `progress_colour`); `edge` (the edge the panel holds, a card or command bar's, a file's `"game"`); the game's words as codes: `text` (the panel's, its 0xFA pairs, to 0xFF), `place`, `in_use`, `empty`, `fresh`; `cluts[1..2]` the two location CLUTs as `d.image_load` takes them; `palette`, `location_palette`: the images of the row's palette and of the location palette swapped in, as `d.image_store` and `d.image_load` name them) |
| `map_rooms` | the classic look's only, on the map screen (MENU5's `_renderMap`): the visited rooms' polygons, lines, markers and icons, drawn by the game's own room draw (`pc_menu5_map_rooms`) from the camera in the record; the present pass draws what it drew at the display's rate (`pc/src/ui_shapes.c`); the map's labels and the compass stay the game's. `d.map_rooms(yaw, pitch, distance, gx, gy)` runs it | `map` (`yaw`, `pitch` (game angles, 4096 a turn), `distance`, `gx`, `gy` (the screen pan), `epoch` (counts the jumps: a snap to a room, the scale)) |
| `minimap` | the classic look's only, in the field (146C.c `vs_field_drawRoomScene`): the area map in the corner, its rooms, shapes and markers drawn by the game's own `vs_field_drawMinimapScene` (`pc_field_minimap_draw`) from the yaw in the record (`e.minimap.yaw`, `e.minimap.slide`: how far the map has slid in, 1 to 8; `d.minimap(yaw, slide)`); the present pass draws what it drew at the display's rate (`pc/src/ui_shapes.c`); its frame and drawing areas are the game's |
| `menuf`, `menuf_load` | the classic look's only, on MENUF's screens (3B8.c, currentMenu 15: the congratulations, the time attack's start and end, the cube puzzle's start, end and quit; reached after a fight, or by RPC `menuf`) and, `menuf` only, the ending's MISSION COMPLETE screen (ENDING D4.c: the same leaves; its words, score, map completion and rank; not the picture under them): `menuf` a frame's sprites as the screen's drawing leaves make them (`_renderTextureFadeIn` and its CLUT, tint, pop-in and wipe kin from `src/renderTextures.h`, the stat wheel's lines and its two draw areas, the PRESS BUTTON prompt: its words by the raw printer in `unk8`, the rest in `vs_scratch.depthOt - 28`); `menuf_load` the screen's VRAM uploads, done **at once** (`PC_CLASSIC_IMMEDIATE`, below: the TIMs and CLUTs `_initMenu` loads, once, and the CLUT row the time attack's end and the cube puzzle's end and quit pulse every frame) | `menuf` (`screen` (the submenu: 0 congratulations, 1 / 2 the time attack's start / end, 4 / 5 / 6 the cube puzzle's start / end / quit; 16 the ending's MISSION COMPLETE), `prompt[1..2]` (the prompt's words: the game's codes), `calls[i]`: the frame's calls in order, each `edge` (`"game"`, `"left"`, `"right"`: the edge the piece it draws holds: the PRESS BUTTON prompt, the time attack's results' two blocks), `op` (1 fade, 2 fade with its CLUT, 3 tint, 4 pop-in, 5 wipe, 6 a stat wheel's lines, 7 a draw area, 8 the prompt), `tex` (the picture's index, 255 none) and its `u, v, w, h`, `tpage`, `clut` as the game reads them, `x, y`, `a, b` (fade: the step, the CLUT; wipe: the wipe's edge; a draw area: its `w, h`; the prompt: its slide step, the blink timer), `colour1`, `colour2` (tint, pop-in, wipe: the two colour words, `r \| g << 8 \| b << 16 \| step << 24`)); `load` (`screen`, `phase` (0 `_initMenu`, 1 a frame), `uploads[i]`: `w, h` and `pixels`, the game's own pixels' handle: `d.image_load(pixels)` makes the upload again where the game made it) |
| `rename_grid`, `rename_box` | the classic look's only, on the rename grid (MENU8 21A0.c, currentMenu 8: Setup's Rename after Yes; a new weapon's name after Assemble): the grid (`_renderRenameMenu`, sliding in from the right: the Cross / Square / Triangle buttons and the pad's sprite in `unk8`; each command's bar of 12 shaded lines fading by its counter in `unk4 - 4`; the commands' words in the text boxes' font in `unk4 - 8`; the name typed and the character table in `unk8 + 4`; at rest the L1 / R1 arrows (their digits and letters by the raw printer, their sprites) and the name's window in `unk8`; the four shaded polygons of the background in `unk4 - 4`) and a highlight box on it (`_highlightSelection`: the character under the hand, the name's pen; a semi-transparent shaded polygon in `unk8`) | `rename` (`x_offset` the slide, 0 at rest; `fade[1..4]` the bars' counters, Insert first, 8 the command just chosen; `lit`, `step` the arrows' light and step; `name` its 20 codes, `commands[1..4]` (Insert, Delete, Back, OK) and `table[1..9]` (14 codes a row): the menu charset's codes, for `d.font_text`); `highlight` (`x, y, w, h`) |

Every element: `kind, id, text, x, y, w, h` (the game's drawing's box in its
screen, 320 x 224 in the field, `x, y` its centre; a damage number: where the
game placed it, before its bounce; travel: the picture's point the prompt is
anchored to, the picture as 320 x 240), `rgb`, `age`, `life`, `anchor`
(`centre`, `left`, `right`: where widescreen anchors it; `picture`), `held`,
`synthetic`, `flavour` (`modern`, or `classic`: below); `parts` are `{x, y, w, h, text}`. One
table, reused.

Events: `rood.on("hud.<kind>", fn)` (`hud.status`, ..., `hud.name_window`) fires once per
appearance, at the tick after the game drew it, with the element's fields (a copy) — for logic;
drawing is the claims'.

| | |
|---|---|
| `rood.hud.claim(kind, fn[, {flavour, at}]) -> owner?` | the kinds of `rood.hud.kinds()` (not `name_window`); `fn(e, d)` draws each element of the kind on every presented frame; while the claim is honoured the game's packets for it are no-ops (the Travel prompt: its C++ drawing skipped). `flavour`: `"both"` (default), `"modern"` or `"classic"`, the looks it draws in. `at`: accepted and not used (an older plugin's time function for the classic element's in-betweens). Per flavour: a classic draw runs once a game frame and has no in-betweens, so a third-party classic claim's drawing steps at the game's rate (the native presenters of `actor_word`, `gauges`, `menu_cursor`, `menu_command` and `menu_row`, which move between game frames, are granted to the shipped `rood.classic` alone); a modern draw runs in every presented frame's pass. One owner per kind and look: a claim made for that look's flavour alone first, then the last in load order (a console sandbox after every plugin), with a warning |
| `rood.hud.release(kind)`, `rood.hud.kinds([flavour])`, `rood.hud.honoured(kind)`, `rood.hud.look()` | `kinds()`: the modern look's kinds (`kinds("classic")`: the classic look's, with `gauges`, without `travel` and `notice`, the port's own); `look()`: `"classic"` (ui_menus 0) or `"modern"` |
| `rood.hud.typography(style, {...} \| nil)` | a ui_text style's fields (`font`, `size`, `stroke`, `tracking`, `stretch`, `slant`, `embolden`, ...: the `ui_text_<style>_<field>` settings) and ui_text's tunables (`word_space`, `edge_margin`, `popup_scale`, `descender_lift`: the `ui_text_<tunable>` settings, held through the style named) for this run, over the settings, never saved; nil gives the settings' back; dropped when the plugin unloads. What the classic look may change (with ui_text font) |
| `rood.draw.style{...} -> style` (also `d.style`) | an immutable handle, parsed once (make styles at load): `font` (a ui_text style's font: `dialogue`, `menu`, `info`, `digits`, `status`, `labels`; or the modern menus' own, the modern pass's only: `theme_name`, `theme_label`, `theme_data`, their theme.json font files, which `d.text`, `d.fit` and `d.measure` raise on in the classic flavour), `size` (em, game pixels), `cap` (instead of size: a capital H this tall), `color` (`0xRRGGBB` or `"#rrggbb"`), `alpha`, `stroke` (game pixels), `stroke_color`, `stroke_alpha`, `tracking` (em), `stretch`, `align` (`left`, `center`, `right`), `anchor` (`top`, `middle`: the capitals' middle, `baseline`, `bottom`); unknown fields and bad values raise; at most 256 at once (a collected handle lets its slot go) |
| `d.text(style, s, x, y[, color[, alpha]]) -> queued` | inside a draw function only; game coordinates (widescreen narrows them about the element's anchored edge, as the game's 2D) |
| `d.fit(style, s, x, y, w, h[, color[, alpha]]) -> queued` | inside the box (its top-left at `x, y`): no larger than the style, smaller to fit its height and condensed to fit its width (`w` 0: any) with the outline kept in; across by the style's align, the capitals' middle on the box's |
| `d.glyph(button, x, y, h[, style[, color[, alpha]]]) -> w`, `d.glyph_width(button, h)` | the button's prompt icon for the device used last (`l2` .. `left`, `travel`), `h` high, its left at `x`, its middle at `y`; the style's stroke outlines it; 0 when that device has none |
| `d.rect(x, y, w, h, color[, alpha])`, `d.measure(style, s) -> w, h` | |
| `d.gradient(x, y, w, h, color, color2[, vertical[, alpha]])` | `color` at the left (the top) to `color2` at the right (the bottom) |
| `d.circle(cx, cy, r, color[, alpha[, width]])` | the modern pass only (raises in the classic flavour): a circle, `r` in panel pixels; `width` nil or 0 fills it, else an outline that wide. RPC `hud {stats}` lists it as `{"type":"circle", x, y, w}` (`w` the radius) |
| `d.item_icon(kind, cx, cy, size, color[, alpha[, sub]])` | the modern pass only: the Items list's own icon (`kind` `weapon`, `blade`, `grip`, `shield`, `armor`, `gem`), centred, `size` pixels square; `sub` the part's category word (`"Helm"`: an armour row picks its limb icon by it). RPC lists `{"type":"icon", "kind", "sub", x, y, h}` |
| `rood.draw.theme()` | the modern menus' live theme (tinted, at their opacity), read only, a new table each call: `colors` (`ground`, `panel`, `rule`, `rule2`, `bone`, `ash`, `dim`, `accent`, `accent_soft`, `gold`, `hp`, `mp`, `risk`, `up`, `down`: `0xRRGGBB`), `alpha` (the same names, 0..1), `sizes` (`tab_size`, `label_size`, `name_size`, `body_size`, `hint_size`, `margin_x`, `top`, `tab_height`, `row_height`, `rail_width`, `layout_min_w`: layout units of 1280 x 720 or 960 x 720; `focus_grow`: seconds), `fonts` (`name`, `label`, `data`: the style `font` values `theme_name`, `theme_label`, `theme_data`); nil where the menus are not linked |
| `d.sprite(x, y, {page_x, page_y, bits, u, v, w, h, clut_x, clut_y, bgr?, set_page?, abr?}[, color[, alpha]])` | classic only: a VRAM rectangle allocated/linked by `vs_battle_setSprite` (page_x a multiple of 64, page_y 0 or 256, bits 4, 8 or 15; dimensions 0..256). `color` modulates it, white: as it is. Optional descriptor `bgr` overrides color with an exact GPU modulation word (0xBBGGRR, 0x80 full), preserving the game's colours without RGB conversion. `set_page=false` leaves the game's NOP before the sprite instead of setting a texture page, inheriting the preceding draw mode (default true). `abr` (0..3) the page's blending (the game's setTPage), for a semi-transparent sprite (`alpha` below 1). |
| `d.option_text(text, x, y, colour[, {room, upper}])`, `d.option_width(text[, {room, upper}])`, `d.option_bar(x, y, fill, colour)` | classic only (option_value's): our Option pages' value text by their own draw (encoded as the page encodes it, capitals unless `upper` is false, cut to `room` pixels with `..`; colour 0 white, 1 lit, 3 grey; returns the pen), its width (nothing drawn), and a slider's gauge (`vs_battle_renderStatBar`, `fill` 0..64) |
| `d.menu_int(value, x, y, word) -> x, y` | classic only: a number by MAINMENU's printer (`vs_mainMenu_renderIntColor`: its digits right to left from `x`, 8 pixels each, a `-` before a negative; `word` the PS1 colour word `0xBBGGRR`, 0x80 full); returns the pen the game's call returns (left of its last digit) |
| `d.stat_bar(x, y, fill, colour)` | classic only: the game's gauge (`vs_battle_renderStatBar`, the HP / MP / RISK and DP / PP bars: `colour` 0..3 its table's, `fill` its width in pixels, 0..64 within its frame) at `x, y`, in the layer's slot |
| `d.button_background(x, y, w, h)` | classic only: a button's window as MAINMENU draws it behind a button and its word (`vs_mainmenu_renderButtonBackground`: `h` shaded lines, the i-th from `x` to `x + w - i`, dark gold to near black, semi-transparent; the STATUS strip's), in the layer's slot (the game's: `vs_scratch.depthOt - 12`) |
| `d.draw_run(mode, after[, primitive[, primitive]])` | Classic only. Submit up to two primitives together at the current layer. Pass a draw mode value or `nil` for `mode` and `after`. Each primitive has a `kind` (`tile`, `sprite`, `line`, `quad` or `area`) and a `vertices` list of `{x, y, bgr, u, v}` arrays. Rectangles take `w` and `h`, textured shapes take `page` and `clut` (sprites use the run's mode as their page), boolean options are `shaded`, `textured`, `semi` and `raw`, and `call` names the record call a quad or area draws (MENUF's: 1 + its index; the end screen's font places its pictures by it and grows only its own areas). MENU7 draws runs immediately in call order. |
| `d.image_store(name, x, y, w, h)`, `d.image_load(name, x, y, w, h, pixels)`, `d.image_load(upload)`, `d.image_restore()` | classic only: transfers of an image's words by its name (`pc/src/images.h`; `x, y, w, h` in the image's own words, 1..1024 of them): read into the draw's own buffer (`StoreImage`), written from `pixels` (a string of `w * h` 16-bit words, little-endian: a record's CLUT, `e.file.cluts[i]`, into `e.file.location_palette`), or a record's upload made again where the game made it (`e.load.uploads[i].pixels`: the game's own pixels as its range recorded them; `LoadImage`), the last read put back. In an immediate draw each is done in its place among the packets (the file menu's CLUT swap for a location picture: read the row's palette `e.file.palette`, write the location palette, the sprite, put it back) and compared as the game's are (an upload by its rectangle and a hash of its pixels, a read by its rectangle); elsewhere done at once, as the draw is made |
| `d.text_glyph(code, x, y, advance)` | classic only, immediate draws: the next command, a `d.draw_run` of one sprite, is a printer's glyph `code` (the menu charset's) set at `x, y` with the printer's `advance`, reported to ui_text as the game's printer reports its own (`pc_text_glyph`: its line layout with the upgraded font, the button roles' glyph); `code` -1 a space (the pen moved, nothing drawn). Before any other command the glyph is dropped (logged once) |
| `d.font_text(s, x, y, style[, step]) -> x`, `d.font_width(s, x) -> x` | classic only: `s` (the menu charset, `vs_encode`; or a table of the charset's codes as a record gives them, 0..0xE6, at most 64) in the text boxes' font by the game's printer (`vs_battle_printVariableWidthFontChar` after `vs_battle_setFontStyle(style)`: the header of the class / affinity / type table), from `x` along `y`; `step` (1..64) moves the pen that far a glyph whatever its width (the rename grid's table and words); returns the pen after it. `d.font_width`: that pen, nothing drawn |
| `d.menu_row([{x, y, w}])` | classic only (menu_row's): the row the element recorded drawn by the game's own emit (58EC.c, through `pc_mainmenu_render_row`) on a copy of its record; `x, y` (its place) and `w` (its window's width, 0..255) replace the record's when given |
| `d.menu_item{x, y, w, text, icon, material, selected, gradient, color, invert, background, count, max, scroll, outset, unselectable}` | classic only (a plugin's own screen's, `rood.draw.panel`): a menu row by the game's own emit (58EC.c, through `pc_mainmenu_render_row`, as `d.menu_row`) on a row built from the fields (the game's `vs_battle_menuItem_t`'s, idle at `x, y`) instead of a recorded one: the row's window, its words (UTF-8 in the menu charset, at most 31 glyphs; the game's row printer, so ui_text upgrades it as the game's), the item icon (`icon`: the row icon number: a blade's category, a shield 15, armour's limb + 14; the combine title's 24) and material mark (`material` 1 Wood .. 7 Damascus), the counts. `selected` 1 with `gradient` 7 is the lit row (the teal title bar: `w` 164, `background` 8, the title icon; the blue list rows: `w` 151 at x 169; the list's heading: `w` 165 at x 155, `color` 1 yellow). `w` 0..255; text, icon and the rest left out are 0. `unselectable` 1 draws the row unavailable, its words in the game's dim blue-grey as Setup shows outside a workshop (with `color` 0); `scroll` 1 / 2 the game's scroll-up / scroll-down arrows; `count` the number at the row's right end; a field not listed raises |
| `d.information(text)` | classic only: the information box's words (the band under INFORMATION, where every menu screen describes itself) by the game's own routine (`vs_mainmenu_setInformationMessage`: 96 glyph bytes, two lines of about 44), set when `text` changes (the box types them out again for each set; it is not set in the images between two game frames); `\n` splits the lines. The plugin draws no text of its own there |
| `d.quad(x, y, w, h, {page_x, page_y, bits, u, v, w, h, clut_x, clut_y, bgr?, raw?, abr?, corners?, uvs?}[, alpha])` | classic only: a textured four-point polygon (POLY_FT4) as the label loop builds its numbers and buffs (2842C.c vs_battle_drawActorValueLabel, vs_battle_drawEquipmentStatChange: setPolyFT4, setXY4, setUV4, setTPage, setClut, AddPrim): `x, y` its top-left, `w x h` on the screen; the descriptor's `u, v, w, h` its texels (their own size: a quad may squash them); `bgr` the colour word (`0xBBGGRR`, `0x80` full; default `0x808080`), `raw = true` the texture unmodulated (setShadeTex 1), `abr` the page's blending (0..3), `alpha` below 1 semi-transparent. `corners = {x0, y0, .. x3, y3}` (from `x, y`, in the packet's vertex order) with `uvs = {u0, v0, .. u3, v3}`: each corner and its texel given (a mirrored balloon, a turned arrow); `w, h` and the texel rectangle are then unused |
| `d.frame(x, y, w, h, {box, shape, flip?, tail?})` | classic only: a text box's frame by the game's own routine (vs_menu_drawTextBoxFrame) on a copy of box `box` (0..7: it links into that box's entries of the text boxes' ordering table): its place, size, shape, flip and tail as given, the rest the box's. The vector talk bubbles (`ui_bubbles vector`, an option) redraw it as they redraw the game's |
| `d.band(box, {top, edge, lines, settled?, icon?})` | classic only: a text box's band across the screen by the game's box record (vs_menu_drawInformationBoxBackdrop -> pc_info_box_emit, the name window's) on a copy of box `box`: from the top or the bottom, `edge` rows grown (a fraction of a row moves the feather's edge by it), its lines, its icon when settled |
| `d.char(code, x, y, font, style, brightness[, align])` | classic only (box_text's): one glyph of the text boxes' font by the game's printer (vs_battle_printVariableWidthFontChar) in the element's box, its font table, colour style and brightness set for it, `align` how the printer set its line (`box_text`'s seventh integer a glyph: 0 nothing said, 1 left, 2 centre, 3 right; a text box's justify code is centre, any other line left) so ui_text keeps a left line left however wide it is; ui_text sets it as the game's (the dialogue and menu styles, `ui_text_layout`, `ui_text_bubble_align`: the settings stay the source) |
| `d.plate(x, y, w, h, left, right, shadow_x, shadow_y, shadow_w, shadow_h)` | classic only (target_row's): a target row's plate as vs_battle_drawSphereTargetLabel builds it, one packet: a black tile (the shadow), then a dithered gradient across `x, y, w x h` from the colour word `left` to `right` (`0xBBGGRR`, `0x80` full) |
| `d.leader(x0, y0, x1, y1, count, left)` | classic only (target_line's): a leader line by the game's own routine (vs_battle_drawRightTargetLabelLink; `left` true: vs_battle_drawLeftTargetLabelLink) as vs_battle_drawSphereTargetLabel calls it: from `x0, y0` to `x1, y1`, `count` its sweep; in the kind's slot |
| `d.image(image, drawer, clut)` | classic only (image's): a portrait or still by the game's own drawer (vs_render_gimLayerDrawRoutines[drawer], as vs_render_drawGimLayer calls it), in the kind's slot; the drawer's own widescreen placement (a full-screen still fills 16:9) applies as to the game's |
| `d.window(x, y, w, h[, brightness])` | classic only: the game's text box window (its stone body, frame and shadow); brightness 1 a selected box, 0.5 the others. It is the dialogue's box (speech, pick-up messages), not a menu piece: a screen that sits among the menus uses `d.menu_item` and `d.information` |
| `d.cursor(x, y[, step])` | classic only: the menus' pointing hand, its brightness animation at `step` (0..15; default: the game's) |
| `d.bar(x, y, value, max[, pool])` | classic only: the status display's bar (`hp`, `mp`, `risk`) filled value / max |
| `d.text_raw(s, x, y, word[, typeset])` | classic only: the game's raw printer (`vs_battle_renderTextRawColor`: the status words, RISK ZERO) called as the game calls it: `s` as given (`$` centres it on `x`, `#` right-aligns, the game's narrow blanks), `word` the PS1 colour word (`0xBBGGRR`, `0x80` full); `typeset` how ui_text sets it: `{style = "status", blanks = "one" \| "each", keep_on_screen, screen_w, margin, word_space}` (fields left out: ui_text's defaults, its settings) |
| `d.edge(where)` | classic only: the screen edge the commands that follow hold in 16:9: `"left"`, `"right"`, `"game"` (the game's own placing) or `"element"` (the draw's, `d.anchor`'s, the default). A piece of a draw that holds its own edge: in a draw made through the ordering table its packets and items are anchored as a range of their own inside the draw's, in a draw made at once (the file menu) they are drawn held to it. rood.classic's file menu, rename grid and MENUF use it |
| `d.layer(slot \| nil)`, `d.layer("unk8", bytes)` | classic only: the ordering-table slot the commands that follow link into, as the game names its slots: bytes from `vs_scratch.depthOt` (-64..64, a multiple of 4: the status words' -16, the gauges' bars and labels -12, their digits -16); `"unk8", bytes` `vs_scratch.frontOt` plus bytes (-64..64, a multiple of 4: a menu row icon's + 4); nil the kind's own (an emote's: its actor's depth slot, `unk4 + z` words, resolved per element). `"unk8"` resolves `vs_scratch.frontOt` at the draw, also for shadow-slot identity and OT sorting (not a guessed offset). A slot draws its packets in the order of the commands (the game's: the reverse of its calls) |
| `d.value(font, x, y, value) -> x, y`, `d.digit(font, x, y, digit)` | classic only: the HUD's digits (`vs_battle_renderValue`: the rightmost at `x, y`; font 0 small, 1 large, 2 the separator (value 0: the DP / PP slash); returns the pen the game's call leaves) and one digit (`_renderDigit`; font 2 the separator) |
| `d.xy(x, y, delta) -> x, y` | the game's packed position arithmetic: `x, y` packed as the game packs them plus `delta` written as the game writes its steps (`56 \| (-8 << 16)`), so x's carry or borrow reaches y as in the game |
| `d.anchor(where)` | where the draw's commands sit in 16:9: `"left"`, `"right"`, `"centre"`, `"element"` (its own, the default), `"game"` (classic only: placed as the game's own 2D is, no anchor of its own: widescreen's edge extension and cover guesses as for the game's packets; the text boxes' frames and band use it so 16:9 looks as today), `"screen"` (a panel's: the picture's square pixels, 240 high; not in the classic flavour); in the classic flavour the range is placed exactly (`PC_ANCHOR_EXACT`: no edge extension, cover or side-paint guesses) |
| `d.opacity(v \| nil)` (classic flavour) | the commands that follow are drawn at opacity `v` (0..1) over what is behind them (a fade: the field dimmed by a black `d.rect`, a picture coming in), not the PS1's half blend (`d.sprite`'s alpha); nil or 1: as they are. Drawn on the hardware renderers (2D at an opacity, setting `opacity_2d`); rood.classic's `menu_background` uses it for menu_fade plain |
| `d.fade(y0, a0, y1, a1 \| nil)` (classic flavour) | the commands that follow draw at an opacity (0..1) that runs from `a0` at screen line `y0` to `a1` at line `y1` (clamped beyond them): the edge of a window a row slides across (the game's own list-end fade is this); nil: whole. Hardware renderers only |
| `rood.draw.panel(fn \| nil[, {classic = true}])` | the plugin's own layer over the picture (one a plugin; nil removes it): `fn(d, view)` every presented frame, in the modern pass whatever the look, after the HUD and the menus, whatever `rood.ui.hide` hides; `view`: `width` (240 times the picture's aspect), `height` 240, `aspect`, `look` (`classic`, `modern`), `flavour` (`modern`, or `classic`: below), `dt`. Coordinates are the picture's square pixels from its top-left (`d.anchor("screen")`, its default); the classic-only primitives raise. Never in a photo (captured before the overlay). A draw over its budget is drawn again next frame; one that raises an error stops it until the plugin sets it again or reloads (a shipped plugin's: for `plugin_fault_cooldown` seconds). While one is set its commands replace the HUD's in RPC `hud {stats}`'s last frame. **`{classic = true}`: the panel in the classic look is drawn by the game's own frame, with the classic primitives** (`view.flavour == "classic"`: `d.window`, `d.sprite`, `d.cursor`, `d.text_raw`, `d.glyph`'s button sprites, the game's fonts; below), and not in the modern pass; with the modern look on it is the modern pass's as before. Not a claim (nothing of the game's is suppressed; no packet parity); the game's 320 x 240 pixels (`view.width` 240 times the aspect: more in 16:9), placed from the left edge exactly (`d.anchor("left" \| "right" \| "centre")`, `"screen"` raises; the commands link where the menus' windows do, over the HUD, under nothing). It is drawn with the game's frame (30 Hz, `dt` the last presented frame's) and only where the game draws the field's ordering table (the field, battle, the original menus; not the title or a movie), never in a photo (its packets lie in the hidden game 2D layer). RPC `hud {stats}`: `panel_last` (its first 16 commands), `panel_items` (how many draw items it made in the last frame; RPC `items {kind = "panels"}` walks them) |
| `rood.dev.show(kind, {...})` | dev mode only (`ROOD_RPC` set or `ROOD_DEV=1`): in the field the game's own spawner (status: `timing`, `variant`; chain: `count`; buff: `slot`, `stat`, `value`, `sign`; damage on Ashley: `value`, `heal` or `sign`, `pool`, `stat`; travel: the prompt without a Circle of Magic; name_window: `index` (184), `message` (11), the game's own `vs_battle_displaySceneMessage`), held at `age` (10) until `rood.dev.clear([kind])` (`hold = false`: it plays out; a name window closes after 120 vsyncs); elsewhere a synthetic element (the name window's `text`) only modern claims draw. `rood.dev.list()` (with `drawn`, `suppressed`) |
| `rood.dev.bench.save(name)`, `list()`, `load(name)`, `current()` | the gallery (below) |

Honoured: a claim that has not failed, and the modern look (`ui_menus 1`);
in the classic look a claim made for the classic flavour when the kind's
`hud_classic_<kind>` is on (every kind `rood.classic` draws, by default: each
passed the parity gate before its default went on), any
claim with `hud_classic_override 1` (default 0). With the parity mode on
(below) nothing is honoured in the classic look: the game draws and the
Lua draw is only compared.

Two flavours (`e.flavour`). Modern: the presented frame's pass, drawn over
the picture (ImGui, the fonts of ui_text's styles, outlines, any size).
Classic (the classic look, as honoured above): the claim runs
inside the game's frame at the element's own hook and its commands become
PS1 packets of the game's kinds in the HUD labels' slot, anchored as the
element in widescreen (`pc/src/hud/hud_bridge.c`): `d.text` and `d.measure`
use the game's printers (fonts `dialogue` and `menu`: the menus'
variable-width font, through `vs_encode`; the others the status words'
capitals, `align` by the printer's own centring; the `status` style's word
restyled by ui_text as SLOW! is; size, stroke and tracking are ui_text's,
not the style's), `d.fit` places without scaling, `d.glyph` is the game's
16 x 16 button sprite (triangle, square, circle, cross, L1, R1, L2, R2;
the button prompts setting and the Circle/Cross roles redraw it as they do
the game's), `d.rect` and `d.gradient` are tiles and Gouraud quads (alpha
below 1: the PS1's half blending), and the classic-only `d.sprite`,
`d.window`, `d.cursor`, `d.bar` exist (in the modern flavour they raise). A plugin panel can draw in this flavour too (`rood.draw.panel(fn, {classic = true})`: "A panel in the classic look" below).
So the classic look gains only what a plugin draws with the game's own
pieces; the Travel prompt has no classic flavour (its classic look is the
game's), and synthetic elements are drawn only in the modern look. A draw that raises counts a fault; over its budget (a slow
frame) the element is the game's for that frame and the claim is drawn again
next frame (the fault policy disables a plugin that keeps overrunning); an
error hands the kind back to the game until the plugin reloads, or for a
shipped plugin for `plugin_fault_cooldown` seconds, so one slow moment never
costs a shipped kind for the session. The command buffer is fixed (1024
commands, 16 KB of text: past it `d.text` returns false). The host's own
work inside every call (a font loaded and its glyphs baked on first use, any
`d.*`) does not count against the draw's budget (Budgets and faults). A reload drops the plugin's claims, styles
and typography; held moments belong to the host and stay, so an edit shows
on the held word about half a second after it is saved (the hot reload
check).

Classic elements also carry `call_x, call_y`: the place the game's call
was given (the timing word's 44, 48 before its slide), which an exact copy
of the game's draw starts from.

RPC `hud`: `list`, `show {kind, ...}` (as `rood.dev.show`; the name
window's `index`, `message`, `text`), `clear {kind}`, `stats {reset}` (per
kind: seen, suppressed, fallback, drawn, faults, owner; the claims' Lua per
presented frame and, classic, per game frame: mean / p99 / max ms; Lua
allocations per frame; events emitted; the last frame's commands, and the
last classic draw's), `bench {op save / list / load, name}`, `set
{classic_override}`; `pc/tools/rood_rpc.py hud-show KIND` (`--index`,
`--message`, `--text` for the name window).

### Performance

The plan's budget: at most 0.25 ms of Lua per presented frame for the whole
HUD and 0.1 ms per game frame for classic claims; `plugin_budget_ms` stays
the hard ceiling of each draw. No allocation per frame on the host's side
(a fixed pool of 64 elements, 256 styles, 1024 commands and 16 KB of text;
256 classic commands and 4 KB), and the element tables, their parts and the
query tables are reused, so a draw function that makes no strings makes no
garbage. RPC `hud {stats}` reports it; hud_bench_smoke asserts it with
rood.hud's five kinds held.

### Queries

`rood.game` (`pc/src/lua/lua_api_game.cpp`, `pc/src/hud/query_bridge.c`):
read-only game state for logic and draw functions. The game's records are
copied at most once per game vsync, on the first query; each plugin gets one
read-only table per query per vsync (the same table until the next one, so
`==` tells whether it changed; nothing to collect in a draw function).

| | |
|---|---|
| `rood.game.ashley()` | nil, or `{hp, max_hp, mp, max_mp, risk, str, int, agl, position = {x, y, z}, facing, battle, statuses = {{name, buff, seconds}, ...}}` (his HUD record and actor; `battle`: the weapon drawn; statuses as the Status screen lists them, in the game's words) |
| `rood.game.status_timings()` | Read-only map from timing ID to update count, after startup import. See [battle status timings](ContentCatalogs.md#battle-status-timings). |
| `rood.game.status_rules()` | Read-only map of applicability masks and limb rules after startup. See [battle status rules](ContentCatalogs.md#battle-status-rules). |
| `rood.game.break_art_learning()` | Read-only kill thresholds by weapon category and art index. See [Break Art learning](ContentCatalogs.md#break-art-learning). |
| `rood.game.battle_ability_learning()` | Read-only total-kill thresholds by ability progression index. See [battle ability learning](ContentCatalogs.md#battle-ability-learning). |
- `rood.game.item_catalog(group)` reads effective item names, help, or category boundaries by zero-based ID.
- `rood.game.material_catalog()` reads effective combine stat modifiers and workshop material masks.
- `rood.game.workshop_catalog()` reads effective workshop matrices and result fields by field ID.
| `rood.game.mode()` | `title`, `attract`, `cutscene` (an event script), `menu` (the field menu or the modern menus), `battle`, `field`, or `none` (no room: loading) |
| `rood.game.room()` | nil, or `{zone, room, area, name}` (the game's names) |
| `rood.game.first_person()` | the first-person view |
| `rood.game.menu()` | nil (no menu frame), or the classic menus' model (`pc/src/classic/menu_model.h`; battle builds): `{menu, screen, loaded, submenu, hidden, rows, cursor, command, command_next, fade, fade_in, info}`. `rows` are `vs_battle_menuItems`' live rows (`{id, state, x, y, w, background, target_x, target_y, selected, unselectable, invert, scrollable, gradient, anim, button, icon, outset, material, color, count, max, page, text, glyphs, sub}`: `text` decoded, `glyphs` the codes the game set); `cursor` MAINMENU's list (`{row, page, sub_menu, row_info, rows, list_open, list_row, row_offset, memory_row, memory_page}`); `info` text box 7 while it is up. A skin for the classic menus reads it; actions stay the game's |
| `rood.game.save_safe()` | `ok, code`: whether the game can be saved now, on a save point or not, and why not (`pc/src/save_safe.h`): `ok`, `no_room`, `warped`, `event`, `game_over`, `disabled`, `menu`, `time_attack`, `timer`, `hostile`, `falling`, `climbing`, `carrying`, `on_crate`, `trap`, `busy`, `drops` or `room_state` (the room holds crates, traps, moving platforms, an open door or something a script changed, which a save does not record). With a menu open it answers for the field under it. RPC `save_safe` gives the same with the details |
| `rood.game.paused()` | the photo mode's pause holds the game (or was asked for); `pause()` / `resume()` with the `game.pause` grant (below) |
| `rood.game.inventory()`, `weapons()`, `shields()`, `armour()`, `accessories()`, `equipment()`, `workshop()`, `labels()`, `combine(a, b)`, `combine_key(a, b)`, `craftable()`, `storage()`, `storage_counts()` | the player state: below |

### Player state

`rood.game` (`pc/src/lua/lua_api_player.cpp`, `pc/src/hud/player_bridge.c`,
the records `pc/src/hud/player_query.h`): the bag, the weapons and armour,
what is equipped, the workshop, and the game's own combine run on copies.
Read only, with the same once-per-vsync tables as the queries above (`==`
tells whether the next vsync's answer is a new table; the values are the
same when nothing changed). RPC `game_state {parts}` and `combine_preview`
give the same structures as JSON (`pc/README.md`).

Where the values come from. The bag is `vs_main_inventory` in the menus'
order (`vs_main_inventoryIndices` as `vs_mainMenu_rebuildInventory` leaves
it: records the list lacks appended, worked out on a copy), each record
described as the Items screen's card describes it (`pc_ui_items_describe`:
DP in whole points rounded up, the game's names, materials and words), as
the menus see it: Ashley's battle record holds the equipped items' current
values and MAINMENU's `vs_mainMenu_initInventory` copies them into the bag
as every menu opens, so the query runs that copy and puts the bag and the
record back afterwards. A weapon or shield not equipped is computed with
`vs_battle_applyWeapon` / `Shield` as the Items screen computes it; their
scratch block in the game's heap is put back too. A query leaves the game's
memory and save state byte for byte as they were (`player_state_smoke`: the
RPC `snapshot {action "hash"}` before and after). The bag queries do not
list the container's records; `storage()` does, from the resident store.

| | |
|---|---|
| `inventory()` | nil (no player), or `{counts, items, keys, sigils, blades, grips, gems}`: `counts` per bag category (`weapons`, `blades`, `grips`, `shields`, `armor`, `gems`, `misc`) `{count, capacity}`; `items` the misc records that are not keys or sigils (Cure Root, grimoires, ...), `keys`, `sigils` (by the game's item ids), each `{kind, record, id, name, count}`; `blades`, `grips`, `gems` every such record (a part, below), in a weapon or shield or not |
| `weapons()` | nil, or the weapons in the menus' order: a part of kind `weapon` (its totals, as the Items screen shows the assembled weapon) with `blade`, `grip` (parts) and `gems` (a list of parts) |
| `shields()` | nil, or the shields: a part of kind `shield` (with its gems' effect, as the Items screen shows it) and `gems` |
| `armour()`, `accessories()` | nil, or the armor records that are body armour (kind `armor`), or accessories (kind `accessory`) |
| `equipment()` | nil, or what each slot holds: `weapon` (a weapon as `weapons()`), `shield`, `right_arm`, `left_arm`, `head`, `body`, `legs` (armor), `accessory`; an empty slot is absent |
| `workshop()` | nil (not in a workshop), or `{number, name, materials}`: the game's workshop number (`vs_battle_inWorkshop`, 1..6), the room's name, the materials it works (MENUC `_workshopMaterials`), as names |
| `labels()` | the game's words for the keys below, in its order: `{classes, affinities, types}` (its sort menu's names: HUMAN .. EVIL, PHYSICAL .. DARK, BLUNT .. PIERCING) |
| `combine(a, b)` | the result the game would produce, or nil and why: `a`, `b` two blades, two shields or two armor records (tables from these queries, or `{kind = "blade", record = 3}`; a weapon stands for its blade). Gives `{kind, first, second, allowed, why, result}`: `first` / `second` `{record, name}` (the result goes into the first's record, so the order matters), `allowed` whether the current workshop would do it (not in a workshop, or a material it does not work: `why`, the game's own line), `result` a part as the game would store it, `raw` that record as the game stores it (hex). `a` or `b` may also be a result table of an earlier `combine` (recognised by its `raw`; its record is the first's `first.record`), so a route of several combines is predicted step by step on copies: `combine(combine(b1, b2), b3)` is what the game would make by combining b1 and b2 for real and then that result with b3. Each call predicts against the live bag, and the caller tracks what its route has consumed: a result stands for its `first` and `second` records, and a call refuses (nil and why) an operand pair that shares a record (the same record twice, or a record the result's own combine used), but a record consumed two steps back is not remembered. `a` or `b` may also be a part of `storage()` (`storage = true`) or `template()` (`template = true`): the game's code runs on its `raw`, and its identity for the same-record guard is the negative of its store position (a stand-in: of 1000000 and its `record`), so it never equals a bag record; a result made with a stored part first has that identity in `first.record`, and its own index is the stand-in 1 until the part is fetched A forged `raw` cannot crash the game: the game's own recipe lookup bounds-checks every index a record's ids and materials form and refuses what it does not know |
| `combine_key(a, b)` | what `combine(a, b)` makes, without the table: `name, material, allowed, raw, first, second, category` (the result's name, its material or nil, whether the current workshop would do it, the record as the game would store it in hex, the first's and the second's records as `first.record` / `second.record`, the result's class word or nil), or nil and why as `combine`. The same operands and rules; for a search that asks thousands of pairs (rood.crafting's planner) |
| `storage_counts()` | the resident container's records and room per category, by the bag's names: `{weapons, blades, grips, shields, armor, gems, misc}` each `{count, capacity}` (capacity: the `container_capacity` setting), or nil and `"no_store"` |
| `template(kind, id, material)` | a stand-in for an item the player does not own: the workshop's template row `id` (a blade's item id; a shield's or armour's subId) in `material` 1..7, every stat zero, as a part with `raw` and `template = true` (nil for no such template). Give a copy a `record` of your own, its identity in `combine`: the game's recipes read only a record's id, category and material, so a stand-in combined with real parts gives the real result's type and material (the planner's "Any weapon") |
| `grip_fits(grip, blade)` | whether a grip (a bag part or its record, or a stored weapon's `grip`) fits a blade given by its `raw` (a `combine`'s, or a stored part's): the assemble check's rule, nil when it cannot say; a plan asks it before the new blade exists |
| `craftable()` | every combination the Combine screen allows here (an empty list outside a workshop): every ordered pair of two blades, two shields, two armor records (not accessories) whose materials the workshop works, each as `combine` gives it |
| `storage()` | the resident container's blades, shields and armour (accessories are armor records of kind `accessory`), in the store's order, or nil and `"no_store"` when the game holds no container for the journey. Read anywhere (not only on the Container screen), and without `rood.storage`. Each is a part with `storage = true`, `equipped = false`, `where = "storage"`, `record` its store position (1-based, in its category), `category` the container's category (0..6: 1 blades, 3 shields, 4 armour; the game's word for the part's class is `category_name`), and for a blade of a stored weapon `weapon`, that weapon's store position (loose blades have none): a plan that takes such a blade must fetch the whole weapon. for a shield or a weapon's blade, `stored_gems` the gems fetching it brings, and for a weapon's blade `grip` `{raw, gem_slots}` (its weapon's grip, a part `grip_fits` takes); `raw` its record as the game stores it (hex), what `combine` reads, so a route over stored parts is predicted exactly before the fetch. RPC `game_state` parts `storage` |

A part (a record) has the fields its kind has:

| Field | Kinds | |
|---|---|---|
| `kind` | all | `weapon`, `blade`, `grip`, `shield`, `armor`, `accessory`, `gem`; misc records: `item`, `key`, `sigil` |
| `record` | all | its record in the game's array of that kind, from 1 (accessories are armor records); the game's own references use the same numbers (a weapon's blade, a gem's weapon) |
| `id` | all | the game's item id (a weapon: its blade's record, as MAINMENU's `_getItemId`) |
| `name` | all | the game's name (a weapon: its own name) |
| `count` | item, key, sigil | the stack's count |
| `material` | weapon, blade, shield, armor | the game's material name (Wood, Leather, Bronze, Iron, Hagane, Silver, Damascus) |
| `category` | weapon, blade, grip, shield, armor | the menus' word: a blade's weapon class (Sword, Axe & Mace, ...), a grip's kind (its line in the Items list), armor's body part |
| `dp`, `dp_max` | weapon, blade, shield, armor | as the menus show them (whole points, rounded up) |
| `pp`, `pp_max` | weapon, blade, shield | |
| `str`, `int`, `agl` | all but misc | |
| `classes` | all but grip and misc | `{human, beast, undead, phantom, dragon, evil}` |
| `affinities` | all but grip and misc | `{physical, air, fire, earth, water, light, dark}` |
| `types` | weapon, grip, shield, armor, accessory | `{blunt, edged, piercing}` (a weapon: its grip's) |
| `damage_type` | weapon, blade | `blunt`, `edged` or `piercing` |
| `range`, `risk`, `two_handed` | weapon, blade | the RISK cost; a two-handed weapon class |
| `gem_slots` | weapon, grip, shield | (a weapon: its grip's) |
| `weapon` | blade, grip, gem | the weapon record it is part of (absent: none) |
| `shield` | gem | the shield record it is set in |
| `raw` | blades, shields, armor, accessories | the record as the game stores it (hex): what the classic look's rows take their icon from; a bag part's is read by `combine` through its `record`, not its `raw` |
| `equipped`, `where` | all but misc | worn, equipped, or part of the equipped weapon or shield; `where` `equipped` or `bag` |
| `slot` | weapon, shield, armor, accessory | the slot it is equipped on (`equipment()`'s names) |
| `quick` | weapon | its quick-swap slot (the port's weapon slots), absent: none |

The combine preview runs the game's code, not a copy of its rules: MENUC's
own `_combineBlades`, `_combineShields`, `_combineArmor` (`src/MENU/MENUC.PRG/
168.c`, through its `ROOD_PC` entry `pc_menuC_combine`) on copies of the two
records as the menus see them, into a buffer prepared as the Combine
screen's (`_setCombineBladeUi` and its shield and armor twins), with the
SYD tables read from the disc into host memory. Those functions write only
the result and the overlay's own table pointers, which the entry puts back;
the records' table entries are checked to lie in the files before the call
(a corrupt save cannot make it read past them). `player_state_smoke` does a
preview, checks the state hash is unchanged, then the same combine on the
original Combine screen: the record it stores is the preview's `raw`, byte
for byte (blades and armor).

`pc/plugins/rood.crafting` (optional, off by default; turned on in Options >
Plugins) is the shipped example: at a workshop it plans routes of several
combines from `craftable()`, the bag and storage, and draws its screens with
`rood.draw.panel` in both looks (`README.md` in its folder). It has a section per kind the game's Combine makes
(Blades, Shields, Armor; L1 / R1 between them, Select the game's sort list, R2 "Any weapon" in each; Start hands over to the original Combine). The classic look is
the menus' own pieces: the heading and the list's blue rows (`d.menu_item`), the hand, the words under INFORMATION
(`d.information`), and, by `rood.game.workshop_screen`, the Items screens' category strip, the Equip screen's DP / PP gauges,
class / affinity / type page and ORG / EQP numbers for the focused result, and the bag's own sort list.

### The gallery

`rood.dev.bench` (`pc/src/lua/lua_bench.cpp`; dev mode) keeps moments to
come back to. `save(name)` (a-z, 0-9, `-`, `_`) writes the game's save state
at the next vsync boundary as `<bench>/<name>.snap` and, beside it,
`<name>.lua`: a Lua table of what the save state does not hold (the held
`rood.dev.show` moments are the host's), the room and when (`<bench>` is
`ROOD_BENCH`, else `pc/user/bench`). `list()` gives the entries (`name`,
`saved`, `zone`, `room`, `area`, `room_name`, `held` (kinds), `valid`,
`why`): an entry goes stale when the game's code changes (a rebuild of
`src/` or a unit built like it; Lua edits and engine rebuilds keep it).
`load(name)` restarts the process resuming it (RPC `restart {snapshot}`'s
way: the same command line and environment, so the RPC socket and the
memory cards stay; paused if the RPC had it paused), and the new process
holds the entry's moments again (`current()` names it). About 0.4 s from
`load` to the word held again.

### rood.hud (shipped, on)

`pc/plugins/rood.hud` claims every kind. Its look is the table in its
`main.lua`, built from the settings it reads (`rood.settings.get`; read
again when one changes): the status words and chains in the status style's
typography (`ui_text_status_*`) outlined, where the game centres them; a
buff's words and digits each fitted inside the game's box for it, the
outline kept in; a damage number's digits where the game bounces them; the
Travel prompt as the C++ prompt lays it out (`qol_fast_travel_prompt_*`,
`ui_prompt_*`): the icon and TRAVEL outlined, no plate. The classic look is
`rood.classic`'s (below); there rood.hud's claims draw only with
`hud_classic_override`, for the kinds rood.classic does not draw yet.
Turned off, everything is the game's and the C++ drawing. Its Lua tests (`tests/hud_test.lua`) summon each kind and wait
for its fields and drawn frames.

Try it (the Lua console, F1, in the field with the modern look):

```lua
rood.dev.show("status", { timing = "slow" })
rood.dev.show("chain", { count = 3 })
rood.dev.show("buff", { slot = "weapon", stat = "human", value = 2 })
rood.dev.show("damage", { value = 123 })           -- { heal = true }, { pool = "mp" }, { pool = "stat", stat = 2 }
rood.dev.show("travel")
w = rood.draw.style{ font = "status", size = 14, stroke = 1.5, align = "center", anchor = "middle" }
rood.hud.claim("status", function(e, d) d.text(w, e.text, e.x, e.y, e.rgb) end)   -- the console's claim wins
rood.hud.release("status")   -- rood.hud's again
rood.dev.clear()
```

### A panel in the classic look: `rood.draw.panel(fn, {classic = true})`

With the modern UI off, new prompts and HUD keep the game's own button sprites
and layout; only typography may be upgraded. A plugin's panel can follow that
rule with the primitives rood.classic draws with, not an imitation of them:
declare it `classic` and, with the classic look, the game's frame calls it with
`view.flavour == "classic"` and the classic-only `d` primitives work (`d.window`
the game's text box: stone body, frame and shadow; `d.glyph` its 16 x 16 button
sprites, redrawn per the button prompts setting and pad family as the game's;
`d.text`, `d.fit` and `d.measure` the menus' font through ui_text, so the
typography settings and `rood.hud.typography` apply; `d.sprite`, `d.cursor`,
`d.text_raw`, `d.bar`, `d.value`, `d.layer`). With the modern look the same
function is drawn in the modern pass (`view.flavour == "modern"`), so one
function draws both, branching where the looks differ (the window against a
rect, the metrics: the menus' font is 12 pixels high, the game's 320 wide).

```lua
rood.draw.panel(function(d, view)
  if view.flavour == "classic" then
    d.window(8, 42, 200, 40, 0.5)                      -- the game's own window
    d.fit(menu, "Crafting", 16, 50, 184, 12)           -- the game's font
    local w = d.glyph("triangle", 16, 70, 14, menu)     -- the game's button sprite
    d.fit(menu, "Combine", 16 + w + 2, 64, 160, 12)
  else
    d.rect(8, 42, 168, 40, 0x0E1014, 0.8)               -- the modern panel
    d.fit(label, "Crafting", 12, 46, 160, 9)
  end
end, { classic = true })
```

Panels are new drawing, not claims: no kind is suppressed, nothing is compared
by the parity gate, `rood.classic`'s claims are unaffected. See
`pc/plugins/rood.crafting` (`screens.lua`). The game side is one hook under `ROOD_PC` in
`BATTLE.PRG/146C.c` vs_render_presentFieldFrame (before `DrawOTag`), `hud_bridge.c`
`pc_hud_panels_classic`; the test is `crafting_screens_smoke` (`crafting_smoke.py --only craft_screens`:
the screens' rows drawn in the classic and the modern look, nothing of the
classic panel in the modern pass).

### The classic look in Lua: rood.classic (shipped, on)

Plan `pc/docs/plans/2026-10-20-classic-ui-in-lua.md` (phase 0 and the first
slice of phase 1). With the modern UI off the classic look keeps the
game's own sprites, windows and layout; only typography may change. So
`pc/plugins/rood.classic` draws each kind it owns as an exact copy of the
game's own drawing, made of the game's own pieces (`d.text_raw` is the
game's raw printer), and what it may change is a table:

- `look.status`, `look.chain`: the game's strings, colour words and slides
  (vs_battle_drawAbilityTimingResult, vs_battle_drawChainCount) as data, and `place = {anchor, dx, dy}`
  (16:9: the left edge, as the game's hook anchors them);
- `look.gauges`: the HP / MP / RISK gauges' places, labels (the field UI
  page's HP, MP, RISK), steps (as the game writes them: packed
  `x | y << 16`), slots and RISK ZERO, and their `place`;
- `look.figure`: Ashley's five-part body/damage silhouette, both stances' rectangles,
  texels, palette, condition colours, layer and `place`. Its read-only fields are
  `stance` (0/1) and `limb_0_status` through `limb_4_status` in the game's limb order
  (condition 0 critical, 1 damaged, 2 wounded, 3 good, 4 excellent). C still decides
  conditions and visibility: there is no `rood.dev.show("figure")`; it is a classic-only kind;
- `look.status_icons`: the status carousel's clipped texture cells, supplemental stat glyphs,
  palettes, count/selection indicators, layers and left-edge `place`. Read-only fields are
  `previous`, `current`, `next` (icon IDs 0..31, 255 absent), `count`, `selected`
  (the pre-rotation ordinal, 255 absent), `offset` (the draw's pre-increment slide offset),
  and `slide` (the panel's packed Y displacement). C retains status decisions, carousel
  mutation, tickspeed and visibility; there is no `rood.dev.show("status_icons")`;
- `look.battle_mode`: the BATTLE MODE sprite, right-edge `place`, layer, entry spacing,
  packed base colour and semitransparency. Read-only `step` (1..4), `slide` (packed panel
  displacement before its update), and `pulse` (`rsin(phase & 0x7ff) >> 5` before phase
  advance) are copied at the emit boundary. The pulse adds to the packed BGR word,
  not to every channel. C retains slide/reset/phase logic; no `rood.dev.show("battle_mode")`;
- `look.ability_icons`: marker/label rectangles, cross and face-button texels, palettes,
  spacing and centre-edge `place`; `layer = "unk8"`. Read-only `animation`, `offset`
  (the game's negative row-animation displacement), `group` (0..3 right labels and
  face buttons, 4..7 left labels, 8 cross), and `availability` (0 absent, 0x140 dim,
  0x180 bright) are copied after the original C availability call. Nine emit ranges
  share this kind but have separate stable keys. `pc_weapon_slots_label` is invoked
  exactly once in its original order; its weapon-mode names/markers and button-prompt
  side effects remain C, outside these ranges. No `rood.dev.show("ability_icons")`;
- `look.buff`: WEAPON HUMAN +1 (2842C.c vs_battle_drawEquipmentStatChange) as `d.quad`s of the field UI page: the
  equipment's and the class or affinity's words (`slots`, `stats`: by word, the game's
  `vs_battle_statChangeFirstWordRects` / `vs_battle_statChangeSecondWordRects` texels), the colour words of a gain and a loss, the gaps, the sign's
  and the small digits' cells, its layer (+8) and left-edge `place`. Its fields are `slot`, `stat`,
  `sign`, `value` and the read-only `rise` (the record's unk12: 10 for each buff shown after it);
- `look.damage`: a number over an actor (vs_battle_drawActorValueLabel): the large digits' cells, the colour
  words by pool (`hp`, `mp`: a loss, a gain), the bounce by frame (the game's table; each digit to
  the left half the one before), and a stat's change (vs_battle_drawValueLabelCaption): its icon (the combat labels'
  texels by stat), its sign, the drift by half the age. Fields `value`, `sign`, `pool`, `stat`,
  `age`; the place is where the label loop put it (`call_x`, `call_y`, its spread applied). Its
  digits are the digits style's, so `look.typography.digits` sets them as it sets the gauges';
- `look.actor_word`: MISS (its four capitals' texels, the squash by step, half blended) and the
  combat labels (`labels`: each its colour and pieces, the game's vs_battle_statusLabelLayouts; `pieces`, vs_battle_labelCaptionRects's
  texels; `colours`, vs_battle_statusLabelColors), their slide in and out, fade, held brightness, and a lowered
  stat's arrow (its cell stepping from age 15); layer -20, centred like the numbers;
- `look.emote`: the emote balloons: the balloon's corners and texels by side (vs_battle_markerFrameScreenCorners,
  vs_battle_markerFrameTexCoords), the marks' offsets by side (vs_battle_markerIconOffsets, packed as the game adds them), the dots,
  '!', heart and '?' sprites, the off-screen arrow's eight points and its direction table; drawn in
  the actor's depth slot (the kind's own layer, `d.layer(nil)`), the arrow in -16;
- `look.text_frame`: a text box's frame drawn with `d.frame` from the box's own fields (its
  place, size, shape, flip and tail are the game's), centred; `place` offsets it;
- `look.text_band`: the name window's band by `d.band` from the box's fields, placed as the game's
  (`anchor = "game"`);
- `look.box_text`: a text box's text, each glyph the printer set again by `d.char` (last first: each
  links at the head of the box's entry), placed as the game's; its typography is ui_text's, from
  the settings;
- `look.image`: the portraits and stills by `d.image`, placed as the game's;
- `look.target_row`: a target row: its name (`d.text_raw` at `left` or `right` from the row by the
  screen's half, grey or the selected white), its plate (`d.plate`: `w x h`, the banks' `near` and
  `far` colours lerped by the fade step as vs_battle_uiGradientStop does, mirrored on the left half)
  and the plate's shadow; placed as the game's (anchor `game`);
- `look.target_line`: the selected row's leader lines by `d.leader`, to the row's `ring` point by the
  screen's half, their count the age less `lag`, and from `trail` a second (the age plus `step`,
  wrapped at `cycle`);
- `look.target_marker`: the area target's marker: its sprites (`d.sprite`: the game's packed steps,
  sizes and texels; the locked set from `locked`; `pulse_at` by the brightness step's `pulse`) and,
  unless locked, the brackets (`d.quad`s with corners packed as the game adds them);
- `look.option_value`: our Option pages' value column, from the row's copied inputs, in the page's
  order of calls reversed (each glyph links at its slot's head): `d.option_text`, `d.option_width`,
  `d.option_bar`; `arrow_gap`, `note_x`, `bar_room` as the page spaces them;
- `look.items_category`, `look.items_status_button`: the Items screen's category icons (`left`, `gap`,
  `raised_y`, their texels from `u0`, `v`, the `cluts` lit and dim) and its STATUS strip (`window`, `button`,
  `word`, `colour` shifted by the state), by `d.sprite`, `d.text_raw`, `d.button_background`;
- `look.equip_stats`, `look.dp_pp_bars`, `look.gem_slots`: MAINMENU's stats panel (`line`, `header_x`,
  `columns`, the colours `colour`, `up`, `down`, the words: `header`, `unknown`, `range_risk`, `names` by
  index as the game's table), the DP / PP bars (`bars`: each word's `x`, its digits' `digits`, its `gauge`
  colour) and a grip's gem slots (`icon`, `text`, `prefix`), by `d.text_raw`, `d.menu_int`, `d.value`,
  `d.stat_bar`, `d.sprite`, each in the game's slot (`layer`);
- `look.stat_page`: the class / affinity / type table: `rows` (per page the stats' offsets of its values, the
  compared and the equipped ones, its rows' extent), the columns (`name_x`, `value_x`, `diff_x`, `gauge_x`),
  the colours (`white`, `grey`, `up`, `down`), the gauge's `positive` / `negative` lines, `frame`,
  `frame_light`, `shade`, `shade_dark`, the shaded `line` and the draw `modes` (`d.draw_run`), the `window`,
  `button`, the `header` (its parts and which page each names, in `styles` + `font_style`: `d.font_text`). Its
  calls are recorded in the game's order and made last to first;
- `look.ok_mark`: the OK mark (`word`, `grey` times the game's level, `layer`); `look.buttons`: the buttons'
  sprite (`sprite`) and each button's texels (`u`: triangle, square, circle, cross);
- `look.storage_buttons`, `look.storage_counts`: Storage's button strip (`windows` and `window_layer`, `buttons`,
  `words`: each its text, x offset from the slide (STATUS / CANCEL / END packed as the game packs them), y, colour
  and how the state lights it) and counts (`colour`, `low` under half full, `slash`, `slash_dx`; the strip's
  `names`, `categories`, `name_x`, `count_x`, `name_y`, `top`, `line`; the top menu's `heads`, `head_x`, `head_y`,
  `columns`, `name_x`, `categories`), by `d.text_raw`, `d.menu_int`, `d.sprite`, `d.button_background` at the
  game's packed places (`d.xy`: the slide's borrow into y kept);
- `look.loot_capacities`: Loot's capacities strip (`head`, `top`, `line`, `name_x`, `slash_x`, `capacity_x`,
  `count_x`, `categories`; the colours `colour`, `dim` (lit `<< 1`), `low`, `over`; `windows`, `window_layer`,
  `words`: each its text, place, button and the button's place, ALL lit by its state too). The strips' calls are
  recorded in the game's order and made last to first;
- `look.discard_count`: a misc item's discard amount (`style`, the digits `step` apart, right to left from the game's
  place, split as the game splits them), by `d.font_text`;
- `look.rename_grid`: the rename grid (`buttons`: which, x from the left edge, y; the pad's `sprite`; `bar`: `rows`
  shaded lines `length` long from `top`, `line` a command, their colours the game's gradient stop between `near`
  and `far` at the bar's fade, the line `code` and the draw `modes` around each; `words`, `name`, `table`: places and
  steps in the text boxes' font, `style`, the name's `blank` skipped; `arrows`: the digits' and letters' places,
  `lit` / `dim`, the sprites' places, texels and CLUTs `clut_lit` / `clut_dim`; `window`: the name window's words;
  `background`: its draw mode, colour words and `corners`), by `d.sprite`, `d.draw_run`, `d.font_text` (the record's
  codes, a fixed step), `d.text_raw`; recorded in the game's order and made last to first. `look.rename_box`: the
  highlight box (`mode`, `colour`), by `d.draw_run`;
- `look.file_menu`: MENU7's file menu (`font`: its printer's page, CLUT row, cell, colour and draw mode, `widths` its
  advances as runs, the blank, the blinking arrow, the line step; `info`, `digits`, `hp_digits`: the save info's
  sprites and figures; `panel`: the gradient's colours by its blend steps; `gauge`; `picture`: the location
  pictures and the CLUT row they swap; `clear_badge`; `frame`: the band, its rows, the caution, the message tile, the
  hand and its saturation steps, the fade; `progress`), by `d.draw_run`, `d.image_store` / `d.image_load` /
  `d.image_restore` and `d.text_glyph`; made in the game's order (an immediate draw: no table to reverse);
- `look.menuf`: MENUF's screens' leaves (`layer` the sprites' slot; `semi`, `subtract` the pages' blending bits;
  `fade`: its steps, their grey unit, the grey after; `pop`: the flash greys by step, the settling steps toward
  `toward`, the dim CLUT below `dim`; `wipe`: the strips' width, the lit `edge`; `wheel`: the lines faded outside
  `top` .. `bottom` by `step` a line, drawn twice there (added, subtracted) by `faded_clut`, else by `clut`;
  `prompt`: its slide (`dx`, `steps` of `step`), its words' place and `colour`, the bobbing button (`look.buttons`'
  sprite); `place`: the pictures and the prompt moved from the game's places), by `d.draw_run` (four-point textured
  polygons, flat and shaded, the draw areas' two words) and `d.text_raw`, made last to first; `menuf_load` by
  `d.image_load` with the record's handles, in the game's order;
- `look.menu_row`, `look.menu_cursor`, `look.menu_command` (and `menu_tabs`, `menu_background`):
  MAINMENU's shared frame. A row by `d.menu_row` (the game's emit on a copy); the hand and the
  command title by `d.sprite` from the game's tables (the hand's `pulse`, `cluts`; the title's `sizes`,
  `uvs`, right-aligned at `right`); placed as the game's (anchor `game`); `dx`, `dy` move a piece;
- `look.timer`: the time attack's timer, the game's string (`e.text`, composed by `_renderTimer`)
  through its raw printer at 128, 200, grey, slot -4;
- `look.typeset`: how ui_text sets the words (`blanks = "one"`: a run of
  the game's narrow blanks is one space, `keep_on_screen`, `screen_w`,
  `margin`, `word_space`; the playtest fix `645a7477` as Lua values, the
  settings `ui_text_edge_margin` and `ui_text_word_space` read into it);
- `look.typography`: per ui_text style, its fields and tunables for this
  run (`rood.hud.typography`): `digits = {descender_lift}` is playtest fix
  `1d2f20c5` (the old-style figures risen into the room above them before
  any is squeezed), read from the setting `ui_text_descender_lift`;
- `look.overrides`: per kind, each deliberate difference from the game's
  packets (`typography` for the status words, the chains, the gauges, the buffs and the
  numbers; a non-zero `dx` would be `place`). The parity
  gate's waivers (`pc/tests/classic/waivers.toml`) must list the same.

Edit and save: the running game reloads it. From the REPL
(`pc/tools/rood_repl.py --plugin rood.classic`) `M.look.typeset.margin = 4`
shows on a held word at the next frame; `M.draw.status` replaced draws from
the next frame; saving the file brings its own back.

```lua
rood.dev.show("status", { timing = "success", variant = 5 })  -- WELL TIMED!, held
rood.dev.show("chain", { count = 3 })
```

The fallback: rood.classic off or failing (a draw that raises: counted, the
game draws until the plugin reloads), a kind's `hud_classic_<kind>` off,
or Lua off: the game's own drawing (its typography ui_text's defaults,
which keep the same fixes). Settings: `hud_classic_status`,
`hud_classic_chain`, `hud_classic_gauges`, `hud_classic_figure`, `hud_classic_status_icons`, `hud_classic_battle_mode`, `hud_classic_ability_icons`, `hud_classic_buff`,
`hud_classic_damage`, `hud_classic_actor_word`, `hud_classic_timer`, `hud_classic_emote`, `hud_classic_text_frame`, `hud_classic_text_band`, `hud_classic_box_text`, `hud_classic_image`, `hud_classic_target_row`, `hud_classic_target_line`, `hud_classic_target_marker`, `hud_classic_menu_row`, `hud_classic_menu_cursor`, `hud_classic_menu_command`, `hud_classic_option_value`, `hud_classic_menu_tabs`, `hud_classic_menu_background`, `hud_classic_items_category`, `hud_classic_items_status_button`, `hud_classic_equip_stats`, `hud_classic_dp_pp_bars`, `hud_classic_gem_slots`, `hud_classic_stat_page`, `hud_classic_ok_mark`, `hud_classic_storage_buttons`, `hud_classic_storage_counts`, `hud_classic_loot_capacities`, `hud_classic_discard_count`, `hud_classic_rename_grid`, `hud_classic_rename_box`, `hud_classic_file_menu`, `hud_classic_file_element`, `hud_classic_map_rooms` (all on); the Lua console's Bench toggles those of status, chain, buff, damage and gauges.

**The parity gate** (`pc/src/classic/classic_parity.c`; plan §3). The
hooks (`PC_CLASSIC`, `pc/src/classic/classic_hook.h`; `PC_HUD` is one)
capture the draw items of their range in the order they are drawn, each as
its records (`classic_records.h`: a record per primitive, with named fields
and the widescreen anchor). With the parity mode on
(`ROOD_CLASSIC_PARITY=1` or RPC `classic {parity: true}`; dev mode only) the
game draws and the classic claim of the same element draws into a shadow
slot (items after the game's, never drawn, given back); both are compared
record for record: kind, flags, colours, vertices, texels, palette and page,
sizes, draw modes, anchor (read where the frame ends, once the game has
placed its items). Text needs nothing more: a glyph sprite's texels and CLUT
are its code, and ui_text restyles at raster time, after the gate. What is
never drawn is not compared: a raw-textured primitive's colour.

**Immediate draws** (`PC_CLASSIC_IMMEDIATE`, classic_hook.h; the recorder in classic_parity.c, the site in
hud_bridge.c). Some screens draw at once (`DrawPrim`, `LoadImage`) instead of through the ordering table: MENU7's
file menu, MENUF's uploads. Their range records, in order, every item the statement draws and every VRAM transfer (an
upload with its rectangle and a hash of its pixels, a read with its rectangle); that list is the kind's capture. While a classic claim on the
kind is honoured the recorder holds the game's draws and uploads back (reads are done: the game reads them); at the
range's end the claim draws at once in their place, or, with no claim (or a draw that fails), the held ones are
done after all, in their order. In the parity mode nothing is held: the game draws, the claim's draw is made into
the list only. A kind may keep its uploads' pixels (`menuf_load`: up to 160 KB a range, MENUF's three TIMs): its
record then gives each upload a handle (and its size) that `d.image_load` takes alone, in the parity mode too.

| RPC | |
|---|---|
| `items {kind}` | a site's last capture (`status`, `chain`, `buff`, `damage`, `gauges`, `figure`, `status_icons`, `battle_mode`, `ability_icons`, `actor_word`, `timer`, `emote`, `text_frame`, `text_band`, `box_text`, `image`, `target_row`, `target_line`, `target_marker`, `menu_background`, `menu_command`, `menu_row`, `menu_cursor`, `menu_tabs`, `option_value`, `items_category`, `items_status_button`, `equip_stats`, `dp_pp_bars`, `gem_slots`, `stat_page`, `ok_mark`, `storage_buttons`, `storage_counts`, `loot_capacities`, `discard_count`, `rename_grid`, `rename_box`, `file_menu`, `file_element`, `menuf`, `menuf_load`, `map_rooms`, `status_panel`; `panels`: the classic panels' items of the last frame, `rood.draw.panel {classic = true}`), as records (`classic_records.h`): each one's kind, flags, vertices, texels, palette, page, colours, size, a draw mode's or window's value, its anchor; in the parity mode the Lua draw's beside it. Sites capture from the first call |
| `classic {parity, reset}` | per kind: frames compared, matched, mismatched (by field), skipped (why), the first difference with both records |
| `menuf {submenu, boss}` | tests: MAINMENU's screen 15 (MENUF) opened as BATTLE opens it after a fight, `vs_main_stateFlags.menuFSubmenu` set to `submenu` (0 the congratulations, 1 / 2 the time attack's start / end, 3 the heal bonus: nothing drawn, 4 / 5 / 6 the cube puzzle's start / end / quit) and, given, `timeAttackBoss` to `boss` (the course, 0..6); only in the field with Ashley free to act; `{opened}` |

`pc/tests/classic_parity.py` (run.py `classic_parity`, the null renderer;
also in verify.sh's CPU lane) plays every element of each kind with
`rood.dev.show`'s spawners: each timing and success word, chains 1, 2, 3,
9, 10, 99, first held, then its whole life (slide in, held, slide out:
every age compared, the slides required); the gauges through HP / MP of
one to four digits, empty and full, RISK ZERO and RISK's bar, the display
sliding out and back (Ashley's record and `vs_battle_hudHidden` written); the figure in both
stances at all five limb conditions and their threshold boundaries, mixed conditions,
and hidden/restored by the menu slide and lower-screen UI gate. Status icons cover all
32 IDs on/off and clipped (including zero-width cells), counts 1/2/3/8/9/16/32,
all carousel phases at tickspeed 2 and 4, invalidated slots, visibility and panel slide.
BATTLE MODE covers entry/exit, hidden, pulse extrema and phase wrap at both tickspeeds,
all panel slide positions and the right anchor. The same-mark state proof includes an
active carousel and advancing BATTLE MODE phase, in Lua and fallback at both tickspeeds.
Ability icons cover all nine groups, locked/enabled/disabled availability, every entry
index, hide/hidden, and real weapon-slot mode off/on with occupied and empty slots.
Their counter counts group comparisons (nine per display frame); `items` shows the
last group. State parity checks normal and occupied weapon-slot modes held open, then
weapon-slot exit, preserving C names/markers and side effects. Buffs cover every
equipment and class / affinity word, both signs, digits of one to three figures and
the rise (10, 20, 30); the numbers HP and MP damage and healing (the four colours,
both bounces) of one to three figures and each stat's change both ways, every age of
their lives; the actor words every combat label's whole life plain and lowered, MISS from
both of the loop's MISS calls (a number's, a word's) and two words at once (records
written as the game's spawners write them); state parity holds a buff and a number beside
SLOW! and plays a lowered stat's word out from the mark; the timer every digit in each
place, the carries' boundaries and the overflow (59:59:99), hidden and shown, and runs in
both state parity runs. Emotes play in their own game at the opening (the `first_bubble`
checkpoint: actors on screen): every kind on every actor with both side bits (all six balloon
sides), then one emoting actor moved through a grid of places beyond the view (its position
written each frame) for the off-screen arrow, all eight directions; state parity there for three
kinds. The proof masks what a classic draw's later allocation moves: the primitive buffers, the
ordering tables (the text boxes' private one, vs_menu_textBoxOrderingTables, too) and the packet pointer and its
copies (vs_field_roomPrimitiveRangeStart, vs_field_roomPrimitiveRangeEnd). The talk bubble's frame plays there too: the duke's
bubble zooming in, every shape of the frames' table at each flip and tail (written into the
open box), the next two lines' bubbles closing and opening; with `ui_bubbles vector` on, the
vector bubbles verify rood.classic's frames as the game's. The name window's band: two whole
lives, then held from the top and the bottom with one to four lines and each icon (its icon
compared too: it links into `vs_scratch.frontOt`); state parity holds it. The bubble's text at the
opening: the duke's line, its box as other kinds (font table, colour style) and selections
(brightness), the next line typed out glyph by glyph; state parity there; the name window's
text, in the save room, is compared with its band. The target rows, in the save room with targeting up (no
enemy about: the gate writes the rows as vs_battle_initTargetSelectionRow does): every part's name on a row's whole life
from either side (its slide, the plate's fade 8..0, its slide out), four rows at once on each side and
bank with one selected, a deselected row's fade; the selected row's leader lines from points about
Ashley in every direction to a row on either side, at their sweep's ages (every age 0..33 once);
default, fallback and state parity with targeting up. The area target's marker in a fourth game from the
save room (Explosion's target through the original menus): moved about with the d-pad, every
brightness step locked and with its brackets, Square held; its default, fallback and state parity
there. The part details are text box 7 (the band, its text): compared as those kinds. The images play in a third game, New Game
from the title: from the first card's first frame (a mark) the default and fallback and state
parity, then back to the mark and the opening cards' whole lives compared (a routine's own
widescreen range in the shadow is noted, not recorded, and compared as the anchor). It
requires no unwaived mismatch and waivers = declared overrides; checks the
default (drawn by rood.classic), the fallback (setting off, a raising
draw, the plugin off) and state parity (from one mark, rood.classic
drawing then the game: every vsync's state the same but the packets and
the host clock: Oracle page digests). Reports `<out>/<kind>.json`.

## Photo mode foundation

What a photo mode plugin is built on (`pc/src/photo.h`, `photo.cpp`; Lua:
`pc/src/lua/lua_api_photo.cpp`; the post overrides in `post_profile.cpp`).
Each part is behind its own capability, declared in `plugin.lua` and granted
as any other (RPC `lua {action "grant"}` in dev mode, `plugin_grant` lines);
a table or function exists only when granted. Everything a plugin holds is
its own and stacked with other plugins' (the pause holds while any plugin
holds it, hidden layers add up, post overrides apply in the order the
plugins began), and is given back when it lets go, when it unloads or
reloads (an edit, a revoked grant, turned off), when it is disabled for its
faults, and at an engine reload. An input handler that raises gives the
input back at once. Nothing of it is saved: settings.cfg, the post presets
and room files never see it, and the game's state is untouched (below).

| Capability | Functions |
|---|---|
| `game.pause` | `rood.game.pause([{audio, duck}]) -> true \| nil, why`, `resume()`; `rood.game.paused()` (any plugin) needs no grant |
| `camera` | `rood.camera.begin()`, `finish()`, `active()`, `get()`, `set{...}`, `orbit(yaw, pitch[, zoom])`, `move(right, up, forward)` |
| `post` | `rood.post.list()`, `get(key)`, `set(key, value)`, `reset([key])`, `overrides()` |
| `ui.hide` | `rood.ui.hide{hud, game2d, overlay, actors, savepoints}` (no table: the three layers), `show()`, `hidden()` |
| `capture` | `rood.capture.photo{scale, path, done} -> path, id[, note]`, `status(id)`, `folder` |
| `input.capture` | `rood.input.capture(fn)`, `release()`, `captured()`, `state()` |

### The pause and the frozen moment

`rood.game.pause()` holds the game at the next vsync boundary (at once when
asked between frames, as from the REPL or the RPC): no vsync advances (RPC
`step`s asked meanwhile are dropped, so a test's `run` returns at the same
vsync), no game-time Lua (ticks, game-clock timers). The sound:
`audio = "stop"` (the default: nothing fed, the queued tail plays out, then
silence), `"keep"` (the sound driver's ticks and the SPU go on in real time,
nothing else of the game: the music and the sound loops play on, sounds
already playing finish, no new one starts since the game's logic is held)
or `"duck"` (kept, at `duck` 0..1 of the master volume, default 0.35). With
several holders the quietest wins. When audio is kept, the sound state
advances in real time and resumes from where it got to. Game logic and its
vsync stay at the held boundary (RPC `photo` `audio`, `audio_vsyncs`). The window, the overlay, Lua's frames
(`frame` events, `{clock = "real"}` timers), the post stack (the focus and
auto exposure follow real time while held) and the RPC go on. Refused, with
the reason, during loading without a room or memory card I/O (a card file
open, the save screen). At the start of a room's outgoing fade, the last
whole displayed room can still be held. Once that boundary has passed,
entry waits for the transition to finish. The title and the attract demo
may be held.

The hardware renderer draws camera moves and visibility changes from the
held scene. It keeps the displayed frame’s room, models, material inputs,
effect data, and ordering. Camera steps take zero game vsyncs and read zero
game assets. Resuming continues from the held boundary. The renderer
checkpoint includes the original colour, G-buffer and depth targets, the
displayed rectangle and interpolation state. Camera finish restores the held
view. Visibility choices from any active holder still apply.

An explicit RPC rewind restores the scene saved with the mark. Photo mode
can open at that boundary. Studio retains its native stage, model textures
and pose while the game is held. The cutscene camera and capture use the
same retained presentation as photo mode. When a seek to the first mark
leaves the renderer without a scene, camera entry holds the first completed
game draw from a ready room.

The host poll allocates the checkpoint
before the first borrowed render, outside budgeted Lua callbacks. Allocation
failure releases the camera, emits `photo.released`, and reports `photo.error`
without rendering a borrowed view. A renderer reconfiguration that
makes restoration incompatible is reported in `photo.error`, never silently
claimed as an exact restoration. Loading or seeking to another game state
discards the old presentation checkpoint and releases/notifies the camera
owner (other pause owners remain held). The RPC `renders` counter counts
completed presentation updates, including restoration. The hardware meter's
`frames` counter measures game vsyncs independently of photo redraws.

### rood.camera

The editor's live free camera (`editor_view.cpp`), borrowed: its eye, yaw
and pitch for the plugin's time, the editor's own camera given back after,
the editor not turned on. World units (y down), degrees. While begun,
occlusion (see-through walls, `occlusion.c`) is suspended: its fades follow
the game's camera, so the held moment's renders draw every wall solid (the
setting itself is kept; RPC `occlusion` lists no subjects meanwhile). The
room is drawn whole: every group it has, without the cutaway walls or the
hide list the game uses for its own camera (the black shells, which mask the
void outside the room, left out), and the sky about the free camera's eye
(`photo_full_room`, RPC `photo {full_room}`; pc/docs/Native_Rendering.md "A
plugin's free camera sees the whole room").

| | |
|---|---|
| `begin() -> true \| nil, why` | needs the game paused (or asked to be) and a room; starts with the displayed game camera and its focal length, the orbit's target on Ashley's middle (else 1500 units ahead) |
| `finish()` | releases the borrowed camera and redraws the held moment with the game's camera; when the last pause owner resumes, the original renderer presentation is restored exactly rather than regenerated from the later pause boundary |
| `get() -> {position, target, yaw, pitch, roll, fov, collision}` | nil unless begun by this plugin |
| `set{position, target, yaw, pitch, roll, fov, collision}` | any of them: `position` / `target` as `{x, y, z}` or `{x =, y =, z =}`; a target without yaw / pitch turns the camera to it; a position alone keeps the direction (the target moves along); `pitch` -89..89; `roll` (-180..180) is the game's own view roll (`vs_scratch.camera.angles.vz`); `fov` (5..120, vertical) scales the game's projection distance; `collision` keeps the eye in front of the room's solid surfaces between the target and it |
| `orbit(yaw, pitch[, zoom])` | about the target, the distance times `zoom` |
| `move(right, up, forward)` | in view space; the target moves along |
| `active()` | this plugin has the camera |

### rood.post

The post profile's live values by key: every field of `post_profile.cpp`'s
table (depth of field: `dof`, `dof_focus`, `dof_focus_depth`, `dof_fstop`,
`dof_aperture`, `dof_max_blur`, bokeh; `tilt_shift` and its band; exposure:
`exposure`, `exposure_mode`, auto exposure; bloom; `chromatic_aberration`;
`vignette`; grading: white balance, the four ranges' saturation / contrast /
gamma / gain / offset, `lut`, `lut_intensity`; `tonemapper`; film `grain`;
...) and three of the photo mode's own: `preset` (a named post profile from
`pc/assets/post` or `pc/user/post` under the plugin's values: a filter;
`""` none), `format` (the picture cropped to an aspect ratio, width over
height, 0 the whole picture: bars over the live view, the photo cropped to
it) and `format_color` (the bars' colour, `0xRRGGBB`, 0 black).

| | |
|---|---|
| `list()` | `{key, kind, group, label, tip, components, min, max, log, integer, default, choices, labels}` per key (`kind`: `bool`, `float`, `enum`, `color`, `vec4`, `text`) |
| `get(key)` | what the stack resolves now (every layer and every plugin's overrides): a boolean, a number, a name, `{r, g, b}` / `{r, g, b, a}`, a string |
| `set(key, value) -> true \| nil, why` | this plugin's override: numbers clamped to the field's range, names checked; applies at once (no blend) |
| `reset([key])`, `overrides()` | this plugin's overrides gone (one, or all); the keys it set and their text |

The overrides are a layer over every other (before the lens blur's gate:
depth of field and tilt-shift stay off on the title, in menus, without
Ashley), never written: the user's layers (RPC `post` `layers`) are as they
were.

### rood.ui

`hide{hud = true, game2d = true, overlay = true}` (any of them; no table:
all three), `show()` (this plugin's), `hidden()` (every plugin's together).
`hud`: the HUD's elements (the status display: figure, gauges, status icons;
timing words, chains, buffs, damage numbers; the words over the actors and
the time attack's timer too, RPC `photo {hud_words, hud_timer}`, 1 by
default), every `PC_CLASSIC` / `PC_HUD`
site's packets made no-ops after the game ran them (claims' classic packets
too), and the modern pass (Lua claims, the Travel prompt, the save state
notice). `game2d`: the rest of the game's 2D in the field: the packets
linked at the ordering table's first `game2d_slots` entries (35: the text,
window and HUD layer, `vs_scratch.depthOt` +- 16 entries; RPC `photo
{game2d_slots}`): text boxes, the name window, the minimap, targeting
marks; and anywhere in the ordering table, the 2D anchored in the world:
packets drawing from the battle page (VRAM (448, 256): the emote bubbles
over actors, the status words and numbers over heads); native lists'
markers and mode packets are kept. `overlay`: the
developer overlay (its windows and the free camera's grid) as if closed.
`actors = "ashley" | "others" | "all" | "none"`: characters left out of the
renders (actor_native.c: a model drawn from an actor record's memory, slot
0 Ashley, the others enemies and NPCs; its drop shadow too, and the weapon
and shield it holds (their own records, `vs_battle_wepModels`, by their
holder's slot; RPC `photo {actors_held}`, 1 by default); props stay);
`hidden().actors` says which (nil: none); `hidden().hud_words`,
`hud_timer`, `actors_held` the tunables.
`savepoints = true`: the save point left out (room_native.c `pc_room_savepoint_hidden`: the room's groups that hold its
scrolling column and the semi-transparent pieces touching it, its sigil and caps, not drawn; its generated glow light
muted, glows.c; the room's baked floor light stays); `hidden().savepoints`; the card's Show save points row.
While held, a change is drawn by a render.

### rood.capture

`photo{scale = 1, path = nil, done = fn} -> path, id[, note]`: the next
picture presented once the frozen moment is drawn as it is to be (no render
waiting), post applied, read back before the overlay (so no ImGui: the dev
overlay, modern HUD claims and a plugin's own drawing are never in it;
the HUD and 2D the game draws are, unless hidden), cropped to the format,
written as a PNG with a timestamped name (`rood-boi-YYYYMMDD-HHMMSS.png`,
`-2` ... when taken) in `pc/user/photos` (`ROOD_PHOTOS`; `rood.capture.folder`).
`path`: only inside a folder the plugin's `fs.write` grant names (audited).
`scale` 2..4: not supported yet; the photo is the window's resolution, nothing
upscaled, and a third result says so. `done(result)` and the plugin's
`photo.capture` event get `{id, ok, path, width, height, scale, error}`;
`status(id)` the same meanwhile (`done` false).

### rood.input

`capture(fn) -> true \| nil, why` (one plugin at a time): the keyboard (its
keys while the overlay does not take them), the gamepad and the RPC's input
go to `fn(e)` instead of the game, which sees no buttons and no stick
(what it held is let go). Events: `{type = "button", name, down, device}`
(the PS1 buttons by name: `cross`, `circle`, `start`, `up`, ...; `device`
`pad`, `keyboard` (through the key bindings), `rpc`), `{type = "key", name,
down, device = "keyboard"}` (any key by its settings name: `w`, `left`,
`f1`), `{type = "analog", dt}` each frame a stick or trigger is off rest, and
`{type = "released", reason}`; each also carries `held` (the buttons held:
`{cross = true, ...}`), `left` and `right` (`{x, y}`, -1..1, down +y), `l2`,
`r2` (0..1; -1 bound to buttons). `state()` gives the same now. `release()`.

The safety: Escape (taken before the developer overlay, which it would
open) or Start gives the input back (`released` with the reason; the Start
press does not reach the game until let go). With nothing captured while a
plugin holds the game, Escape or Start gives every plugin's photo holds back
(each told by a `photo.released` event `{what, reason}`).

### RPC and the engine reload

RPC `photo` (`pc/tools/rood_rpc.py`: `Game.call("photo")`) reports the pause
phase (`running`, `asked`, `held`), owners, vsync, presentation updates,
render time, error, camera, visibility, format, input and captures. The
`game2d_slots`, `hud_words`, `hud_timer` and `actors_held` parameters tune
visibility. Before an engine reload (`build_boot.py --engine-library`),
each owner gives back its hold.

### Example

`pc/tests/lua/plugins/test.photo` (a test fixture, not shipped):

```lua
-- plugin.lua: capabilities = { "game.pause", "camera", "post", "ui.hide", "capture", "input.capture" }
function M.start()
  assert(rood.game.pause())
  assert(rood.camera.begin())
  assert(rood.camera.orbit(35, 12))            -- degrees about Ashley
  assert(rood.post.set("dof", true))
  assert(rood.post.set("dof_fstop", 1.4))
  assert(rood.post.set("exposure", 0.7))
  assert(rood.ui.hide { hud = true, game2d = true, overlay = true })
  assert(rood.input.capture(function(e)        -- the game sees nothing meanwhile
    if e.type == "button" and e.name == "cross" and e.down then rood.camera.orbit(-10, 0) end
  end))
  return rood.capture.photo { done = function(result)
    M.photo = result
    rood.input.release() rood.ui.show() rood.post.reset() rood.camera.finish() rood.game.resume()
  end }
end
```

### What the foundation lacks

For the reference card (`rood.photo` below): no pose (Ashley's poses are the
game's animations; a pose picker needs an animation query
and a way to hold a chosen frame), no shaped masks or borders for the format
(crop and bars only), no LUT files shipped (`lut` takes a `.cube` path, and
a plugin cannot list `pc/user/post/luts` without an `fs.read` grant). Missing
as effects: photos above the window's resolution (`scale` > 1: needs an
offscreen present at a larger size), halation, motion blur,
a light leak or frame overlay, and the modern HUD in photos (ImGui is not
captured). The 2D the game draws as screen sprites (some particles, sky
tiles) follows the camera only as the game draws it from the free camera.

### Developer tool windows

The overlay's tool windows written in Lua (`pc/src/lua/lua_api_imgui.cpp`,
`lua_dev_tools.cpp`; plan `pc/docs/plans/2026-10-27-rood-imgui.md`): a window
in Window, drawn with Dear ImGui from a plugin, edited and hot-reloaded while
the game runs. They need the `dev.tools` capability: a shipped plugin has it
when it declares it, yours when you grant it (RPC `lua {action "grant"}`;
tied to the code's hash like every grant), and in dev mode (`ROOD_RPC` set or
`ROOD_DEV=1`) declaring it is enough, so a tool you are writing keeps it
through every save.

```lua
-- plugin.lua: capabilities = { "dev.tools" }
local imgui = rood.imgui
local strength, name = 0.5, "lamp"
rood.dev.window {
  id = "lamps", title = "Lamps", size = { 320, 200 },
  draw = function()                         -- between the host's Begin and End
    local changed
    changed, strength = imgui.SliderFloat("strength", strength, 0, 1)
    changed, name = imgui.InputText("name", name)
    if imgui.Button("Pause") then rood.dev.rpc("pause", { paused = true }) end
    local g = rood.dev.rpc("graphics")      -- a reply is a table
    imgui.Text(string.format("scale %s", tostring(g and g.scale)))
  end,
}
```

| | |
|---|---|
| `rood.dev.window{id, title, draw[, open][, keys][, size = {w, h}][, size_em][, flags][, replaces][, menu = "Window"]}` | a checkable entry of Window (sorted by title); `draw()` runs every presented frame while it is open and the overlay shows. Returns `"<plugin>/<id>"`; registering the same id again replaces it. Its open state is yours: kept across reloads (`open` is only the first state) and runs (settings `dev_window <id> 0\|1`). `keys`: while it is focused the editor's shortcuts (Ctrl+Z, H, ...) stand aside. `size_em`: the first size in font heights. `flags`: `imgui.WindowFlags_*`. `replaces`: a C++ window's name (`"material_review"`): while this window is registered the C++ one is neither drawn nor listed, and its open flag is this window's open state (the plugin off: the C++ one is back) |
| `rood.dev.window_open(id[, open]) -> open`, `rood.dev.remove_window(id)` | |
| `rood.dev.command{id, title, run[, category][, shortcut]}` | a command in the editor's registry (`pc/src/editor_commands.h`): the command palette (Ctrl+Shift+P) lists and runs it, so does RPC `editor_command`. `run()` runs under the plugin's call budget; `category` defaults to the plugin's id, `shortcut` is a label only. Returns `"<plugin>/<id>"`; registering the same id again replaces it. Every `rood.dev.window` also registers `window.<plugin>/<id>` (opens and focuses it). `rood.dev.remove_command(id)` |
| `rood.dev.rpc(method[, params]) -> result \| nil, error` | one developer RPC method (`pc/tools/rood_rpc.py`'s, dev_rpc.c) in-process: the same handler, its undo; refused: `lua`, `quit`, `restart`, `reload`, `auth`, `raw` (memory by address), `state_flag`, `record`, `replay`, `input_record`, and a call from inside another |
| `rood.imgui.*` | Dear ImGui by its own names (below) |

`rood.imgui` keeps Dear ImGui's names, so its documentation applies:
`ImGui::SliderFloat` is `imgui.SliderFloat`, `ImGuiWindowFlags_MenuBar`
`imgui.WindowFlags_MenuBar`, `ImGuiCol_Text` `imgui.Col_Text`,
`ImGuiKey_Enter` `imgui.Key_Enter`. Values go in and come back Lua's way:
`changed, v = imgui.SliderFloat(label, v, min, max[, format, flags])`;
`changed, text = imgui.InputText(label, text[, flags])`;
`changed, rgb = imgui.ColorEdit3(label, {r, g, b})` (a new table);
`changed, i = imgui.Combo(label, i, items)` (1-based); `visible, open =
imgui.Begin(name, open, flags)`, `selected, open = imgui.BeginTabItem(...)`;
`clicked, selected = imgui.MenuItem(label, shortcut, selected, enabled)`.
A canvas (the node editor's needs, `pc/plugins/rood.material_graph`):
`x, y = imgui.GetCursorScreenPos()`, `imgui.SetCursorScreenPos(x, y)`,
`GetCursorPos` / `SetCursorPos`, `GetWindowPos`, `GetWindowSize`,
`pressed = imgui.InvisibleButton(id, w, h[, flags])` (an item: `IsItemHovered`,
`IsItemActive`, `IsItemClicked` apply), `GetItemRectMin` / `GetItemRectMax`,
`SetNextItemAllowOverlap`, `x, y = imgui.GetMousePos()`,
`IsMouseDown/Clicked/DoubleClicked/Released([button])`,
`IsMouseDragging([button[, threshold]])`, `dx, dy =
imgui.GetMouseDragDelta([button[, threshold]])`, `ResetMouseDragDelta`,
`IsMouseHoveringRect(x0, y0, x1, y1[, clip])`, `GetMouseWheel()`,
`PushClipRect(x0, y0, x1, y1[, intersect])` / `PopClipRect()` (a scope, like
every Push), and the window's draw list in screen coordinates with colours
as `{r, g, b[, a]}`: `DrawList_AddLine(x0, y0, x1, y1, color[, thickness])`,
`DrawList_AddRect(x0, y0, x1, y1, color[, rounding[, thickness]])`,
`DrawList_AddRectFilled(x0, y0, x1, y1, color[, rounding])`,
`DrawList_AddCircle(x, y, r, color[, segments[, thickness]])`,
`DrawList_AddCircleFilled(x, y, r, color[, segments])`,
`DrawList_AddTriangleFilled(x0, y0, x1, y1, x2, y2, color)`,
`DrawList_AddBezierCubic(x0, y0, x1, y1, x2, y2, x3, y3, color[, thickness])`,
`DrawList_AddText(x, y, color, text)`. Positions come back as two numbers,
like `GetContentRegionAvail` and `CalcTextSize`.
Text is never a format string (`imgui.Text(string.format(...))`). Dear
ImGui's own indexes stay (`TableSetColumnIndex` is 0-based). There are:
Begin/End, BeginChild/EndChild, SetNextWindowSize/Pos, IsWindowFocused/Hovered;
Text (TextUnformatted), TextWrapped, TextDisabled, TextColored(`{r,g,b,a}`, text),
LabelText, BulletText, SeparatorText; Button, SmallButton, Checkbox,
RadioButton, Selectable, ProgressBar, Bullet; SliderFloat, SliderInt,
DragFloat, DragInt, DragFloat2/3/4 (tables), InputFloat, InputInt,
InputText, InputTextMultiline; Combo, BeginCombo/EndCombo,
BeginListBox/EndListBox; ColorEdit3/4; SameLine, Separator, Spacing,
NewLine, Dummy, Indent, Unindent, BeginGroup/EndGroup,
PushItemWidth/PopItemWidth, SetNextItemWidth, AlignTextToFramePadding,
GetContentRegionAvail, CalcTextSize, GetFontSize, GetFrameHeight,
GetTextLineHeightWithSpacing, GetStyleColorVec4 (`{r, g, b, a}`);
SetScrollHereY, SetScrollY, GetScrollY; ListClipper_Begin(count[, row height]) and
`more, first, last = ListClipper_Step()` (cimgui's names for Dear ImGui's
ImGuiListClipper: only the rows in view drawn; 1-based, inclusive; Step
until it returns false);
TreeNode (TreeNodeEx: flags), TreePop, CollapsingHeader, SetNextItemOpen;
BeginTable/EndTable, TableSetupColumn, TableSetupScrollFreeze,
TableHeadersRow, TableNextRow, TableNextColumn, TableSetColumnIndex;
BeginTabBar/EndTabBar, BeginTabItem/EndTabItem; BeginTooltip,
BeginItemTooltip, EndTooltip, SetTooltip, SetItemTooltip, SetClipboardText;
OpenPopup,
BeginPopup, BeginPopupContextItem, EndPopup, CloseCurrentPopup;
BeginMenuBar/EndMenuBar, BeginMenu/EndMenu, MenuItem; IsItemHovered,
IsItemClicked, IsItemToggledOpen (a tree node's arrow), IsItemActive,
IsItemEdited, IsItemDeactivatedAfterEdit,
IsAnyItemActive, SetItemDefaultFocus, SetKeyboardFocusHere; PushID/PopID,
BeginDisabled/EndDisabled, PushStyleColor/PopStyleColor,
PushStyleVar/PopStyleVar; PlotLines, PlotHistogram; IsKeyPressed,
IsKeyDown, IsKeyReleased, HasKeys, GetIO (a copy: KeyCtrl, KeyShift,
KeyAlt, WantTextInput, DeltaTime, ...), GetTime.

Keys answer only while the window has the keyboard: focused, nothing being
typed, no right mouse held, the camera not flying (`imgui.HasKeys()`), so a
tool's shortcuts never fire while you type into one of its fields or fly.

Errors never unbalance the overlay. Every Begin/Push is checked against
its End/Pop before Dear ImGui sees it (a stray `imgui.End()` is a Lua
error, not Dear ImGui's assertion). A draw that raises, or returns with a
Begin or Push left open, is rewound with Dear ImGui's error recovery (every
window, table, tree, ID and style push it opened closed) and its window
shows the error and its traceback with Retry until Retry, reopening it or
the plugin reloading; one fault is counted (the fault policy as for every
handler). A draw over its budget is drawn again next frame. `rood.imgui`
answers only inside the plugin's own draws.

The shipped `rood.dev_example` (off: turn it on in the Lua console's
Plugins list) is Window > Lua example: the game's status by `rood.dev.rpc`,
Pause / Resume, an RPC explorer, a few widgets. Edit
`pc/plugins/rood.dev_example/main.lua` while it is open: the window redraws
from the saved file and stays open. The shipped `rood.material_review`
(off) is Window > Material review in Lua (pc/docs/Materials.md, "Reviewing
in the game"): the C++ window's picture pixel for pixel and its keys, on RPC
`material_review` alone. The shipped `rood.materials` (off by default) is
Window > Materials in Lua (pc/docs/Materials.md, "Masters and instances"):
the instance tree, the master's parameter rows, the assignment and the
instance tools, on RPC `material_instance` alone (`status` each frame, the
tree read again only when the catalog's structure or its unsaved layer
changed, `get` for the selected instance); off, the C++ window is Window >
Materials. RPC `lua {action "windows"}` lists the
windows (`id, title, plugin, menu, open, keys, focused, replaces, failed, error,
frames, failures`); `lua {action "window", id, open, focus, retry}` opens,
focuses or retries one.

The editor is one docked workspace (`pc/src/editor_shell.cpp`, plan
`pc/docs/plans/2026-10-30-editor-shell-plan.md`): the Outliner (with the
Library tab) left, the Game panel (the game picture) centre, Details right,
and the tool windows, yours included, tabbed below it the first time they
open; drag any tab to dock it elsewhere or float it. Window > Reset layout
puts the default back (its proportions: Details > Graphics > Editor shell,
settings keys `editor_shell_left`, `_right`, `_bottom`; RPC `graphics` sets
them). The layout lives in `pc/build/boot/imgui.ini` (per user; a test's own
through `ROOD_IMGUI_INI`). RPC `editor_shell {action "state" | "reset" |
"palette" | "window", open, query, name}` reads the layout (its nodes, the
Game panel's rectangle, the picture's inset and view, the palette), resets
it, opens the palette with a query, or reports one window's docking by name;
`editor_command {action "list" | "query" | "run", query, id}` lists the
registry (`query`: ranked as the palette ranks) and runs a command.

Click-to-inspect (`pc/src/editor_inspect.cpp`, plan
`pc/docs/plans/2026-10-30-click-to-inspect-plan.md`): a plain click on a room
surface or a drawn model (a character, weapon or prop) in the Game panel
selects it (selection ids `surface:<zone>-<room>:<polygon offset>` and
`model:<hash>`, outlined in the view; Escape clears it, then closes the
editor as before). Details shows what it is, its mesh, the texture and palette
under the click (a nearest-sampled preview), the material entry and the layer
it came from (shipped catalog, user layer, unsaved edit, review preview), the
shader, and where the texture is used (the rollout survey's rooms,
`$ROOD_MATERIAL_ROLLOUT` or `pc/build/material_rollout`, with Go); "Open in
Material editor" is Details > Material on that texture. The Outliner's
"Surfaces and models" section lists the models drawn now and the surfaces
inspected. View > View mode and the commands `view.mode.<name>` (lit, unlit,
lighting, base_colour, vertex_colours, normals, roughness, metal, emissive,
ao, wireframe; the four material ones need the Vulkan renderer). RPC
`editor_inspect {action "pick" | "state" | "items" | "outliner" |
"where_used" | "go" | "open_material" | "view_mode" | "view_modes", x, y |
u, v | world, select, id, key, clut, zone, room, name}`: `pick` selects (unless
`select` false) and replies the item as Details shows it (kind, room, polygon
or model, actor_slot, triangles, polygons, list, key, size, clut_key, tpage,
clut, box, entry, entry_source, entry_name, entry_preset, maps, shader);
`state` the primary's (or `id`'s); `where_used` the rooms (zone, room, name,
share, live) of `key` or a palette `clut` (default: the primary's texture)
and a `status` when the survey data is missing; `view_mode` sets a mode by
name and replies `previous` and `current` (a test restores with `previous`).

Master materials and instances (`pc/src/materials.cpp`,
`material_instances.cpp`, `material_preview.cpp`; plan
`pc/docs/plans/2026-10-30-master-materials-plan.md`; `pc/docs/Materials.md`
"Masters and instances"): the catalog's presets are root instances of the
standard surface master and its entries instances of their preset; an
instance may parent any instance. **Window > Materials** (command
`window.materials`) is the tree and the parameter panel (a row per parameter
of the master, inherited values greyed with the ancestor they come from,
Reset to the parent's value), the assignment (a texture, a palette, the
part-2 selection's texture or palette scoped to this room), New child,
Duplicate, Remove, Save / Revert (the unsaved layer Details > Material
shares). **Window > Material preview** (`window.material_preview`) is a
sphere shaded on the CPU with the shared GGX model, textured with the
instance's texture where it is drawn now, with the planes' per-texel values
and relief; lit like the room by default (`material_preview_room`: the
strongest light at Ashley as the key, the game's room light as the ambient,
times `material_preview_room_key` and `_room_ambient`, taken
`_room_height` above his feet), else by its own light; the settings keys
`material_preview_size`, `_light`, `_yaw`, `_pitch`, `_ambient`, `_swatch`,
`_room`, `_room_key`, `_room_ambient`, `_room_height`, `_relief` (RPC
`graphics`). RPC `material_instance {action "list" | "masters" | "get" |
"set" | "parent" | "new" | "duplicate" | "assign" | "assign_selection" |
"unassign" | "remove" | "select" | "save" | "revert" | "validate" |
"migrate", id, params, name, where, review, parent, of, root, key, size,
clut, scope, palette, out, offset, limit, masters}`: `list` pages the
instances (`offset`, `limit`; `masters` false leaves the masters out), each
with its own values (`own`), every parameter resolved (`values`), the ids
walked (`chain`), which ancestor sets each value (`from`: "" the master's
default), its match, scope and children, with the catalog's `problems`;
`set {params: {name: value | null}, reset: [names], master}` sets or resets to the parent
(`master`: another master, e.g. a node graph; the Materials panel's Master
combo; a colour parameter, `type` "color" with a `[r, g, b]` default, takes
`[r, g, b]` each 0..1 or null for all three, and shows in `own`, `values`
and `from` as its parts `<name>.r`, `.g`, `.b`; the files write it as one
`[r, g, b]`); `new {id, parent, params, root, master}` makes an unassigned child
(`root` true: a new preset); `assign {key, size, clut, scope}` and `assign_selection {palette}`
(the primary selection's texture, or its palette, in this room); `validate`
counts what resolves; `list {brief: true}` lists each instance as a tree row
only (id, name, parent, master, root, user, pending, preview, assigned: no
resolution); `get {slots: true}` adds the master's texture slots with the
layer each channel map comes from; `json {id}` replies the entry as the
catalog writes it (Copy JSON for the catalog); `migrate {out}` writes the user layer's instances into
a file (never the layer itself unless named); `status` replies the catalog's
`generation` (any change), `structure` (more than values: an instance added,
removed, re-parented, re-assigned or given another master), `file_reads`
(catalog files read so far), `dirty`, `pending` and `selected`. A value edit (`set`
with the same structure, as a dragged slider sends) is laid over the
catalog in memory: no file is read, `structure` stays, and a graph
instance's edit only refills the values table; the files are read on load,
Revert and `material reload` (and when one changes on disk) and written on
Save. RPC `material {action "palettes"}` lists the palettes drawn now by
CLUT slot (`depth`, `clut`, `key` of the colours now, `identity`, `variants`
seen this room, `uses`, `entry`): an animated palette is one palette, matched
by any of its variants and named by its identity (Materials.md, "Animated
palettes"); emissive entries' `match.clut` and RPC `emissive pick`'s
`clut_key` the same. RPC `material_preview {action
"state" | "select" | "open" | "save", id, open, path}` replies the sphere's
`digest` (and `digest_hex`, every bit), `mean`, `centre` and `edge` pixels,
the texture used, `relief` (0 none, 1 a height map, 2 estimated), `planes`
(the values from the material planes), `lighting` (`room`, `key_from`:
"light <n>", "sun" or "preview", `key`, `dir` in the preview's frame,
`ambient`) and the settings; `save {path}` writes the sphere as a PNG. RPC
`material list` and `reload` take `entries: false` (the uses and tunables
without the entries: a layer of hundreds of entries outgrows one reply).

Node material graphs (`pc/src/material_graph.cpp`, the Lua editor
`pc/plugins/rood.material_graph`; plan
`pc/docs/plans/2026-10-30-node-materials-plan.md`; `pc/docs/Materials.md`
"Node graphs"): a graph master is a master file with a `graph` (nodes,
links, promoted knobs); a node definition is a small GLSL function with
declared inputs and outputs in `pc/assets/materials/nodes/<name>.json` (the
user's under `<user maps layer>/nodes`). **Window > Material graph** (the
Lua plugin, on; `rood.material_graph/graph`) is the node palette, the canvas
(drag a node by its header, drag a link from an output pin to an input pin,
click a linked input to cut its link, right-click for a node, Delete removes
the selected node; pinned knobs on the node bodies) and the parameter panel
(every knob of the selected node with *Pin* and, for a number or a colour
knob, *Promote* to a master parameter instances then set in Window >
Materials: a slider, or a colour swatch). A value edit (a knob, an
instance's parameter) is live on the next frame: the generated include reads
every unlinked knob and every instance's parameters from a values table
(`graph_values[]`, the native draws' binding 7), so dragging a slider
rewrites the table, not the shader. A structural edit (a node, a link, a
promotion, an assignment) regenerates `material_graph.glsl` into
`pc/build/shaders/generated` (`$ROOD_SHADERS_GENERATED`) and the shader hot
reload swaps it in within about a second; an invalid graph outlines its node
and keeps the last good shader. RPC `material_graph {action "list" |
"nodes" | "status" | "values" | "get" | "new" | "set" | "save" | "remove" |
"generate" | "node_add" | "node_remove" | "node_move" | "link" | "unlink" |
"knob" | "pin" | "promote" | "reload", name, graph, id, type, x, y, from,
to, input, value, on, param}`: `list` the graphs (`user`, `dirty`, `ok`,
`error`) and the `status` (the generated file's `path`, `written`,
`generation` (its writes: a value edit leaves it), the `slots` in use, the
values table's size `values` and the game `time` it carries, the first
`error`, `node_problems`); `values` the table as the next frame uploads it
(`{key, value [x, y, z, w]}`: `time`, `k:<graph>:<node>.<input>` a knob,
`p:<instance>:<param>` a parameter); `nodes` the node library (each with
`inputs`: name, label, type `float|float2|float3|float4`, `default`, `min`,
`max`, `pin`, `color`, `knob`, `optional`, `time` (unlinked, it reads the
game time); `outputs`; `builtin`, `user`); `get` / every edit reply the graph (`graph.nodes` with
`pos`, `knobs`, `pinned`; `graph.links` `{from "node.port", to
"node.input"}`; `graph.promoted`), whether it generates (`ok`, `error`,
`error_node`), its promoted `params` and the `instances` using it with
their slots; `generate` replies the graph's own GLSL (`glsl`), the node
functions it calls (`functions`) and the whole include (`include`); `set
{graph}` replaces the whole graph; `save` writes the master file into the
user's graph folder (`$ROOD_MATERIAL_GRAPHS`, else `<user maps
layer>/masters`; a shipped graph saved becomes the user's copy of the name);
`promote {param}` saves as well (`param` null unpromotes; a number knob, or a
`float3` knob marked `color`); `knob {value:
number | [..] | null}` (null: back to the definition's default); `reload`
re-reads the node and graph files.

## Testing

- `ctest lua_probe`: the Lua side over a fake host: the grants (none: the
  functions absent; not elevated), pause refused with its reason, the camera's
  pose both ways, post values both ways (names, the format, presets), the
  hidden layers, a capture's path rules and its event, input events with the
  held state and sticks, a raising handler, the host's notices, an unload
  giving everything back, a revoked grant; a panel (`rood.draw.panel`).
- `pc/tests/run.py photo_foundation_smoke`:
  the example plugin granted, then step by step from the REPL and its own
  session to the end (above).
- `photo_engine_reload_smoke`: the same on the dev64 split build (built
  first, as `engine_reload_smoke` does), then an engine reload while the
  plugin holds the pause, the camera, hidden layers, a post override and the
  input: everything given back, the moment's state kept, the plugin started
  again with nothing held.

## Photo mode (rood.photo, shipped, on)

`pc/plugins/rood.photo` is the photo mode, made only of the foundation
above, `rood.draw.panel`, `rood.settings`, `rood.storage` and `rood.menu`.
It does nothing until its button is pressed: the binding slot `photo`
(`bind_key_photo` F12; `bind_pad_photo` `back+dpup`: Back (Select) held,
then D-pad up; System > Bindings: Photo mode), which the host sends as the
event `input.action {name = "photo"}` whether or not the input is captured,
so the same button enters and leaves.

**The pad's default.** Vagrant Story reads every button of its digital pad:
the D-pad, the face buttons, L1 / R1 (the camera's 45-degree turns), L2 /
R2, Start (the first-person view) and Select (the field camera's mode, on a
press: `146C.c`); the port adds the right stick (the camera), R3 (its reset;
R3 is `PAD_R3`, which battle code reads too), L3 + R3 (fast-forward) and Back
for Travel at save points, and many pads' Share / Capture button is the
system's (the old default, `misc1`). So the photo mode takes a **chord** the
game never sees (`pc_bind_pad_mod`, `boot_gamepad.c`): while Back is held,
its PS1 buttons (Select) are kept from the game for up to 15 polls (~250 ms)
waiting for D-pad up; D-pad up then fires the photo mode, and neither
reaches the game (nor Travel); Back let go before that without D-pad up is a
Select tap the game gets at the release; Back held longer is Select as
always. Any port action may be a chord in `settings.cfg` (`bind_pad_photo
back+dpup`, `bind_pad_travel leftshoulder+start`, ...); a binding captured
in System > Bindings is a single element. D-pad up alone, or pressed before
Back, is the game's.

Entering is allowed in the field and in battle (`rood.game.mode()` `field`,
`battle`); elsewhere a short notice says why ("Photo mode: not in a menu",
"... not during a scene", "... not while loading", the title, the demo), and
the foundation's own refusals (a room transition, memory card I/O) are shown
the same way. Then: the game held (`rood.game.pause` with the Music
setting: keep by default, the music and sound loops playing on), the free
camera begun at the game's (its pivot on Ashley), the HUD, the game's 2D and
the developer overlay hidden, the input captured, and the card drawn as a
panel. Leaving gives back the input, the layers, the post overrides (the
format and its bars too), the camera and the pause, in that order; the
plugin unloading or reloading does the same by itself. Disabled for its
faults, the photo button loads it again and opens it with a notice ("Photo
mode was restarted after an error"; Budgets and faults).

| Pad (keyboard) | |
|---|---|
| L1 / R1 (Q / W, E) | the previous / next tab |
| D-pad up / down (arrows) | the row (the card scrolls) |
| D-pad left / right (arrows) | the row's value (held: repeats); on a preset: left saves, right loads |
| Left stick (I J K L) | Orbit: move sideways (J L) and the distance to the pivot (up / down); Free: fly (forward, sideways). The pivot stays within `radius` of where it began. The camera's only: while a plugin captures the input, the stick's D-pad (the game's menus') gives `rood.input` no button events |
| Right stick (F H T G) | Orbit: turn about the pivot; Free: look around |
| L2 / R2 (1 2; U O) | lower / raise |
| (C V) | the distance to the pivot |
| Circle (Z) | take a photo (`rood.capture.photo`, the "Photo size" setting's scale): "Saved <name>" |
| Cross (X), Start (Enter), Escape, the photo button | leave |
| Triangle (S) | hide / show the card; hidden, only the camera, Triangle, Circle and leaving act (`M.hidden_buttons`): the D-pad, L1 / R1, Square, R3 and Select do nothing |
| Square (A) | reset the row (its override dropped); on a preset: clear it |
| R3 (R) | reset the tab (the Camera tab: the camera too) |
| Select (Tab) | reset everything: every row, the filter, the camera |

The tabs (`M.tabs` in `data.lua`; each row live, a post override of the
plugin's never saved, or the camera, or the plugin's own; values shown with
units; a row that depends on another is dimmed and does nothing until it
applies):

| Tab | Rows (post keys) |
|---|---|
| Camera | Camera Orbit / Free; Field of view 10-110 degrees shown with the focal length giving it on a 24 mm sensor (`rood.camera` fov); Roll -45..45 degrees; Move speed (the Camera speed setting); Collision (`rood.camera` collision); Show Ashley, Show others (`rood.ui.hide{actors}`), Show save points (`rood.ui.hide{savepoints}`, on by default); Reset camera |
| Lens | Depth of field (`dof`); Focus: Camera subject, On Ashley, Screen centre, Cursor, Manual (`dof_focus`); Focus distance in metres (Manual; `dof_focus_depth`); Model Physical / Artistic (`dof_model`); Aperture f/1.2-f/22 in stops (Physical; `dof_fstop`); Blur amount (Artistic; `dof_aperture`); Lens mm or From FOV (`dof_focal_length`); Max blur, Near blur (`dof_max_blur`, `dof_near_blur`); Bokeh blades (Round, 3-9), Blade curve, Bokeh rotation, Anamorphic squeeze, Bokeh edge Soft / Even / Rim, Highlights, Bokeh fringe, Cat's eye (`bokeh_*`) |
| Effects | Vignette, Vignette size, Vignette shape (`vignette`, `vignette_gain`, `vignette_roundness`); Lens distortion (`lens_distortion`); Grain, Grain size, Grain colour; Aberration px; Bloom, Bloom threshold, Bloom size; Sharpen; Tilt-shift, its band, width and blur |
| Colour | Filter: Off, Noir, Sepia, Faded, Vivid, Warm, Cold, Bleach, Teal & orange (grades), then every post preset (Film, Cinematic, Clean, the user's); Filter strength (a grade blended over the picture's own values); Exposure EV; Contrast, Saturation (the master of `contrast`, `saturation`); Temperature K, Tint; LUT strength (with a LUT set) |
| Frame | Format: Fullscreen, 4:3, 3:2, 16:9, 1.85:1, 2.39:1, Square, 4:5, 9:16 (`format`); Bars: Black, White, Grey, Ink (`format_color`); Guides: Off, Thirds, Grid 4x4, Golden ratio, Centre (over the view, never in the photo) |
| Presets | six slots in the plugin's storage (`presets`): every row of the Lens, Effects, Colour and Frame tabs (not the camera's place), named after what they hold ("Noir, f/2.0, Cinema 2.39:1") |

Rows start at the live value (so entering changes nothing); a filter's grade
writes the rows on its keys (a starting point the rows then change).

Not offered, and why: a Pose row (the game has no pose system, and Ashley's
animation is game state, not something a read-only camera changes); borders inside the photo
(the capture crops to the format; the bars' colour is for the live view);
naming presets (no text entry on a pad: they are named after their content).

Look and feel are tables in `data.lua` (hot-reloaded; the REPL's `M`):
`M.look` (the card's place, size and row count, the modern and classic
colours and typography, the tabs, the notices, the guides, the hints),
`M.audio` (the duck gain), `M.camera` (speeds, dead zone, radius,
collision, sensor, the keys, the repeat), `M.formats`, `M.filters`,
`M.preset_labels`, `M.apertures`, `M.focus`, `M.dof_models`,
`M.bokeh_edges`, `M.camera_modes`, `M.guides`, `M.bars`, `M.tabs`. The card
is drawn over the picture (never in the photo): with the modern look in the
labels font with the button prompt icons; with the classic look in the
game's window colours and its menu font (ui_text's typography) and the
buttons named in words, since the game's own button sprites cannot be drawn
over the picture.

The player's settings (the Option screen's Photo mode page, saved in the
plugin's own `settings.json`, never `settings.cfg`): Photo size (1x; 2x-4x
are not supported yet: saved at the window's size, the notice says so),
Camera speed, Invert camera Y, Music (keep, duck, stop), Thirds grid (the
Guides row's first value); the page also shows the binding.

Tests: its Lua tests (`tests/photo_test.lua`, in `lua_smoke`: where it
opens, the tabs' rows, keys and ranges, the choices, the settings and page)
and `photo_mode_smoke`: in the save room,
the button refused in the field menu; F12 enters; the tabs by L1 / R1 and
E and rows of each read back live (a dimmed row, the f-stops, a filter's
strength, units, Square, R, Select, a preset saved and loaded); the camera
keys; a photo; Cross leaves with the state digest, the vsync, the post
values and the picture as without the session (Music stop); D-pad up alone
does nothing, the pad's chord enters, F12 leaves, Start leaves; Music keep
(the sound driver runs, the vsync held); a host call made 6 ms slow every
frame never faults it; disabled by faults, F12 brings it back open with the
notice, and the cool-down brings it back by itself; settings.cfg untouched.

## Option pages

`rood.menu` (`pc/src/lua/lua_api_menu.cpp`; plan
`pc/docs/plans/2026-10-18-lua-m1-options.md`): pages of the Option screens. The
page model (`pc/src/ui/option_pages.h`) holds them; the modern System tab
(`pc_ui_settings_*`, `ui_shell.cpp`) lists every page in tree order, and the
game's own Option screen shows the top-level pages as entries below its nine
rows (`pc/src/ui/classic_options.c`, MENU8's `ROOD_PC` hooks): a page there is
drawn with the game's own windows, cursor, font, flyouts and information box,
and a link opens its sub-page. A page's rows name settings of the settings catalog
(`pc/src/ui/ui_settings.cpp`; `rood.settings.list()` lists the keys), so a new
option is a catalog row plus a line of Lua.

```lua
rood.menu.page{ id = "tweaks", title = "Tweaks", help = "Small things.",
  after = "rood.options/gameplay",          -- or before; ids or "group:<name>"; or parent = a page id
  rows = {
    "view_aspect",                          -- a catalog key
    { setting = "aspect", label = "Fill", help = "How it fills.", where = "classic" },
    { define = "fast", kind = "toggle", default = false, label = "Fast" }, -- rood.settings.define in place
    { setting = "plugin:other.plugin/speed" }, -- another plugin's: greyed while it is not loaded
    { header = "Advanced" },
    { help = "Restart to apply." },          -- a line of help
    { page = "more" },                       -- a link (a page id; local names are this plugin's)
    { action = "settings.save" },            -- a core action
    { action = "clear", label = "Clear" },   -- this plugin's (rood.menu.action)
  } }                                        --> "me.tweaks/tweaks"
rood.menu.page{ id = "more", title = "More", parent = "tweaks", rows = { "filter" } }
rood.menu.action("clear", function() rood.storage.set("seen", {}) end, { help = "Forget what was seen." })
```

| | |
|---|---|
| `rood.menu.page(t) -> id` | defines (or, again, redefines in place) a page `"<plugin id>/<id>"`. `id`: a slug (1-32 of a-z 0-9 _ -); `title` 1-24 characters the game's font has (`vs_encode`); `help`; `after` / `before` (ids, local names, `group:<name>`) or `parent` must name pages that exist; `group` defaults to `plugins` (after every core page; `system` is the shipped pages', except those of an `optional` plugin, which sit with the plugins by default, next to Options > Plugins); `rows` at most 64, 16 pages a plugin. A row is a key or a table with exactly one of `setting`, `define`, `header`, `page`, `action` (or `help` alone: a help line), plus `label`, `help`, `where` (`classic`, `modern`, `all`), `preview` (true / false: the row offers a preview; default the setting's own: every choice, toggle and slider except those that change only the menus or the next start, and a risky display change). A setting must be in the catalog (the plugin's own defined first; another plugin's is allowed); `define` takes `rood.settings.define`'s spec, with `kind` `toggle` / `choice` / `slider` for `type`. Errors raise in the plugin; text the font lacks in labels and help is a warning (shown as `?` in the classic look) |
| `rood.menu.action(name, fn[, {label, help}]) -> id` | `"<plugin id>/<name>"`, run in the plugin's sandbox under its budget when the player picks its row (an error: the plugin's fault) |
| `rood.menu.style{ classic = {...}, confirm = {...} } -> values` | the Option screens' look and feel (`pc/src/ui/option_style.h`; fields `<group>_<name>`): the classic page layout (`row_x`, `row_w`, `value_x`, `uppercase`, `toggle_gap`, `bar_colour`, `bar_width`, `lit`, `other`, `help_width`, `help_seconds`, `help_lines`) and `confirm.seconds`. Only `rood.options` sets it (its `M.style` table; the C defaults are the same values); back to the defaults when it unloads; RPC `options {style}` tries values live. No argument: the values |
| `rood.menu.remove(id) -> bool`, `rood.menu.pages()`, `rood.menu.rows(id[, where])`, `rood.menu.actions()`, `rood.menu.generation()` | own pages only; every listed page (`id, title, help, source, group, parent, depth`); a page's rows a screen shows now (`id, form, kind, label, help, text, enabled, reason, page, where, preview`); the core actions (`plugin_ok`) and plugins' (`owner`); the page model's change counter |

In the classic look a label wider than its column is cut (the game logs it;
RPC `options` lists them as `cut`): keep labels short (about 20 capitals).
A catalog row flagged `confirm` (only the exclusive fullscreen mode: a mode
the display cannot show leaves a black screen; the window mode and the display
apply and save at once) asks "Keep these settings?" in both screens: it
applies at once, settings.cfg keeps the old value until it is kept, and it
reverts by itself after `confirm.seconds` (`pc/src/display_confirm.h`).

**Preview.** Every choice, toggle and slider offers one by default (`preview`;
the settings catalog opts out the few whose change shows only in the menus or
from the next start, and the risky display changes). Such a row says "Hold SQUARE: preview."
after its help (both screens). While it is focused and Square is held the
menu steps aside (`pc/src/ui/option_peek.c`): the classic screen's 2D layer
(its windows, text, information box) and the HUD, or the modern shell, are
hidden (an Interface row keeps the HUD: its change shows there; the classic
screen hides only the draws its menu printers tag as the menus', wherever they lie), so the live 3D view shows the value; Left / Right still change it
and a small readout at the bottom names the row and its value (drawn over the
picture, `hud_draw.cpp pc_option_peek_draw`, in the typography the page sets
its row labels in: the classic look's in the ui_text menu style, at the game's
menu capitals' height, `ui_preview_label_cap`/`_margin`/`_color`; the modern
look's in the theme's name font at the row-label size; RPC `options` and
`ui_menu` report `peek_font`); releasing
Square brings the menu back as it was. The game stays paused under the menu
(the field does not move) while the 3D view is redrawn every frame (lighting,
occlusion, post; lens blur is allowed during the preview). What darkens the
field under a menu is the game's own dim of the room: opening a command menu
scales the room's three palettes (CLUT slots 0 to 2) down to three quarters
less a little (`vs_main_transformClutSlot` mode 13), which roughly halves the
picture, glow lights included (they are read from the dimmed texels); the
game's restore puts them back on close. It is not a layer of the menu's, and
the held lights and flames are drawn as in play. During the preview that dim
fades out over `ui_preview_fade` seconds (default 0.2; 0 at once; settings
key, the dev tools slider "Option preview: dim fade", RPC `settings
{apply: "ui_preview_fade 0.5"}`) and back in on release: the host commits the
room's palettes `peek_level` of the way back to the base palette the game
restores to (`main.c vs_main_commitClut`, `option_peek.c pc_option_peek_level`;
the game's own palettes are not touched, and a room that is not dimmed
is not changed). RPC `options` (classic) and `ui_menu` (modern, in `system`)
report `peek_level`. See-through walls only fade when Ashley is
hidden, so its help says to stand behind something first. RPC `options`
(classic) and `ui_menu` (modern) report `peek` and each row's `preview`.

Rows show live values and greyed reasons from the catalog; a plugin's own
settings (`plugin:<id>/<name>`, and standalone schema kinds' `<kind>/<field>`)
come through the catalog's provider (`lua_api_settings.cpp`): booleans are
toggles, enums choices, numbers sliders, colours read-only. Other plugins'
settings stay read-only to code: only the player changes them in the menus.

Actions: core ones (`pc/src/ui/option_actions.c`: `settings.save` "Save now",
`plugins.reload` "Reload plugins"); a plugin's page offers only those flagged
`plugin_ok` and its own; the shipped `rood.*` plugins any. The pages are also
registry entries (`menu.page`, owned by the plugin: `registry.changed`);
everything a plugin defined goes when it unloads or reloads, and a screen
showing it keeps its focus by id (or goes back to the list).

### rood.options (shipped, on)

`pc/plugins/rood.options/main.lua`: the core pages as a table (`M.pages`):
Gameplay, Display, Graphics, Audio, Interface, Controls (group `system`) and
Bindings under Controls (the classic screen reaches it by a link; the modern
list shows it as an entry). The game's own options carry `where = "modern"`
in the catalog: the classic Option screen has its own rows for them. With it
off, broken or without Lua, `option_pages.cpp` builds the same pages from each
catalog row's home page; `lua_menu_probe` checks they are equal row for row
and its Lua tests check every catalog row is at home on exactly one page. The
one row set shown away from home: Graphics lists the See-through circle's look
rows (`occlusion_style`, `occlusion_radius`, `occlusion_softness`, the dither's)
after the silhouettes' own, the same settings (`SILHOUETTE_LOOK` in
`option_pages.cpp`).

## Menu extensions

A plugin adds to the bag's menus and the loot through registry kinds (`rood.registry.register`: ids `<plugin id>/<name>`,
ordered by `after` / `before`, gone when the plugin unloads) and asks the core for effects by name. The design: the registry holds
data (a label, a help line) and the plugin's own functions; vanilla rows stay the core's, named for the relations as `core/<id>`
(`core/use`, `core/search`, `core/discard`, `core/discard_all`, `core/sort`, `core/move`); the plugin's functions are queries (state,
read only) and actions; an action changes the game only by requesting a core effect, which the core validates and executes with the
game's own logic, so a save stays valid whatever a plugin does. Off or without a plugin, every menu is the original's.

| Kind | Data | Where |
|---|---|---|
| `menu.item_action` | `label`, `help`, `state(item) -> ok, reason`, `run(item)` | a row of the Items action list: MENU3's Items menu and MENUB's Organize inventory (classic), the Items screen and the Loot screen's bag panel (modern). `item = {category, slot}` (category: `weapon blade grip shield armor gem misc`, slot: the bag record, 0-based). Placed after the core row `after` names (`core/move` by default means after Move where the menu has one, else last); at most two rows (the classic list holds five) |
| `menu.loot_organize` | the same; `item = {category, record}` (the loot's own record) | the loot's Organize menu (the one with Disassemble, Consolidate and Organize inventory), for a row the bag has no room for; listed only while `state` says ok; one row (the classic menu has one free slot) |
| `menu.take_all_hook` | `ask(left) -> question or nil`, `apply(row)` | Take all would leave rows behind (`left = {{category, record}, ...}`): `ask` may return a question, which the menu puts in the game's Yes / No frame (`\n` breaks a line); Yes takes what fits and calls `apply(row)` for each row left; No takes only what fits (the original's); backing out takes nothing. The first hook decides |
| `menu.data_save` | `state() -> nil`, or `ok, reason` | **DATA > Save** away from a save point: `nil` leaves the original's grey row; `true` turns the row on (the save is made in the room: its `place` in the JSON, the room's name in the lists); `false, reason` greys it with the reason on the help line. The core also refuses whatever `rood.game.save_safe` refuses. Only the first registered is asked |
| `menu.workshop_screen` | `open(look)`, `button(name)`, `tick() -> "running" \| "back" \| "classic"`, `close()` | a screen that replaces **Setup > Combine** (MENUC, the classic look) and the **Workshop's Combine command** (the modern Items tab), in a workshop where Combine is on offer. Only the first registered is honoured (`tick` is required, the rest optional); a plugin that is off or unloaded leaves the original Combine, byte for byte. While it is open: MENUC's rows are cleared, the SETUP and COMBINE titles with them, as a sub screen's list does (the screen draws its own titles; modern: the tab's frame only) and the plugin draws the rest itself (`rood.draw.panel`, `{classic = true}` for the game's own frame). `open(look)` runs once (`look`: `"classic"` or `"modern"`), then each frame `button(name)` for every pressed edge of the pad, in PS1 names (`cross`, `circle`, `square`, `up`, `down`, `left`, `right`, `l1`, `r1`, `l2`, `r2`, `start`, `select`; never `triangle`, which closes the menu as everywhere) and `tick()`, whose answer says what is next: `"running"` (or nothing), `"back"` (to the Setup list on Combine; modern: the commands), `"classic"` (the original Combine top menu; modern: its category list). `close()` runs once whichever way the screen ends: back, classic, Triangle, the menu closing. `rood.game.effect.run` is allowed in all four, so a plugin can run one effect per `tick` (e.g. a route of combines); a weapon / shield model reload an effect starts is serviced by the menu (MENUC's `_loadObject`, as after the original's own combine), so the next step sees `busy` clear. A `tick` that raises hands the original Combine back. The classic look's screen is a classic panel (`rood.draw.panel` with `{classic = true}`): the game's information band covers the picture from line 186 down, so a screen's pieces end above it and its words are `d.information`'s (the game's own box); with `d.anchor("centre")` for the draw and `d.edge("left" \| "right" \| "element")` per piece each piece holds its 4:3 edge in 16:9. The shipped screen is `pc/plugins/rood.crafting` (off by default, a plugin of its own: `README.md`) |

`rood.game.workshop_screen` (`lua_api_menu_ext.cpp`; MENUC state 12 in `168.c`, `2D10.c`, `items1.h`, `16C.c`) lets a workshop screen use the game's own
stat panels, category strip and sort list instead of drawing look-alikes. It runs only inside the screen's `open`, `button`, `tick` and
`close` (the game thread). A part is its hex `raw` as `rood.game.combine` answers it; `kind` is `"blade"`, `"shield"` or `"armor"`.

| Call | Does |
|---|---|
| `stats(kind, raw)`, `stats()` | the stat panels (DP / PP gauges, the class / affinity / type page with its Square page flip, the ORG / EQP numbers) show that record, by the fill the bag's parts use (`2D10.c` `pc_mainMenu_setStatsFromRecord`: the same code as `vs_mainMenu_setStatsFromBlade`, `...Shield`, `...Armor`); `stats()` zeroes them. A record shorter than the kind's is refused (the panels stay zero) |
| `category(kind)`, `category()` | the Items screens' category strip (`_renderItemCategory`: eight icons, L1 / R1 triangles) slides in with that kind's icon lit; `category()` slides it out. It sits where the game's Items screens have it, top left |
| `panels(on)` | the stat panels slide in or out (they come in when the screen opens, as the Combine title does) |
| `frame()` | the modern hand-off's layout: `{x, y, unit, w, h, top, prompts}`. `x`, `y` where layout (0, 0) is and `unit` the size of a layout unit, both in panel pixels (`rood.draw.panel`'s 240-high space: from the picture `pc_gl_view`, `unit = k * 240 / view height`); `w`, `h` the layout's size (960 or 1280 by 720 at 100 % `ui_scale`); `top` the body's top in layout units, below the sub-tab strip; `prompts` the number of plugin prompts set by `prompts()` (the footer draws them before Triangle's). nil when the hand-off did not draw in the last two presented frames (classic look, closed). Not guarded: `draw` calls it |
| `prompts(list, crumb)`, `prompts()` | the modern footer's prompts (before Triangle's "Exit menu") and the breadcrumb's parts after "Combine". `list`: `{button, text}` or `{button, button2, text}` with `d.glyph`'s button names, at most 5 (more raise); `crumb`: at most 3 strings; strings cut at 31 bytes. nil clears. Cleared when the screen closes. A click on a prompt is its button's press: `button(name)` gets it on the next tick, as from the pad (of two buttons the icon clicked, the text the second; Triangle closes the menu; `l3`, `r3` and `travel` press nothing) |
| `sort_criteria(kind)` | `{{stat, name, help}, ...}`: the game's sort criteria of that kind in its list's order (the stats `sort_open` lists; By name and the screen's own row are not among them). `name` and `help` are the Items screen's wording (ITEMHELP's sort rows) |
| `open()` | whether the screen is open: opened by the game's tick, closed by the game when the menu is left any way (Triangle, a back, a reset to the title). The calls below raise unless it is, and inside `open`, `button`, `tick` |
| `sort_open(kind, label, help)` | opens the bag's sort list for that kind (`_sortItems`'s criteria, labels, descriptions in the information box, the action list's rows and pad) with one row more after By name: the screen's own (`label` at most 25 glyphs, `help` UTF-8). The screen gets no button edges while it is open; Triangle, like Cross, leaves it. Returns whether it opened |
| `sort_poll()` | `nil` while the list is open (or none was asked), then once `false` (left without a choice) or the criterion: the game's sort stat id, 57 By name, 1000 the screen's own row |
| `sorting()` | whether the list is open (the screen leaves the information box to it) |
| `sort_value(kind, stat, raw)` | the number the bag's sort orders that record by under that criterion (`_getEquipmentStatValue`, `_getShieldStatValue`); the game sorts highest first, By name a to z |

The same screen draws with two more primitives: `d.menu_item` and `d.information`, above.

`state` returns `ok` (a missing function means enabled) and, when not ok, the reason shown as the row's information line; the menus grey
the row (classic: the game's grey row; modern: the reason under the list) and refuse it. Queries and actions run in the plugin's sandbox
under its budget; a query that errors greys its row. A locked Items menu (a disable mask: the game says why) greys every plugin row.

`rood.game.effect.check(name, args) -> ok, code` and `rood.game.effect.run(name, args) -> ok, code` (`run` only inside an action's `run`
or a hook's `apply`: elsewhere it raises). `args = {category, slot | record | index}` for the storage effects; the workshop's take
`a`, `b` (two records, 0-based), `blade`, `grip`, `gems` (a gem record + 1 per byte, slot 0 low) and `record`; `category` is a name
or the container's number (1 blade, 3 shield, 4 armor). The codes: `ok`, `full`, `no_item`, `assembled`
(a blade, grip or gem that is part of a weapon or shield), `equipped`, `no_store` (the game holds no container for the journey), `key`
(a key or sigil is a flag of the journey), `busy` (a weapon / shield model reload runs, or the worn piece cannot reload now: retry
on a later tick), `material` (the workshop does not work a record's material), `no_combine` (no recipe for the pair, an accessory,
or fewer than two of the kind), `not_workshop`, `no_fit` (the grip does not fit the blade), `refused` (the bag is locked). A refusal
changes nothing; every workshop effect refuses with `busy` while a reload runs. (Tests: RPC `lua {action: "eval", acting: true}` runs the code as an action's `run` does.) The effects:

| Effect | Does |
|---|---|
| `container.store_bag_item {category, slot}` | the bag's item (a weapon with its blade, grip and gems, a shield with its gems, a misc stack whole) into the journey's resident container (`menu_effects.c`, the move API); the bag's records keep their slots and its display order closes up |
| `workshop.combine {category = 1\|3\|4, a, b}` | two records of blades, shields or armor combined as MENUC's Yes does it (`workshop_bridge.c` `pc_workshop_commit_combine`, shared with the modern Workshop tab): the first record becomes the result, the second is cleared, a worn weapon or shield is unequipped and its models reload |
| `container.fetch {category, index}` | a stored item into the bag (`pc_move_to_bag`); a stored weapon comes whole, its blade, grip and gems with it, so a stored weapon's blade is fetched through the weapon (`rood.game.storage()` lists its `weapon`); the last item out sets the saved `containerEmpty` flag, as MENUD's exit does |
| `workshop.assemble {blade, grip, gems}` | a weapon assembled from an unassembled blade and grip in the first free weapon slot, the name blank (the blade's) |
| `equip.weapon {record}` | the weapon equipped as the Equipment screen does (`equip_hands`), models reloading |
| `save.auto {slots}` | asks for an autosave of this room among that many files (1 to 20), at any time, not only in an action: written off the game's thread on the first field frame `rood.game.save_safe()` allows, into the first missing of them, else over the oldest; one not yet written is dropped by a newer one, by leaving the room, by `slots = 0` and as the plugin unloads. Nothing is written when the newest autosave holds the same but for the time played. The player's own files are never written. Then the event `save.written` or `save.failed` |
| `container.store_loot_row {category, record}` | a loot row into the container (a copy of the loot's inventory is what is emptied, the loot's records stay as Take leaves them); the menu then claims the row as a Take claims it |

The C side is `pc/src/ui/menu_ext.h` (the menus' view: defs, state, run, the Take all hook, placement among the core rows), the
effects `menu_effects.h`, the provider `lua_api_menu_ext.cpp`. The classic menus (`items2.h`, MENUB `260.c`) keep the game's sprites and
layout, with the label in the game's capitals and the plugin's text encoded (`menu_ext_text.c`).

### Options > Plugins

`rood.options` adds a page, Plugins, to the Option screens (the game's own, classic, and the modern System tab): a switch row for each plugin
whose manifest says `optional = true` (unsaid: true for the player's own plugins, false for the shipped ones, so rood.classic, rood.options
and the other core plugins are neither listed nor switchable there; `rood.plugins.set_enabled` refuses them). The row's label is the
manifest's `name`, its help the `description`. Circle flips it: `plugin_enabled <id> 0|1` is written through the normal settings save and the
plugin loads or unloads at once, no restart. The rows are made when rood.options loads and again when a plugin appears or goes. Without
rood.options (the C++ fallback) there is no page: the Lua console's table and RPC `lua enable` still switch plugins.

### rood.save_rest (shipped, off)

DATA > Save in any room without enemies (`menu.data_save`): the setting `save_anywhere` (off by default) on its Option page, Save and rest.
Whether a moment is safe is the core's answer (`rood.game.save_safe`); the words for each reason are the plugin's `M.words`. Loading such a
save needs no plugin.

Autosaves: `autosave` (off by default) asks for `save.auto` on each `room.clear` but a loaded save's, among `auto_slots` files (3) for each journey (a new game, or
one begun from a clear save, is its own; 20 files in all, then the journey not played for longest gives up its oldest). The one the game was continued from is
never written over: with 1 it stays beside the new one. The plugin says "Autosaved" when one is
written (`rood.hud.notice`: while a menu is open it waits for the field), "Autosave failed" when it could not be (once, until one is written again). The lists show them as Auto 1, Auto 2..., newest first among the other
saves; DATA > Save greys them. Their files are `BASLUS-01040AUTO<n>.json` in slot one's folder, with the newest picture any save took of the
room (`rooms/`).

### rood.storage (shipped, off)

`pc/plugins/rood.storage/main.lua`: Send to storage (an item action after Move, the loot's Organize row, and Take all's overflow
question), the three registrations above with the words in a table (`M.words`, hot-reloaded). Gameplay-changing, so off until the
player turns it on, in Options > Plugins (below) or `lua enable`, the Lua console's table, `plugin_enabled rood.storage 1` in `settings.cfg`; the large
container itself (999 per category) is stock. The old setting `qol_storage_anywhere` is gone: a settings file that has it on enables
the plugin on load (unless it also says `plugin_enabled rood.storage` itself), and the key is dropped when the file is next saved.

### rood.targeting (shipped, off)

`pc/plugins/rood.targeting`: three switches on its Option page (Targeting), each on its own, on `rood.battle` below.
**Facing target**: the target screen opens on the enemy nearest Ashley's facing (the smallest turn inside the cone,
the nearer on a tie; nothing in the cone: the nearest of all; hostile actors first), for actions aimed at the other
side; an action whose list has Ashley himself (`rood.battle.state().sides.self`: the heals and buffs, which may also
reach an enemy) opens where the game opens it, on its default target. **Best body part**: on that enemy
(or, facing off, on the enemy the game's cursor is on) the part with the highest hit chance, list order on a tie.
**Action mode** (off by default): with the weapon drawn a tap of Circle attacks the faced enemy at its best part with no
target screen; held for the hold time it opens the usual screen (preselected by the other two switches); sheathed,
Circle draws as before. The attack is the game's normal attack: chains, defence, range and hit chance are the game's.
The cone (60 degrees either side) and the hold time (0.33 s) are settings on the same page, the rules plain Lua
(`rules.lua`, tested in `tests/`). Gameplay-changing, so off until the player turns it on (Options > Plugins).

### rood.fps_camera (shipped, off)

`pc/plugins/rood.fps_camera` (design `pc/docs/plans/2026-12-17-fps-camera-design.md`): a first-person view from
Ashley's eyes, his body visible. Off by default (Options > Plugins). On, its button (System > Bindings > First-person
camera, `bind_key_fps_camera` / `bind_pad_fps_camera`, the port's action `fps_camera`: no key by default) or its
Always setting puts the view at his eyes, in the field and in battle mode; the button again eases back to the player's
own camera exactly. The eye sits at the middle of his head's bones (hair, head, neck: the bones whose vertices stand
within Head depth of his highest; `actor_native.c` hands their place each game frame) plus Eye height and Eye forward
along the view, followed through a stabiliser (Smoothing; Head bob the share of the head's motion kept about its long
average; the view has no roll). His head's bones are collapsed out of his body's draw while the view is at his eyes
(Hide his head); everything else of him draws. The ray-traced scene skins the same palette, so there his head's
shadow and reflection are left out too while the view is at his eyes (his drop shadow is whole). The right stick turns the view (Turn speed, Look up / Look down limits;
R3 levels it), the left stick walks where it looks (the follow camera's yaw is the view's, so the game's own movement
follows it), and standing in the field his body turns to the view over Body turn lag (the game's own turn). Battle mode
is the game's: the target screen and action mode (`rood.targeting`, when on) start on the enemy nearest the view's centre
(`rood.follow_camera.eye_state().view_from_facing`); during an attack, spell or item the eye stays at his head and the
game's action camera and zoom are not applied. The lens is fixed (Field of view); the room's near plane is the plugin's
(Near plane, as an ordering-table bucket: `room_render.c`); the cutaway is off (the view is from inside the room).
Depth of field is the first-person one (`dof_fp`, Post_Processing.md "First-person view": focus on the depth at the
view's centre), not the third-person one, whose subject is Ashley himself.
Camera collision is a sphere cast from his body's middle to the eye (Collision radius). Menus, the
shown targeting sphere, the loot, events, the game's own first-person look and photo mode suspend it (eased out over
Ease) and hand back; drawing or sheathing the weapon does not. Its Option page holds every number; the dev tools'
Details show them (`plugin:rood.fps_camera`), RPC `lua` sets them (`rood.settings.set`) and RPC `camera_eye` sets and
reports the host's. The rules are plain Lua (`rules.lua`, tested in `tests/`); test `fps_camera_smoke`.

### rood.follow_camera

The host's follow camera (`pc/src/camera_stick.c`, "the eye view"; `pc/src/lua/lua_api_follow_camera.cpp`), for a
plugin that shapes it. No grant.

A camera that draws its own view and wants Ashley seen through what stands in front of him (the hole,
`pc/docs/Native_Rendering.md` "Seeing Ashley through walls") asks the host each time it builds the view:
`pc_see_player_camera(weight)` in C (`camera_stick.h`); with `see_player auto` (the default) the hole is there only
while it asks. The hole's look is System rows: `rood.settings.get/set("see_player_radius", 120)`, likewise
`see_player`, `see_player_taper`, `_behind`, `_softness`, `_opacity`, `_style`, `_height`, `_floor`, `_stop`, `_dither_scale`,
`_dither_noise`.

| | |
|---|---|
| `eye(t)` | the eye view, first person from Ashley's head: `t` = `{engaged, up, forward, fov, bob, smoothing, body_lag, pitch_up, pitch_down, turn_speed, radius, near, ease_in, ease_out, hide_head, head_depth}` (world units, degrees, seconds; `fov` fixed: an action's zoom is not applied; `near` the room's near plane in this view, world units; `bob` 0..1). One plugin owns it; it is released (eased back) when that plugin unloads |
| `eye(false)` | released (its owner only): eases back to the player's camera |
| `eye_state()` | `{owner, engaged, weight, suspended, held, yaw, pitch, head_bone, head_bones, head, feet, eye, target, reach, wanted, checks, blocked, inside, hidden_draws, cutaway, near_bucket, facing, view_from_facing, ...}` (`view_from_facing`: the turn from Ashley's facing to the view's yaw, degrees, in `rood.battle`'s `angle` sense; `lens`: the projection distance the game set and the one drawn) (RPC `camera_eye` the same, and sets its fields) |

## Battle targeting

`rood.battle` (`pc/src/lua/lua_api_battle.cpp`; the game's side `pc/src/battle_targeting.c`; design
`pc/docs/plans/2026-12-14-targeting-plugin-design.md`): the battle's target list for any plugin. The game builds the
list (the collectors, `vs_battle_setSphereTargets`) and judges range, hit chance and the attack; a plugin reads the list
and highlights or confirms an entry through the menu's own steps (`vs_battle_updateTargetSelectionMenu`), so what it
can do is what the d-pad and Circle can. Valid while a list is open (the target screen, or the hidden selection).

| | |
|---|---|
| `rood.battle.targets()` | nil while no list is open, else the game's entries in list order: `{index, actor, limb, hit, angle, distance, enemy}`; `index` 1-based; `actor` the actor slot (nil: not an actor, a chest); `limb` the body part (nil: the body); `hit` the percentage the screen shows; `angle` the signed turn from Ashley's facing to the entry's actor (a chest: its tile), degrees; `distance` from Ashley to that point on the floor, world units; `enemy` a hostile actor (allegiance 4) |
| `rood.battle.state()` | nil, or `{count, action, hidden, selected, direct, sides}`: the action's index (1 the weapon's attack), whether the screen is hidden, the highlighted entry (as the list opens: the game's default target), whether this is the action's first (direct) list; `sides` `{self, ally, enemy, neutral}`: who the action may aim at, the game's own rule for who is listed (its category's actor mask against each actor's allegiance; `self`, Ashley, only when the category includes the caster: the heals and buffs, whose default is him) |
| `rood.battle.select(i)` | highlights entry `i` as the d-pad would (no sound); asked during the event it is where the cursor starts -> bool |
| `rood.battle.attack(i)` | confirms with entry `i` as Circle would, through the game's commit -> bool |
| `rood.battle.begin_attack()` | starts the weapon attack's selection with its screen hidden at the field's next free frame (the attack's own conditions: weapon drawn, Ashley ready; else nothing) -> bool, asked. The event follows with `hidden = true`; given no `attack` during it the selection is cancelled as Cross would |
| `rood.battle.action_mode{hold = s}` / `(false)` / `()` | action mode on: in the field, weapon drawn, Circle is held back; let go before `hold` seconds (the game's own held count) it starts the hidden selection, held to `hold` it opens the usual screen. One plugin owns it (another's call raises); off when that plugin unloads. No argument: `{on, hold, owner}` |
| event `battle.targets {count, action, hidden, direct}` | a list is ready: the screen's first step (before its rows are made, so a `select` is the cursor's start), or the hidden selection's. Raised inside the battle's frame |

The hidden selection is the game's own with three things left out: the room's dim, the sphere and the menu's rows and
box. It closes at its first step with the plugin's entry (the game's commit, the normal attack) or none (the game's
cancel). RPC `battle_targets` reports the list and the counts (tests: `pc/tests/targeting_smoke.py`).

## Data layers

`rood.data` (`pc/src/lua/lua_api_data.cpp`; the engine `pc/src/data_layers.cpp`, the content root
`pc/src/content_root.cpp`): every JSON document the game reads from data is one base document seen through layers,
lowest first:

| Layer | Folder | |
|---|---|---|
| `base` | the content tree: `$ROOD_CONTENT`, else `$XDG_DATA_HOME/rood-boi/content` (Linux; default `~/.local/share`), `%LOCALAPPDATA%\rood-boi\content` (Windows), `~/Library/Application Support/rood-boi/content` (macOS); then `<disc id>/v1/` | generated from the player's disc, never committed; `manifest.json` records each document's source and sha256 |
| `shipped` | `pc/assets/data` | defaults that ship with the port |
| `plugin:<id>` | `<plugin folder>/data` | each plugin with a `data/` folder, in load order; only while it is on |
| `user` | `$ROOD_USER_DATA`, else `pc/user/data` | what the player's editors save |

A layer patches the document at the same relative path: `rood.myplugin/data/catalogs/items.json` patches
`catalogs/items.json`. The merge: objects merge by key and `null` removes a key; an array whose elements are all
objects with an `id` merges as records (a known id merges into its record, `"$remove": true` deletes it,
`"$before"` / `"$after": "<id>"` place a new one, otherwise it appends); `{"$append": [...]}` and
`{"$remove": [...]}` change a value array; any other array or value replaces. Keys starting with `$` never reach the
result. Kinds with their own patch vocabulary (event scripts) register a patcher for their folder instead. A layer
file that does not parse or apply is skipped and named in the log (`rood: data: <path>: skipped <layer>: <why>`); the
other layers still apply.

| | |
|---|---|
| `rood.data.get(path)` | the effective document as a read-only table, or `nil, reason` (no base) |
| `rood.data.base(path)` | the base document alone, or `nil, reason` |
| `rood.data.patch(path, tbl)` | a patch from code, owned by the calling plugin: it applies right after that plugin's `data/` layer, and goes when the plugin unloads (or reloads) -> true |
| `rood.data.layers(path)` | `{{layer, state, reason}, ...}` lowest first: `state` is `applied` (reason: the file), `skipped` (reason: why) or `absent` (`disabled` for a plugin that is off); a plugin's code patches are `dynamic:<id>` |

RPC `data {action, path, context}` (`context` `play`, the default, or `preview`: an editor's view, where the plugin
being edited applies even when off): `get` -> `{path, doc, applied, skipped}`; `base` -> `{path, doc}`; `layers` ->
`{path, layers: [{layer, dir, state, reason}]}`; `list` -> `{prefix, paths}`, the base documents under a prefix.
Tests: `pc/tests/data_layer_smoke.py`, CTest `content_root` and `data_layers`.

## The REPL

An nREPL-style bridge over RPC `lua {action "repl"}` (`pc/src/lua/lua_repl.cpp`;
plan `2026-10-18-freedom-and-fast-iteration.md` F6), used mostly by agents.
Dev mode only (`ROOD_RPC` set or `ROOD_DEV=1`). It rides the existing RPC
socket rather than a socket of its own: the RPC already runs on the game
thread between frames (where Lua must run), has the auth (a Unix socket, or a
token over TCP), the pause and stepping an agent drives tests with, and one
client library; a second listener would duplicate all of that for nothing a
request/reply eval needs.

A session evaluates in one sandbox, chosen when it starts: a plugin's (its
globals; its module as `M`) or a console's (`@console`, the overlay console's
own, the default; `@<name>` makes one of that name). Sessions are named by
the client (letters, digits, `_ - .`, up to 32; made on first use) or by the
host (`s1`, ... in the reply); 64 at most, the least recently used dropped.
Its bindings live in its own environment over the sandbox's globals:

- a new name (`x = 1`) stays in the session (another session or the plugin
  does not see it); a name the sandbox already has is the sandbox's, so
  `function bump() ... end` redefines a plugin's global function live
  (`_G.name = v` always writes the sandbox's); a top-level `local` lasts one
  form;
- `_` is the last form's first value, `_e` its last error;
- a reload of the plugin (its files saved, `repl.reload()`, RPC `lua reload`)
  gives it a new state: the session's bindings and anything it redefined are
  gone, the file's code runs again, and the next reply says so (`reset`).

A form is evaluated as the console does (as an expression if it parses as
one, else as statements) under the eval budget (`plugin_load_budget_*`;
errors are logged, never counted towards disabling a plugin). A draw
function or handler a session installs runs as the plugin's own: its budget
and fault rules are the plugin's (a draw that raises stops the claim until
the plugin reloads).

| `op` | Params | Reply (besides `session`, `plugin`, `generation`, `reset`) |
|---|---|---|
| `eval` | `code`, `session`, `plugin` | `ok`, `values` (each result printed as Lua: strings quoted, tables to 6 levels and 200 entries, `function<source:line>`), `results` (JSON; `null` when not plain data), `output` (what the form and anything it called logged: `print`, warnings; others' lines prefixed with their id), `ms`; failed: `error`, `traceback`; `incomplete` when the code ends early (an open `function`, `{`: send more lines with it) |
| `describe` | `code` (an expression) | `result`: `type`, `repr`, a table's `keys` (key, type, value, `where`), `count`, `length`, `metatable`; a function's `where` and `function` (`source`, `line`, `last_line`, `nparams`, `vararg`, `upvalues`: names) |
| `inspect` | `what`, `arg` | `result` of `repl.<what>(arg)`: `plugins`, `claims`, `exports`, `queries`, `globals`, `upvalues` (`arg`: an expression), `complete` (`arg`: the text) |
| `sessions` | | `sessions`: `session`, `plugin`, `generation`, `current`, `evals`, `idle_s` |
| `close` | `session` | the sessions left |

In a session, `repl` (kept in its environment's metatable: `repl = 1`
shadows it, the RPC still finds it) holds what plugins never get:

| | |
|---|---|
| `repl.describe(v)`, `repl.repr(v)`, `repl.where(f)` | as `describe`; printed; `"source:line"` |
| `repl.plugins()` | every plugin and console: `id, state, status, generation, shipped, console, enabled, claims` (kinds), `exports` (`name, type, where` of its module) |
| `repl.claims()`, `repl.claim(kind)` | every live claim: `kind, owner, active, failed, honoured, where`; this plugin's draw function for kind |
| `repl.exports()`, `repl.queries()`, `repl.globals()` | the module's fields; each `rood.game` query and its value now; the sandbox's and the session's names |
| `repl.upvalues(f)`, `repl.getupvalue(f, name)`, `repl.setupvalue(f, name, v)` | a function's upvalues: a main chunk's locals are reachable through the functions that use them (`setupvalue` changes the local every closure shares) |
| `repl.reload([id])` | the plugin (default this one) reloads after the form |
| `repl.complete(text)` | completions of the identifier chain ending text |

Clients: `pc/tools/rood_repl.py` (interactive, with history, Tab completion
and `>>` continuation lines; `-e CODE` one-shot, repeatable, `-` for stdin;
`-s NAME` a session kept between calls; `-p ID` the sandbox; `--json` one
reply per line; `--describe`, `--inspect`, `--sessions`, `--close`; exit
status 1 when a form failed), `rood_rpc.py repl eval|describe|inspect|sessions|close`,
and `Game.repl(op, session, plugin, ...)` in tests. An agent's loop:

```sh
export ROOD_RPC=...   # the game's socket
rood_repl.py --json -p rood.hud -s hud --inspect claims
rood_repl.py --json -s hud -e 'rood.dev.show("status", { timing = "slow" })'
rood_repl.py --json -s hud -e 'M.draw.status = function(e, d)
  d.text(M.style.word, e.text, e.x, e.y - 4, 0xFF8040) end'     # drawn from the next frame
rood_repl.py --json -s hud -e 'M.look.words.nudge = 1.5'          # a field of the look, live
rood_repl.py --json -s hud -e 'repl.reload()'                     # or save main.lua: the file wins
```

## Developer tools

- The console: F1, Window > Lua console. Evaluate in the console's own
  sandbox or a plugin's (Up/Down history); the plugins with on/off and
  reload; the budgets and the master switch; in dev mode the Bench: summon
  each HUD kind, clear, the classic override, and the gallery (save this
  moment, the entries with their room and held kinds, Load).
- RPC `lua` (`pc/src/lua/lua_rpc.cpp`): `eval`, `console`, `repl` (above), `plugins`,
  `reload`, `rescan`, `enable`, `grant`, `budget`, `test`, `test_status`,
  `log`, `audit`, `emit`, `registry`, `api` (every rood function's class, the
  unclassified ones, and each plugin's view: entries, hits, misses).
- `pc/tools/rood_rpc.py lua 'return rood.version'` and
  `rood_rpc.py lua-test --plugin my.plugin` against a running game;
  `Game.lua`, `Game.lua_test`, `Game.lua_plugins` in tests.
- The characters' rim light (`pc/src/actor_rim.h`, Native_Rendering.md "Rim light"): settings.cfg keys
  `actor_rim_strength`, `actor_rim_width`, `actor_rim_softness` (read by `rood.settings.get`);
  RPC `actor_rim` sets any of them and lists the last game frame's character bodies (`slot`, `draws`, `rim`,
  `color`, `offset`) and the renderer's rim slots (`tag`, `color`, `offset`, `view`); the dev overlay's Graphics
  tab, "Rim light (characters)".

## Testing

- `ctest lua_probe` (seconds, no game): allocator cap, budgets, sandbox,
  values between plugins, events, timers, registry, manifests, storage,
  capabilities, hot reload, the test harness, the RPC, the HUD layer, the
  REPL (dev mode only; sessions, printed values, output, errors, incomplete
  input, the budget; a plugin's sandbox, its module and upvalues;
  inspection; a draw redefined live, then reloaded from its file).
- Lua tests: `tests/*.lua` in a plugin, run inside a running game with no
  relaunch: `rood_rpc.py lua-test`, or `python3 pc/tests/lua_smoke.py
  --tests-only --plugin my.plugin` (one launch).
- `ctest lua_menu_probe` (Linux; the real settings catalog and page model):
  rood.options' pages equal the C++ fallback's row for row and the fallback
  comes back identical when it is off or broken; every validation error; a
  plugin's page placed after the core ones, its rows per screen, links,
  parents; actions (refused core ones, its own greyed until registered, run
  in its sandbox, a raising one its own fault); hot reload and turning off.
- `pc/tests/run.py lua_smoke`: one game, every Lua test (rood.options': its
  pages against the catalog; the fixture test.menu: a page with settings
  defined in place shown as toggle / slider / choice rows, its actions), then runaway and
  failing scripts, memory, capabilities, hot reload and settings.
- `pc/tests/run.py player_state_smoke`: one game from the test card: the
  player state queries against the bag's records and the Items screen's
  lists, Lua's tables once per vsync and read-only, the state hash unchanged
  by queries and previews, `workshop()` and `craftable()` at a workshop, the
  combine preview against the original Combine screen's stored record
  (blades, armor).
- `pc/tests/run.py hud_bench_smoke`: one game in the save room:
  `rood.game` against RPC state; the name window (the game's own call,
  held, its event, closed; a damage number's event); SLOW! summoned and
  held, claimed (suppressed, drawn), hot-reloaded while held (the loop's
  seconds printed), and the game's own drawing with no claim, a draw error,
  the plugin off, the classic look; the classic flavour (packets at the
  hook, every classic primitive, the game's font measured, the primitives
  refused in the modern flavour, a classic draw error); then rood.hud on
  every kind (claimed, suppressed, drawn; all five held at once: under 0.25
  ms of Lua a presented frame, p99 under 1 ms, no allocations, memory flat;
  the classic flavour under 0.1 ms a game frame; its Lua tests; an edit of
  its look hot-reloaded; off: the game's drawing; typography never saved);
  last the gallery (save, list, the moment changed, load: the restarted
  process holds the word again; a stale entry refused).
- `ctest classic_parity_probe`: the parity gate's walker and comparison on
  synthetic items (each kind of difference found and named by its field
  through the whole gate, records kept past their items, a claim's hold, the
  emit-only suppression, the dump).
- `pc/tests/run.py classic_parity` (null renderer): the gate (above), as
  three suites, one per game the run makes, that can run at the same time:
  `classic_parity:battle` (the save room's battle HUD, its default,
  fallback and state proofs), `classic_parity:menus` (the menus, the file
  screens, the ending's MENUF) and `classic_parity:scenes` (a new game's
  image, the targeting marker, the opening); `classic_parity.py --group`.
- `pc/tests/run.py classic_hud_smoke`: rood.classic on a renderer: the
  word and the gauges drawn by default, its typeset handed to ui_text, its
  Lua tests in the field, the two-word phrases one space apart and on
  screen at 16:9 (sizes 1 and 1.6), the same HUD picture as the game's, the
  digits' descender lift edited in its look (the setting untouched), hot
  reload timed (paused and running), a live REPL edit, an undeclared
  `place.dx` reported by the gate.
- `pc/tests/run.py lua_imgui_smoke`: one game at the title, the overlay
  shown, the fixture test.imgui: no rood.imgui without dev.tools; its two
  windows in Window (RPC `lua windows`), the open one drawn every frame, one
  opened by RPC and saved; widget values round-tripping through Lua;
  rood.imgui outside a draw refused; `rood.dev.rpc` (a result, an error, a
  refusal); keys with the window focused; a draw raising and one leaving
  scopes open: that window failed with its message, the other and the
  overlay going on, no Dear ImGui assertion; Retry; hot reload with the
  window open; the shipped rood.dev_example on.
- `pc/tests/run.py repl_smoke`: one game in the save room, driven as an agent
  does with `rood_repl.py -e` processes: a session's bindings across them,
  JSON replies, an error's exit status and traceback, multi-line input from a
  pipe; rood.hud's sandbox and module; claims, exports, queries, plugins,
  describe; SLOW! held, `M.draw.status` redefined (drawn one vsync later),
  a claim from the REPL, then rood.hud's file saved: its drawing again and
  the session started over; no faults counted; `rood_rpc.py repl`.
