# T5 slice 6, S4: images that the host places (design note, approved)

## Problem
A6's fixed homes (`pc/src/image_homes.h`) cover loaders that always put an image in the same place: the menus, the
title and the interface. The rest choose a place at run time from a page index:

- the GIM screens (`vramSlot` from the GIM file; `vs_render_reserveTexturePages`, draws at `(vramSlot - 18) << 6`);
- effects (`vs_effects_updateEffectTextureLoading`), ETM (`load_etm`), SHP (`parse_shp`), the tiled backgrounds;
- later, A7's room animation, models and rooms.

They mark pages as taken in a 32-byte flag table (`vs_render_legacyTexturePageReservations`: pages 0x19..0x20 with an
owner byte, retired over frames with the 0xFE/0xFD markers). A table of fixed names and places cannot describe this.

## Proposal
1. **`pc_image_alloc(name, w, h, kind, depth, hint) -> handle`, `pc_image_free(handle)`.** The host owns a table of live
   images: name, size, kind, depth, place and generation. A pinned home's handle stays its index + 1; a placed image's
   is `generation << 16 | (homes + slot + 1)`, past the homes. A stale handle (freed, or from an older generation) is an
   image fault, fatal under ROOD_TEST. `pc_image_write`, `_read`, `_page_word(_at)` and `_palette_word` take handles of
   either kind. The fixed homes stay a table of their own in read-only data; one walk (`pc_image_home_at`: the homes,
   then the placed images) is what every lookup by name goes through: `pc_image_named`, the state digest by image name
   and the Lua HUD's image places.
2. **The hint keeps the picture.** Until draws carry handles (T8), any place is visible in the words, so the first step
   places an image where the game would have: the loader passes the page it reserved (`hint`), and the host checks that
   the hinted rectangle is free of the pinned homes and of other live images (an overlap is an image fault). Game code keeps computing nothing
   else from the page: its draws ask the handle for page words and texels, as A6's do. Once draws carry handles, the hint
   goes and the host chooses freely (first fit over the space, later an atlas outside it).
3. **The reservation table goes with it.** `reserveTexturePages`, `retireTexturePages` and `advanceTexturePageRetirements`
   become allocation and deferred free (while the hint is in force the free waits the game's own frame counts; from T8 it
   waits for the frames still drawing from the image: the renderer's fences). The flag table stays only as long as some caller reads it (the
   lint can count `legacyTexturePageReservations` reads so that they only fall).
4. **Names.** `subsystem.what[.instance]`, with the instance from data, not the slot: `gim.<file>.<layer>`,
   `effect.<id>.<n>`, `etm.<id>`. These are the HD pack keys (A6 rule), so they never carry places or slot numbers.
5. **State.** The live table is game state: save states, rewind and engine reload must bring it back. It is a static of
   `boot_sdk.c`, saved with the game's statics (`rood_state_bss`) and covered by their layout key; nothing in it is an
   address (names are held inline), and the snapshot version moves with it. Handles held in game memory then stay valid
   across a restore.

## Order
S4a: the API and the host table, with the fixed homes pinned in it (no change in any picture), plus `image_table_smoke` /
RPC `images` listing allocations with their generation. S4b: GIM (load, activate, crossfade, scanline wipe), gated on
`gim_text_smoke` and the GIM routes' build_compare. S4c: effects and ETM/SHP (shared with A7's plan). The HUD's raw
words on the interface images convert alongside S4b, since they need no allocator.

A7 follow-ups, after A7-3a (the save list's pictures as the renderer's own textures):
- An image drawn by handle must not outlive its pages' reservation. Game Over gives its GIM picture's page up (gim.9 in
  0x1F) at its start and goes on drawing it, so a live image sits on a page the game's table calls free, and the copy a
  shared image's claim moves into a lent page is the same. A later load that takes that page faults on it or would
  overwrite it. The root: the image's life is not tied to the use that draws it. Release it when Game Over stops drawing
  it, or have the image hold its page in the table while it lives.
- A7-S20: a model's texture moved off page 31 by a shared image's claim goes to page 0x19 only (0x1A-0x1C the main menu
  reserves, 0x1D-0x1F lie under the help's homes), and one an effect's pages claim to a lent page past them. With no lent page
  free it is parked (2026-12-29, A7-4b): the host keeps its texels and puts them back when the place is clear, or into a lent
  page that frees first (boot_sdk.c pc_image_unpark), so after the claimer the enemy holds its own texels; while the claimer
  holds the place the enemy draws the claimer's texels, as the original. The claim itself holds the place until its claimer is
  asked for or it is given up (pc_image_claims), whatever the page, so an image freed between the two does not put him back
  under the claimer; a room left ends every claim. The actors' texture moves (frames, overlays, scrolls) and the script's patch go
  into the kept texels while parked (2026-12-29: model_images.zig move), so it comes back on the frame it would show. Sixteen can be parked at once: the actors' slots in rows 256-511. Once every upload is a placed image the claim can move
  it to any free place, and it is whole during the claim too. With it, the emissive content key (emissive_editor.cpp
  content_key: the page word with the box) by image rather than page, so a moved texture's authored emissive still matches.

## What is still not a placed image (inventory, 2026-12-28, after A7-3 S1)
Uploads into the space that the host does not place (named only, `image.upload`/`pc_surface_upload`, or raw), by when they live:

| Upload | Caller | Size, place | Lifetime | Drawn by |
|---|---|---|---|---|
| effect package textures, "effects.texture" | vs_effects_updateEffectTextureLoading | 64 x 256, page 24 + the FBT's slot (1-7, mostly 1-3; 4-7 only in effects 83 and 84 (page 28), 128 (25-30) and 272 (25-31): pages 25-30 are the lent pages, 31 slot 20's; slot 0, E000_0, is page 24: the pinned effect.system_sprites) | reserved (owner 2) per effect, retired in vs_effects_releaseEffectPackageResources | the effects' meshes and particles, page words from data |
| effect palettes, "effects.palettes" | the same | 256 x (5 - slot) at (768, 240 + slot): over interface.fixed_palettes' row for slot 0 | per effect | CLUT words from data |
| ETM, "etm.<file>.<page>" (done 2026-12-29: a placed image, game/battle/load_etm.zig) | load_etm | 64 x h at the bank's page, row 256: the scripts' 0x1A (22 loads), 0x1B (11), 0x1C (4), 0x1D (5), measured over the event scripts' main threads | reserved (owner 4) per shared sequence bank, retired in load_etm and vs_content_releaseSequenceEffectTexture; parked under an effect's or a sheet's claim of its page, the actors' moves reading its kept texels | the source of the actors' texture moves |
| room textures, "room.texture" | load_znd_tims | the ZND's TIMs, x - 320, y + 256 (pages 16-22) | a room | the room's polygons (MPD), page words from data |
| tiled backgrounds, "room.background" | vs_field_finishTiledBackgroundLoad | a TIM at the reserved background page | queued to vs_field_releaseTiledBackground | the tiled background drawer |
| palette rows (vs_main_loadClut, "main.palette_row") | rooms (rows 224-226, platform freeze), ZND rows, material, models (parse_shp; appearance transitions; palette pulse), gimmicks (237), backgrounds (238), INITBTL (239), GIM and the menus (227) | 16-256 colours at (768 + offset, 224 + row) | per owner | CLUT words |
| a script's texture patch | vs_event_restoreScriptTextureRectangle (pc_frame_move) | 18 x 36 from the battle sheet (470, 384) to (16, 400): inside actor slot 0's texture | one copy | that model |
| the menus' backgrounds and Game Over's words | MAINMENU, MENU5, MENU7 (vs_battle_renderImage) | (640-767, 256) 160 x 240, (832, 256) 24 x 128, palettes in row 511 and (832, 384) | while those menus are up | the menus |
| Lua HUD images | hud_bridge PC_HUD_CMD_IMAGE_LOAD (pc_vram_transfer) | the plugin's rectangle | per draw | the HUD |
| the title and the ending | TITLE 22C.c, ENDING D4.c (pc_texture_upload) | their screens' rectangles | those screens (no battle state then) | those screens |

(2027-01-01, the title's first part: the logos and the save screen's background are placed images (image_homes.h pc_image_shared, given up once shown
and as the title is left), its palette a pinned home with the card palettes', and their draws take their words from the handles; the menu's erase patch
is made from the backdrop's and the panel's texels kept as the title loads them, so the title reads nothing back from the space. Left: the backdrop
itself (a picture into the frame), the outlines and menu panel and the menu's palettes (over interface.battle_sheet's and effect.system_sprites' pinned
homes, so they cannot be placed where they are: they move with the draws that name them), the menu patch's writes, and the copyright.)
| tools | dev_rpc texture writes, classic_parity's replay of held loads | any | a call | - |

Order: effect package textures first (A7-4, done: game/battle/effect_images.zig; E000_0 is written into effect.system_sprites, whose
page it is; each image placed exactly at its page, pc_image_alloc_at, and checked there, since the draws name the page; an enemy's image
lent one of the pages moves off it, or with no lent page free is parked and back after the effect, as under a shared sheet;
texture_slots_smoke's effects cases, effect_images_smoke's reloads), then ETM (done 2026-12-29), the palette rows (one slice: a palette bank by owner), rooms and tiled
backgrounds, the script's patch (a write into the model's image), the menus' battle-time uploads, the HUD's. The title and ending go with
A9. A7-S20 after the battle-time ones.

## The palette rows by owner (inventory, 2027-01-01)
Rows 224 to 255 of columns 768 to 1023. `vs_main_loadClut(colours, slot, first, count)` (main.c) writes slot s = row 224 + s: slots 0 to 13 go
into the bank (`_clutState`, `_clutBuffer`), which `vs_main_commitClut` uploads whole, 256 x 14, as "main.palette_bank" (at a room's entry and every
field frame; only the slots whose colours moved reach the renderer); slots 14 and up go straight to their row as "main.palette_row". Nothing in the
game clears a row: an owner that ends leaves its colours until the next writer. Limits: actors 0 to 16 (battle 0 to 15, automatic 2 to 9, a second
body part at slot + 4, 16 the menus' preview model), weapon models 20 (actor * 2 + k, actors 0 to 9), gimmicks 16; an actor's colours are at most 160.

| Row(s), columns | Writer | Owner, made | Read by | Owner ends |
|---|---|---|---|---|
| 224-226, all (bank 0-2) | vs_field_uploadRoomPalettes (load_mpd_room_section) | the room, at its load | the room's polygons (MPD palette words), the sky's flat colour (row 226) | the next room's load writes over it |
| 226, 816-831 | vs_field_setPlatformFreezeAppearance | the room (the freeze tint and back) | as above | as above |
| 227, all (bank 3) | vs_render_updateGimImageSet; MAINMENU 58EC, MENU5 4D8 (twice), MENU7 260; the card and title homes (image_homes.h) | a GIM picture, a menu's background, a card screen | vs_render_drawGimLayer, the menus' backgrounds (MENUE 494) | never; the last writer wins (as the original) |
| 228+a, 768-927 (bank 4+a) | parse_shp (first row), vs_actors_updateActorAppearanceTransition | actor a, at its model's parse | the actor's draws (FB0.c keys, clutA) | vs_content_releaseActorModel |
| 228+(w>>1), 928+(w&1)*48, 48 or 96 | load_material_palette (parse_wep); the appearance fade (line 245) | weapon model w, at its parse | weapon_model.zig (wepTextures[w].clut0) | vs_content_releaseWeaponModel |
| 246+a, 768-927 | parse_shp (second row), the palette pulse (enable, update) | actor a | the actor's draws (clutB) | vs_content_releaseActorModel |
| 247, 768-927 | parse_shp for actor 16 | the menus' preview model (over actor 1's second row, as the original) | its draws | releaseActorModel(16) |
| 237, 768+g*16, 16 (bank 13) | vs_field_createGimmickInstance | gimmick g, at its creation | vs_actors_placeGimmick (0xED) | vs_field_releaseGimmickInstance |
| 255, 768+g*16, 16 | the palette pulse and the appearance fade of gimmick g | gimmick g | vs_actors_placeGimmick (0xFF, while pulsing or fading) | as above |
| 238, all | vs_field_finishTiledBackgroundLoad | the tiled background, when its TIM loads | vs_field_drawRoomBackground (CLUT 0x3BB0) | vs_field_releaseTiledBackground |
| 239, count from the data | INITBTL 18.c _loadSystemDat | the interface (SYSTEM.DAT), at the battle's start | not found by name (the words are data's) | never (as interface.fixed_palettes) |
| 240 | INITBTL 18.c (a pinned home) | interface.fixed_palettes | the trails and the effects' rings (rows 240 to 247 by their index) | never |

Collisions in the original: actor 9's rows (237, 255) under gimmicks' palettes; weapons 18 and 19 under gimmicks 10 to 15 in row 237;
a double weapon palette at an odd slot runs into the next row's first 48 colours; actors 10 to 15 (through slot + 4) land on rows 238 to
243 and, for the second row, past row 255; the effects' rings may read rows 241 to 247. These are not kept: they come from rows that had
to be shared, and an owner with an image of its own has nothing to run into (a 96-colour weapon palette is a 96-wide image; actors 10 to
15 get theirs like any other). For each, the slice that gives the owners their images says whether any picture depended on the
overlap, with a capture if one did.

The order, each step landing alone:
1. The check: a placed image that goes gives up its part of the palette rows (boot_sdk.c pc_image_gone, a record in the draws' order),
   and the renderer counts a draw that reads a colour given up before something writes it again (`render_stats palette_reads_released`;
   palette_release_smoke makes it fire on purpose). The image table shows what is held (`images {allocations}`).
2. The bank committed by owner: each slot's row by itself, when its colours changed (the slots a bit each of `uploadPending`), named
   by the owner of the slot (room.palette 0-2, picture.palette 3, actor.palette 4-12, gimmick.palette 13). A room's load marks every row
   (`vs_main_clutInit`), as the whole bank went at the next change before: the actors' rows are kept across a room's load. No lifetime
   or picture changes.
3. Actors with their weapons, and the gimmicks: each owner's palette an image of its own, made where the owner is made (parse_shp,
   parse_wep, vs_field_createGimmickInstance), given up where it ends (vs_content_releaseActorModel, vs_content_releaseWeaponModel,
   vs_field_releaseGimmickInstance); the draws take their palette words from the images.
4. Later: the tiled background's row 238 waits for a way to reach the scenes that load one (event scripts 0500 and 0502 only); the
   interface's row 239 goes along with another slice if it costs nothing.

## Decisions
- A shared image's claim of its fixed home (`pc_image_create`) moves an image drawn by handle that still lies there into a
  free lent page (0x19-0x1F, unreserved, no image or home there), keeping its place in its page; with none free it faults by
  name. The rest of the space joins that search only once every upload there is a placed image (A7): until then the host
  cannot prove a place free of the game's untracked uploads, and moving onto them would corrupt the picture silently.
- Save states taken before S4 need not load. The snapshot layout is versioned and an older one is refused with a clear
  message; there is no path that rebuilds the table from the reservation flags. Real saves are JSON and unaffected.
- While the hint is in force, frees keep the game's retirement timing (its frame counts): the hint is the game's own
  reservation, and placement must match it. The fence-based deferred free comes in the same step that drops the hint
  (T8).
