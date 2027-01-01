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
   in the image table's statics: the words are up to 24 + 20 + 3 pages. The format number is asked for when S6 starts.

## Texture moves and the script's patch
Frame, overlay and scroll moves become host copies at queue time: a source rectangle, then a destination box in the image. The
source is the ETM image (found by the bank, through `sharedSequenceBankTexturePages` as now, but with words from its own store) or,
for a scroll, the image itself. The game's DR_MOVE cursor handling stays: the packet is written as a no-op marker, so the ordering
table bookkeeping holds. `pc_actor_texture_scroll` (the display-rate atlas motion) records image boxes instead of page boxes, and
`render_list_pages` makes the image layers current. The script's patch is a write into slot 0's image. The battle sheet source stays
in the space (pinned).

## What gets deleted (after S7)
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
- **The ETM source and its parking go** with S7. The ETM is an off-space image read only by the moves, so no claim of 0x1A-0x1D
  touches it. The ETM's page reservation stays as the game's bookkeeping. The effects then write a page nothing else holds (what the
  PS1 did, minus the loss).

## Slices (each with its check)
- **S1 Host image store and provider key.** `host` images in the image table (words with the renderer, a version, no place),
  decoded by image id; RPC `images {host, read}`. Check: `tex_provider_test` (a host image decoded equal to the same words in a
  page, at each texel size), `image_table_smoke` (a host image made, read back while a page of the space is written, refused where
  its name or size is wrong, given up), ctest, three builds. No picture change: nothing in the game makes a host image yet.
- **S2 Actor lists by image (mirror).** It starts with the **census of packets drawn without a list** (`pc/tools/actor_census.py`: none
  raw, with a positive control). Then every model's and weapon's placed image has a host **twin**, and the actors' lists read it. The
  pictures must equal main's.
  - **The twin's source** is the image's true texels: its place in the space, or its kept texels while it is parked under a claim. The
    twin is copied again when the source changes, in the records' order (after the write, before the draws that follow it). The
    triggers: a write into the space reaching the place (an upload is "placed", a copy or fill "moved"), a move into the kept texels
    ("moved"), and every twin after a save state, a rewind or an engine reload (marked stale through `pc_hwc_resync`, "restored" at its
    next draw; the twin made again at its image's extent first, since a restore can bring back another image under the same slot and
    generation, and an engine reload's renderer holds no twin). The copies are counted by reason (`images {twins}`). S4 makes the moves write the twin, and these copies go.
  - **An instance names its twin** by the image whose place holds its mesh's texels (the slot they lie in, whatever list carries it:
    the actors', the photo mode's rejected actors). A mesh whose texels run past its image's head or foot names its image's **column twin**: the image's
    columns over its whole page (256 rows), its own rows from its true texels, the rows around them the space's there, followed as the
    space is written (another model's image, or whatever was left: the picture main draws). Zone 63's shade is such a mesh: model 192
    (OBJ/C0.SHP), in slot 8 at (704, 0), has coloured polygons at rows 96-191 of its page, 64 rows past the foot of its 128, into slot
    10's rows, which are empty when it first draws and model 195's once that loads. Found on 2026-12-31 by the ending's rooms, by warp
    and by the story; the disc's only such model (202 SHP files, each one's rows against its own or its shared model's texture). S6,
    which takes the space away, must give those rows a source of their own. A textured actor mesh with no twin is a fault (`pc_image_twin_fault`: counted in
    `images {twins}` as faults, said once per record, texture word and cause, fatal in a test run). The causes: no image holds its
    texels, its unplaced image is gone or smaller than its box, every twin is taken, or its image is larger than a twin. In a player's
    game the mesh is drawn as before S2, from the page its texture word names (twin 0), which still holds the image's texels until S6;
    an unplaced body drawn so shows slot 0's texels, as the original did. The tests read the count and need 0, and `texture_slots_smoke`
    forces both kinds (no image, pool full) to prove the fault is seen. **The offset is temporary:** the
    instance carries the twin's id and the image's place in its page, and only the texel fetch (`native_frag.glsl list_texel`, every
    pass of the native lists) reads the twin at the polygon's (u, v) less that offset. The mesh keeps its page UVs, so every key
    (material, emissive, tint, atlas motion) stays the page's. A polygon's box outside its image is a fault (the containment test in
    `boot_sdk.c pc_image_twin_for`); a texel outside it in the shader is drawn magenta, never read from another page.
  - **Still reading the space after S2** (each moves in a later slice): the rays (`rt_common.glsl`, `probe_bvh.glsl`, `rt_skin.comp`
    through `ray_res` / `texel_page`; S3), the emissive index sets (`emissive.glsl`, on the page's layer; S3), the material, variant
    and tint keys (page coordinates; S3), the atlas motion's source (`native_frag.glsl atlas_motion`; S4), the packet path
    (`hw_frag.glsl`: no actor draws there, by the census), the readers (`ui_upscale`, inspect picks; S3), the OpenGL renderer (left
    to break), and the rooms' gimmicks (chests, levers: `vs_actors_placeGimmick`, drawn by the actors' builder with no actor, their
    texels at page 0x11 in no image; counted as unowned by `images {twins}`; they get an image of their own in S5).
  - A twin holds a page of its image's texel size (an 8-bit image up to 128 words a row, as The Paling's boss's 128 x 256), not only a
    4-bit page's 64 words. Parking stays at 64 words (`boot_sdk.c pc_image_move_tenants`): no claim reaches a wider image's place today (lent pages 25-30
    hold none), and one that did would fault there, before any twin.
  - The parts of a two-part enemy hold the slots they draw with (the commit before S2), so an actor's image lives while any part
    draws from it. A state saved before that commit (format 58) frees the image under the second part, which a build with the twins
    stops at: S2 lands after format 59, which refuses 58.
  - Found on the way, fixed before S2 (the original's mistake): an actor's two weapon model records are
    `vs_battle_wepModels[slot * 2]` and the next, a table of 20 for actors 0-9. An actor in slots 10-16 read past it, on the PS1 into
    `vs_content_lastAssetRequestType` and `vs_field_gimmickInstances`, here into `vs_actors_sharedSequenceData` and the actor records,
    and set its weapon flags there: a two-part enemy's second part in slot 13 set the weapons' "shown" bit in records 2 and 3 (record
    3's texture slot count one more, which its release took as one slot too many), one in slot 12 in Ashley's records 0 and 1. The
    disc's rooms never put an actor with a record past slot 9 (enemies 2-9, second parts at most 9, script actors 2-9, and the room
    objects in 10-15 are gimmicks with no actor record); the training spawn could. Every index into the table goes through
    `game/battle/weapon_records.zig` (C: `pc/src/weapon_records.h`), none past it; a weapon's load into a record past it faults by
    name (`parse_wep.zig`), and the training spawn takes an armed enemy in slots 1-9 only (`weapon_records_smoke.py`). Known, not assumed: a room's
    unload removes actors 2-15 with their second parts (`vs_field_unloadCurrentRoom` -> `vs_field_removeRoomActors` ->
    `_removeActorAtIndex`, slot + 4 for a two-part enemy), so a room's spawns find only Ashley's records (0, and 1) from before:
    a second part's slot is its room's own, at most 9.
  - **Unplaced textures.** A model's load that finds no texture slot (slots 4-11, or 12-19 for records 1 and 16, full) and cannot take
    the slot-20 fallback (page 31 held, or a texture of more than its four slots: the original took slot 20 for an 8-slot texture too
    and counted slots 24-27, past the table of 24; here that is unplaced as well, `parse_shp.zig`) was drawn by the original with slot
    0's texture: another's texels, counted as one more of slot
    0's users. Here its texture is an image of its own **born parked** (`boot_sdk.c pc_image_unplaced_place`): its texels in the image
    table's kept strips, no place in the space (none taken, none written, none ever moved into: a place freed later is not taken), drawn
    through its twin. Its record keeps the game's values (textureSlot 0, a count of one) but holds no slot (`holdsTextureSlots` 0, no
    refCount), and the host reads neither for it:
    - who draws with it is the table entry's mask of actor records: the load's record, a copy of it (`parse_shp.zig .copy_shared`) and a
      part that references its texture (a two-part enemy's second, `f.shares()`), each added once (a second add faults); each record's
      release (`vs_content_releaseActorModel.zig`) takes itself out, the last freeing it. A record is in the slots' refCount or in a mask,
      never both (a release that is in both faults). S6 should leave one of the two: the slots' counts go with the slots.
    - every reader of an actor record's `textureSlot`: `actor_prepare.c` (the draw's page word: for an unplaced record the page word
      keeps slot 0's page with the image's texel size, and `actor_native.c actor_twin` reads the image's twin by the record, never slot
      0's: `pc_object_native_image`; photo mode's rejected actors are drawn there too); the texture moves
      (`vs_actors_textureFrameMove`, `vs_actors_textureOverlayMove`, `vs_actors_stepTextureScrolling`: through `model_images.zig
      moveFor`, into its kept texels, its own texture as a scroll's source); `parse_shp.zig fix_uvs` (not run for it: its texture
      coordinates are the image's own, and a referencing part of it skips it too); `.copy_shared` and `f.shares()` (above);
      `vs_content_releaseActorModel.zig` (its slot block runs only for records that hold slots); `texture_slots_smoke.py` and
      `bestiary_zud_probe.py` (reports). The palettes are not read by `textureSlot` but by the record (`object.index`). No effect reads
      it: the effects that draw an actor draw it through `actor_prepare.c`.
    - Still on the space for it after S2, as for every actor until S3/S4: the rays, the emissive sets, the material keys and the atlas
      motion of a scroll read the page its page word names, slot 0's, which holds another's texels (main reads the same page, its draw
      too). Its scroll is made into its kept texels with no in-between motion.
    - How many at once (the records and strips): the disc's rooms (each room's placed enemies at their worst flags, with every object
      its scripts load, `ZND` enemy records, `MPD` spawn lists and the scripts' op 0x20) never run out of slots in the game's order of
      loads; in any order, or with page 31 held by other than an actor, one at most (zone 27 room 0 in the worst order; 5/1 with its
      scripts merged), two with the debug zone 250's event 511 (the same with an 8-slot texture past slot 20 counted as unplaced: no room's order reaches it). The table's size alone would allow 13 (14 records of 3-4 slots past the
      three loads the ranges take). So two records, and eight strips: the widest texture of the disc (256 x 256 at 8 bits, 128 words a
      row, eight strips of 32 rows) or two of up to four slots. A load past them faults by name and fails; it never takes slot 0's
      texels. Seen in play: none (read from the disc); seen in tests: the spawns of `texture_slots_smoke.py` (`twenty`, `unplaced`).
    - Save state format 66 (two more records, eight more strips, the mask). Save, load, rewind and engine reload keep it with the table
      and the strips; its twin is copied again from the strips.
  - Effect 272 is reached in play: defeating actor 79 in zone 27 room 1 (The Paling) meets the room's kill trigger 3, which runs
    `EVENT/0044.EVT`, whose op 0xA0 plays effect 272 (its images at pages 25-31). No action carries it (the action table's effect is a
    byte).
  - Pool: measured with a full fight plus effect 272, and `fills_refused` must stay 0. The twins take their layers from the pages'
    pool (`tex_layout.glsl VK_TEX_LAYERS`, 144). The refusals first seen after a rewind (187 at twenty then unplaced, 52 in
    `texture_slots_smoke`'s effects-free) were no shortage: the restored frames kept their old recording numbers, so every layer
    stamped since the mark stayed kept (fixed by `tex_keep_floor`; 288 layers were refused alike). The layers in use (bound, or kept
    by a recording) peak at 58 over all of `texture_slots_smoke` (twenty, unplaced, eight, the menus, both effects variants) and at
    41 through The Paling's death with effect 272: 144 holds that peak 2.5 times over, so the pool stays at 144 (palette slots peak
    at 78 of 1024). `texture_slots_smoke`'s health check holds `fills_refused` at 0. Cost: frame time in a fixed fight against main,
    twin copies and bytes per frame (an idle fight close to 0), and the store's memory. Check: golden frames, the fight lane and
    `build_compare --present` at 0 differing frames, `tex_resources_smoke` `tex_unresolved` 0, `material_migration_check` keys equal,
    the blink scene frame by frame against main, Death under effect 272, a photo-mode picture in the opening with candidate actors.
- **S3 Rays and readers by image.** BVH and `ray_res` image entries, the emissive index sets, and inspect picks. The material,
  variant, tint and emissive keys move to the image's coordinates (with S4's atlas boxes, the last users of the page offset). Check:
  PTGI paired frames within the old path's own noise; `tex_resources_smoke` with GI on; the emissive suites; `material_migration_check`.
  See "S3 as built".
- **S4 Moves into the twin.** Moves and the patch write the twin (host copies), and the atlas motion uses image boxes. Check: the
  opening's blink (`moves` case) equal to S2's run, `cutscene_player_smoke` digests, scroll smoothing captures.
- **S5 Gimmicks by image.** The rooms' gimmicks (`vs_actors_placeGimmick`: chests, levers, and anything else the room's gimmick table
  places; the one builder take with no actor, named there through `actor_native.c pc_object_native_gimmick`) get an image of their own,
  "gimmick.<room>.texture" at page 0x11 (64, 256) where their loader writes it today, with its palettes at (0x300 + slot * 16, 0xED /
  0xFF), freed with the room. Their instances then take a twin as the actors' do, the unowned count falls to 0, and the named take is
  deleted: every take without an image faults. Check: a chest (opened and closed), a lever (pulled), a door if it draws by the same
  path (found by the take's census first), each main against branch, pictures equal, and `images {twins}` unowned 0 over those scenes
  and the fight.
- **S6 Off the space.** Model and weapon images get no place, and the ETM becomes a host image read by the moves. The save state
  chunk and its format number come here. With no page left to read, a mesh with no twin can no longer be drawn from the space: S6
  decides what it does then (a hard stop only if nothing safer exists; S2 draws it from the space). It cannot land while any instance still carries a page offset (S2's temporary
  `render_instance.twin_place`): the offset and the field are deleted, and a check counts instances drawn with an offset over the
  fight, the opening and photo mode, which must be 0. Check: `texture_slots_*` rewritten (Death whole during Bloody Sin and effect 272, pictures
  looked at enlarged), the snapshot suites, the Windows build, golden frames. Negative control: an effect writing pages 25-31 with
  Death on slot 20; he must be whole during the spell in every frame, with main's picture beside it.
- **S7 Delete.** Everything in "What gets deleted". The lint baseline is lowered (`texture_space_calls` and `words` fall). Check: the
  same suites, and `ps1_address_lint`.

**Cost of the twin steps.** S2, S3 and S4 keep the space copy beside the twin, so every step can be compared picture for picture
against the current path, but they cost something while both are there. Each of them states it: frame time in a fixed fight against
main on a quiet machine, and the host store's memory. S6 must not be slower than main is today.

S2's cost, measured: The Paling's death (600 vsyncs from the kill), 8 alternating pairs against main, one game at a time. The CPU
takes +0.21 ms a frame on average (median +0.29, sd 0.65; the branch slower in 7 of 8) of about 20 ms, the GPU nothing. The store's
pool is unchanged (144 layers, 27 MiB). This is a cost to win back when the twins no longer need both paths (S6): the twins' host
copies are made beside the space's.

S2 and S3 are the largest slices.

## B12 and the classic path
- **B12** (rood.classic off packets, classic_parity retired). S6 waits for B12's S3 and S4, which delete classic_parity's packet
  comparisons: after S6 those would name pages the actors no longer use. There is no waiver. If B12 slips, the coordinator decides.
- **The classic look** (PS1 nearest textures, original framing) is unchanged. It is sampling and presentation, not place: the
  decoded layers are the same texels.
- **OpenGL** is left to break (owner, 2026-12-25: "Leave it to break, don't port"). OpenGL still reads the rectangle, so from S6
  its actors lose their textures. It is not ported to the host store. It must keep compiling, and GL-only bookkeeping that Vulkan
  does not need is culled as the slices reach it.

## Settled questions (2026-12-29)
- v is rebased in the mesh, with the cautions in "What the renderer needs". **Changed 2026-12-29 for S2:** the mesh keeps its page UVs
  and the instance carries the twin's offset (see S2), because the keys still read page coordinates; S3 and S4 move the keys, and the
  offset is gone before S6.
- The pool is measured in S2 (full fight plus effect 272, `fills_refused` 0).
- The store's words go in a chunk, and the format number is asked for at S6.

## S1 as built
- `tex_provider.h` `pc_tex_image_*`: a store's host images (64 ids), each with its words, a version from the versions' epoch, and a
  layer decoded whole when its version moved. A reset, feed or resync of the space leaves them. `pc_tex_current` knows image handles.
- `hw_cmd.h` `pc_hwc_image_{set, write, drop}` are records applied in order with the others (gpu_hw.c `pc_hw_image`, the null
  renderer's store too). `pc_hwc_image_read` is a request (`PC_RQ_IMAGE_READ`).
- `images.h` `pc_image_host` and `pc_image_host_place` add a third table of handles past the placed images. `pc_image_write`,
  `pc_image_read`, `pc_image_named`, `pc_image_create` and `pc_image_free` take host images. Page and palette words of one are an
  image fault. `pc_image_free_placed` leaves them (their loader gives them up). `pc_image_size_named` is the RPC's lookup with no
  fault.
- Until S6 the words are not in a save state, and the digest by image name does not cover host images. No game image is a host
  image before S2, and S2's twins are refilled from their space copies after a restore.

## S3 as built
- **Rays.** A mover's triangles carry its twin (rt_skin.comp: the image id in `info.z`'s top byte, the UVs less the twin's place, so
  they are the image's own), and `texel_ray` reads that image's layer (`tex_pages.glsl ray_image_layer`: the rays' table row, after the
  pages' head, has each host image's physical layer + 1). `pc_vk_movers` asks for the twin (`pc_tex_resource_image`); the refresh makes
  the twins asked for in the last three refreshes current in a pass of their own after the pages and palettes, stamped as they are. A
  layer the pool refuses is counted as unresolved (`rays_full`). The room's triangles and the probes' (ptgi.c) carry no image and read
  pages as before. The rays read no key plane: `surface_texel` reads the texel only.
- **Key planes by image** (`image_cells.h`). Every per-texel key the draw shaders read is one of 18 planes: the emissive slot, its
  amount, the glow colour (3), the material planes (roughness, specular, metal, the relief's two slopes and cavity, the graph's slot,
  the detail's binding and coverage) and the studio's tint (4). Materials by object (the variants) are keyed by object and UV box, not
  by page, and need nothing. Every reader goes through one rule, `plane_cell` in `emissive.glsl` and `rule_value` (image_cells.c) on the CPU:
  a draw through an image reads that image's area of the plane by its own coordinates, or the plane's "none" with no fetch when the
  image has no key there; anything else reads the space. The index sets read the twin's layer at the image's coordinates.
  - Storage: a second R8 image, 2048 wide. Its first 36 rows are the table, 16 bits by plane and image id (the area + 1, 0 none,
    0xffff read from the space), then from row 64 areas of 1024 x 256 cells, two a band, one for each (image, plane) that has a key. It grows by doubling its bands (a
    new image, all its rows uploaded again) up to the card's limit (16384 rows: 126 areas). When the card refuses the memory, that
    plane of that image is read from the space, where its keys still are until S6 (counted in `render_stats image_cells.refused` and
    said once in the log). No key is dropped.
  - The table is keyed by image id, not by instance: a room's polygons can name theirs the same way when rooms move (A7, agreed with
    the rooms' side on 2026-12-31: a room image is a page at a depth, so its UVs are its own and it has no place; one id per polygon,
    a flat varying where the actors have the UBO's twin; a fixed block of ids after the actors' 128 until S6, hence 16 bits). Only the
    actors' twins use it now. Two ids over one memory (a page seen at two depths) have two areas over the same cells; both follow a
    key write, since the bridge is keyed by the planes' rows, not by id.
    - Rooms (agreed 2026-12-31):
      - A room polygon carries one image id. room_texture (room_polygon.h) is the polygon's one opaque 32-bit value (its blend mode its
        own field, the palette word asked of it separately); it becomes the image handle (generation << 16 | index) without touching
        its readers again. The renderer gets the index as a flat varying, where an actor's draw takes its id from the UBO.
      - A room image is a whole page at one depth. Room UVs are page-relative and a page may hold several of the zone's TIMs, so an
        image per TIM would need a place; an image per page needs none: the shader reads a room's area at (u << depth, v), place zero.
      - Census of the disc's 512 rooms (483426 polygons): at most 5 images in a room (mean 3.4) and in a zone; five pages in the whole
        game (page words 17, 19, 20, 21, 22, after the texture-id offset), all 4-bit, 256 x 256 texels each; no page seen at two depths
        (no aliased pairs for rooms); a zone image drawn by 1 to 32 of the zone's rooms; 91 rooms draw no polygons.
      - Ids: a fixed block 129..133, one per room page, after the actors' 1..128: the same all game, their texels changing with the
        zone, their keys staying by place.
      - Zone change: the zone's TIMs replace the five pages' texels; the key writers (emissive, material, tint) re-key by content as on
        a load today, and the bridge copies the rows they report. VRAM animations (325 rooms) change texels, not keys.
      - Busiest case: 5 images x the planes with keys, one 1024 x 256 area each; with the emissive slot, amount and three colour planes
        25 areas, 6.25 MB (all 18 planes would be 22.5 MB; no room keys all of them).
      - Until S6 rooms read through the bridge like everything else placed in the space; after S6 room images have no place and their
        writers key by image directly.
  - **The bridge (deleted by S6).** The writers still key the space (the catalogs match uses there). Each area is a copy of its image's
    rectangle: made when the image is first drawn at a place (before that draw), brought up to date where its rows differ when a
    plane's rows there change (the map's, the material planes' and the tint's dirty rows, each frame), let go when the plane has no key
    left or the image is not drawn for 600 game frames. The rows copied and their bytes are counted (`render_stats image_cells`). An
    unplaced image (no place) has empty cells until S6. S6 makes the writers key by image, and the copies and their counters go.
  - The instance carries its twin's page word (`render_instance.twin_page`, 0xffff for an unplaced image) beside its place: the area's
    source. S6 deletes it with `twin_place`.


## A7's rooms' storage as built
- A room polygon names its image: `room_polygon.h room_texture_image` gives ids 129..133 (`ROOM_IMAGE_FIRST`, one for each page word
  17, 19, 20, 21, 22 at 4 bits; `room_image_page` the other way), 0 for any other page or depth (read from the space at its page, as
  before). room_native.c puts it in `render_polygon.image` (textured polygons only), the mesh's vertex carries it (the two bytes of
  `mesh_vertex` that were padding: the vertex is still 44 bytes, so rt_skin.comp is unchanged) and native.geom hands it to the
  fragment stage as the flat `v_image`. A polygon drawn with halved UVs (the page before) or with an instance's texture override
  reads no image. native_frag.glsl: an actor's twin from the UBO first, else `v_image`, at place zero and size (256 >> depth, 256);
  its texels and the index sets still read the page's layer.
- `image_cells.h` `PC_IMAGE_CELL_IDS` is 133: the twins' 128, then the rooms'. A mesh knows which room images its polygons read
  (`mesh_slot.room_images`, kept with an update's old ones), and each draw of it names them to `pc_image_cells_draw` with their page
  word and the whole page as the place, as a twin's draw names its own: the same bridge makes, copies and lets go their areas.
- `render_stats image_cells.room_areas`: the areas the rooms' ids hold. `image_cells_smoke` keys a texture of the save room as well
  as Ashley's and checks the rooms' areas, the two rules, and the refused card's frame, which is the areas' frame pixel for pixel.
