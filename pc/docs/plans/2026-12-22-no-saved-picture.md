# No saved picture: states and rewind marks without the target

A save state and a rewind mark used to carry `CHUNK_PICTURE`: the renderer's target read back at the PS1 1x grid. After a load that
low-resolution picture was on screen for about four vsyncs, and the Map's afterimage blended it into the next twenty or so. The picture
was only there for the screens that draw an earlier frame into the next one. This plan lists every such read, says what each one
needs, and removes the chunk.

## Census: what reads an earlier picture

Method: a debug build kept, per 16 x 16 cell of the target, the vsync each cell was last drawn in, and logged every read of a cell drawn
before the current vsync. A read is one of: a primitive sampling it as a texture, a CLUT lookup in it, a copy from it, a frame read
(`pc_frame_read` / `pc_vram_read`), or the display showing a frame buffer more than four vsyncs old. Same-frame reads (rows drawn
earlier in the frame being built) are not history and were left out. The routes were the menu tours `build_compare.py --play-menus`
drives (title, opening and its quote, main menu, manual, Level Up, Items, Magic, Break Arts, Abilities, Status, Map, Score, Data,
Setup, Loot, Storage, ending, Workshop, dialogue, game over, area map, room transitions, platforms, forest, rain, damage numbers, emote
arrow, buffs, story scenes), each with the pinned test card. The instrument was not committed.

| Site | Reads | Purpose | When | Needs the earlier picture? |
| --- | --- | --- | --- | --- |
| Map, `MENU5 4D8.c _darkenBackground` (called from `_renderScreen` every frame) | the frame buffer shown last (two sprites, 192 + 128 wide, from 0,0 / 192,0 or 320,0 / 512,0) into the other one, semi-transparency 3 | the afterimage: the rooms, the compass and the cursor leave trails that fade | every frame the Map is open | yes, the previous frame is its input |
| Map, `MENU5 4D8.c _applyPalingScreenEffect` (`mapPaling` scenes) | the same buffer, redrawn in one-line strips with a ripple | the paling effect over the Map | while a scene's paling plays | yes, the same history as above |
| Events' screen wipe, `vs_render_drawFramebufferEffect` (game/battle, `vs_render_framebufferEffectUsesPreviousFrame` set by `vs_render_setFramebufferEffectPreviousFrame`) | the other frame buffer, five 64-wide strips, rotated or scaled | the event screen's zoom / spin / wipe out of the last frame | 5 to 51 frames in story events 0001, 0036, 0069 and room 001's | yes, while it runs: a load during it reads an empty previous frame first, and what it draws from that is carried on while the wipe feeds its own frames back (not measured: the tests load no state inside a wipe) |
| Main menu, `MAINMENU 58EC.c _renderBackground` with `menu_fade original` | the frame buffer shown last, blended in during the eight-frame fade | the PS1 fade of the field behind the menu | opening / closing a main menu with that setting (default `plain` draws no copy) | only during the fade; a load lands on a fade at most eight frames long |
| Title, `TITLE 22C.c _saveScreenExitScreen` | the other frame buffer, subtracted | the save screen's exit darkening | leaving the title's save screen | only for that exit's few frames; after a load there it subtracts from an empty buffer |
| Opening cutscene and its quote | the display shows a buffer 5 to 8 vsyncs old | the movie-like scenes draw at a low rate | the opening | no read: the hold below covers it |

Everything else the game reads from the frame is from the frame being built: the menus' row-end fades (`MENU9 238.c`,
`MAINMENU 58EC.c` row ends: the band just drawn, subtracted), Status' slide fade and background (`MENU4 120.c _fadeScreenLeft`,
`_drawMenuBackground`), the help screen's areas (`MENUE 494.c`), Workshop's leaf areas (`MENUF 3B8.c`), the screen effect overlay's
blur (`GIM SCREFF2.PRG 0.c`: the display area copied to 704,256 and drawn back in the same frame), the battle's texture moves
(`pc_frame_move`: texture areas, not the picture) and the two pixels the game copies from the screen's corner every frame. The menus'
saved backgrounds (`MENU5` init `menuBgBackup`, `TITLE 22C.c` `pc_frame_read`) are read when the screen opens and kept in the heap, which
the state already holds. The census found no other history read on any route.

## Census: what a screen keeps

The census above counts reads of an earlier frame. A screen can also keep content without reading it: drawn or loaded once, shown or
drawn over every frame after. Measured on the checkpoints the save-state suite resumes (title, the publisher and developer logos and
their fades, the intro movie, the opening, its first bubble): after a resume, every read and display of a cell the game drew in before
the load and had not drawn in since was logged.

- Every such read was the display: the screens draw their frame without covering every cell, and the cells they leave keep what is
  there. None sampled or copied such a cell.
- What they keep is what the game uploaded or filled, which the state's texture memory chunk already holds: the title's backdrop
  (`TITLE 22C.c`: loaded at 480,0, shown from row 16; only the menu over it is drawn each frame), the logos' cleared buffers, the
  opening room's own pictures seen through the window. Emptying those cells on load (black) was the bug: the title kept two black bands,
  the opening's window kept holes.
- The intro movie is not in the target at all: the presenters show it from a host texture (`movie.c`), so a hold that waited for the
  target would never end there.
- The first frames after a load are not whole on the Map and Status (above): the hold covers them.

## What changed

- `CHUNK_PICTURE` is gone from save states (`snapshot.c`, version 37) and from rewind marks (`state_rewind.c`), with its capture
  (`pc_hwc_capture_picture`, `PC_CAPTURE_PICTURE`), its upload (`pc_vk_hw_upload_picture`, `upload_picture.frag`), its read
  (`pc_vk_hw_read_picture`) and the drawn-cell mask's reader (`pc_vram_drawn_bit`). The texture memory chunk stays: it is the game's
  textures and uploaded pictures, not a picture of the target.
- A load (`pc_hw_resync`) makes the target the texture memory the state holds. What a primitive drew is the game's next frames' to draw.
- Until the presenters draw from game frames begun after the load, the window keeps the image it presented last (`pc_hw_restore_held`,
  `vk_present.c`, `gl_present.c`); a new process that has presented nothing shows black. A load lands inside a game frame: the game
  waits for the vsync after building a frame and before drawing it, so the frame it was building comes back with the state's draw book
  but without the classic UI's records of it (`draw_items.c pc_frame_restored`; Status drew its text as loose glyphs, in another order).
  The producer tells the renderer when the first frame begun after the load starts its table (`hw_cmd.c pc_hwc_begin_ot`); a table
  drawn before that is the frame in flight. A screen that draws as it builds (the title, the logos) drew its frame in flight into the
  recording the load dropped, and its next frame is whole. An image is drawn between the newest frame and the one before, so the hold
  ends once two whole frames in a row are finished; the frames in flight are counted (RPC `render_stats restore_partial`: one for every
  field and menu load the tests make). The typography learns no columns from the frames in
  flight and forgets those it learned before the load (`ui_text.c pc_ui_text_untaught`, `pc_ui_text_restored`). Neither the cells drawn
  (the game copies two pixels into the shown buffer every frame) nor the display flips (a load sets the display before any frame is
  drawn) tell when the display is whole. A paused game begins no frame: the hold stays through its redraws (there is no recording to
  draw) and ends with its frames once it runs. The movie ends the hold at once: the presenters show it from a host texture, not the
  target.
- A cutscene repro starts at a mark at least the seek's draw window (16 frames) before its frame, so the log draws the frame again
  (`cutscene.cpp repro`, as seeks already did).
- The Map's afterimage starts from the texture memory's frame buffer. It draws the previous frame at half under the new one, so its
  difference from a run that kept the history halves every game frame: under one level of the 8-bit image after eight game frames
  (sixteen vsyncs at 30 frames a second). It does not always reach 0: the rounded halving has two resting values a level apart
  (x = floor(x / 2) + c rests at 2c and 2c + 1), and which one a pixel keeps depends on its history. The restored picture did not reach
  0 either: it was the 1x grid, not the target, and the same Map kept 385 pixels a level off after a rewind. Accepted as is.
- The paling strips, the events' wipe, the `original` menu fade and the title's save-screen exit read the previous buffer the same way:
  after a load they start from the texture memory's, for the frames they run (not measured: the tests load no state inside them).

- A photo session ends the hold too: it holds the game, which then finishes no frame, and draws its own picture.

## Proof

- `picture_state_smoke` (new; the Map and Status from the save room, rewound in the same process and resumed in a new one): the
  image presented before the load is held for 5 to 6 vsyncs, then the game's frame. Rewound, Status is exact from the first image after
  the hold; the Map's difference halves from 63 levels to 1 in 12 images and stays at 1 (1471 pixels). Resumed in a new process the Map
  is 1 level off (1518 pixels, one at 13); Status differs at the edges of Ashley's figure (about 3400 pixels), which a run in a new process
  did with the restored picture too.
- State size: the Map's state 15,474,053 to 12,385,574 bytes, Status' 15,080,943 to 12,352,910.
- `snapshot_equivalence` (all eight checkpoints), `cutscene_player_smoke`, `cutscene_viewer_smoke`, `engine_rewind_smoke`,
  `snapshot_resume_smoke`, `engine_saved_state_test`, `ownership_smoke`, `engine_reload_render_smoke`, `photo_foundation_smoke`,
  `photo_engine_reload_smoke`, `map_label_state_smoke`, `golden_frames`, `ps1_address_lint` and its test pass; ctest passes.
- Captures at 1920 x 1080, scale 4, with the owner's settings: the Map and Status before and after a load, the old build and this one.

## Open

- Not measured: the paling strips, the events' wipe, the `original` menu fade and the title's save-screen exit after a load inside them
  (no test loads a state there). They start from the texture memory's buffer for the frames they run.
- Failing before this change and after it: `engine_reload_smoke` (host data points into the old library), `photo_mode_smoke`
  (hidden HUD: the word over Ashley), and since the change that made disc loads immediate, `golden_frames` (six room frames: the
  scene's pose differs from the recorded frames) and `cutscene_player_smoke` (four 16:9 wipe checks). The last two passed with this
  change on the base before that one.
- The setup and loot menu tours do not run (the setup tour's DP goes negative in its preparation; the loot tour never reaches a row), so
  the census did not cover those screens.
