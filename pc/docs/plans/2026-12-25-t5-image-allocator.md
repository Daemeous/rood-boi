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
  reserves, 0x1D-0x1F lie under the help's homes); with 0x19 held it gives its place up ("<name>.lost", the original's
  result: the enemy shows the sheet's texels). Once every upload is a placed image the claim can move it to any free place,
  and the fallback and its mark go. Test: texture_slots_smoke menus-reserved and menus-full then expect the enemy's own
  texels and no mark. With it, the emissive content key (emissive_editor.cpp content_key: the page word with the box) by
  image rather than page, so a moved texture's authored emissive still matches.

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
