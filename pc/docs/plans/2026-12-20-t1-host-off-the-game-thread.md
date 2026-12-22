# T1: the host's per-field work off the game's thread (plan, 2026-12-20)

**Status: done (2026-12-21).** All six slices landed (W1 to W6; W4 in three steps). T1 and T23 are native in
[PS1_Ties.md](../PS1_Ties.md); what still runs at the cut runs there on purpose (save states, the RPC's `cut` requests,
applying plugins' writes). The sections below are the plan as it was carried out, with each slice's notes.

The renderer has its own thread (`render_thread` 2, since 2026-11-29; [2026-11-12-t1-renderer-thread.md](2026-11-12-t1-renderer-thread.md)).
What T1 still means ([PS1_Ties.md](../PS1_Ties.md) T1 and T23): the game calls `VSync`, `pc_vblank_wait` (`pc/src/boot_sdk.c`) crosses
to the host through `pc_vsync_boundary` (`pc/src/snapshot.c`), and the host's whole field step runs there, one step after another, on the
thread that runs the game. A host step that is slow (a plugin, an RPC request, the window system) makes the game's next field start
late: one hitch in the picture and in the game's own timing. This plan moves each piece of that work to the thread it belongs on, in
slices that each land alone.

## 1. What runs inside `VSync` today

On x86 the game runs on its own stack (`run_game_on_low_stack`) and `pc_snapshot_run_fields` (`snapshot.c`) is the host loop that
switches to it once per field; elsewhere `pc_tick` (`boot_runtime.c`) runs the same list. All of it on the process's main thread,
which is also the thread SDL treats as the window's (`SDL_PumpEvents` asserts it). In order:

| Step | What it does | What it touches in game state | Where it belongs |
|---|---|---|---|
| `pc_field_begin` | vsync count, stream digest close, hook meter, frame room, cost marks, state diff (dev) | reads the game at the cut | game thread (it *is* the cut; cheap) |
| `pc_field_rpc` (`pc_rpc_poll`, `dev_rpc.c`) | the handlers of the methods the table `rpc_methods` marks `cut`; the paused and focus-held wait loop (redraws, `pc_window_tick`). The socket work (accept, recv, line framing, auth, reply writes) is the RPC thread's since W2, and the `host` methods' handlers since W3 | handlers read and write anything (memory, pause/step, input holds, snapshots, rewind) | transport: the RPC thread (**W2, done**); handlers that need the cut: at the boundary; host-only handlers: the RPC thread (**W3, done**) |
| `pc_field_reload` | engine library swap (dev builds) | none of the game's; needs no engine frame on the stack | game thread at the cut (stays) |
| `pc_field_prepare` | cost meter start | none | stays (meter) |
| `pc_field_fog` (`fog_sim.cpp`) | the interactive fog's fields, one step | host state that follows the game (saved in snapshots) | a worker started at the cut and joined at the next one (**W5, done**): deterministic, it is a function of its inputs |
| `pc_field_plugins` (`pc_lua_tick`) | plugins' tick handlers and game-time timers | read and write game memory through `rood.*` | a plugin thread against a published view, writes queued to the next cut (W4; decided, section 4) |
| `pc_field_charge_skip` | the battle charging skip: is this field shown | game state | stays (it is game logic) |
| `pc_window_poll_events` (`boot_window.c`) | **the OS event pump** (`SDL_PollEvent`: X11/Wayland round trips, Windows' message loop, a modal drag), then the handlers: keys/pad bits, focus, quit, resize, overlay, photo input, binding capture, save-state keys; device-lost; window mode switch; cursor | handlers: input state the pad sample reads, Lua events | pump and SDL window calls: the main (window) thread (**W1, done**); handlers: game thread, fed by a queue |
| `pc_window_pace_field` | sleep to the field's 59.94 Hz deadline | none | the game's clock: stays, the only wait the game thread has (**W6, done**: `game_clock.c`) |
| `pc_field_media` | XA and audio ticks without a sound device (tests), movie sector delivery | the game's sound and movie state, clocked by fields | stays: game-clocked I/O (T19, T21 own any change) |
| `pc_field_present` | the frame handed to the renderer (`pc_present_post`) | a copy (T4/T5) | stays: already a hand-off to the renderer thread |
| `pc_window_sample_pad` | the pad for the next field | writes the game's pad | stays: the boundary's input sample |

## 2. Rules for every slice

- The game thread owns game state. Other threads see it only through a copy made at the cut (a snapshot/published view) and change it
  only through a queue applied at the cut. No lock is held across the game's step; a lock, where one exists, guards a queue push/swap.
- No setting turns a slice on or off, and the old path is deleted in the slice that replaces it.
- The pad is sampled at the cut, as now: replays, input recordings and golden frames see the same input at the same field.
- Unfocused: the focus hold (`pc_window_focus_hold`, `dev_rpc.c` hold loop) and the pad swallow keep working; no gamepad input reaches the
  game without the focus.

## 3. Slices

| Slice | What moves | Size (agent time) | Proven by |
|---|---|---|---|
| **W1** | The game (its host loop and stack switch included) runs on its own thread; the process's main thread becomes the window thread: it pumps the OS events into a queue and runs the SDL window calls (mode switch, cursor, title, text input, mouse grab) posted to it (`SDL_RunOnMainThread`). The handlers stay on the game thread, draining the queue at the same point of the field. Exit parks the window thread first. | 1 day | `host_pump_stall_smoke`: the window's pump stalled 80 ms every 5 pumps; with W1 no field starts more than 40 ms late (before: every stall does); golden frames, focus, window, input, cursor, overlay suites unchanged |
| **W2** | RPC transport on an RPC thread: accept, recv, auth, framing, reply writes; requests queued to the cut, replies queued back; the paused/focus-held loop waits on the queue instead of `poll()` on sockets | 1 day | `rpc_io_stall_smoke`: the RPC thread's socket work stalled 80 ms every 3 reads, a client that never reads the megabytes of replies it asked for, one that sends half a line; no field starts more than 40 ms late (before: the game stopped for good in the first client's write); `rpc_smoke`, `focus_pause_smoke` |
| **W3** | RPC requests that need no cut answered on the RPC thread; a table marks each method `cut` or `host` (done 2026-12-20: 140 methods, 138 `cut`, 2 `host`; section 8 says why so few) | 3 to 4 days (about 300 methods to classify) | `rpc_host_stall_smoke`: the injected slow host-only request (`ROOD_TEST_RPC_STALL`) leaves field lateness at 0; `rpc_smoke` and every suite that uses RPC |
| **W4** | Plugins: `rood.*` reads served from the view published at the cut; writes queued and applied at the next cut; plugin ticks run on a plugin thread during the game's next field (three steps, section 11; steps 1 and 2 done 2026-12-21; step 3, ticks on the plugin thread, done 2026-12-21) | 1.5 to 2 weeks (API audit, both menus' bridges, `rood.classic`) | a plugin that spends ~10 ms a tick leaves field lateness at 0 (late on main); a 40 ms one is reported as the cause of its lateness; `lua_smoke`, plugin suites, golden frames, replays and `determinism_smoke` identical with a ticking plugin |
| **W5** | Fog step on a worker between cuts (done 2026-12-21) | 1 day | fog snapshots identical; `snapshot_equivalence` |
| **W6** | Pacing as the game's clock object: the game thread's only wait; `ROOD_PERF`/lateness stats from it; T1/T23 in PS1_Ties.md rewritten (done 2026-12-21) | 1 day | `present_pacing_smoke`, lateness stats (`field_lateness_smoke`) |

W1 first: every later slice needs the game off the main thread (SDL pumps only there, so nothing that waits on the window system can
leave the game's thread until the game leaves the main thread). W2 before W3 (W3 needs the transport off the game thread). W4 is the
largest; its decision is below. Total about 3 to 4 weeks of agent time with one worker.

## 4. Decisions (W4)

- Plugin writes land one cut later than today (a tick handler that writes memory now changes the field that follows at once; queued, it
  changes it at the next cut, so the field after that: see the pipeline below). Reads see the cut's view. The
  difference is for a handler that reads back its own write in the same tick: it would see the old value. Options: (a) reads check the
  pending queue first (a handler sees its own writes); (b) document it. Decided (2026-12-20): (a), read-your-writes: a plugin's
  reads see its own queued writes in the same tick.
- The pipeline is fixed (ruling, 2026-12-21): the tick of cut N runs on the plugin thread during field N+1, and its queued
  writes are always applied at cut N+1; if the tick has not finished by then, the game waits for it. Rejected: waiting
  only within the field's pace slack and letting a slow plugin miss the cut, because whether a tick's writes landed at
  N+1 would then depend on the machine's speed and load, and plugin-driven game behaviour (rood.targeting, combat
  plugins) and replays would stop being deterministic. Determinism wins: the pipeline hides up to one field of plugin
  work per field; a plugin slower than that delays the game, and that is made visible (each plugin's tick cost and the
  times it made the game wait, in RPC `lua {action "api"}`/the plugins' stats and the dev overlay, and a log warning).
- Approved with it (2026-12-21): a game-thread call into a plugin waits for that plugin's tick only; calls from a tick
  into other plugins and to `game` functions run on the game thread at the next cut; one short lock for the Lua host's
  lists.
- Plugin draw hooks and `ui_text` calls already go to the renderer as records; they stay as they are.

## 5. How each slice is measured

- Field lateness: `present_stats` reports `field_start_late_ms` (paced fields, max, counts over 4/20/40 ms): how late each field's pacing
  found the game against its deadline, i.e. how much host work plus game work overran. The injected stall for each slice runs on the
  thread the slice moves work *to*; on the old layout it lands on the game thread and shows as lateness.
- Golden frames ("PASS: 8 golden frames match"), `snapshot_equivalence`, `determinism_smoke`, input recordings: unchanged, since the
  game's inputs still come from the cut.
- A few minutes of real play driven through `rood_rpc.py`, with `present_stats` read before and after: no hitch.

## 6. W1 notes (what the slice changes)

- `pc/src/host_thread.c` (a host unit: it survives an engine reload): `pc_host_run_game` starts the game thread (16 MB host stack for
  Lua, ImGui, Vulkan; the game's own stack is unchanged) and turns the main thread into the window loop; the event queue
  (`pc_host_events_take`, `pc_host_events_inject` for RPC-injected keys, mouse and focus); `pc_host_window_call` and `pc_host_window_post` for window calls
  (direct when the window thread is parked or not started); the exit park (an `atexit` handler: the window thread stops at the top of
  its loop before the process tears down); `SIGUSR1` forwarded to the game thread (stack dumps are the game's).
- `boot_window.c`: `pc_window_poll_events` drains the queue; the mode switch, cursor, title and the lost device's message box run on
  the window thread. The display and mode lists are read there too, once and again after a display event, and kept: the System
  menu's Display rows ask every frame and wait for nothing. `dev_overlay.cpp`: text input and the free camera's mouse grab likewise.
- No SDL video call is made off the main thread (OpenGL's own context calls aside, on the thread that holds the context). What the
  other threads ask of the window (its id, flags, size and pixel size, pixel density, display, content scale and refresh, whether it
  has the keyboard's focus, the pointer, whether a key is held, the clipboard's text) they read from a snapshot the window thread
  takes after every pump and every window call (`pc_window_state`, `pc_host_clipboard`). Dear ImGui's SDL3 backend keeps its event
  handling (no SDL call with one viewport); its init and shutdown run on the window thread, and its per-frame step is replaced: the
  cursor shape is posted to `boot_window.c`, which owns the OS cursor (the last device used and the shape decide it together, so
  there is no second writer), the mouse capture and warp are posted, and the IME, clipboard and open-URL hooks post their calls. `gl_present.c`: the OpenGL context moves to the game thread
  with it.
- Deleted: the game thread's own `SDL_PollEvent` loop, and the `SDL_PushEvent` round trip for RPC-injected input (now straight into the
  queue, in order with the request that made it).
- Not changed: every handler, the pad sample point, the focus hold, the pacing.
- Fixed on the way: the simulated display of the tests (`ROOD_PRESENT_SIM_HZ`) placed its vblanks by the host's count of fields
  presented since the process started, so a run resumed from a checkpoint's save state saw them at another phase than a booted one:
  `display_rate_smoke`'s game-frame rows (`orb_tick`, `ribbon_tick`) failed whenever `run.py` had the checkpoint cache (on main
  too). A process that starts by resuming a save state now counts the fields a booted one would have presented by the state's vsync
  (`pc_window_resumed`, called by `snapshot.c`).
- Presents no longer wait on the pump (X11): the swapchain's surface was on SDL's X connection, whose events only the window thread
  reads. While its pump was held, events backed up on that connection and the presents' requests behind them waited, so fields still
  started up to 100 ms late (`host_pump_stall_smoke`, intermittent: 172 fields over 40 ms in one run, 0 to 98 in others; the
  game thread caught in `xcb_put_image` and in `pc_rt_drain` behind it). The surface now has its own connection to the X server
  (`own_x_surface`, vk_present.c; SDL's surface elsewhere or if the X library is missing): 0.00 ms late in three runs out of three.
- Later the same day the smoke's control (no stall) failed too: some 200 of 320 paced fields over 40 ms, up to 99 ms, with the GPU
  idle, on W1's commits and on the commit before W1 alike. Not the game: on Xvfb a Vulkan present is a CPU copy of the image
  (`xcb_put_image`), done in the kernel on the renderer thread (`rood-render`: ~95 % of a core, nearly all system time), and it grows
  with the window: 26 ms a frame at 960 x 720 on cores 8-11 (11.5 ms on 5-11), 3.6 ms at 320 x 240. Over a field, the renderer
  falls behind and the game waits for it in `pc_rt_drain`. `vkcube` on a private Xvfb shows the same cost (300 frames: 7.7 s of system
  time at 960 x 720, 2.2 s at 480 x 360, 30 s at 1920 x 1440); a real window (Wayland, or X11 on the desktop) presents in 0.04 ms and
  the same run keeps real time. `rood_rpc.py` now opens Xvfb games at 320 x 240 unless a test names a size, and the smoke reports
  each run's present cost and names the display when it is what made the fields late. The threads have names (`rood-game`,
  `rood-render`, `rood-audio`) so `top -H` and a debugger say which one is busy.
- Found with it, left for its own change: after a rewind the tests' lanes (`present_steps.both_rates`) meet the simulated display at
  another phase than the first lane (the count goes on), so their "image for image" pairs are not. Aligning them makes
  `menu_present_smoke`'s list scrolls measure their real glide (10 of 14 images change, under its 0.75); they pass today because
  the lanes differ.
- Proof of the above: every public SDL video, mouse, keyboard, clipboard, message box, Vulkan and event-pump entry point broken on
  in gdb with the condition "not the main thread", while the dev overlay and the editor were driven for a minute (pointer over
  panels and edges, drags, the free camera's right-drag, typing, copy and paste, the command palette, F1, the display queries).
- Not verified at runtime here: the Windows build (it builds with no warnings; no Wine on the build machine). The window thread on
  Windows owns the window's message queue as before, and the game thread's window calls reach it through `SDL_RunOnMainThread`.

## 7. W2 notes (what the slice changes)

- `pc/src/rpc_transport.c` (a host unit: an engine reload keeps the thread, the connections and both queues): the listener
  (`ROOD_RPC`: the Unix socket, or TCP on the loopback with its token, generated or given), accepting, reading, cutting the bytes
  into request lines, a TCP connection's `auth` and its refusals (an HTTP line, a wrong token, an over-long line), and writing each
  connection's replies as it takes them, all on the RPC thread. The lines go to a queue in the order they arrived; the game takes
  them at the boundary (`service`, `dev_rpc.c`) and its replies go to the connection's queue, which the RPC thread writes. A lock
  guards the queues and the connections' open state only, never a handler. A connection is a slot and a serial (`pc_rpc_peer`), so a
  reply owed to a connection that closed is dropped and never reaches the one that took its slot.
- Backpressure as a socket gives it: a connection with 4096 requests not yet taken, or 64 MB of replies not yet written, is not
  read until that drains; its requests wait in its socket.
- The paused and focus-held loop waits on the request queue (`pc_rpc_transport_wait`) instead of `poll()` on the sockets.
- Replies before the process goes: `quit_exit` exits through an exit handler that writes what is queued (up to a second), and a
  restart (`restart`, the device-lost save, `rood.dev.bench`'s) writes them before it runs the executable again.
- `rpc_json.h`: the JSON reading the transport's `auth` shares with `dev_rpc.c`.
- Deleted from `dev_rpc.c`: the listener, the sockets and their buffers, the blocking reply writes (`rpc_set_blocking` around every
  deferred reply), `wait_for_requests`' `poll()`/`select()`, and the engine reload's carry of the listener, the descriptors and
  each client's unread bytes (the carry is now what the game owes each connection: version 2).
- Not changed: every handler, and where they run (the boundary): requests that need no cut answered on the RPC thread are W3.
- Proof (`rpc_io_stall_smoke`; `ROOD_TEST_RPC_IO_STALL=80:3`, the RPC thread's socket work held 80 ms every 3 reads; a client
  reading a `status` reply per request through the run; one that asked for 4000 replies and reads none; one that sent half a line):
  a control run first (the same clients, no stall); either run fails on a field started over 40 ms late, the stalled one also on
  taking longer than the control.
  - Before (main, the same stall put in `service`, without the client that reads nothing): 127 stalls during the run, which took
    16.96 s against the control's 11.73 s. With the client that reads nothing, the game stopped for good in its first reply's
    write (the game thread in the kernel's socket send; the run was killed). (Those runs were on Xvfb at 960 x 720, where every
    run's fields were late, the control's too: see W1's notes on the present's CPU copy.)
  - After, at 320 x 240: 54 to 55 stalls during the run; the control and the stalled run 0.00 ms late, 6.00 s against 6.06 s,
    in two runs out of two, and the game answers afterwards.
- Found with it: a paused game's redraw counted as a paced field. The RPC's paused loop redraws at `ROOD_PAUSED_REDRAW_HZ` (run.py:
  20 Hz), each redraw advanced the field schedule by one field, so a paused redraw was "late" by 33 to 99 ms and so were the first
  fields stepped after it: the stalled run, whose `step` request waited behind a stall while the game was paused, showed 3 or 4
  fields over 40 ms (up to 69 ms) in three runs out of three; run directly (60 Hz redraws), none. Neither a paused redraw nor
  the fields that catch up after one count now, until a field starts on time (`pc_window_tick`); the pacing itself is unchanged
  (resetting the schedule at each paused redraw instead changed the game's saved state across an engine reload while paused:
  `engine_reload_smoke`).

## 8. W3 notes (what the slice changes)

- `dev_rpc.c`'s table `rpc_methods` is the one place that says where a method is answered: `CUT(name)` (served at the field
  boundary by `handle_method`'s chain, on the game's thread, as before) or `HOST(name, function)` (answered by that function on the
  RPC thread as soon as the line is read). The code routes by it: `rpc_transport.c` asks `answer_on_rpc_thread` for each line it
  reads; a `cut` line is queued to the game, a `host` line is answered there. A name the table lacks is an unknown method (answered
  on the RPC thread too); a `cut` name the chain does not handle is an error the RPC reports. RPC `methods` gives the table
  (`{"methods": {name: "cut" | "host"}}`), and `rpc_host_stall_smoke` checks it against the chain in the source.
- Counts: 140 methods, 138 `cut`, 2 `host`: `methods` (the table itself) and `symbols` (the layout table's symbols: read-only once
  loaded; its load now takes a lock, `dev_layout_ready`/`dev_layout_load`, so the two threads never load it at once).
- Why so few. The rule (section 2) is that only the game thread touches what the game thread writes, and nearly every method does:
  game memory (`read`, `write`, `field`, `symbol_info`, which follows pointers in game memory, `state`, `battle_state`), the pause and
  step (`status`, `wait`, `step`, `pause`), input holds, saves and save states, Lua, the editor and its undo, settings and tunables
  the game or the renderer read each field (`graphics`, `settings`, `button_prompts`, `camera_options`, ...), counters the game or
  the renderer write (`present_stats`, `render_stats`, `perf`, `sfx`, `gim_text`, ...), and the renderer: a screenshot or any
  renderer request (`pc_renderer_rq`) first applies the game thread's pending records (`pc_hwc_flush`), so it is the game thread's
  call to make, and a picture taken off the boundary would not be the field the client stepped to. Reading such things from the
  RPC thread would need a view published at the cut (W4 builds one for plugins: `read`, `status` and the settings getters can move
  onto it then); none was added here for the RPC alone.
- Each connection's replies stay in the order it asked (`rood_rpc.py` reads replies in order and matches no ids): a host line is
  answered on the RPC thread only when its connection owes nothing to the game (`owed`: its lines queued to the game and not yet
  served; the game says when it has served one, `pc_rpc_transport_done`). Otherwise it waits its turn in the queue and the game
  answers it at the boundary with the same function. Replies the game defers (`wait`, a snapshot's, a reload's) can come after
  later requests' replies, as before.
- Host functions build their replies in buffers of their own (`host_reply`, `host_fail`, `json_escape`) and read nothing the game
  writes, so one can run on each thread at once; the chain's static buffers stay the game thread's.
- An engine reload: the RPC thread runs this library's code, so `pc_rpc_unload` clears the transport's answer first
  (`pc_rpc_transport_host(NULL)` waits for a line being answered), and the library that follows sets it again (`pc_rpc_resume`;
  `pc_rpc_reloaded` too, for a refused swap). Between the two every line goes to the game.
- Proof (`rpc_host_stall_smoke`; `ROOD_TEST_RPC_STALL=80`: every host method sleeps 80 ms before it answers, logged with the thread
  that answered; a client asks for `symbols` and reads each reply through the run; a control run first without the stall):
  - Before (the routing left out, so every request is served at the boundary as on main): the stalled run took 29.15 s against the
    control's 6.00 s, all 361 stalls on the game's thread. (On main itself the smoke fails earlier: no table, no `methods`.)
  - After, at 320 x 240: the control and the stalled run 0.00 ms late, 6.00 s against 6.05 s, 78 stalls during the run, all on the
    RPC thread.
- Found with it: `present_stats`' lateness cannot see a game that is late at every field after a pause. W2's rule (the fields
  stepped after a paused redraw catch up with the schedule and do not count until one starts on time) never ends when every field
  is late, so the run above with every request at the boundary reported 0 paced fields and 0 late ones. The stall smokes also
  compare the paced fields with the control's and the run's time, which caught it; the rule itself is left for W6 (pacing as the
  game's clock), which owns the lateness stats.

## 9. W5 notes (what the slice changes)

- `fog_sim.cpp`: `start` runs one vsync's steps of the simulated volumes and the vsync's end (events expire, volumes not stepped
  for a while are forgotten) on a worker thread (`rood-fog`), which runs while the game runs its next field; `finish`, at the next
  cut, takes their results (each volume's field and velocity, the layer it was given and whether it moved). What needs the game is
  still read at the cut, on the game's thread, before the worker starts: the actors and the battle action (`begin_vsync`), and each
  volume's frame and tuning (`atmosphere.cpp` `frame_of`), copied into the worker's jobs.
- Every other call into the fog (the RPC's `environment`, the editor's Atmosphere tab and its preview, stamps and the ghost, a reset,
  a save state's save and load, an engine reload's carry) waits for the worker first, so the game thread never sees a field in the
  middle of a step, and what it reads at a cut is the fields stepped to the last cut's vsync: the same as when the steps ran at the
  cut. A reset or a loaded save state drops the results in flight. With no simulated volume no thread is started.
- `atmosphere.cpp` `fog_tick`: the results go to the medium texture's layers at the cut after the one that started them, and each
  volume shows the layer it was given then. The picture's fog is one field behind the characters (about 17 ms; they move every
  2 fields): the step's cost no longer lands on the game's thread at all.
- An exit waits for the worker (`atexit`, in the library that started it: glibc runs a library's handlers when it is unloaded).
- Deleted: the steps at the cut, and `step`, `end_vsync` and `velocity_world` as calls from outside `fog_sim.cpp`.
- Proof:
  - `fog_sim_smoke` (every check, the volumes' fields included) gives the same numbers on main and with W5, and a new check: 30
    fields after a save state, the resumed game's fields are the saved game's, every value as the RPC gives it (largest difference
    0). The fields 30 fields on are the same on main and with W5 (digest `850520a880141da2` of every value).
  - `snapshot_equivalence`, `atmosphere_smoke`, `engine_reload_smoke` (the fog's state carried across a reload while the worker
    may be in flight), golden frames, `present_pacing_smoke`, `display_rate_smoke`, `host_pump_stall_smoke`,
    `rpc_host_stall_smoke`, ctest 55/55; the Windows build with no warnings. `fog_volume_smoke` fails one check (a volume's
    opacity against the room's haze limit: least transmittance 0.098) on main too, with the same value; it draws no simulated
    volume there.

## 10. W6 notes (what the slice changes)

- `pc/src/game_clock.c` (a host unit: an engine reload keeps the schedule and the counts, and the RPC thread may wake it at any
  time) is the game's clock and the one place its thread waits for time:
  - `pc_clock_field(fields)`: a field's pace (from `boot_window.c` `pc_window_pace_field`, which only decides how many fields:
    0 in fast mode, while fast-forward is held, a charge is skipped or the cutscene player goes to a frame; 2 or 4 in its slow
    motion). Absolute deadlines a field apart; a field more than 100 ms late is counted, then the schedule starts again from it.
    The field's start (its deadline) and the deadline go to the present request as before.
  - `pc_clock_hold()`: the RPC's held loop (a paused game, the window without the focus, a photo mode pause) runs no fields, so its
    redraws stop the schedule (`pc_window_tick`), and the first field after the hold starts it again from its own time. A held
    redraw is presented as of its own time.
  - `pc_clock_wait(ms)` / `pc_clock_wake()`: the held loop's wait between redraws, which the RPC transport ends when it queues a
    request (a wake that comes before the wait ends the next wait at once, so none is lost).
  - The lateness counts (`present_stats` `field_start_late_ms`) and ROOD_PERF's `[perf] frame work` line (the game thread's work
    from one field's start to the next one's pace; the presenter's objects line still follows it).
- The other things the game thread blocks on are hand-offs to other threads' work, not time: the renderer's queue (`pc_rt_drain`)
  and the fog's worker (W5).
- Deleted: `boot_window.c`'s schedule, its lateness counts and W2's catching-up rule (`paused_tick`, `catching_up`: the paused
  redraws advanced the schedule a field each, and the fields after them did not count until one started on time),
  `rpc_transport.c`'s `pc_rpc_transport_wait` and its condition, and the 100 ms resynchronisation that dropped a field from the
  counts.
- The bug section 8 records: with every field late after a hold, W2's rule never ended and the counts saw nothing. Now a hold
  leaves no schedule to catch up on, so every paced field counts. `field_lateness_smoke` (on Xvfb, paced, 3 s of fields from
  the title in six parts with the game held 0.3 s between them; then the same with `ROOD_TEST_STALL=25:1`, 25 ms of the game
  thread's time a field):
  - Before (main): on time, 144 of 174 fields counted; late at every field, 0 of 174 counted (0/0/0 over 4/20/40 ms).
  - After: on time, 174 of 174 counted, none late; late at every field, 174 of 174 counted, 168/132/96 over 4/20/40 ms, the
    latest 107 ms.
- A paused game's state depending on the paused redraws' pacing (found in W2): `engine_reload_smoke` passes with the redraws no longer
  touching the schedule (the change that failed it in W2 reset the schedule at each redraw); the cause itself was not looked for.
- Proof also: `rpc_host_stall_smoke`, `rpc_io_stall_smoke`, `host_pump_stall_smoke` (each 359 of 359 fields paced, none late, in
  the control and the stalled run), `present_pacing_smoke`, `display_rate_smoke`, `focus_pause_smoke`, `rpc_smoke`, `engine_reload_smoke`, golden frames,
  ctest 55/55; the Windows build with no warnings; ROOD_PERF's line printed in `host_pump_stall_smoke`'s logs.

## 11. W4 plan and notes

W4 lands in three steps, each alone, in this order:

| Step | What | Proof |
|---|---|---|
| **1** | The API table: every rood function's class (`lua_api_table.cpp`). The view published at the cut (`lua_view.cpp`): a tick's reads served from it; a tick that changes something reads at once for the rest of it (step 1's read-your-writes). Ticks still run at the cut, on the game's thread | `lua_smoke` (no function unclassified, no stale entry, `test.view`'s tick served from its view and equal to a read at the same cut), plugin suites, golden frames |
| 2 | Writes through the queue: a tick's `write` calls are queued and applied at the next cut in the order it made them (the cut the pipeline of step 3 applies them at, so step 3 moves the thread and not the timing); read-your-writes: each `write` names the reads it changes, and such a read, or a `game` function, first applies the plugin's queue so far (in step 3 that call runs on the game thread at the next cut); a queued write returns true, and a refusal is the plugin's fault at the cut | `lua_smoke`: a tick's write is not seen from another state after its tick, and is one vsync later; `test.view` reads back its own write; the plugin suites, golden frames |
| **3** | Ticks on a plugin thread (`rood-plugin`): at the cut the game thread applies the queue, publishes the views and hands the tick to the plugin thread, which runs while the game runs its next field; `game` functions and calls into other plugins from it run on the game thread at the next cut, the tick waiting for them | a plugin that spends ~10 ms a tick (under a field) leaves field lateness at 0 where it is late on main (`field_lateness_smoke`'s numbers); a plugin that spends 40 ms is reported as the cause of the lateness it makes (its waits and their total, the warning); `determinism_smoke` and replays identical with a ticking plugin; `lua_smoke`, plugin suites, golden frames |

Step 3's design, as far as it is decided now:

- The join (ruled 2026-12-21, section 4). A fixed pipeline: the tick of cut N runs on the plugin thread during field
  N+1; at cut N+1 the game thread waits for it if it has not finished, applies its queue, publishes the views and starts
  the tick of N+1. The same in fast mode and paced. Up to one field of plugin work per field costs the game nothing; a
  tick longer than that makes the game wait, counted per plugin (its tick cost, the waits and their total), shown in RPC
  `lua {action "api"}` and the plugins' stats and in the dev overlay's plugin list, with a log warning (rate-limited).
- One plugin's state, one thread at a time. The game thread calls into plugins during its field (events it emits, the
  classic HUD's claims, the menus' bridges, settings watchers, frame handlers at the present): such a call into a plugin
  whose tick is running waits for that tick (per plugin, so a slow tick delays only the game's calls into that plugin;
  rood.classic, rood.hud and rood.options have no tick). The plugin thread holds one plugin at a time: a call into another
  plugin from a tick (`rood.emit`, a proxy) is a `game` call, so no two waits can cross. A tick parked waiting for a `game`
  call lets the game thread's calls into its plugin run meanwhile (nested, as a call from a handler is today).
- The Lua host's own lists (handlers, timers, the registry's reads, stores, the log, plugins' stats) get one short lock
  around each change and each copy the game thread takes; never held across a plugin's call.
- A read that misses the view on the plugin thread is a `game` call (it runs at the next cut, and is published from then).

Not changed by W4: plugins' draws (claims, panels, ImGui windows) and `ui_text` go to the renderer as records, as before;
every other entry into Lua (events the game emits, menu actions, evals, frames) runs on the game thread when the game
calls it.

### Step 1 notes (what it changes)

- `lua_api_table.cpp`: the table (section 3's model is `dev_rpc.c`'s `rpc_methods`): `immediate` (the plugin's own
  state, the Lua host's own lists, nothing), `read` (what the game thread writes: game memory, the host's game-side
  state, settings), `write` (what the game thread reads; its result no more than its arguments checked), `game` (the game
  thread only: draws inside the host's draw callbacks, the game's work now such as `combine`, an effect or a selection,
  other plugins' code such as `emit` and registry changes, registrations the game reads during its field such as claims,
  pages and windows, the developer RPC, restarts). `rood.draw.*`, `rood.imgui.*`, `rood.dev.*` and
  `rood.game.workshop_screen.*` are `game` by prefix. When unsure, `game`: it is always correct, only slower from a tick.
  Counts with every capability granted: see the proof.
- Every guarded rood function carries its class and name (`push_cfunction`'s closure: the function, the class, the
  name), set when `open_rood` walks the table it built (`classify_rood`); a function the table lacks is
  `unclassified` and runs as `immediate`. RPC `lua {action "api"}`: every function seen and its class, the unclassified
  ones, the table's entries no state has shown, and each plugin's view.
- `lua_view.cpp`: a plugin's view is the reads its ticks made (function, arguments, results), kept in its own state's
  registry. `view_publish` (at the cut, in `rl::tick` before the `tick` event: `pc_field_plugins`) runs each again in
  the plugin's state; a tick's read is served from it (the same read-only table a second call would give in the vsync;
  a plain table as a copy); a read first made in a tick runs at once and is published from the next cut; one no tick
  asked for in `plugin_view_keep` cuts (60) is let go. Arguments are the key (nil, booleans, numbers, strings, the API's
  read-only tables by identity, plain tables by content); a read with a function or userdata argument is never kept.
  The publish is the host's call (`BUDGET_VIEW`: call-sized, neither a call in the stats nor a fault).
- What a tick sees changes in one case: another plugin's change made earlier in the same tick is seen at the next cut
  (the cut's view, as on the plugin thread). Only `rood.fps_camera` (off by default) and `rood.example` (a game-time
  timer) of the shipped plugins tick.
- For the RPC (W3, section 8): the view here is per plugin, Lua results run in the plugin's state, so it cannot serve
  RPC `read`/`status` as it is; the same publish point (the cut, `pc_field_plugins`) is where a C copy for the RPC's
  getters (`status`, `read` of a published range, the settings getters) would be taken, and then those methods could
  move to `host`. Left for later.
- Proof:
  - `lua_smoke`'s new part: a plugin granted every capability, so its rood has every function: 366 functions, 254
    `game` (153 of them `rood.imgui`, 50 `rood.draw`), 55 `read`, 18 `write`, 39 `immediate`; none unclassified, no
    entry of the table that no state has. `test.view` (a fixture whose tick reads `rood.game.mode/ashley/room/
    first_person`, `rood.registry.kinds` and its own setting): 6 entries, 212 and 219 reads served from its view in two
    runs, 6 misses (each read's first use), 1 read at once after its own change, 178 and 183 publishes in 0.85 and
    1.02 ms (about 5 us a cut); its Lua tests:
    what the tick read equals a read at the same cut (the same `ashley` and `room` tables), a plain table comes as a new
    copy each read, and the tick reads back its own change.
  - `fps_camera_smoke` (the shipped plugin that ticks: `first_person` and its settings from the view, `follow_camera.eye`
    a write), `classic_hud_smoke`, `options_classic_smoke`, `plugins_page_smoke`, `photo_foundation_smoke`,
    `crafting_smoke`, `targeting_smoke`, `ui_menus_smoke`, `lua_imgui_smoke`, golden frames (8 match), ctest 55/55; the
    Windows build with no warnings.
  - The Craftbook's streamed search (`crafting_smoke`: `rood.crafting` steps its planner in the game's Combine screen, a
    host call-in, not a tick, so the view serves none of its reads) against main, two runs each: cold search work 1.40
    and 1.40 s here, 1.34 and 1.41 s on main; longest step 3.6 ms (main 3.6 and 4.0); first rows 0.20 s; faults and
    kills 0 -> 0; the cache answers. A gate run that failed it (a step killed at its 4 ms wall budget having run 154,001
    instructions, the rest of the search lost with it) was the machine, not the view: builds and other suites shared
    its cores.

### Step 2 notes (what it changes)

- `lua_view.cpp`: a `write` made in a tick is queued in the plugin's registry (the function, its name and a copy of its
  arguments: a plain table as it is at the call) and returns `true`. `view_apply_writes`, first at each cut (`rl::tick`,
  before `view_publish`), runs every plugin's queue in the order it was made, so the cut's view and the next tick see
  the writes. A write that raises there is the plugin's fault (`<name> (queued in a tick)`), counted as a raising call
  in a handler was.
- Read-your-writes without an overlay. Each write in the table names the reads it changes, as name prefixes
  (`settings.set`/`reset`: every read, since a setting can change what any read gives; `follow_camera.eye`:
  `rood.follow_camera.`; `camera.set/orbit/move`: `rood.camera.`; `post.set/reset`: `rood.post.`; `ui.hide/show`:
  `rood.ui.`; `input.release`: `rood.input.`; `game.pause/resume`: `rood.game.paused`; `data.patch`: `rood.data.`;
  `effects.*`: none). Such a read after a pending write, or any `game` function, first applies the plugin's queue so
  far (counted as `early`), then runs at once, and every read after it in that tick runs at once. Step 3 runs that call
  on the game thread at the next cut (queue first, then the call), the tick waiting for it: the reads give the same
  values, from that cut. Writing the overlay per pair instead was rejected: each read's answer would have to be
  computed from its write's arguments (a setting's normalised value, the eye view's state), a second implementation of
  every write to keep in step.
- Program order outside the tick too: a plugin whose tick left writes pending and which, before the cut, writes or
  reads one of them from a handler on the game thread (an event, a frame, a menu action) has its queue applied first.
- What a plugin sees change: a tick's write changes the game a field later than before (a tick at cut N: from field N+2, not N+1);
  a write in a tick returns `true` (before: `settings.set` gave the value set, `follow_camera.eye` true or nil and why);
  a refusal is logged at the cut instead of raising in the tick. Only `rood.fps_camera` writes in a tick of the shipped
  plugins (`follow_camera.eye`).
- `rood.fps_camera`'s latency, measured (vsyncs, Zone 9 room 18, the view at his eyes; three trials each):
  the right stick turns the image 1 vsync after it is pressed, before and after (the stick is the host's: the eye
  view's yaw is camera_stick.c's, never the plugin's). What did move was a change of its settings: Always on reached
  the image in 3 vsyncs before and 5 with the queue (its update ran only in the tick, whose write lands at the
  next cut). Its settings now also run its update from `rood.settings.on_change` (the settings' poll, on the game's
  thread, outside the tick: written at once): 3 vsyncs again. Its button already ran the update from its
  `input.action` handler. The tick's write still carries `first_person` (the game's own first-person view), which the
  host's eye view already yields to by itself (`view_suspended`), so a field late there shows nothing.
- RPC `lua {action "api"}`'s views: `queued`, `applied`, `early`, `refused` per plugin.

### Step 3 notes (what it changes)

- `lua_pipeline.cpp`: the plugin thread `rood-plugin` (started at the first tick, one for all plugins). At the cut
  (`pc_lua_tick`) the game thread joins the last cut's tick (waiting if it has not finished), applies the queues,
  publishes the views, collects this cut's work (`tick` handlers and due game-time timers, in the order they ran on the
  game thread before) and hands it over; the plugin thread runs it during the game's next field. The same in fast mode
  and paced: where a tick's writes land never depends on how long it took.
- One thread in a plugin's state at a time: a gate per plugin (`gate_take`/`gate_give`, recursive for its owner). A call
  of the game thread's into a plugin (an event it emits, a frame, a menu action, a settings watcher, an eval, an RPC
  `lua plugins` reply) waits for that plugin's tick of the last cut, so it lands at the same point of the plugin's
  state every run; while the game thread holds another plugin's gate it doesn't wait for a tick (that tick might be
  the one waiting on it), and a tick parked on a game call lets it in.
- Game calls. On the plugin thread a tick runs its own Lua, reads its view, queues its writes, logs and reads the
  clocks (`rood.log`, `rood.warn`, `rood.error`, `rood.clock.game`, `rood.clock.real`); every other rood function (a
  `game` function, a read not in its view, another `immediate` such as `rood.on`, timers, storage, a call into another
  plugin) parks the tick: it lets go of its gate and waits; the game thread runs the call at the next cut (the
  plugin's queue applied first when the call reads what the queue changes), in the plugin's state, with a budget of
  its own, and the tick goes on with its results. So a tick that makes game calls takes one cut per call; the shipped
  plugins' ticks make none.
- `host_lock`: one short lock around the handler and timer lists, the log and the references a call frees later;
  never held across a plugin's call.
- Budgets: the budget clock is the calling thread's CPU time (the tick's, the plugin thread's); a nested call keeps the
  outer call's budget across a thread change (`resume_budget`). Settling plugins (loading, hot reload, revivals) waits
  for a cut with no tick out.
- Visibility: RPC `lua {action "plugins"}` `tick` per plugin (`ticks`, `ms`, `max_ms`, `total_ms`; `waits`, `wait_ms`,
  `wait_max_ms`, `wait_total_ms`: the cuts at which the game waited for it, less the game calls it served meanwhile;
  `game_calls`; `held`, `held_ms`: calls of the game thread's into it during a field that waited for its tick), the
  console's plugin list (Tick: its cost, and "game waited N" in orange) and a log warning naming the plugin (a wait of
  `plugin_wait_warn_ms`, 2 ms, or more; once in 10 s a plugin).
- Proof (`plugin_thread_smoke`, fixture `pc/tests/lua/thread_plugins/test.slow`), paced from the title, 174 fields:
  a 10 ms tick while the game thread does 8 ms of its own each field (`ROOD_TEST_STALL=8:1`): 0 fields over 4 ms late
  (main, the same build otherwise: 161 of 174 over 4 ms, 111 over 20 ms, the latest 58 ms); the game waited 11 times,
  10 ms in all, at the first cuts after a hold, whose cut comes sooner than a field. A 40 ms tick: 168 of 174 fields
  late, the game waited for test.slow at 169 cuts, 6652 ms, and the log named it. Determinism (the save room, fast, 4
  CPU burners, 30 steps of 10 vsyncs): test.slow's trace (the vsync, Ashley's place, its own write read back a cut
  later, the events its game calls made) and the game's state hashes were the same whether its ticks took no time or a
  random 0..30 ms (the game waited 313 and 318 times), 2042 ticks, 68 events from its game calls.
  `determinism_smoke` itself (40 burners, play mode's idle class, two routes) failed alike on main and with step 3 on
  2026-12-21 (the state hash differs from route step 8 to 13): open on main, not this step's. One route took 143 s on
  main and 130 s with step 3 under that load.
- Fixture change: lua_probe's test-harness case reads its tick count after a `t.wait(1)` (a test step's coroutine is
  a call of the game thread's, which no longer sees a tick that has yet to run).
