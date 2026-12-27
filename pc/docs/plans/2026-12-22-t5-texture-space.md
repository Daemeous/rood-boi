# T5: textures and palettes as objects, not places in a 1024 x 512 space

Status: plan, 2026-12-22. Tie T5 of [PS1_Ties.md](../PS1_Ties.md), inside [the off-the-PS1 plan](2026-11-08-off-the-ps1.md). It follows
[the VRAM lane](2026-11-17-vram.md) and [the native renderer plan](2026-11-27-native-renderer.md) (K2 to K9), which took away the arrays: the
game's VRAM array went 2026-11-29, the renderer's backing image 2026-12-07, and the CPU rasterizer with them. What is left is the
**addressing**: every upload, palette write, copy and draw still names a rectangle, a texture page or a palette row of the PS1's 1024 x 512
16-bit space, and the renderer's texture provider (`pc/src/tex_provider.c`) keeps its store in that shape. This plan replaces the addressing.
T8 (the classic 2D as records) is blocked on it: a record should name "the status sheet, the HP gauge sprite", not "page 0x1c, CLUT 0x7f8c,
u 64 v 128".

## 0. The short version

- Census (section 1): 129 calls take a rectangle of the space, 2,916 page or palette words, 11 texture-window sites. The game side is
  small and concentrated (loaders, the palette bank, the menus' and title's sheets, the effect plug-ins' quads); most of the words are the
  host's (the renderer, the materials and emissive keys, the text and HUD readers), which translate the words into the provider's resources.
- The palette animation is already data: `_clutState` (main.c) holds 14 slots of 256 colours with their animation state (transitions,
  pulses, the room dim and its preview) and uploads them as one 256 x 14 block at (768, 224). It only needs to stop being an upload.
- The native model (section 2): images and palettes are objects with ids and their own sizes; a draw names an image, a palette and texels in
  the image's own space; palette animation writes palette objects; copies inside the space become frame indices or image copies.
- Ten slices (section 3), each landable with the usual lanes. The first only counts and fences; the second gives every rectangle in the
  space a named owner; from the third on, code moves from places to objects, consumer side first, so the space can be deleted last.
- T8 can start on a screen once slice 4 (items carry handles) and that screen's loader slice have landed (section 4).

## 1. Census (main 8cd093e86, code only, comments stripped)

Counted by `pc/tools/ps1_address_lint.py` (rules added by slice 1, `--where RULE` lists every hit):

- `texture_space_calls`: `pc_texture_upload`, `pc_surface_upload`, `pc_vram_read(_area)`, `pc_frame_read`, `pc_vram_transfer`,
  `pc_frame_move`, `vs_main_loadClut`;
- `texture_space_words`: `getTPage` / `getClut` / `setTPage` / `setClut` / `setDrawTPage` / `pc_tex_tpage4`, and the identifiers `tpage`,
  `clut`, `tpageId`, `clutId`, `texPage`;
- `texture_window`: `SetTexWindow`, `DR_TWIN`, `PC_ITEM_WINDOW`.

| subsystem | calls | words | window | files |
|---|---|---|---|---|
| host renderer (gpu_hw, render, hw_cmd, tex_provider, draw_items, vk_*) | 2 | 758 | 7 | 18 |
| host materials (emissive, material editor, materials) | 0 | 584 | 0 | 12 |
| menus C (MENU/*.PRG; MENUF alone 301 words, 12 uploads) | 23 | 406 | 0 | 9 |
| host other (studio and editors 170, ptgi, prim_native, dev RPC) | 6 | 400 | 2 | 33 |
| host UI, HUD, text (ui_text 157, ui_upscale, hud_bridge, button_prompts) | 4 | 333 | 2 | 13 |
| battle Zig (game/battle: loaders, palettes, GIM screens, texture moves) | 39 | 86 | 0 | 35 |
| effect plug-ins C (EFFECT; shared grids/rings/meshes headers) | 0 | 99 | 0 | 43 |
| title C | 17 | 39 | 0 | 1 |
| host runtime, state (boot_sdk, boot_runtime, the command parsers) | 13 | 41 | 0 | 5 |
| ending C | 5 | 30 | 0 | 1 |
| battle C (BATTLE, INITBTL) | 8 | 12 | 0 | 9 |
| game C shared headers (renderTextures, menuItem, spriteItem, immediateItem, include) | 4 | 39 | 0 | 6 |
| Zig common (sprite_item, sky_item) | 0 | 16 | 0 | 2 |
| host effects (effect_native, weather) | 0 | 14 | 0 | 2 |
| main C (SLUS) | 8 | 4 | 0 | 2 |
| total | 129 | 2,916 | 11 | |

Texel coordinates in that space (`u0..v3` fields, `setUV*`, `pc_item.u/v`), counted by hand for this plan rather than by the lint (u and v
stay in the native model, measured in the image instead of the page): 554, of which 279 are the effect plug-ins' quads, 128 the host's
text and HUD readers, 38 the renderer, 25 the battle Zig, 20 the ending.

What the counts are made of, by kind:

- **Uploads (53 `pc_texture_upload` in 14 files).** MENUF 12, TITLE 9, INITBTL 6, main.c 5, ENDING 5, the effects' texture loading 3,
  MENUE 2, the room's tiled background 2, `render_image` 2, the ZND TIMs 2, the ETM 2, MENU7 1. Each picks its rectangle: fixed places
  (sheets, the font, the HUD), slot tables (`vs_actors_textureSlotOrigins`, `vs_actors_textureSlotRowOffsets`: a model's texture goes to the
  slot its actor holds, and the loader adds the slot's rows to the model's texture coordinates in the heap), or the room's layout.
- **Palettes (29 `vs_main_loadClut` in 15 files).** Slots 0 to 13 are the palette bank (`_clutState`, 14 x 256 colours, uploaded at once
  when `uploadPending`); slots 14 and up go straight to row 224 + slot. Writers: room palettes, actors' appearance transitions and palette
  pulses, the platform freeze, shapes (`parse_shp`), gimmicks, the GIM image sets, materials' palettes, the menus (MENU5, MENU7, MAINMENU),
  INITBTL. The room dim (`PC_UPLOAD_ROOM_DIM`) and its options preview already blend the bank on the host side before the upload.
- **Copies inside the space (9 `pc_frame_move` sites).** The room texture effects of type 1 (`vs_actors_textureFrameMove`,
  `vs_actors_textureOverlayMove`, `vs_actors_stepTextureScrolling`, `vs_render_queueTextureRectangleMove`,
  `vs_event_restoreScriptTextureRectangle`, one in BATTLE): atlas frames copied over a texture's box, and scrolls.
- **Reads (`pc_vram_read`, `pc_frame_read`, 17 `pc_vram_transfer`).** Reads of texture words (the text box's image, the HUD's
  `image_store`, the card thumbnails) and of the drawn frame (TITLE's and MENU5's StoreImage: cross-fades and backups).
- **Words in draws.** Every classic 2D item (`pc_item.mode` holds the page, `pc_item.clut` the palette row), every native mesh vertex
  stream's page and CLUT (models, rooms, weapons), the effect plug-ins' quads, the sky, the GIM screens.
- **The host's translation.** The provider resolves (page, CLUT, window, uv box) into layers and palettes (`pc_tex_describe`,
  `pc_tex_resource_for`); the materials, emissive maps and the text and prompt readers look up texels by page and CLUT to recognise images
  (keys are the md5 of the texels and palette, `pc/docs/Materials.md`).

## 2. The native model

**Images.** An image is an object: an id, a size (any width and height, not bounded by a 256 x 256 page), a format (4-bit or 8-bit indices,
or 16-bit direct colour), and a version that moves when it is written. A loader asks for an image of its size and writes its pixels; it gets
a handle, not a place. Ids are stable across builds: for a disc image, the content id the K2 log already computes (FNV-1a of the payload);
for an image the game composes (a text box), a name given at the call site. The provider keeps each image in its own storage (a layer
region it allocates; packing is the provider's business, not the game's).

**Palettes.** A palette is an object: an id and 16 or 256 colours. The palette bank's 14 slots are 14 palette objects; slots 14 and up,
models' and rooms' palettes, the gimmick table and the menus' palettes are palette objects too. "Set palette (id, first, count, colours)"
is the one write; animation is the game's own data (`_clutState`, the gimmick instances, the pulses), which already computes the colours
and only stops calling an upload.

**Draws.** A draw names (image, palette, uv box in the image's texels, wrap box). The texture window becomes a wrap box in the image. The
semi-transparency mode stays a field of the draw, not of a page word. Native meshes carry the image and palette handles in place of their
page and CLUT words.

**Texture animation.** A type 1 room effect is a set of frames and a position: the effect's runtime is a frame index or a scroll offset the
draw (or the image's view) applies, not a copy of texels inside the space. Where the effect really overwrites part of a texture that other
draws share, it stays an image copy between two image objects, named.

**Frame reads.** The drawn frame is a render target; a read of it is a capture with a handle (the menus' backups and cross-fades, TITLE's
dissolve); a read of texture words is a read of an image by handle.

**Keys stay.** Material, emissive and text keys are the md5 of an image's texels and palette; they are computed from the image object the
same way, so no authored file changes.

**State.** Save states and rewind hold images and palettes by id (a state format bump, coordinated with T17), instead of the layers' cells
of the space.

## 3. Slices, in landable order

Each slice keeps main playable and is proven before the next starts. Proof, unless a slice says otherwise: the 64-bit and Windows builds
with 0 warnings, ctest, `ps1_address_lint` (the slice's rules fall and none rise), golden frames, and the suites `pc/tests/affected.py`
names. A slice that changes no picture proves it by 0 differing golden frames and `build_compare --menus ... --present` 0 frames differ;
any slice that changes the picture sends real-play captures at the owner's settings, before and after.

1. **Fence (count, no code change).** The three rules above in `ps1_address_lint.py`, the baseline, the lint test. Proof: the lint and its
   test; the build is unchanged.
2. **Every rectangle has an owner.** Each upload, palette write and read names what it is (`pc_texture_upload` grows a name or role at its
   14 call files: "menu sheet F", "model slot 3", "room TIMs", "palette bank"); the provider keeps an image table (rectangle, name, content
   id, format), listed by the `images` RPC. No draw changes. Proof: the state lane's images digest equal, `tex_resources_smoke`,
   `model_ids_smoke`, golden frames 0 differ.
3. **The palette bank as palette objects.** `_clutState`'s upload becomes 14 "set palette" writes; slots 14 and up likewise; the provider
   resolves the CLUT words of rows 224 to 237 (and the other palettes' rows) to palette objects instead of reading them out of a layer. The
   room dim and its preview write the same colours. Proof: `emissive_palette_anim_smoke`, `material_palette_anim_smoke`, golden frames 0
   differ, `options_preview_all_smoke` (the room dim and its preview), a fight with flashes (`build_compare` fight lane 0 frames differ).
4. **Items and meshes carry handles.** At the item boundary (`pc_frame_*` builders, the native meshes' vertex streams) the page and
   CLUT words resolve once to (image, palette, uv box in the image); the renderer samples by handle. The words remain only as the
   builders' input. This is the step that turns the renderer from pages to objects; the provider's page-keyed lookup goes. Proof: golden
   frames, `menu_present_smoke`, `build_compare --menus title,map,mainmenu,data,storage,loot,setup --present` and the fight lane 0 frames
   differ, `tex_resources_smoke`, `tex_provider_test`, the materials and emissive suites (keys unchanged).
5. **Texture animation as data.** The type 1 room effects (the 9 `pc_frame_move` sites) become frame indices and scroll offsets the draws
   apply; the per-step rehash of the animated boxes goes with them. Proof: `texture_animation_smoke`, the save room's animated page in
   golden frames, captures of two animated rooms at owner settings (visible if anything differs).
6. **Loaders allocate images, by subsystem.** Each loader asks for an image by size and gets a handle; its draws name the handle and
   image-space uv, and the slot tables and the row offsets added to the heap's coordinates go. One landing each, in this order: (a) models
   (actors' slots: `model_ids_smoke` proves the ids), (b) the room (ZND TIMs, the tiled background), (c) effects (ETM and the effect
   plug-ins' shared headers, 279 uv sites through `grids.h`, `rings.h`, `meshes*.h`), (d) the menus' sheets (MENUF first, then MENU5, MENU7,
   MENU9, MAINMENU, MENU4, MENUE), (e) TITLE and ENDING, (f) the HUD, font and GIM screens. Proof per landing: golden frames and the
   subsystem's suites, `build_compare` lanes of the screens touched, captures if a picture changes.
7. **Frame reads as captures.** `pc_frame_read` and the StoreImage sites (TITLE, MENU5, the HUD's `image_store`, the text box) become
   named captures or image reads by handle. Proof: `menu_fade_smoke`, `title_fade_smoke`, `transition_fade_smoke`, `text_fade_smoke`, the title's dissolve in golden frames,
   `opacity_2d 0` text-box read in a fight (not exercised before: add the route).
8. **The host's readers by handle.** `ui_text`, `ui_upscale`, `button_prompts`, `ui_emotes`, emissive and materials look images up by id
   and texels by image coordinates; their keys stay the md5 of texels and palette. Proof: the ui_text suites, `emissive_*`, materials
   suites, captures of menus with prompts and text at owner settings.
9. **State by id.** Save states and rewind hold images and palettes by id (format bump; T17). Proof: `snapshot_equivalence`,
   `snapshot_resume_smoke`, `engine_rewind_smoke`, `engine_reload_smoke`, the photo suites.
10. **Delete the space.** `pc_texture_upload(RECT, ...)`, the page and CLUT words in `pc_item`, `pc_tex_tpage4`, the 64 x 16 cell
    versions, the 1024 x 512 layers. `texture_space_calls`, `texture_space_words` and `texture_window` at 0 (the decomp's own libgpu
    macros, if any are still used to read disc data, are named format readers by then). Proof: the whole affected set, golden frames.

Rough sizes (agent time): 1 is an hour; 2, 3, 5, 7 and 9 a day or less each; 4 two to three days; 6 is the bulk (a day to two per
sub-slice, effects and menus the largest); 8 two days; 10 a day.

## 4. What T8 needs from this

- **Slice 4** is the minimum: items name images and palettes, so a T8 record can name a sprite as (image, uv box) without knowing pages.
- **Slice 6d to 6f** per screen: a menu or HUD screen's record is stable only once its sheet is an image allocated by its loader (until
  then the handle exists but the sheet's layout is still a place in the space). T8 converts a screen after its loader slice.
- **Slice 7** for the screens that sample the drawn frame (cross-fades, the map's darkening, the title's dissolves).
- **Slice 3** for anything that flashes or swaps palettes in 2D (the menus' palette swaps, the card thumbnails).
- Nothing in T8 waits for slices 9 and 10.

## 5. Open questions

- Whether a 16-bit direct-colour image the game composes (a text box drawn and read back) should stay an image at all once T8 draws text
  natively; slice 7 keeps it as a named image, and T8 may retire it.
- Whether the effect plug-ins (43 files) are converted through their shared headers only (likely: the quads take uv from the header's
  tables) or file by file; slice 6c measures it first.
- The modern menus read sprites through the bridges (`pc/src/ui/*_bridge.c`); any change they need is listed for their owner, not made here.

## Slice 2 done (2026-12-22): every rectangle has an owner

- The game names each upload where it makes it: `pc_texture_upload(rect, words, name)`, `pc_palette_upload`, `pc_picture_upload` (into a frame
  buffer), `pc_surface_upload(..., kind, name)`, `vs_battle_renderImage(xy, words, wh, kind, name)`, and in Zig `common.image.upload(rect, words,
  kind, name)`; the model loader names model and weapon textures. Names are "subsystem.what" (`title.background`, `main.palette_bank`,
  `room.texture`, `interface.font0`, `end_screen.time_attack_end`, ...).
- `pc/src/image_table.c` keeps the owners: a name goes with its rectangle and the content id of its words, so the write takes it whenever it
  reaches the stream (at once, or later when the classic layer held it back or a script replays it). A write that covers an image whole
  replaces it, in part counts a partial overwrite; fills clear; copies count into the images they land in. RPC `images {table: true, reset}`
  lists the owners and the writes no call named. Host state only: no draw, no game state and no picture changes.
- Proof: `image_table_smoke` (boot, title, Continue into the save room, the field menu, a fight: 926 writes, 0 unnamed), `image_table_test`
  (ctest), `build_compare --states` (state and the stream's images digest equal), golden frames 0 differ. `texture_space_calls` rose by 5
  (the new entry points' declarations and two helpers; the game's call sites are as many as before).
- Seen on the way, for later slices: every copy lands in a named image (the save room's 288 a run are the type 1 texture animation, slice 5;
  the field menu's 52 and the fight's 156 too).

## Slice 3 done (2026-12-22): the palette rows are palette objects

- The provider (`pc/src/tex_provider.c`) keeps the rows 224 to 255 of columns 768 to 1023 as 32 palette objects, a row each: the palette bank's 14
  slots, then the slots past it (`vs_main_loadClut` slot 14 and up, the actors' second rows, the weapons'). An object's version is its own
  (`pc_tex_versions.palette`): a write moves it only when the object's colours change, compared with what the store holds, and a write that gives no
  words (none in the renderer's store) moves every object it meets. A CLUT word in those rows takes its object's version, not its 64 x 16 cells':
  slot 5 no longer moves when slot 3 flashes, nor a palette when the bank is committed as it was.
- A write into the palette rows reaches the renderer as one "set palette" per object it changes (`pc_hwc_palette_set`, record `C_PALETTE_SET`,
  `pc_hw_palette_set`), not as the rectangle: `boot_runtime.c` compares the write with a window over the rows (what the renderer holds; every row is sent
  while a primitive may have drawn there). The bank's commit sends the slots whose colours moved. The stream, its log and the image table still have the
  write whole, as the game made it, and the colours are still written through to the texture memory (the readers of those rows remain until slice A5).
- A draw takes the version current when its record is applied, in the order the game made the writes and draws; recordings and replays bind the palette
  slots they drew with, as before.
- Proof: palette refills (RPC `render_stats` `palette_fills`, new, with `page_fills`) over 600 frames: 1,590 to 140 in 9/0 with its enemies (animated
  palettes), 1,851 to 650 in the fight room 48/10; page refills unchanged (738, 418). `tex_provider_test` (palette objects), ctest,
  `emissive_palette_anim_smoke`, `material_palette_anim_smoke`, `menu_fade_smoke`, `screen_fade_smoke`, `title_fade_smoke`, `tex_resources_smoke`,
  `image_table_smoke`, golden frames 0 differ, `build_compare` fight lane 0 of 120 frames differ, `--states` every state and images digest equal
  (the fight and 13 routes). `options_preview_all_smoke` fails one check (master_volume's Square preview, 3.3% left over against 3%) with the same
  numbers, every option's, on main: not this slice's. The states lane's `setup` and `loot` routes stop in their harness on main as well
  (`ui_workshop_smoke` packs a negative durability; "a row taken: never reached") and were left out.

## A4, first part: no VRAM present; the movie its own layer (2026-12-22)

- With no target the presenters drew the texture memory's display rectangle (a 1024 x 512 R16UI copy each present, Vulkan
  `present_vram`, GL `vram_texture`). There is always a target while the renderer runs, so the only picture that path showed was
  the intro movie's. It is gone: the movie is its own layer (`present_movie.frag`, the GL program's `movie` sampler), drawn from
  the picture the movie decoded, fit or fill; no movie and no target is black.
- A screenshot during the movie took its 24-bit picture from the texture memory when the decoded one was missing; `show` sets
  the picture before `pc_display_movie`, so that read never ran. Removed.
- Proof: the movie through `present_dump` at 4:3 and 21:9, fit and fill, owner settings: 0 pixels differ from the base, four
  pictures. `movie_smoke`, `movie_resume_smoke`, `stream_smoke`, `skip_intro_smoke`, golden frames pass.
- Waiting on A3 (frame reads as render targets): targets sized to the view, frames and draw areas by handle, the own_from_colour
  write-back, screenshots off the display rectangle. Each of these moves what the game's frame reads find at a position.

## A3, first part: frames by id (2026-12-22)

- A frame is what the game draws into and samples, by id (`pc/src/frames.h`, `game/common/frames.zig`): the two buffers
  (`PC_FRAME_0`, `PC_FRAME_1`, as `vs_main_frameBuf` counts them), the screen effect's copy of the display (`PC_FRAME_EFFECT`) and the
  title's copyright line (`PC_FRAME_TITLE_COPYRIGHT`, which the title puts and reads back as it fades its menu). Coordinates are the
  frame's logical units at the size it was made with (the buffers: as `vs_main_setFrames` made them).
- Where a frame lies is one function, `pc_frames_place` (`frames.c`); every other entry point goes through it. A renderer that gives each
  frame a target of its own (A4) changes that function, and the game code does not change.
- Each site that sampled a frame through a texture page at `buffer * 320 + column` now asks for `pc_frames_page(frame, column, row, abr)`:
  MENU5's afterimage and paling, MENU4's slide fade and background, MENU9's and MAINMENU's row ends and MAINMENU's `original` fade,
  the title's save-screen exit, the events' screen wipe (`vs_render_drawFramebufferEffect`), the trail page
  (`vs_effects_mapTrailFramebufferTexture`), the GIM fade and cross-fade, and SCREFF2's blur (its two draw areas too).
- Reads: `pc_frame_read` is gone. The text box's composite (`render_text_immediate`, with `opacity_2d 0`) captures its frame by id
  (`pc_frames_capture`) and draws the box back at `pc_frames_xy`. The title's copyright read is of its own frame. MENU5's backup of
  672,256 was a read of the main menu's background texture, which MAINMENU renders there, and is a texture read now (`pc_vram_read`).
- Not frame reads: `_drawScreenTransition` (flat fades and a subtractive tile, nothing sampled).
- Proof: `build_compare --menus ... --present` against main, 0 of 2,987 presented frames differ on title, map, mainmenu, status,
  opening_quote and six story scenes (the wipes, the screen effect with its warp, the GIM images). `menu_fade_smoke`,
  `menu_list_end_fade_smoke`, `title_fade_smoke`, `title_panel_fade_smoke`, `transition_fade_smoke`, `text_fade_smoke`,
  `screen_fade_smoke`, `map_present_smoke`, `gim_text_smoke`, `picture_state_smoke`, `snapshot_equivalence` and golden frames pass;
  `menu_end_fade_smoke` and `fade_present_smoke_1` fail the same on main.
- Done in the second part (below): the renderer keys a frame sample by frame, not by the stale cells under a page (`pc_hw_sample_texture`), so that
  a frame of its own size (A4) is sampled at its own resolution.

## A3, second part: frame samples are captures of the frame (2026-12-22)

- A draw that samples a frame is keyed by frame: `pc_hw_sample_texture` asks `pc_frames_at` (`frames.c`, the inverse of
  `pc_frames_place`) which frame its texels lie in, and the capture (`pc_vk_hw_capture`) is of that frame, clipped to its place, at the
  target's resolution. It never reaches past the frame into texture memory or another frame.
- `own_from_colour` is gone, with what it left unused: the GL `vram_copy` program, Vulkan's `vram_from_target.comp`,
  `pc_vk_hw_vram_from_target`, `pc_vk_hw_observed_sample` and the R16 storage usage of the VRAM image, the replay's
  `replay_sample_own`, the recorded `IMAGE_SAMPLE` observation, and `own_bands` (the sampled copy no longer holds the target's
  pixels, so there is nothing to fold back).
- A replayed batch that samples what an earlier op of the replay drew (`op_feedback`) reads the replay's capture of the frame too.
- The `screen_copy ps1` setting (`ROOD_SCREEN_COPY`) and `capture_mask.py` are retired: there is no PS1-resolution copy to choose.
  `cutscene_viewer_smoke` compares its replays from two marks with the native capture: 0 pixels apart.
- Where no capture serves a draw (an indexed page over a frame whose palette is not ready, or OpenGL), the target is still read back
  into the renderer's VRAM (`capture_into_renderer`). GL is the contributors'; it compiles.
- Proof: `build_compare --menus ... --present` against main, 0 of 2,987 presented frames differ on the part 1 routes. The fade suites,
  `map_present_smoke`, `picture_state_smoke`, `snapshot_equivalence`, golden frames, `gim_text_smoke`, the engine reload suites and the
  cutscene viewer and player pass; Linux and Windows build with 0 warnings; ctest and `ps1_address_lint` pass (baseline lowered).

## A4, second part: frames by handle (2026-12-22)

- The game sets its display and drawing area by frame: `vs_main_setDisplay(frame, area, screenHeight, interlaced)` and
  `vs_main_setDrawArea(frame, clip, tpage, bg, r, g, b)` (`area` and `clip` in the frame's logical units; NULL: all of it). `boot_sdk.c`
  places them through `pc_frames_place`. `vs_main_Frame` holds the frame each buffer draws into and shows, and their size; it no longer
  holds rectangles. Save states are version 38.
- New frames for the title's own targets: `PC_FRAME_SAVE_0/1` (the save screen's two buffers), `PC_FRAME_LOGO_0/1` (the logos'),
  `PC_FRAME_TITLE_MENU` (512 x 480, interlaced). The game's buffers lie side by side as wide as `vs_main_setFrames` made them (the title's
  640-wide pair too).
- What still names places reads them from the frame: the field menu's and the help screen's areas and the minimap's (`vs_main_drawPlace`,
  `frames.place`), until draw items name frames.
- Screenshots and checkpoint pictures take the frame on show (or the frame just drawn, for a checkpoint), placed when taken, not the
  display rectangle. The RPC `screenshot` reply names the frame and the size it was made with; `rpc_smoke` compares against that.
- Proof: `build_compare --menus ... --present` against main, 0 of 2,987 presented frames differ on the part 1 routes. The part 2 gate
  suites pass. Linux and Windows build with 0 warnings; ctest and `ps1_address_lint` pass. `rpc_smoke` (its memory read of a spare
  arena address, before the screenshot) and `opening_smoke` (197 colours in the card, the test wants more than 256) fail the same on
  main; the screenshot check was run separately: the title shows frame 8 (512 x 448), the game frame 1 (320 x 224).

## A4, frame space (plan, 2026-12-22)

Goal: the renderer's target holds frames, not a picture of the PS1's texture space. Today the target is 1024·sx x 512·sy (integer
scales), every draw, clip, capture, replay op and presenter source is in VRAM-grid units, the producer adds the draw offset to every
vertex (`boot_gpu_polygons.inc`, `boot_gpu_lines.inc`), and every upload is written to the target too (`pc_hw_upload` ->
`pc_vk_hw_upload_rect`), textures included. The end state: one shared target whose cells are the frames, each `logical size x scale`,
packed by `pc_frames_place` (the renderer's side of it); texture memory lives only in the texture provider. At the owner's settings
(internal_resolution auto) frames are already at least view-sized, so this is structural: no step changes the picture. A non-integer
scale per frame is not part of it.

Every step is its own commit and leaves the picture identical. The common gate for each: Linux and Windows builds with 0 warnings,
ctest, `ps1_address_lint`, `build_compare --menus <the part 1 routes> --present` against main with 0 differing frames plus the
default fight lane, and the fade, map, picture, reload and cutscene suites of A3 part 2. Extra gates are named per step.

1. **Writes by space.** Classify each write to the target by `pc_frames_at`: an upload, fill or copy into a frame goes to the target
   as now; one into texture space goes to the texture provider only. Stale cells (`cstale`) and the own-copy read-back
   (`capture_into_renderer`) are kept only over frames. A census (temporary, removed in the commit) counts any target read outside
   a frame over the gate's routes: it must be 0. Extra gate: `image_table_smoke`, `tex_resources_smoke`, `resolution_switch_smoke`.
   Done (2026-12-23) as classification only: the target still takes every write. The census showed frame liveness is part of
   the step: the title's frames overlap texture pages the game uses once under way, so "in a frame" means a frame in use
   (`frames.c`: from the game's first naming of it until `vs_main_setFrames` makes the buffers again). That set is game state
   (frames.c's statics are saved) and reaches the renderer in the stream (`C_FRAMES`; what was sent is hw_cmd.c's, so a
   reloaded engine sends it again). `pc_hw_space` counts writes by space (RPC `vram_stream` "spaces"); `frame_space_smoke`
   holds that copies stay in texture space. Skipping the target for texture-space writes, with a lazy catch-up before every
   read, was tried and dropped after three reviews found new holes each time (narrow writes over stale cells, sampled copies
   stale after fills and copies, reads outside the one choke point): the target stops covering texture space in step 6, so no
   catch-up is ever needed.
2. **Draw area by frame.** The command stream carries the draw area as (frame, local clip) and the draw offset as the frame's own
   origin (`pc_hwc` draw env, recordings). `gpu_hw.c` keeps `draw_frame` and maps clip to the target through one function,
   `frame_target_rect(frame, local, out)` (scaled pixels), used by `ms_*`, `fill_target`, `mark_stale`, scissors; `vk_hw.c` takes
   scaled rectangles as now. The mapping is the identity of today's place, so the picture is the same. Extra gate: `golden_frames`
   digests, `snapshot_equivalence`.
   Done (2026-12-23): the game's drawing area is `(frame, local area, local offset)` (`boot_runtime.c` `draw_area`, hw_cmd.h
   `pc_hwc_draw_area`). `vs_main_setDrawArea` and the studio name their frame; the raw GP0 E3-E5 words and the RPC's `item_draw` give
   where the area lies, and the first draw in it names the frame in use that holds it whole (`area_now`; the one drawn into before
   first, as frames in use can share a place), -1 when none does (texture space, or across frames). Naming it at each word instead
   cost the walk about 5% on the status screen. The stream carries it as its own record (`C_DRAW_AREA`, sent
   when the frame, local area or offset changed, and again after a restore or an engine reload); no draw record carries a clip or a
   draw offset any more. The renderer maps it with its frames state (`pc_hw_draw_area`) and its scissors, fills, MSAA scope and native
   surfaces scale through `frame_target_rect`. Left for later steps: `gpu_hw.c` past the hook and `vk_hw.c` still take target-unit
   rectangles (frame -1 to `frame_target_rect`), and the producer still adds the offset where it lies (`draw_x`, step 3); the display,
   the checkpoints' `display_source` and the photo draw state still read where the area lies (steps 4-5). `mark_stale` is in target
   units, not pixels, so it does not go through `frame_target_rect`.
3. **Frame-local vertices.** The producer stops adding the draw offset; the renderer adds the frame's target origin when a batch is
   drawn (`draw_batch`, lines, fills). Bounds, `pc_hwc_set_bounds`, the widescreen 2D classification and the UI motion's `draw_x` move
   to local coordinates. Extra gate: widescreen (16:9) `build_compare` run of the same routes, `menu_open_slide_smoke`,
   `menu_open_scale_smoke`.
   Done (2026-12-23): the walk draws in the drawing area's frame's units. It adds the area's offset (`draw_area.offset`, the
   frame's units) to every vertex and asks for the area first (`area_now`: a raw area is named and the renderer has it before the
   primitive), and every position the stream carries is in those units: vertices, precise and flipped corners, bounds, a rectangle's
   and a line's ends, a text piece's place and area, the attributes' screen (`pc_hwc_set_attr` takes the area) and the stale area a
   draw leaves. The renderer adds where the frame lies (`draw_place`, from `C_DRAW_AREA`) once, as hw_cmd.c applies a record, so the
   hooks and everything past them (`draw_batch`, `batch_clip`, the widescreen classification, the recordings, `shown_rect`) keep the
   target's units: that is the renderer's own space, which step 6 packs, and recordings follow in step 5 and the display in step 4.
   The game's VRAM notes (`area_note_drawn`) and the photo draw state still take where the area lies. The decisions hw_cmd.c makes on
   the game's side (`pc_hw_triangle_decide`, `pc_hw_drawn_area`) compare with texture space, so they get the bounds where they lie
   and hand back their stale area in the frame's units. `vk_hw.c` still takes rectangles in the target's units and scales them
   itself, as `gpu_hw.c`'s GL side does through `frame_target_rect`: the target's units are the renderer's own space (nothing of the
   game reaches `vk_hw.c` in frame units), and its 1024 x 512 targets change shape in step 6 (`make_targets`), where its rectangles
   follow the packing.
4. **Display by frame.** `pc_hw_set_display(frame, local area)`; the present request's source becomes the frame's target rectangle
   (`display_rect`, `shown_rect`, widescreen picture, `pc_window_frame`). `display_source` in `boot_runtime.c` goes. Extra gate:
   `present_pacing`, `movie_smoke`, `photo_foundation`, `present_steps` at 4:3 and 16:9.
   Done (2026-12-23): the display is a frame and the part of it shown, in its units (`pc_present_display`, `present_service.h`):
   `pc_display_env(frame, area)` sets it (the movie's picture is frame -1, its own), and `display_source`, `pc_display_frame` and
   `pc_view_source` are gone. The display keeps the frames as the game had them when it set it, so it lies where it did then; the
   present request, `pc_window_frame` and the presenters carry it, and `pc_hw_set_display(display)` places it
   (`pc_present_display_place`) into `display_rect`, `shown_rect`, the widescreen picture and the screen areas, all still in the
   target's units (the renderer's own space, packed in step 6). The checkpoints present the frame just drawn by its frame and area,
   and the attributes' screen width is the display's. The photo draw state still returns where the drawing area lies: it is read with
   the recordings' and captures' coordinates, which step 5 moves.
5. **Replay and captures follow.** Recordings store ops as (frame, local clip, local texels) and replay maps them through
   `frame_target_rect` (`replay_bake_under`, `op_feedback`, the op's capture, `ms_end_over`). The capture (`pc_vk_hw_capture`) copies
   the frame's cell into the copy image at the same cell; a WINDOW_CAPTURE draw's texels map page -> frame (`pc_frames_at`) -> cell in
   the shader's uniforms rather than VRAM x * scale. Extra gate: `cutscene_viewer`, `map_present` (the afterimage), `screen_fade`,
   `text_fade`, a fight lane with interpolation on.
   Done (2026-12-23): a recorded op keeps its drawing area, where it drew and a native list's draw offset in the units of the frame
   the game named for the area (`recorded_op.frame`, `area`, `drawn`), what it samples in the units of the frame that holds that
   (`sampled_frame`, `sampled`; -1: texture space or across frames, the target's units), and the frames as they were when it was
   recorded (its vertices lie where the frames did then). Frames can share a place (the save screen's and the logos' buffers lie
   where buffer 0 does) or begin inside another (the title menu's in buffer 1), so the renderer infers nothing from earlier draws: an op is filed by
   what travels with it. The drawing area's frame comes in C_DRAW_AREA and is part of the batch's key (a batch is one frame's, as it
   is one clip's); what an op samples is mapped when it is recorded, a pure function of the op (`pc_frames_holding_in` over each
   triangle's texels with the op's frames, the drawing area's frame first, else the first in use that holds them whole; the op's frame
   when the triangles agree, else -1). Fills carry the frame the producer found for them, the drawing area's first. Text pieces, held
   glyphs and the pending translucent range keep the area's frame as they keep their clip (RPC graphics `recorded_areas`,
   `recorded_sampled`; `frame_space_smoke`: an area named after a draw before its batch is flushed, two frames at one place in one
   draw, and a rewind against a fresh run from the same state). The Map's kept game-frame pictures (B4, `kept_frames`) keep their buffer's area
   by frame too (its frame, the area in its units and the frames then), placed when a copy picks a slot (`kept_part`; the slot rule is
   kept_frames.h's, unchanged), and the copy that reads the other buffer (`op_reads_other_frame`) compares the op's placed area and
   texels. The replay, the redraw, the area shift, the invalidation by writes,
   `op_feedback`, the photo scene and the text report read them placed (`op_area`, `op_drawn`, `op_sampled`, `op_origin`, through
   `frame_rect_in`): `replay_bake_under`, `ms_end_over`, the replay's capture and `fill_target` get where the frame lies. The photo
   effects' draw state (`pc_photo_effect_draw_state`) is the drawing area's frame, its area and offset in that frame's units and the
   frames then; the photo replay places it (`photo_draw_area`). Left for step 6: the capture copies the frame's place, which is its cell
   until the frames are packed, so a WINDOW_CAPTURE draw reads its page's texels at the same place in the copy; the page -> frame ->
   cell offset in the shader's uniforms comes with the packing, where the cell first differs from the place (now it would be 0).
6. **Repack.** `pc_frames_place`'s renderer side packs the frames as cells in a target sized to their sum (no 1024 x 512 grid);
   `make_targets` and the copy, scratch, depth, gbuffer, room and MS images take that size. This is where texture-space writes stop
   reaching the target (step 1 only classifies them): with no texture space in the target there is nothing to catch up, and what
   samples texture space reads the texture provider. The game's logical coordinates and
   `pc_frames_place` for the game (texture-space pages that sample a frame) stay as they are. Extra gate: `present_pacing`, `frame_cost`
   (no noticeable cost: memory falls, time within noise), `resolution_switch_smoke`, `photo_engine_reload_smoke`.
   Decision (2026-12-24): the frames stay at their own places, and the target reaches from (0, 0) to the live frames' places' far corner,
   re-made when the live set changes (`C_FRAMES`). No frame moves within it, so nothing drawn changes. Packing (cells of
   frames moved together in a smaller target) was built and measured first. A test layout that moved the whole texture memory
   by (64, 64) in the target gave sparse differences on 3D polygon edges and seams: 2 to 130 pixels in a differing frame, most of
   them ±1, some up to 51. Of the menu routes, `status` differed in 315 of 638 frames and the story routes in 16 to 109; at
   (1024, 512) it was 452 and 252. The cause is the GPU's viewport transform: it adds the viewport's offset in fp32 before it snaps
   to the subpixel grid, so a perspective vertex (w not 1) rounds differently at another offset. Where a buffer happens to sit
   would change the picture, a new kind of nondeterminism, so moved cells were rejected. In the game phase the target is
   FRAME_0 and FRAME_1 (about 640 x 240 of the 1024 x 512). The title phase stays near full size, because `TITLE_MENU` (512, 0)
   and `EFFECT` (704, 256) lie far out. Order: texture space out of the target first, then the smaller target and the re-layout.
   Texture space out (`gpu_hw.c` `space_parts`, `frames_changed`): texture space is the texture memory's alone. Uploads, fills
   and copies change the texture memory, and the target takes them only where they meet a frame in use. Its texels elsewhere are
   unused: nothing reads texture space from the target. Captures, read-backs, a copy's source and dumps take the texture memory's
   picture there, and a primitive that samples texture space reads the texture provider, live and in a replay
   (a replay's capture is of a frame, as the live one's). The one sync point is the live set
   changing: where a frame comes into use, the target takes the texture memory's picture once; where one goes out of use, what
   only the target held there (stale) is read back first. A copy the target cannot make whole (its source or destination not all in
   frames in use) gives its destination's live parts the texture memory's result, so what only the target holds of its source is
   read back first. No draw and no fill without pixels goes to texture space (the texture memory would never have it). A census
   of the gate's routes, the fight lane, the save screen and the opening found none. `ROOD_SPACE_CHECK=1` stops the game at the
   first one; `frame_space_smoke` and `snapshot_equivalence` run with it on. Since step 5 the title's captures at
   640..800 x 256..480 are `TITLE_MENU`'s (frame 8), cut at its edge (480); measured against the texture memory they are 0 texels
   apart.
   Smaller target (`vk_hw.c` `pc_vk_hw_set_extent`, `gpu_hw.c` `target_reach`): the Vulkan target and every image of its size (the
   G-buffer, depths, copy, scratch, the UI copy, the translucent layers, a recording's opening) reach from (0, 0) to the far corner
   of the frames in use, and are made again when the set changes, between reading back what leaves and filling what comes: each
   image keeps what it held where the old and new sizes meet. The draws' viewport stays the whole VRAM scaled, so every vertex
   transforms and rounds as before. Shaders take the target's scale per axis from their uniforms (it was the image's size over
   1024 x 512); copies are cut to where both images reach; the MSAA twins stop at the corner (their sample count is still decided
   over the whole VRAM); a dump stays the whole VRAM scaled, the texture memory's picture past the corner. GL keeps the whole VRAM.
   At 3840 x 2160 (4x) the game's GPU memory fell from 3039 to 1615 MiB; the title (1024 x 480) from 2639 to 2637. `frame_cost_bench`'s
   GPU time per frame fell by about 0.2 ms in each scene (field 0.93 to 0.73 ms), and title-game-title switches leave the memory where it was.
   Ties left (not this step's): the frames keep the PS1's positions. The game also aliases regions instead of naming what it means:
   a draw named `SAVE_1` is the right half of `FRAME_0` while the buffers are 640 wide, and the title's frames overlap the same
   way. Packing can come back once the game names the pictures it means and 3D is drawn with coverage that does not depend on
   the offset.
7. **PTGI, RT and post.** What sized itself from the target (`vk_rt.inc`, `ptgi.c`, `vk_render.inc`, `vk_present.c` SSAA, the photo
   paths `gpu_hw_photo.inc`, `vk_hw_photo.inc`, the dev overlay's size line) reads the shown frame's cell. Extra gate: the GI, effects and
   sky suites (`effects_world_smoke`, `sky_native_smoke`, `effects_particles_native_smoke`), `frame_cost` with GI on.
   Done (2026-12-24) as a check: nothing here sized itself from the target any more. The traced and probe GI images, the fog
   volume, the particles and supersampling's lit image are sized from the display (the shown frame's place, which is its cell:
   step 6 kept every frame where it lies); the photo depths follow the target and are made again when it changes; the shaders take
   the target's scale per axis (step 6), and the `% (1024, 512) * scale` left in them is the PS1's wrap of a frame past x 1024 (the
   title's buffer 1), still reachable. ptgi.c's shaders and the `textureSize / 1024` fallbacks are OpenGL's, whose target stays the
   whole VRAM. With GI on the picture is not deterministic on main itself (old against old: 19 of 189 `mainmenu` frames, 238 of 267
   `story_evt-0069`, 82 of 120 of the fight), so old against new was measured against that: the same counts and sizes (the fight:
   median 239 pixels a differing frame, channel at most 17, against old's own 329 and 20; the story routes at 16:9 2991 and 46
   against 2797 and 37). `frame_cost_bench --gi`: GPU time per frame 2.11 to 1.65 ms (field), 2.54 to 2.16 (sphere), 1.51 to 0.98
   (status). `effects_world_smoke` fails the same way on main (patches under interpolation, #129).
8. **Cull.** The VRAM-grid leftovers: 1024 x 512 target constants, `cstale` over texture space, `pc_hw_upload`'s target path for
   texture uploads, `capture_into_renderer` if nothing reaches it, the lint baseline lowered.
   Done (2026-12-24): an upload or a fill that meets no frame in use (a texture's, a palette's) is the texture memory's alone:
   `pc_hw_upload` and `pc_hw_fill` no longer bake held text, end the MSAA scope or clear stale cells there (none can lie there:
   no draw reaches texture space), and the target is not touched. The Vulkan target's "whole VRAM until the frames are known" went
   (the extent is always set before the targets are made). Dead since the array went: `pc_hwc_texmem_feed` and its request (the
   photo mark feeds the texture memory on the renderer's side), `pc_stale_bbox` and `pc_stale_meets`; with them two unused hooks
   (`pc_hwr_span_shape_of`, `pc_hw_text_overlay_held` and its meter entry). Kept, and why: `capture_into_renderer` (a copy's source
   or an own copy over a stale frame part still reads back through it); `cstale` stays a 1024 x 512 grid of 64 x 16 cells, and only cells meeting
   frames in use are stale: a cell need not line up with a frame (the title's copyright at 678, 376 180 x 24 shares its edge cells
   with texture space), so when frames leave use, once what they held is read back, every cell meeting no frame in use is cleared
   (`pc_stale_outside`; RPC render_stats `stale_outside`, held at 0 by `frame_space_smoke` after the title and a rewind to it); the `% (1024, 512)` wrap (a frame past x 1024); the 1024 x 512 read buffers and `sync_image` (native reads
   anywhere in VRAM); OpenGL's whole-VRAM target. The lint's counts did not move (nothing culled is a counted call: the 129
   texture-space calls and 2891 words are the game's own uploads and pages, T5's object work), so the baseline stays where it is.

## A5 (slice 4) plan: items and meshes carry handles (2026-12-25)

Where it starts: the renderer already has the resources (the provider's decoded pages as physical layers, the palettes as slots, in the
Vulkan `vram` image below its 1024 x 512 R16UI rectangle, `vk_hw.h`). A draw resolves (page, CLUT) to them when it is made (`tex_note`,
`tex_list_visit`, `pc_tex_resource_for`) and flags itself `WINDOW_RESOURCE`. The shaders still look the page and the CLUT up in tables
(`tex_pages.glsl`), and read the R16UI rectangle with `texel_at` whenever a draw is not flagged: the resources off
(`ROOD_TEX_RESOURCES=0`) or not ready, no free layer or slot, a replayed or photo-redrawn draw whose resources moved on, a ray's pair
past `gi_tex_pairs_max`. The emissive map is keyed by VRAM position (rows 0-511), and the text decoders read palettes from the rectangle
when the CLUT's slot is not current. An "image" here is still a page's layer: images of their own size come with the loaders (slice 6).

Each step is its own commit and leaves the picture identical. The common gate for every step: Linux and Windows builds with 0 warnings, ctest, `ps1_address_lint`
(`texture_space_words` falls from step 4 on, no counter rises), golden frames, `build_compare --menus <the A3 routes> --present` and
the fight lane at 0 differing frames, the emissive and material keys equal (`material_migration_check.py`), `tex_resources_smoke`,
`tex_provider_test`. Steps that touch the rays add PTGI paired frames (GI on, measured against old's own noise, as in step 7 of A4),
and steps that touch text add the text-box capture (`opacity_2d 0` in a fight).

1. **Count.** A counter of every sample that reads the R16UI rectangle, by reader (draws, native lists, replays and photo, rays,
   emissive, text) and by reason, held by a test. The census over the gate's routes says what each later step has to remove.
   Done (2026-12-25): RPC `render_stats` `rect_reads` (`gpu_hw.c` `RECT_*`, through PC_RQ_STATS) and the exit line `[tex] rect reads`;
   `tex_resources_smoke` holds draws, native lists, atlas motion and rays at 0. Census over the 11 A3 routes, the fight lane and a fight
   with GI on: no textured draw, native list, atlas motion or ray reads the rectangle (no ray pair past `gi_tex_pairs_max`, none without a
   resource: the cap costs nothing, so step 3 keeps every pair on its resource). What does: distance text's palette, 940 (a story room)
   to 241,472 (`status`) triangles a route, 115,712 in the fight; and the emissive index sets, 1 or 2 entries in use in the fight's room
   and two story rooms.
2. **The draws always read resources.** No fallback: a full pool evicts the least recently used layer or slot after a flush, a
   replayed or photo draw is resolved again instead of falling back, the `ROOD_TEX_RESOURCES` switch goes. The counter's draw, list,
   replay and photo entries are 0 on every route.
   Done (2026-12-25): a full pool draws what is batched and lets the recordings go (not under a replay); a restored photo mark resolves
   its draws again (`tex_resolve`); held text makes its CLUT's palette current where it is drawn (`held_text_resolve`), so the text
   count is 0 too; the switch is gone.
   Changed after review (2026-12-25): a full pool never lets the recordings go. A fill stamps its layer or slot with the recording
   being recorded, and the one taken when none is free is the least recently used that no kept recording stamped; its key is unbound
   on the GPU too, so a replay or a restored mark never reads another CLUT through a stale table entry. A fill is refused (counted:
   RPC `render_stats` `fills_refused`) only when every entry is kept. Held text is drawn inside flush's bake, before the batch: there
   no flush runs (`tex_quiet`), and a palette fill for the text moves no table entry the batch reads. `tex_pool_smoke` fills a
   56-slot pool in the save room and its menu: `recordings_forgotten` holds, no fill is refused, display pacing holds at 144 Hz, and the
   images (play, menu, a restored mark) are those of a run with every slot.
   Second review (2026-12-25): fills and evictions never happen while drawing. Each pass that reads resources outside the batch is
   prepared first and stamps what it resolved (`tex_pass_begin`/`tex_pass_end`, `tex_*_pass`): a native list's walk, the held text
   (`held_text_prepare`: inside the bake before any of it is drawn, and before the presenter opens the rendering the text is drawn in,
   `pc_hw_text_overlay_prepare`), and the rays' refresh. A fill takes no entry stamped by the pass in flight (nor by the batch: the
   stamp moves on only once a flush has drawn what was resolved); the text's draws fill nothing (`tex_no_fill`). What cannot be prepared
   is counted (`rect_reads`: text, lists, rays_full, which now also counts a ray pair past the cap and a refresh that failed). Tests:
   `tex_present_text_smoke` (Game Over at 144 Hz under validation), `tex_pool_smoke` (slots taken while a pass was prepared, the images
   those of the full pool), `tex_resources_smoke` with GI on.
3. **The rays and the decoders read resources.** `rt_common.glsl` and `probe_bvh.glsl` read only resources, and what a ray sees for a
   pair past the cap is decided (open question below). The emissive map is keyed by (layer, u, v), not by VRAM position (`emissive.cpp`
   writes the masks by layer). The text decoders (`text_dist.glsl`, `text_overlay.frag`) take the palette slot always. The counter is 0
   everywhere.
   Done (2026-12-25), differently in two places: the emissive map keeps its VRAM-position keys (a CPU-written map, not the rectangle) and
   the index sets read the index from the page's resource (`texel_index`), or from the capture for a page over a frame buffer; a pair
   past the cap reads its resource as made (counted as dropped, not kept current). The rays read only `texel_page` (`TPAGE_RESOURCE` and
   their `texel_at` are gone); actor atlas motion reads its source windows' pages, which `render_list_pages` makes current. The text
   decoders keep their VRAM path for OpenGL only (step 6). The counter (draws, text, lists, atlas, rays) is 0 on every route and held at
   0 by `tex_resources_smoke`; GI paired frames within old's own noise (story_room-034: 56 frames differ against the control's 113, at
   most 6 pixels, 1 level).
4. **Handles at the item boundary.** The page and CLUT words resolve once where the item or the list is recorded, to (layer, palette
   slot, uv box in the layer). Vertices carry the handles, a native list carries a resolved table built with the list, and the shaders'
   page and CLUT tables go (the provider's page-keyed lookup). The words stay only as the builders' input.
   4a done (2026-12-25): packet vertices carry handles (`hw_vertex` `res`: the physical layer and the palette slot, from the resolve that
   flagged the draw: `tex_ensure`, `tex_given`; a capture's indexed page its slot, held text its slot when it is prepared). `hw_frag.glsl`
   (`texel_hand`), the text decoders and the packets' emissive index sets read them. A recording stamps what its triangles' handles name
   (`tex_use`), so a replay draws through them with no table pointed back: the recorded bind lists, `tex_rebind` and the bake's
   re-binding go; the photo restore writes the handles again (`tex_resolve`). The tables stay for the native lists and rays (4b, 4c).
   4b done (2026-12-25): a native list carries a resolved table built as `tex_list_pure` walks it (`tex_list_table`: each logical
   page's physical layer, the palettes' (key, slot) by key), handed to the draw with the list (`render_target` `tex_table`, binding 13).
   `native_frag.glsl` resolves its polygon's handles there once per fragment (`list_res`; the geometry shader's halved page and
   overrides included, since the walk visits what it computes) and reads through them, atlas motion and the index sets too.
   4c done (2026-12-25): the rays read their own resolved table (`vk_hw.h` `VK_TEX_RAYS_X`; `tex_pages.glsl` `ray_res`, `texel_ray`),
   written whole by `pc_tex_resources_refresh` after every kept pair is current, before each dispatch that reads it (the room's rays,
   the probes). What it names is stamped as a kept recording's is, so no fill takes it before the next refresh rewrites it. The
   triangles keep their page and CLUT words (the BVH's cache survives refills and the pairs' rehash); the table is keyed by the logical
   page and the palette key. `ROOD_TEX_CHECK` reads it back after every refresh and compares it with the pairs' current resources
   (`[tex] rays: N tables checked, M entries differ`), held at 0 by `tex_resources_smoke` with GI on.
   4d done (2026-12-25): the page and CLUT tables leave the image (`pc_vk_hw_tex_bind_layer`/`_palette`, `tex_gpu_layer`/`_slot`, the
   replay's and the pin's table re-pointing `tex_touch`/`tex_restore`, `texel_page`/`texel_index`/`texel_palette`/`texel_res`). No shader
   looks a page or a CLUT word up any more: draws read the handles they carry or their list's table, the rays their table. The words
   stay as the builders' input and as the keys of the CPU-written emissive, material and tint maps. `texture_space_words` 2874 -> 2869.
5. **The texture window as a wrap box.** The window word becomes a box in the image (origin and size) where the item is recorded; the
   shaders wrap in the box. The 11 window sites are checked first for masks that a box expresses exactly (a run of low bits).
6. **Delete.** The R16UI rectangle (texture space no longer goes to the GPU image), `texel_at`, `fetch`, `vram.glsl`, the
   emissive/text_dist/text_overlay rectangle readers, the GL string copies and the audit that compared layers with the rectangle
   (`ROOD_TEX_CHECK` checks the layers against the texture memory instead). Lint baseline lowered.
   Done for Vulkan (2026-12-25), first, before steps 4 and 5 (nothing on Vulkan read the rectangle after step 3). The image holds only
   the resources: pages from row 0, palettes from 3072, the table from 4096, and beside the table (x 1024) the stage an upload's
   picture is drawn into the target from (`upload.frag`; the PS1 words read from the texture memory). The band uploads, the rectangle
   read-back, `vram.glsl`, `texel_choice` and the emissive/native fallbacks to `fetch` are gone on Vulkan; an own-copy draw without a
   capture makes its resources current after the copy. `ROOD_TEX_CHECK` compares layers and palettes with `pc_tex_layer` and
   `pc_tex_clut`. The rectangle counter is now RPC `render_stats` `tex_unresolved`: draws that would read the table without their
   resources current (there is no fallback left), 0 everywhere. OpenGL is untouched: its texture path, strings, upload and the
   OpenGL halves of `emissive.glsl` and `text_dist.glsl` stay (the owner decides on OpenGL).

Answered (2026-12-25): OpenGL keeps its textures, its strings ported to the resource layout (`texel_page`) in step 6, kept compiling
and noted where untested; a ray pair past the cap reads its resource as any other (step 1's census: at most 24 pairs a room over 42
rooms, against 144 layers and 1024 slots); step 1 built on #137's request.
