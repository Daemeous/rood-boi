# PS1 ties

A map of every way the running game is still shaped like a PlayStation. It is for deciding what to
replace next, and in what order.

First written 2026-11-08. Refreshed 2026-12-13 from the code on main (bd1ac9015), its git history and the plans in
`pc/docs/plans/`, by reading (nothing was built or run; the address lint was run). Where an older document disagrees
with the code, the code is trusted and the disagreement is listed in "Where the docs are out of date" at the end.
Anything inferred but not confirmed in code is marked **unconfirmed**. Sizes are rough judgments in agent time:
small (about a day), medium (a few days), large (a week or more), very large (weeks, and it touches most of the game).

Lint counts quoted below are `python3 pc/tools/ps1_address_lint.py` on 2026-12-13 (they equal
`pc/tools/ps1_address_baseline.json`, which may only fall).

## The short version

The game's logic is native x86-64 C and Zig; no MIPS code runs, and nothing lives at a PS1 address any more: the 2 MB
"RAM", the scratchpad, the I/O page, guest pointers, the game-side VRAM array, the CPU rasterizer, GPU packets written
by hand and ordering-table links are all gone (their lint counts are 0). The build needs no original file, no
decompilation build and no MIPS tools.

What is still PS1-shaped is mostly *timing and shape*, not memory:

1. **The game's own frame loop is the clock.** The game still calls `VSync` and the host's per-field work (RPC,
   plugins, window events, pacing, movie and XA ticks, handing the frame to the renderer) runs inside that call on the
   game's thread. The renderer has its own thread by default and the sound driver runs on the audio thread when there
   is a sound device. The world updates every 2 fields (about 30 per second), sometimes 4; everything smoother is the
   host drawing in-between pictures, now including more and more of the classic UI (T2).
2. **Pictures still speak the PS1's texture language.** Textures and palettes are addressed by positions in a
   1024 x 512 16-bit texture space (texture pages, palette rows), even though the store is now the renderer's own.
3. **Loading is immediate.** Files are asked for by name and read when asked for; the game's 32-slot queue remains
   as the place its loads are tracked, and the game polls it each frame (and finds them in).

### Does the game use the disc?

Yes: it reads the player's own copy of the game at run time, because the repository and the built program hold none
of the game's data.

- **What it reads.** By default the disc image (`disks/SLUS-01040.bin`, or the path in `ROOD_DISC`), a raw image of
  2352-byte sectors. Once the game has unpacked that image (`--setup unpack IMAGE FOLDER`, `pc/src/setup_disc.c`, into the
  game's folder), it reads the unpacked files instead and needs no image at all, the movie and the ending's music included.
  An image named by `ROOD_DISC` still comes first. `ROOD_ASSETS=files` reads any extracted tree in `data/`, checked or not
  (`pc/tools/extract_disc.py` makes one); `ROOD_ASSETS=check` reads both and stops on any difference. A first-run setup
  screen over this is planned (`plans/2026-12-11-first-run-setup-design.md`), not built.
- **How files are named.** Every read goes through the asset catalog (`pc/src/asset_catalog.c`, `pc_asset_read`), one
  row per disc file from the committed table `pc/names/disc_files.tsv` (path, kind, first sector, sectors, bytes). Game
  code names files by catalog id (`VS_<FILE>_ASSET`); no game unit names a sector constant (0 `VS_*_LBA`, enforced by
  `asset_catalog_test`).
- **At start-up** the game checks the executable's header, reads the starting values of every data global and the
  text tables from the disc files, and checks each of those files against a committed size and SHA-256
  (`pc/src/import_data.c`). A missing or different disc is an error that names the file. So it must be the retail
  USA disc (SLUS-01040).
- **What is still sector-shaped.** (a) The disc's own data holds sector numbers: a zone's MPD and ZUD tables, a room's
  background texture and layout, an actor's own sequence. The reader turns the first three into spans ("this file, this
  sector in it", `vs_main_FileSpan`) when it reads the zone or room file (`pc_asset_spans`, `asset_catalog.c`), so the
  game never holds them as sectors; an actor's sequence sector, known only when the actor is set up, is turned where it
  is taken (`vs_main_spanOfSector`, `main.c`). The room browser and the studio read their own copies of the files and
  do the same through `room_catalog.c` and `ui/item_names.c`. (b) The executable's model tables (weapons, shapes, textures, sequences)
  count sectors from the first file of their kind (`vs_main_assetAfter`). (c) Reads are whole 2048-byte sectors from
  a file, each read of its own file (two of the game's reads name a file and its companion: each is read from its own),
  and the two streams (the intro movie, the ending's music) are read by sector index as they are needed. There is no
  emulated CD drive.
- **What is still PS1-shaped about loading.** The game's queue's shape: 32 slots, held by handle in the game's state
  (a file is read when it is asked for; the owner chose immediate loads, 2026-12-22, and the polls that waited for a load
  are gone, C8 S7), and the steps those polls stood in, which the loaders still take a call or a field each. The waits no longer sleep: with `load_screen auto` (the default) a load finishes
  as soon as its work is done and NOW LOADING appears only if it is still going after `load_screen_delay` (0.5 s);
  `load_screen always` gives the original picture and waits.

## Summary table

"Feels" is what the player can notice today. Status: **PS1** (fully PS1-shaped), **partly** (a native path exists
next to the PS1 one, or most of it is native), **native**.

| ID | Tie | Player feels | Status | Size to replace | Depends on |
|---|---|---|---|---|---|
| T1 | The game's loop blocks in `VSync`; the host's field work runs inside it | Up to a field of plugin work a field costs the game nothing (plugins tick on their own thread); a longer tick makes the game wait and is named for it; an RPC request that reads or changes the game's state runs at the field step, between fields, as it must; no logic faster than the original | native: the game on its own thread with its own clock (W6), the window's pump on the main thread (W1), the RPC's sockets and its requests that need no game state on the RPC thread (W2, W3), plugins' ticks on the plugin thread against a view published at the field step (W4), the fog on a worker (W5), the renderer and sound on theirs. What stays at the field step does so on purpose: the cut itself (save states, the RPC's `cut` requests, applying plugins' writes) | done | none |
| T2 | Logic runs at 30 or 20 per second; the host draws the in-betweens | 3D, fades, the battle HUD (gauges, words, status and ability icons, emotes, the targeting's rows, leader and marker), dialogue, the Items status view's windows (category icons, STATUS button, stat page, equipment stats, DP / PP gauges), Status's basic stats, status icons and limb labels, Storage's buttons and counts, Loot's capacities, Rename's grid, commands, character box and name box, the Map's controls and compass, and the file menu's sliding panels (drawn at once, no ordering table; coming in and going out) smooth at the display's rate as native records (Status's limb leaders and the target rows' names too); the HUD gauges while a menu is open, Ashley's model in the menus and the puzzle timer still step at 30 or ride the replay | partly (slices 1, 2, 4, 5 done; 3 partly; 6 not started) | large | T1, T8 |
| T3 | Wall-clock time read as PS1 "scanlines" | Done 2026-11-08 | native | done | none |
| T4 | GPU packets and ordering tables | Draw order follows the game's slots | mostly native: no packets in RAM; items are still lowered to GP0 words for the renderer, and the draw order is still a PS1 ordering table (N1, N2 in the remaining-ties plan) | medium (after T8 S6, S9) | T8 |
| T5 | Textures and palettes addressed in a 1024 x 512 16-bit texture space | Texture size, 256-colour limits, palette animation as the original | partly: no game-side array and no CPU rasterizer; the renderer still keeps a 1024 x 512 R16UI picture, and the coordinates remain | large | none |
| T6 | 320 x 224 display area and 4:3 assumptions | Any window shape (`view_aspect`); classic menus hold the screen edges | partly: the viewport record is native, but the GTE squeeze, `pc_gte_anchored`, 2D placement guesses and 4:3 game-side culls remain (`display_4x3` 0 by renaming) | medium | T5 (frame-buffer slice) |
| T7 | The GTE as a global register state machine | Nothing directly | native | done | none |
| T8 | 2D, text and effects drawn as classic draw items | Original look, magnified; some screens step at 30 | partly | very large | T2, T5 |
| T9 | Disc reads | Loads finish as soon as their work is done, game events no longer wait two fields a file; needs the player's disc (image or extracted) | native: files by name, each read of its own file, read when asked for | done | none |
| T10 | Overlays | Nothing directly | native: overlay files are native modules, each started by its loader (its statics restart at the open, not at a read) | done | none |
| T11 | The build tied to the original binaries | Nothing directly | native: the build reads no original file (2026-12-06) | done | none |
| T12 | A fixed game heap (original capacity), arenas and game stack at fixed addresses | Hard memory limit of the original: gone, the heap grows | mostly: the heap grows from the original's capacity in a 256 MB reservation; default addresses with a fallback when taken; `animationTableToken` left (T17) | small | none |
| T13 | 4-byte "guest pointers" and PS1-layout structs | Nothing directly | native: guest pointers 0; `byte_offset_access` 0 | none | none |
| T14 | The 1 KB scratchpad as shared memory | Nothing directly | native | done | none |
| T15 | Globals at PS1 addresses; address-named code; raw memory in Zig | Nothing directly | native: PS1 addresses 0, `unnamed_symbol` 0 (2026-12-21), `zig_raw_memory` 0; a few record fields still named by offset | small | none |
| T16 | The SDK/BIOS layer | Nothing directly | partly: only the sound driver's library and timer calls are left (`sdk_bios_entry` 50) | medium | T18 |
| T17 | Save states, rewind and tools depend on the memory layout | Save states valid for one build only | partly: regions by name, most states resume without the saved stack | large | T12 |
| T18 | Sound: chip registers and a software SPU | The original's instruments and reverb | partly (native sample banks, WAV instrument overrides; deferred to the end) | large | none |
| T19 | CD-XA audio | Nothing directly (optional WAV replacements) | native: no drive and no sector clock; the ending's music is decoded as the sound needs it (the movie's sound is T21's) | done | none |
| T20 | The controller as a pad read once per field | Analog walking; menus and targeting digital; the camera stick turns the picture 1 vsync after it moves | partly: native pad snapshot, host sticks; T1 no longer stands in the way of latency (the game's own pad-to-picture latency is not measured) | small | none |
| T21 | Movies | The original video quality | native: host decoder and presenter; the stream is a timeline in the game's time, frames read by index when due; no drive, ring or retry | done | none |
| T22 | Memory-card saves | Saves are JSON files with a room picture; no card step | native (cards only for import and export); residue: list pictures placed in the texture space, tests fed card images | done (residue in T5, N7) | none |
| T23 | Threading | As T1 | native: game thread (its waits all on the game's clock and its hand-offs), window thread (the main thread), RPC, plugin, fog, renderer and audio threads | done (with T1) | none |
| T24 | Effects, weather and the sky built as screen-space draw items | Effects and weather move with a free camera and between game frames; the sky dome turns with the game's view only | mostly native: plugins' particles and fades done; the sky dome, trails, effect sorting by the game camera, the weather cull, platform shadows and GI's texture-space reads left | medium | T4, T8 |

## T1. The game's loop blocks in `VSync`; the host runs inside it

**What it is.** The game loops forever and calls `VSync(n)` to wait for the next vertical blank. On the PC, `VSync`
does not wait: `pc_vblank_wait` (`pc/src/boot_sdk.c`) enters the host's field step through `pc_vsync_boundary`
(`pc/src/snapshot.c`), where a save state cuts the stack, and returns to the game afterwards. The field step is a list
of named steps (`pc_field_begin`, `_rpc`, `_reload`, `_fog`, `_plugins`, `_charge_skip`, window events and pacing,
`_media`, `_present`; `pc/src/boot_runtime.c`, `pc_tick` lists them in order). The game runs on its own stack and its
own thread (`pc/src/host_thread.c`): the process's main thread is the window thread, which pumps the window system's
events into a queue the field's window step drains and runs SDL's window calls. The RPC's socket work (accepting,
reading, auth, writing replies) runs on an RPC thread (`pc/src/rpc_transport.c`). The table `rpc_methods`
(`pc/src/dev_rpc.c`; RPC `methods` lists it) marks each method `cut` or `host`: a `cut` request (138 of 140: anything that
reads or changes the game's state, the renderer's or settings the game reads) is queued to the field's RPC step and handled
there; a `host` request (`methods`, `symbols`) is answered on the RPC thread. The interactive fog's steps start at the
field step and run on a worker (`rood-fog`) while the game runs its next field (`pc/src/fog_sim.cpp`). Plugins' ticks
(their `tick` handlers and game-time timers) run on the plugin thread (`rood-plugin`, `pc/src/lua/lua_pipeline.cpp`)
while the game runs its next field, against a view of the game published at the field step; their writes are queued and
applied at the next field step, and anything else a tick asks of the game runs on the game thread there.

The game's time is a clock of its own (`pc/src/game_clock.c`), and it is the only place the game's thread waits: each
field's pace to its 59.94 Hz deadline and, while the game is held (paused by the RPC, the window without the focus, a
photo mode pause), the wait between the held redraws, which an RPC request ends at once. A held game has no fields: the
schedule stops and starts again with the next field. RPC `present_stats` `field_start_late_ms` and ROOD_PERF's frame
work come from it. The field's rate is data, not a TV constant (`pc/assets/game/clock.txt` `field_rate`, 59.94: a game
step of 2 fields is 29.97 a second, owner decision D3, 2026-12-26); the presenters' pacing reads it from the clock too.

**Player feels.** Game logic and the host's field work run one after the other. The renderer no longer does (it has
its own thread), with a sound device neither does the sound driver, and the window system's event pump runs on the
window thread (a compositor round trip or a dragged title bar no longer holds the game) and the RPC's sockets on the
RPC thread (a tool that stops reading its replies no longer stops the game, nor does a slow request that needs no game
state), and the fog's simulation on its worker (its picture follows the characters a field later), so a heavy frame of
lighting or fog no longer delays the game. A plugin's tick runs beside the game's next field: up to a field of it costs
the game nothing; a longer one makes the game wait at the next field step (the pipeline is fixed, so where its writes
land never depends on its speed), and the plugin is named for it (RPC `lua plugins` `tick`, the console's plugin list,
a log warning). An RPC request that reads or changes the game's state still runs at the field step, between two fields,
which is where such a request belongs. Nothing can make the game's logic run faster than the original's rate.

**Status.** Native (2026-12-21). `render_thread` 2 (async, `pc/src/render_thread.c`) is the default since 2026-11-29; 1
runs lockstep, 0 puts the renderer back on the game's thread. The game still calls `VSync` once a field: that is the cut,
and what runs there (save states, the RPC's `cut` requests, applying plugins' writes and publishing their view, handing
work to the other threads) is the work that has to happen between two fields.

**To replace.** Done. Plan: `plans/2026-12-20-t1-host-off-the-game-thread.md` (W1 to W6 all done 2026-12-21); the
renderer's: `plans/2026-11-12-t1-renderer-thread.md` (done). Possible later: the RPC's getters served from a view like the
plugins' (section 8 of the plan), so they could leave the field step too.

**Depends on.** T23 (it is the same work).

## T2. Logic rate, and what the host fills in

**What it is.** The game advances its world once per game frame, every 2 vsyncs normally, 4 in some scenes
(`vs_gametime_tickspeed`). The host presents once or more per vsync and always draws
in-between pictures from the previous and current game frames. Two pacings (`present_pacing`): classic (0) sleeps to
59.94 Hz deadlines and places in-betweens at fixed fractions; display (1, the default since 2026-11-26) follows the
display's own vblank (`present_pace.c`), so 90 Hz, 144 Hz and variable-rate displays get evenly timed images. The rate
(`present_rate`) is the display's unless the player caps it. Display pacing holds
vertical sync on (the Options row says so); classic pacing makes the setting live again.

The classic UI is moving to the display's rate by *records*: the game publishes what a piece of UI is doing (a fade
level, a slide from here to there, a gauge's value) and the renderer draws it at each image's own moment
(`compose_frame` / `draw_present_ui` in `pc/src/gpu_hw.c`). Plan: `plans/2026-12-06-t2-native-ui.md`.

**Player feels.** Smooth at the display's rate: characters, weapons, props, shadows, particles, the camera; every
screen fade (title, soft reset, Game Over, file menu, battle transitions, the credits' skip; since 2026-12-13 the
renderer reads none of them off the game's quads); the battle gauges, Ashley's figure, damage digits, MISS and the
combat words; dialogue boxes and bubbles (both looks, original and vector: their zoom, close and the text's fade); the menu hand, the menu rows' slide, command title and list scroll; the
title menu and its items; the modern menus; the logos, the credits' backdrop and Game Over's choices as they fade
(slice 4: the present-time pass); status, emote and ability icons; the targeting markers; the menus' windows; the
gauges under a menu (46a8d49ac); the menu background's fade (a published level, drawn at each image's step);
texture animation and vertex morphs (evaluated at the image's moment). Still stepping at the game's rate: the map rooms
and the minimap (driven from Lua in `rood.classic`); effect patches; and cuts the renderer
still infers from the picture.

**Evidence.** `pc/src/boot_window.c` (`pc_present_pacing`, `display_rate`, `present_display_images`,
`pc_window_present_rate`); `pc/src/gpu_hw.c` (`pc_hw_interpolate`, `pc_present_rate`, `replay_frame`, `compose_frame`);
`pc/src/project_settings.cpp` (`pc_present_ui_record_on`); `pc/tests/present_pacing_smoke.py`,
`screen_fade_smoke.py`, `title_fade_smoke.py`.

**Status.** Partly native. Slices 1 (screen fades), 2 (battle HUD), 4 (tint ramps: 4a to 4d, 2026-12-13) and 5
(markers, 2026-12-17) done; slice 3 (windows and glides) partly; slice 6 (deleting the bridges: the phase lists,
`phase_pick`, `present_path.h`, `ui_phases`) done 2026-12-23. The stepping pieces above are the plan's remaining work
(`plans/2026-12-22-off-the-ps1-remaining.md`, lane B).

**To replace.** The rest of slices 3 to 6. A higher *simulation* rate is a different, much larger job: the game's logic
counts ticks (animation, AI, timers).

**Depends on.** T1 (presenting fully apart from the game's loop), T8 (what is drawn as classic items).

## T3. Wall-clock time read as PS1 scanlines

**Done 2026-11-08.** The game's elapsed-scanline read (`VSync(1)`, `vs_core_elapsedFrameCounterTicks`) is a fixed step
per read from each vblank (`work_ticks_now` in `pc/src/boot_runtime.c`), never the host's clock, so how much the AI does
in a frame does not depend on the machine. A load's skipped wait restarts the count as the vblank would have
(`pc_work_ticks_new_field`).

**Units (2026-12-26, C11).** The count is the field's work counter in work ticks, not NTSC lines: a named step per read
(8) and a named budget per field (262), both game logic (the AI's choices and random steps hang on them). The credits'
decoder's share is named (`creditsDecodeBudgetTicks`, ENDING D4.c). The title's busy wait for the beam to pass line 248
(TITLE 22C.c `_initTitleScreen`) is gone: there is no beam, and the title uses none of the counter's values.

## T4. GPU packets and ordering tables

**What it was.** The game built PS1 GPU packets in RAM, linked them into ordering tables and the host walked them.

**What it is now.** The frame is typed draw items (`pc/src/draw_items.c`) placed in the frame's tables by slot; a table
holds no packets and no links (`pc_frame_table_clear` / `pc_frame_table_draw` in `pc/src/boot_sdk.c`;
`pc_frame_table_check` is the tripwire for a packet written into one). Texture moves are copy items (`pc_frame_move`).
The room, characters, weapons, props and shadows are native meshes; effects are world-space items (T24).

**Status.** Mostly native. `gpu_packet_writes` 0, `ordering_table` 0, `lift_bridge` 0, `item_lowering` 0, but one PS1 shape stays
under another name (`plans/2026-12-22-off-the-ps1-remaining.md`, N2; N1, the items lowered to GP0 words and decoded again, went with
B9 and B12: an item is drawn, compared and hashed from its fields):
- **N2.** The draw order is still a 0x822-slot double-buffered ordering table in the heap (`battle_exec.zig`), with
  marker packets, slot-indexed photo-mode layers, and painter-order defaults; it is saved in states. The lint reads 0
  because the names changed. It becomes layer keys after T8 S9.

**Also left over.** The renderer still receives classic 2D items in the PS1's own terms (texture page, palette row,
semi-transparency mode) through the draw walk (`pc_draw_table`) and its command records (`pc/src/hw_cmd.c`); that is T5's and T8's
shape, not a packet tie. Plan: `plans/2026-11-12-t4-survey.md`.

## T5. Textures and palettes in a 1024 x 512 texture space

**What it is.** The game uploads textures and palettes to positions in a 1024 x 512 16-bit space
(`pc_texture_upload(RECT, pixels)`, which replaced `LoadImage`), animates palettes by rewriting palette rows, and names
in every draw which texture page and palette row to sample. The store behind those positions is the renderer's texture
provider (packed texture words in layers); the game-side array was deleted 2026-11-29 and the renderer's backing
VRAM image 2026-12-07. Not gone: the Vulkan image still holds a 1024 x 512 R16UI picture in rows 0 to 511
(`vk_hw.h`), read by `texel_at` and three more decoders; render targets are 1024·s x 512·s; `present_vram` presents
from it; and CPU mirrors remain (`hw_calls.c`,
`emissive.cpp`, `engine_reload.c`). The CPU rasterizer is gone. Screens that sample the drawn frame (menu cross-fades, the map's
darkening, the opening's dissolves) read the renderer's drawn frame (`pc_frame_read`), not a copy kept in VRAM.

**Player feels.** Texture resolution and 256-colour palette limits are the original's; palette flicker and swaps work as
the original's. Material maps are keyed by the texels under a texture's box (`pc/docs/Materials.md`).

**Evidence.** `pc/src/boot_sdk.c` (`pc_texture_upload`, `pc_vram_read`, `pc_frame_read`), `pc/src/boot_runtime.c`
(`pc_vram_transfer`), `pc/src/gpu_hw.c`, the texture provider. Lint: `vram_direct`, `vram_pointer`, `vram_sdk_calls`,
`vram_frame_readers`, `cpu_raster`, `stale_area`, `vram_reader`, `vram_readback` all 0. The addressing is counted (2026-12-22):
`texture_space_calls` 129, `texture_space_words` 2,916, `texture_window` 11 (by subsystem in the plan below).

**Status.** Partly native: native storage, PS1 addressing. Every rectangle of the space has a named owner (slice 2); the palette rows
(the bank's 14 slots and the slots past it) are palette objects with versions of their own, set one by one when their colours change (slice 3).

**To replace.** Large. Textures and palettes as assets named by id (decoded once, palette animation as data), so that
draws and native meshes name an asset rather than a texture page and palette row. Plan: `plans/2026-12-22-t5-texture-space.md`
(ten slices; earlier: `plans/2026-11-17-vram.md`, `plans/2026-11-27-native-renderer.md`).

**Remaining tie (frame-buffer slice).** The game aliases frame-buffer regions instead of naming what it means: a draw named
`SAVE_1` is the right half of `FRAME_0` while the buffers are 640 wide, and the title's frames overlap the same way. The frames also keep the PS1's
positions in the renderer's target, which reaches from (0, 0) to the live frames' far corner. The game should name the picture it
draws into; then the frames could be packed.

**Depends on.** Nothing first. T5 comes before T8 S9 (the classic 2D items then name assets instead of texture pages
and palette rows).

## T6. Display area and 4:3 assumptions

**What it is.** The game still sets a 320 x 224 display area and projects and culls in that screen space. Widescreen is
one viewport record (`pc/src/view.h`, `view.c`): how much the projection is narrowed about the centre, from which the
squeeze, the culling margin and the layout width derive. Each 2D piece is placed by a viewport layer
(`pc_view_layer`: world, projected, menu left/right/centre, minimap, cover image, ...) instead of anchoring hints.

**Player feels.** The picture takes the window's shape at any aspect (`view_aspect`: auto, 4:3, 16:9, 21:9 or a ratio),
sharp across its width (`view_square`). Classic menus always hold their screen edges at any aspect (the `menu_edges`
setting was removed 2026-12-12). Tall windows below 4:3 get bars.

**Status.** Partly native. `display_4x3` 0 (was 468 on 2026-12-05; the flag, the 3/4 squeeze, the 54-pixel margin and the
`PC_ANCHOR_*` / `PC_MENU_EDGE*` hints are gone), but the count is 0 partly because the mechanism was renamed
(`ps1_address_lint.py`). Still present: the GTE squeeze (`PsyX_GTE.cpp`) and its projection hash log; `pc_gte_anchored`
(40 hits in 15 files); the 2D placement guesses (`gpu_hw.c`, `side_paint`); the menu edge heuristics (`menu_edges.h`);
and 4:3 culls and clamps in the game. `PC_LAYER_PROJECTED` and `PC_ITEM_SCREEN` exist already, so V3 and parts of V7
are partly done. Plan: `plans/2026-12-05-t6-display.md`; remaining work in `plans/2026-12-22-off-the-ps1-remaining.md`.

**To replace.** Medium: the display area as data the game hands over rather than the picture's size (V5 in the plan),
the movie's fit rule (V6). Whether anything the game culls to its own screen still pops at the edge of a very wide view
is **unconfirmed**.

**Depends on.** T5 (the frame-buffer positions the display area names).

## T7. The GTE as a global register machine (done)

**What it was.** The PS1's 3D coprocessor ran as a software library (PsyCross's GTE, MIT) on one global register set.

**What it is now.** No shared register state. The arithmetic is still PsyCross's, bit for bit, behind explicit inputs
and outputs: value functions (`pc/src/gte_value_core.h`, `gte_value.h`, `game/common/gte.zig`), a frame view
(`vs_frame_view`), a projection record set by `SetGeomOffset` / `SetGeomScreen`, and per-call scratch register sets for
the routines that still work the registers.

**Evidence.** `pc/third_party/psycross/ROOD-NOTES.md`; `pc/tests/gte_value_probe.c`.

**Status.** Native.

## T8. 2D, text and effects as classic draw items

**What it is.** The classic HUD, menus, text and loading screens are drawn by the game's own code as typed 2D items from
texture-space sprites and glyphs. Host layers sit on top: `ui_text.c` (glyphs from fonts), `ui_bubbles.c`,
`button_prompts.c`, `ui_upscale.c`, the display-rate records of T2, and the modern menus and HUD (`pc/src/ui`,
`pc/src/hud`, off by default: `ui_menus` 0). With the modern UI off, the game's sprites and layout are kept on purpose;
typography is upgraded.

**Player feels.** The original look, magnified, with sharper text. Parts that are not yet records step at the game's rate
(see T2).

**Evidence.** `pc/src/ui_text.c`, `pc/src/ui_upscale.c`, `pc/src/hud/`. What is still PS1-shaped: the items lowered to
GP0 words (N1, T4); the 2D in-betweens replayed from the game's recorded frame (`gpu_hw.c`); records captured from
items (`pc_ui_cell` texture page and palette row); text found by sniffing texels (`ui_text.c`); the immediate DrawPrim
path (77 `vs_now_*` calls, `gim_text.cpp`); `rood.classic` re-emitting packets behind a parity gate; MENUF's palette
pulses (`3B8.c`); the puzzle timer; SCREFF2 (`0.c`); and the Map's scanline spans (`map_view.c`,
`draw_area_map_screen.zig`). (The `pc/src/ui/*_bridge.c` files are the modern menus', not this row's.)

**Status.** Partly native.

**To replace.** Very large, by screen: each screen's pieces become records the renderer draws (T2's slices), naming
textures as assets (T5).

**Depends on.** T2, T5.

## T9. Disc reads

**What it is.** See "Does the game use the disc?" above for the plain answer. In code: the game holds a read as a handle
(`vs_main_DiscRead`: its pool slot and the slot's generation), and a slot is `{asset, sector in the file, size}`;
`pc_asset_read(asset, sector, size, dest)` is the one reader. No overlay file is read (T10: its module is opened; the
queue refuses such a read by name), and the main menu's background is a read of its own file
(`vs_main_loadMenuBackground`). A read is in when it is queued, so the game no longer asks whether it is: its polls are
gone (the sound bank still asks `vs_main_cdSlotDispatched`, for the sound chip's transfer); the steps they took stay. A read never runs on past its file's last sector (the reader stops the game with the file's name); the one read
the original made across two files laid out together (the memory card screen's data and its text) reads each file by
name. A full queue stops the game with a named error. Streams are read by asset and sector index (`pc_asset_stream_sector`).

**Player feels.** Room, menu and game-start loads finish as soon as the work is done, with NOW LOADING only after 0.5 s
(`load_screen auto`). A file is in the moment the game asks for it, so what waited on loads (menus opening, effects,
spawns) comes two fields a file sooner. Needs the player's disc image or the extracted tree.

**Evidence.** `pc/src/asset_catalog.c`; `pc/names/disc_files.tsv`; `pc/src/game/SLUS_010.40/main.c` (`_cdQueue[32]`,
`_readSlot`, `vs_main_spanOfSector`, `vs_main_assetAfter`, `vs_main_loadMenuBackground`; `pc_asset_spans`); `pc/src/project_settings.cpp`
(`load_screen`, `load_screen_delay`); `pc/tests/asset_catalog_test.py`.

**Status.** Mostly native (plan `plans/2026-11-29-t9-disc-assets.md`, steps 1 to 7 slice b and the disc-sector reads,
2026-12-06; 2026-12-22: no read across files, no dead error state, a named error for a full queue, the latency no longer a
setting). Native (2026-12-22): the owner chose immediate loads (D2 in `plans/2026-12-22-off-the-ps1-remaining.md`), so
a file is read when it is asked for; the queue's passes, its line, the Reading, Enqueued and Loaded states, the
charge-skip pump's early read and the game's polls of its reads (C8 S7) are gone; the slots are held by handle (C8 S4).
Left: the steps the polls stood in (kept by D2: removing them changes the frame steps). The disc's own records of files are spans by the
time the game reads them (C8 S6); the executable's model tables still count sectors from a first file
(`vs_main_assetAfter`), for the named records of N4.

**To replace.** Nothing for this row.

**Depends on.** Nothing.

## T10. Overlays

**What it is.** The original swapped program files (the title, the main menu, the submenus, BATTLE, ENDING, the effect
plug-ins) into fixed RAM slots. Here all their code and data are linked into the program. Each overlay file is a row of
the generated module table (`pc/src/overlay_module.h`, `overlay_modules.c`: name, file, kind, its `.data` / `.bss`
bounds). Each overlay's loader opens it where the original's read of it was done (`vs_main_openOverlay`: the program
loads, the menus, the effect plug-ins, the main menu's restart after a spell's package), and the open restarts its
statics, as reloading the file did on the PS1. No overlay file is read and there are no RAM slots: the main menu's
background is read into a buffer of the program, and EFFPURGE's and SCREFF2's loads (code linked natively, no module
of their own) read nothing and end at their next step.
Entry is a phase loop in `vs_main_exec` (`_runTitle`, `_runGame`, `_runReset`, ...); leaving a phase from deep inside
the program is a `__builtin_longjmp` to the loop, from four sites in `main.c`: `_enterPhase` and three direct jumps, which
defer `_enterPhase`'s resets rather than skip them.

**Player feels.** Nothing directly; menus and effects start fresh each time they open, as the original's did.

**Status.** Native (2026-12-22; plan `plans/2026-11-29-t10-overlays.md`, steps 1 to 5 and the step 6 decision). The
restart is the module's open, called by name by its loader, no longer a side effect of the queue reading its file. It
comes when the loader takes the load (a pass after the read): the same frame-by-frame game (`build_compare --states`,
casts and menus against the build before), `snapshot_equivalence` and the resume suites. The long jump out of a phase
stays: it is the program's own control flow, and routing the three direct jumps through `_enterPhase` would change
behaviour (`plans/2026-12-22-off-the-ps1-remaining.md`).

**To replace.** Nothing.

**Depends on.** Nothing.

## T11. The build and the original binaries (done 2026-12-06)

**What it was.** The build linked the decompilation's MIPS symbol maps, read the original executable and overlay files
to generate tables and embed the game's initial data, and needed the decompilation's own build (splat, Docker, the 1996
compilers).

**What it is now.** A fresh clone builds with a C compiler and Zig. The facts the build needs about the original's code
are committed tables under `pc/names/` (`symbols_ps1.tsv`, `function_tables.tsv`, `segments_ps1.tsv`,
`plg_duplicates.tsv`, `disc_files.tsv`, `string_assets.tsv`, `string_headers/`, `import_*.tsv`): names, addresses, sizes,
sectors and digests, no game data. The game's data comes from the player's disc at start-up (`pc/src/import_data.c`:
every data global's starting values and the text tables, each source file checked against its committed SHA-256, and the
72 bytes of the sound driver's LFO table). The decompilation's pipeline (`Makefile`, `config/`, splat, the Docker
compilers) is removed from the repository; `pc/tools/export_ps1_symbols.py --decomp DIR` regenerates the tables from a
decompilation checkout.

**Evidence.** `pc/tests/ps1_inputs_baseline.json` (the census `pc/tools/ps1_inputs.py`): 0 reads of `data/`, `build/`,
`config/`, `disks/`, 0 Docker or MIPS tool launches; what the build still reads outside `pc/` and `game/` is the SDK
headers in `include/` and the string encoder in `tools/etc`. `pc/tests/function_tables_check.py`,
`string_headers_check.py` and `import_tables_check.py` check the committed tables against the player's files.

**Left over.** One optional build step reads the disc: `build_boot.py` runs `pc/tools/gim_text_pack.py --generate`, which
writes the text packs of the opening quote and NOW LOADING from the player's files into `pc/build/gim_text` (never
committed); without it those two stay pictures. Plan: `plans/2026-12-06-t11-build-off-ps1.md` (P0 to P7 done).

## T12. A fixed heap, arenas and a stack at fixed addresses

**What it is.** No PS1 memory is left: the 2 MB RAM block went in S9 step 6 (2026-11-22), the sound chip's registers are a
native array (`pc_spu_regs`, `pc/src/game/include/hw.h`), and every data global is a native object. The game heap
starts at the original's capacity (0xF2000, about 968 KB, `vs_main_initHeap` in `main.c`) and grows when a request does
not fit (`_growHeap`: past its end by a step, inside a 256 MB reservation of its own; a log line, the RPC `heap`), so
until the original would have run out it hands out the same blocks in the same order. The capacity is game state
(`vs_main_heapCapacity`): a save state's header records it, a rewind puts it back, and `vs_main_initHeap` (boot, soft
reset, INITBTL's start of play, the ending's credits) starts it over at the original's. The game's own out-of-memory
handling stays for a request past the reservation (logged). Beside it: a port arena in its own mapping, and a 64 MB
game stack. They are mapped at default addresses (`ROOD_HEAP_DEFAULT`, `ROOD_PORT_DEFAULT`,
`ROOD_STACK_BASE` in `pc/src/psx_types.h`; `pc/src/boot_runtime.c`) so a state on the saved stack resumes in a new
process; field and battle states resume at addresses the system picks (C6). If a default
address is taken, the system places that mapping and the game boots and plays (`address_taken_smoke`), on Linux and on
Windows. The port arena is 256 KB with a 1 KB object cap (`port_arena.zig`). One identity is a pointer truncated to 32
bits (`animationTableToken`, MAINMENU `224.c`); the sequencer's `sequenceBase` (`25AC.c`) is a pointer.

**Player feels.** Nothing of the original's memory budget: a load the PS1's heap could not hold grows the heap instead
(the Ashley tab's model and the Bestiary viewer no longer refuse with "no heap" in a full heap, `heap_growth_smoke`).

**Status.** Mostly native (C1 to C3 of `plans/2026-12-22-off-the-ps1-remaining.md`, 2026-12-22).

**To replace.** What is left: the default addresses that a save state's stack form needs, and `animationTableToken`
(T17: C6, C7, C9).

**Depends on.** Nothing (T17's address-free states come after it).

## T13. Four-byte guest pointers and PS1-layout structs

**What it was.** Structs kept the PS1's 4-byte pointers (`psx_ptr`, `psx_get` / `psx_set`) so loaded data stayed valid
on a 64-bit build.

**What it is now.** Pointers are native; `psx_ptr` no longer exists. PS1 layouts remain only for data read from disc
files, checked by `PSX_ASSERT_SIZE` / `PSX_ASSERT_OFFSET` (`pc/src/psx_types.h`, `psx_sdk_layout.c`). Saves no longer
use the PS1 layout (T22).

**Status.** Native. `guest_pointer_field` 0, `guest_pointer_access` 0, `address_as_integer` 0, `byte_offset_access` 0.

**To replace.** Nothing.

## T14. The scratchpad as shared game memory

The PS1 shared 1 KB of fast memory among drawing, camera, actor movement and geometry routines. The PC gives each use
its own record or local: view and submission cursors, camera and text-box temporaries, the minimap, the area-target scan,
the map menu, the screen warp, the targeting sphere, and the movement, navigation, transform and collision workspaces.

**Status.** Native. `scratchpad`, `pad_offset`, `pad_block_offset` and `pad_overlay` are 0.

## T15. Address names and raw memory in Zig

**What it is.** No global is placed at a PS1 address any more: the last build's import list
(`pc/build/boot64/lp64_imports.json`, 910 data imports) has 0 pinned and `imports.ld` is empty. Every symbol is
named: `unnamed_symbol` 0 (e523ff693, from 699 in early December), `unnamed_field` 0, and no Zig reaches memory by raw
address or offset, `zig_raw_memory` 0. A few record fields are still named by their offset (the zone's
`reserved48` to `reserved54`, `vs_field_finishRoomLoad.zig`). Battle logic is Zig: 1827 `.zig` files under
`game/`, 51 subsystems in `game/ownership.toml`, each function keyed by its PS1 address (a naming fact checked against
the committed symbol table, not a runtime tie).

**Player feels.** Nothing directly.

**Status.** Native: addresses gone, raw accesses gone, symbols named. `ps1_address` 0, `ram_reference` 0.

**To replace.** Small: the offset-named fields, by meaning (`pc/names/fields.tsv`).

## T16. The SDK and BIOS layer

**What it is.** The game's calls to Sony's libraries and the BIOS are served natively. Graphics, pad, CD and card calls are
gone from game code (their families became T4, T20, T9, T22). What is left is the sound driver's side (`sdk_bios_entry`
50, all of them): the `Spu*` calls, the root counter that clocks the sequencer (`SetRCnt`, `StartRCnt`, `GetRCnt`,
`StopRCnt`), its event (`OpenEvent`, `EnableEvent`, `DisableEvent`, `CloseEvent`) and `CdMix`, in
`pc/src/game/SLUS_010.40/25AC.c`, `main.c` and TITLE, served by `pc/src/audio_libspu.c` and `pc/src/boot_sdk.c`. The
headers are wider than sound: `libapi.h` and `libetc.h` are included by about 35 files for their types and pad bits;
only `libspu.h`, `libsnd.h` and libcd's `CdlATV` go with this row. No
`INCLUDE_ASM` marker is left in `pc/src/game`. Anything not covered stops with `pc_unimplemented` and a message
(`pc/docs/Unimplemented_Paths.md`).

**Player feels.** Nothing directly.

**Status.** Partly native.

**To replace.** Medium: with T18 (the sound driver's own clock and voice model).

**Depends on.** T18.

## T17. Save states, rewind and tools depend on the memory layout

**What it is.** Save states, rewind, the state diff and the RPC treat the game's state as its native statics, its heap and
port arena and the texture memory (as cells), plus, for some states, the game's call stack. Since 2026-12-08 regions are
saved by name, heap links as block ids, and field and battle states resume at the phase loop without the saved stack
(format 35, `pc/src/snapshot.c`); states taken elsewhere still carry the stack. The game image is pinned at
0x18000000 and linked without PIE (`build_boot.py`) so code addresses in a state match. Since 2026-12-23 (C6, format 39)
a field or effects state resumes with its heap, port arena and stack where the system places them, by default
(`snapshot_equivalence` at every checkpoint, `snapshot_census_smoke`: no raw pointer into them is left); the heap is
saved by its used extent and its digest is of those bytes. Since 2026-12-26 (C7) the tools and tests name the state
they read and write (RPC `field`, `symbol_info`, `heap`, `items {kind}`), the port arena too (`rood_port_base->header`,
since C7b); no method takes an address (C7b deleted `raw`), and `ps1_address_lint`'s `tool_address_read` is 0 outside the
layout table's test.

**Player feels.** Save states (not game saves) are valid for one build of the game's code only; a different build refuses
them and says why.

**Evidence.** `pc/src/snapshot.c`, `snapshot_*.h`, `state_rewind.c`, `state_diff.c`, `pc/tools/snapshot_layout.py`.

**Status.** Partly native.

**To replace.** Large: owned state with a serialization format of its own (as T22 did for game saves), so a state outlives
a build.

**Depends on.** T12.

## T18. Sound: register writes and a software SPU

**What it is.** The game's own sound driver (the original sequencer, compiled natively) writes voice registers into
`pc_spu_regs` and uploads samples (PS1 ADPCM) into a 512 KB sound memory; a software SPU (`pc/third_party/psycross-audio`,
reverb and noise rewritten clean-room) renders them. With a sound device, the audio thread runs the driver's 240 Hz tick,
the register sync and the render (`pc/src/audio_output.c`), sharing state with the game thread through one lock
(`pc_sound_lock`). Without a device (tests, recordings) sound is clocked by the game's fields. Both clocks tick the
driver at 239.76 Hz (four ticks a field, `audio_output.c`), the device's thread included.

**Player feels.** The original's instruments, reverb and sequencing; a long game frame no longer stalls the sound.

**Evidence.** `pc/src/audio_libspu.c`, `sound_stream.c`, `audio_spu.cpp`, `audio_output.c`, `pc/src/game/include/hw.h`.

**Status.** Partly native. Sample banks are parsed and uploaded by the host (T18a B1); a plugin WAV can replace a bank
instrument by name (B4); cutscene and long-effect streams go through the same SPU memory (B5). The modern audio engine
(keep the sequencer, native voices, new reverb) is deliberately left to the end. Plan:
`plans/2026-12-06-t19-t18a-native-audio.md`.

**To replace.** Large: a mixer project; the driver is original code that drives the chip directly.

## T19. CD-XA audio

**What it is.** The intro movie's sound (inside `MOV/TITLE.STR`) and the ending's music (`ENDING/ENDING.XA`) are XA ADPCM
sectors; nothing else on the disc is XA, and CD audio tracks are unused. There is no drive: `pc/src/xa_audio.c` reads the
ending's file by asset (`vs_main_streamXa(VS_ENDING_XA_ASSET, volume)`) and decodes its sectors as the sound needs them:
before each audio slice, until the SPU's CD input holds the slice (`pc_xa_stream_fill`, on the audio thread with a device,
else in the field's slices), so the music plays at its own sample rate. The movie's sound comes from `movie.c`. Both decode
natively, apply the game's CD attenuation and feed the SPU's CD input.

**Player feels.** Nothing directly. Optional replacements: `audio/ENDING.XA.wav` or `audio/TITLE.STR.wav` in a plugin
folder (`xa_replace`, default on), played at the stream's position.

**Evidence.** `pc/src/xa_audio.c`, `pc/src/movie.c`, `pc/tests/xa_clock_smoke.py`.

**Status.** Native (2026-12-22). The drive's sector clock is gone: it fed the ending's sectors at 75 a second, but every
sector of `ENDING.XA` is the music's (2016 frames at 37.8 kHz, 18.75 sectors a second of music), so it pushed four times the
music's rate and the CD input grew by about 3 s of sound a second (a 233 MB backlog by the end of the stream); the queue
played at the sample rate all the same, so the music's timing was its own already. Decoded as needed, the recorded ending
is sample for sample the same (`cmp` of the recorded output over the ending's first 10 s). The CD mixer's four attenuation bytes are the
game's own mix settings (`CdMix`), not a tie. Proof: `xa_clock_smoke` (no underrun through a 300 ms stall, the CD input under
4096 frames), `xa_replace_smoke`, `stream_smoke`. The credits are timed by the game's frames (ENDING `D4.c`), not by the
music. Left: the streams are still raw 2336-byte XA sectors read from the disc image at run time
(`extract_disc.py` does not extract them), and the 33 ms lead-in at the ending's start, which the owner chose to drop
(D24, with the audio work at the end); the movie's lead-in re-arms after an underrun (T21's sound).

## T20. The controller

**What it is.** The game reads one native pad snapshot per field (`vs_main_padInput`, `pc/src/pad_input.h`), written by the
host at each vblank (`pc_window_sample_pad`, `pc/src/boot_window.c`); the pad library's packet and `Pad*` calls are gone
(2026-12-06). The host maps gamepad and keyboard to the 16 buttons, drives rumble from the game's motor bytes, and owns the
sticks: analog walking (`analog_move`, on by default: the stick's angle is Ashley's heading, its travel picks the game's
two paces; `pc/src/analog_move.c`), the camera stick and the map stick. The snapshot's `analog` stays 0 on purpose (owner,
2026-12-06): the game's own analog paths are unused.

**Player feels.** Analog walking; menus and targeting digital; input read once per field and acted on at the game's frame.
The input path runs through the window thread's event pump (`host_thread.c`) and is read after the field's wait, just before
the field's snapshot (2026-12-27). A key press reaches the screen 27 ms after it on average at 60 Hz, 29 ms at 144 Hz (18 to 38
ms; was 43 and 44 when input was read before the wait), and Ashley's walk shows one field after that (`input_latency_smoke.py`).
The camera stick (host) turns the picture 1 vsync after it moves (measured 2026-12-21, the first-person view). The input recorder keeps the left stick and the Travel binding (2026-12-21).

**Evidence.** `pc/src/pad_input.h`, `boot_window.c`, `boot_gamepad.c`, `analog_move.c`, `camera_stick.c`,
`input_record.c`; `main.c` (`vs_main_processPadState`).

**Status.** Partly native.

**To replace.** Small for analog targeting and menus if wanted. T1 is done, so nothing of the host's stands between the pad
and the game's field any more; what is left of latency is the game's own frame (measure it first).

**Depends on.** Nothing.

## T21. Movies

**What it is.** The intro movie is PS1 STR video. `pc/src/movie.c` reads `MOV/TITLE.STR` by asset and sector index,
decodes it in `pc/src/str_decode.c` (the BS v2/v3 Huffman and the picture decoder, translated) and shows each frame as an
RGB texture of the presenters' own; the title calls `pc_movie_step` once a vsync. The stream is a timeline: its sectors are
laid out for playback at 150 a second, so sector i is due (i + 1) / 150 s in, and the movie's time is the game's, a field per
vsync (`pc_movie_tick`). Each field plays the sound sectors that came due; the title takes a frame when its last sector is
due, assembled from the stream by index. No drive, read-ahead ring, retry, MDEC, VRAM strips or 24-bit display mode are
involved. Save states carry the movie's time, its next sound sector and next frame, and the frames held, staged and shown;
a restore decodes those from the asset.
`movie_filter` (nearest by default) and `movie_scale` (fit or fill) are settings.

**Player feels.** The original video at its original quality and frame rate.

**Status.** Native (2026-12-22). The drive is gone: the player no longer reads the stream sector by sector into a six-frame
ring at a drive's 150 a second (dropping incomplete frames, restarting the stream after 2000 vsyncs without one); the
interleave rate is the file's own timeline, read where it is needed. Every picture and the sound are what they were:
`m.shown_hash` and `pc_display_movie` at each of 4497 vsyncs from boot to the title, and the recorded wav, are identical to the
build before (`cmp`). The decoder is the format's (a translation of Sony's, as any decoder of the format is). The sound is
still fed from the game thread at the movie's time, so a hitch of the game is a gap in it as before; letting the sound lead
and the picture catch up is the owner's decision D24 (`plans/2026-12-22-off-the-ps1-remaining.md`). Plan:
`plans/2026-12-05-t21-native-movie.md`.

**To replace.** Nothing; an optional re-encoded replacement is a feature (`plans/2026-12-02-streams-host-path.md`).

## T22. Saves (done)

**What it is now.** Game saves are versioned JSON documents with named fields, validated on load
(`pc/src/game_save.cpp`, `save_store.c`; default folder `pc/save/saves`, or `save_dir` / `ROOD_SAVE_DIR`). Continue, Load
and Save go straight to a list of every save, newest first, each with a picture of its room taken when saving
(`pc/src/save_picture.cpp`, 2026-12-09); the memory-card step is gone. Card images and the earlier RSAV files are
migration inputs, converted once; File > Memory cards (or the `card` RPC) imports or exports a card for emulators
(`pc/src/memory_card.c`). Plan: `plans/2026-12-04-t22-native-saves.md`.

**Status.** Native, with residue: the save list's pictures are the renderer's own textures, outside the texture space (`save_picture.h`
`pc_save_picture_bind`, the host pictures of `hw_calls.h`); the tests still feed the game card images
(`memory_card.c`, `run.py`, `checkpoints.py`), N7 in `plans/2026-12-22-off-the-ps1-remaining.md`.

## T23. Threading

**What it is.** On the game's thread, in turn: the game, the host's field work at the cut (RPC requests that need the
game's state, applying plugins' writes and publishing their view, the window events' handlers, the movie and XA ticks,
posting the frame), and, without a sound device, the sound;
its waits are the game's clock's (`game_clock.c`: the field's pace, the held wait) and hand-offs to other threads (the
renderer's queue, the fog's worker). Its own threads: the window thread (the process's main thread: the window system's
event pump and SDL's window calls, `host_thread.c`), the RPC thread (its sockets, and the requests that need no game
state: `rpc_transport.c`, `dev_rpc.c`'s `rpc_methods`), the plugin thread (plugins' ticks: `lua/lua_pipeline.cpp`), the fog's worker (`fog_sim.cpp`, from one field step to the
next), the renderer (`render_thread 2`, default), the audio device's thread (the sound driver's tick, register sync and
SPU render), shader compiles and some tool workers. The GPU runs two frames in flight on Vulkan.

**Player feels.** As T1: rendering, sound, the fog and plugins' ticks up to a field long no longer cost a game frame.

**Evidence.** `pc/src/host_thread.c`, `pc/src/game_clock.c`, `pc/src/rpc_transport.c`, `pc/src/fog_sim.cpp`,
`pc/src/render_thread.c`, `pc/src/audio_output.c`, `pc/src/lua/lua_pipeline.cpp`, `pc/src/boot_runtime.c` (the
`pc_field_*` steps).

**Status.** Native (with T1, 2026-12-21).

**To replace.** Done.

**Depends on.** T1.

## T24. Effects, weather and the sky

**What it is.** The game's effect, weather and sky code once built one screen-space draw item per polygon from projected
control points. Now: the sky, the weather's four kinds (sparkles, rain, snow, streaks) and the talk bubbles are native
(one or two items each, the renderer builds the polygons, 2026-12-05); the weather's box follows a free camera; the
effect plug-ins' rings, surfaces, trails, meshes and lines are world-space items of an effects list, and the rings and
rotating surfaces are kept as state so they turn along their arcs between game frames (2026-12-11). The grids
(`grids.h`) are kept as state too: their columns, rows, wave amplitudes and phases, which the renderer evaluates at the
display's instant (`render_wave`), so a wave keeps its height between game frames (2026-12-14). The trails, particle ribbons,
lines and meshes hand the renderer their samples in the world, widths in pixels, colours and texels; the renderer builds
each ribbon's edges from the samples' projections at whichever camera looks, with the game's angle and join rules, so a
ribbon faces a free camera and keeps its width (2026-12-20). A weapon's trail is a surface in the world through the
places its blade was drawn at, its newest edge on the blade at every instant shown (`trail_native.c`, 2026-12-31); the
game's own samples of the bone stay as they are.

**Player feels.** Effects and weather move with a free camera and at the display's rate; the sky dome is still projected
through the game's view rotation, so it does not turn with a free camera.

**Status.** Mostly native. Each plugin's own particles and fades are done (census 2026-12-20). Left: the sky dome as a
world-space dome (a GTE screen disc that steps between ticks, `sky_native.inc`); the kind of weapon
trail that shows the drawn frame, still screen quads (`vs_effects_drawTrailSegment.zig`, `mapTrailFramebufferTexture.zig`; no effect file on the disc, animation event or script asks for it); effects
sorted by the game camera's depth with 36 per-plugin `vs_gte_project` calls (`prim_native.inc`); the 320-pixel weather
cull; a prim fallback (`prim_native.inc`); platform shadows (`effect_native.c`, `room_shadows.zig`); and the GI's reads
of the texture space (`environment.cpp`). Plans: `plans/2026-12-05-t24-effects.md`,
`plans/2026-12-22-off-the-ps1-remaining.md` (C10).

**Depends on.** T4, T8.

## Dependency picture

```
 Done or nearly:  T1 T3 T7 T9 T10 T11 T13 T14 T15 T19 T21 T22 T23   (T4, T24 mostly)

 T1 loop and clock, T23 threads (done) ──> T2 true frame rate
 T2 display-rate UI <── T8 classic 2D <── T5 texture addressing
 T12 heap and fixed addresses ──> T17 save states
 T18 sound ──> T16 the last SDK calls
 T15 names   independent
```

What this says in plain order:

1. **Memory is no longer the blocker.** Guest pointers, PS1 addresses, the scratchpad and the RAM block are gone. T12's
   heap capacity is decided (it grows); it comes before T17's address-free save states.
2. **The loop (T1, T23) is done.** The renderer, sound, the window's pump, the RPC's sockets, the fog and plugins' ticks
   left the game's thread, and the game has its own clock; the game's own `VSync` is the cut, where the work that has to
   happen between two fields stays.
3. **The display-rate UI (T2) goes screen by screen** through T8's pieces; slices 1, 2, 4 and 5 are done, 3 partly, 6 left.
4. **Loading (T9, T10) is done**: immediate loads (the owner's choice), overlays opened by their loaders.
5. **Sound (T16, T18) is last by choice.**

### Which ties the player would notice if removed

- **Smoothness (T2, T8):** the menus' windows, icons and markers moving at the display's rate.
- **Textures (T5):** textures and palettes as assets, free of the 256-colour pages.
- **Audio (T18):** a modern mixer and reverb.
- **Invisible, but they decide the speed of later work:** T12, T15, T17.

## Where the docs are out of date

- `pc/docs/Modern_Menus.md` says the default is `original` "until the first screens are verified"; the code's default is
  0 (original), so it is right, but the reason given is history.
- The name `ROOD_PC_BOOT_DIAGNOSTIC` is a leftover from the first slice; it is on in the normal build and still guards
  code in `TITLE/TITLE.PRG/22C.c`.

## What this map could not confirm

- Input latency (T20) and whether anything culled to the game's own screen pops at the edge of a very wide view (T6):
  not measured.
- Whether an RPC request that needs the game's state is ever slow enough to cost a game frame in normal play (T1).
- The import count (910) and the empty `imports.ld` are from the last build on 2026-12-12, not rebuilt for this refresh.
