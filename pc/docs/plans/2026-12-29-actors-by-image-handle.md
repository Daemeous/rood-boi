# Actors' textures out of the 1024 x 512 space, drawn by image handle (design, 2026-12-29)

Goal: the models' and weapons' textures (model_images.zig) and the ETMs (load_etm.zig) become images with no place in the space.
They are drawn, moved and keyed by handle, so no effect, sheet or GIM claim can reach them, and the parking and lent-page code is
deleted. Effects, GIM pictures, sheets, rooms and palettes stay in the space; T5 moves them later. This is T5 slice 6 for one
subsystem (A7-S20 in 2026-12-22-off-the-ps1-remaining.md), and the T8 direction for actors: draws name images, not pages.

## Where it starts (main 3d9cb6ab7: the ETM slice landed)
- A5 is done on Vulkan. Draws and native lists sample decoded layers through handles (`hw_vertex.res`, a list's `tex_list_table`,
  the rays' `ray_res`). No shader reads the rectangle. The tables are still keyed by *logical page + palette key*, resolved from the
  page and CLUT words where the list is walked.
- The texture provider (`tex_provider.c`) decodes from the renderer's copy of the texture memory, with versions per 64 x 16 cell.
  Save states carry that memory (CHUNK_TEXMEM).
- Actor meshes (`actor_native.c` `mesh_for`) are built from the model's records. Page words come from the slot records
  (`vs_render_legacyActorTextureSlots[].tpage`), and v includes the slot's row offset in its page.
- The game still writes packets for every model. The hardware path skips the ones a native list covers.
- Emissive and material keys are already *content* keys: md5 of the texel indices under the box, taken from the provider
  (`emissive.cpp content_key`). They don't depend on position.

## What the renderer needs
1. **Image objects outside the space (host store).** A *host* image has its own words (at most 64 x 256, one page of the 4-bit
   mode), its own version, and no place. The provider decodes it into a layer the way it decodes a page, with a new source key
   kind, *image id*, next to *logical page*. Palettes are unchanged: the actors' CLUT rows are palette objects already.
2. **Meshes and lists carry the image.** Where a model's list is walked (`tex_list_pure`), a polygon whose page word is the slot's
   page resolves to the slot's image layer instead of the page's. **v is rebased in the mesh** by the slot's row offset (u_add and
   v_add from the slot tables), so the box is in the image's own coordinates. Things to watch: v is 8-bit, so the rebase must not
   wrap; boxes that touch the slot's last row must stay inside the image; and the material and emissive keys must stay equal
   (`material_migration_check`). The list's table gets entries keyed by image id. Packets drawn without a native list resolve the
   same way at `tex_note`: a page word that names a slot whose image is off-space maps to that image.
3. **Rays.** BVH triangles of actors carry the image key in place of the page word, and `ray_res` gets image entries. GI is checked
   with paired frames.
4. **Readers by handle.** An `images read` RPC; the image digest (`pc_vram_images_digest` already digests by image name, so it
   reads the host store for off-space images); the emissive and material key's indices from the image layer; and `ui_upscale` and
   inspect picks resolving to the image.
5. **Save states.** The host store's words are game state. They go in a chunk of their own (CHUNK_IMAGES, sparse like TEXMEM), not
   in the image table's statics: the words are up to 24 + 20 + 3 pages. The format number is asked for when S5 starts.

## Texture moves and the script's patch
Frame, overlay and scroll moves become host copies at queue time: a source rectangle, then a destination box in the image. The
source is the ETM image (found by the bank, through `sharedSequenceBankTexturePages` as now, but with words from its own store) or,
for a scroll, the image itself. The game's DR_MOVE cursor handling stays: the packet is written as a no-op marker, so the ordering
table bookkeeping holds. `pc_actor_texture_scroll` (the display-rate atlas motion) records image boxes instead of page boxes, and
`render_list_pages` makes the image layers current. The script's patch is a write into slot 0's image. The battle sheet source stays
in the space (pinned).

## What gets deleted (after S6)
- Parking: `pc_image_parked`, `pc_image_strips`, `pc_image_unpark`, `pc_image_parked_move`, `pc_image_kept_move`,
  `pc_image_kept_source`, the `parked` field and its JSON, and the given_up mode of `pc_image_model_at`.
- Claims for models: the models' and ETMs' part of `pc_image_move_tenants` and of `pc_image_claim_from_models`, plus
  `pc_image_claims`, `pc_image_unclaim` and the RPC's `claim` and `unclaim`. Effects and GIM keep reserving pages, but no model or
  ETM tenant can be there any more. The shared sheets' tenants are then only GIM pictures drawn by handle (`lent_place` stays for
  those until GIM leaves the space).
- Lent pages for models: `pc_model_image_moved`, `_parked` and `_may_return`, `lentAway`, `lentPage`, the slot page-word following
  (`ownPage`, and `resetPages` for lent pages), and `model_images.origin` and `follow` by page word. A slot's image is found by slot.
- Tests: `parks`, the lent and parked parts of `menus-*`, `effects-*`, `moves` and `twenty`. They are rewritten as: an effect over
  pages 25-31 with Death on slot 20 leaves his image untouched during the spell (picture and words), and the blink is right during a
  claim of the ETM's page.
- **The ETM source and its parking go** with S6. The ETM is an off-space image read only by the moves, so no claim of 0x1A-0x1D
  touches it. The ETM's page reservation stays as the game's bookkeeping. The effects then write a page nothing else holds (what the
  PS1 did, minus the loss).

## Slices (each with its check)
- **S1 Host image store and provider key.** `host` images in the image table (words with the renderer, a version, no place),
  decoded by image id; RPC `images {host, read}`. Check: `tex_provider_test` (a host image decoded equal to the same words in a
  page, at each texel size), `image_table_smoke` (a host image made, read back while a page of the space is written, refused where
  its name or size is wrong, given up), ctest, three builds. No picture change: nothing in the game makes a host image yet.
- **S2 Actor lists by image (mirror).** It starts with the **census of packets drawn without a list**: if any actor draw goes that
  way, that is brought to the coordinator as a decision before the fallback at `tex_note` is built. Then model and weapon images are
  written both in the space (as now) and to a host twin, and lists resolve the slots to the twin. Pool: measured with a full fight
  plus effect 272, and `fills_refused` must stay 0. Check: golden frames, the fight lane and `build_compare --present` at 0 differing
  frames, `tex_resources_smoke` `tex_unresolved` 0, `material_migration_check` keys equal.
  - Found on the way, fixed before S2 (the original's mistake): an actor's two weapon model records are
    `vs_battle_wepModels[slot * 2]` and the next, a table of 20 for actors 0-9. An actor in slots 10-16 read past it, on the PS1 into
    `vs_content_lastAssetRequestType` and `vs_field_gimmickInstances`, here into `vs_actors_sharedSequenceData` and the actor records,
    and set its weapon flags there: a two-part enemy's second part in slot 13 set the weapons' "shown" bit in records 2 and 3 (record
    3's texture slot count one more, which its release took as one slot too many), one in slot 12 in Ashley's records 0 and 1. The
    disc's rooms never put an actor with a record past slot 9 (enemies 2-9, second parts at most 9, script actors 2-9, and the room
    objects in 10-15 are gimmicks with no actor record); the training spawn could. Every index into the table goes through
    `game/battle/weapon_records.zig` (C: `pc/src/weapon_records.h`), none past it; a weapon's load into a record past it faults by
    name (`parse_wep.zig`), and the training spawn takes an armed enemy in slots 1-9 only (`weapon_records_smoke.py`).
- **S3 Rays and readers by image.** BVH and `ray_res` image entries, the emissive index sets, and inspect picks. Check: PTGI paired
  frames within the old path's own noise; `tex_resources_smoke` with GI on; the emissive suites.
- **S4 Moves into the twin.** Moves and the patch write the twin (host copies), and the atlas motion uses image boxes. Check: the
  opening's blink (`moves` case) equal to S2's run, `cutscene_player_smoke` digests, scroll smoothing captures.
- **S5 Off the space.** Model and weapon images get no place, and the ETM becomes a host image read by the moves. The save state
  chunk and its format number come here. Check: `texture_slots_*` rewritten (Death whole during Bloody Sin and effect 272, pictures
  looked at enlarged), the snapshot suites, the Windows build, golden frames. Negative control: an effect writing pages 25-31 with
  Death on slot 20; he must be whole during the spell in every frame, with main's picture beside it.
- **S6 Delete.** Everything in "What gets deleted". The lint baseline is lowered (`texture_space_calls` and `words` fall). Check: the
  same suites, and `ps1_address_lint`.

**Cost of the twin steps.** S2, S3 and S4 keep the space copy beside the twin, so every step can be compared picture for picture
against the current path, but they cost something while both are there. Each of them states it: frame time in a fixed fight against
main on a quiet machine, and the host store's memory. S5 must not be slower than main is today.

S2 and S3 are the largest slices.

## B12 and the classic path
- **B12** (rood.classic off packets, classic_parity retired). S5 waits for B12's S3 and S4, which delete classic_parity's packet
  comparisons: after S5 those would name pages the actors no longer use. There is no waiver. If B12 slips, the coordinator decides.
- **The classic look** (PS1 nearest textures, original framing) is unchanged. It is sampling and presentation, not place: the
  decoded layers are the same texels.
- **OpenGL** is left to break (owner, 2026-12-25: "Leave it to break, don't port"). OpenGL still reads the rectangle, so from S5
  its actors lose their textures. It is not ported to the host store. It must keep compiling, and GL-only bookkeeping that Vulkan
  does not need is culled as the slices reach it.

## Settled questions (2026-12-29)
- v is rebased in the mesh, with the cautions in "What the renderer needs".
- The pool is measured in S2 (full fight plus effect 272, `fills_refused` 0).
- The store's words go in a chunk, and the format number is asked for at S5.

## S1 as built
- `tex_provider.h` `pc_tex_image_*`: a store's host images (64 ids), each with its words, a version from the versions' epoch, and a
  layer decoded whole when its version moved. A reset, feed or resync of the space leaves them. `pc_tex_current` knows image handles.
- `hw_cmd.h` `pc_hwc_image_{set, write, drop}` are records applied in order with the others (gpu_hw.c `pc_hw_image`, the null
  renderer's store too). `pc_hwc_image_read` is a request (`PC_RQ_IMAGE_READ`).
- `images.h` `pc_image_host` and `pc_image_host_place` add a third table of handles past the placed images. `pc_image_write`,
  `pc_image_read`, `pc_image_named`, `pc_image_create` and `pc_image_free` take host images. Page and palette words of one are an
  image fault. `pc_image_free_placed` leaves them (their loader gives them up). `pc_image_size_named` is the RPC's lookup with no
  fault.
- Until S5 the words are not in a save state, and the digest by image name does not cover host images. No game image is a host
  image before S2, and S2's twins are refilled from their space copies after a restore.
