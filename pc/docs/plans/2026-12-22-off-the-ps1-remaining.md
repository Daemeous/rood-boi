# Finishing off the PS1: remaining ties and order (2026-12-22)

Base: main at ffd6df032 (T5 plan 4a414cfaa and T5 slice 1 have landed). Every area map below was checked by a critic against the code. Where the map and the critic disagree, this document uses the critic's numbers. Sizes are in agent-days. "Core" means what is needed to be off the PS1; "optional" items are marked as such.

## 1. Summary table

| Tie | Status now (verified) | Sites remaining | Core size | Depends on | Player-visible effect |
|---|---|---|---|---|---|
| T1 logic clock | The game frame is 2 or 4 NTSC fields (`PC_FIELD_NS` 16683350, pc/src/game_clock.h:19). The value is game logic; only its definition is a tie. | 1 constant plus pacing users in boot_window.c (82, 89, 1147-1370) | 0.5 | owner decision D3 | None |
| T2 logic rate / in-betweens | Slices 1-5 are done. Phase lists (slice 6) are live: `pc_frame_variants_*`, `phase_pick`, `ui_phases`, and three Lua `M.at` (pc/plugins/rood.classic/main.lua:1140, 1167, 1271). ui_motion replay is still used by limb leaders, target names, text fade, the default bubbles' GROW (pc/src/ui_bubbles.c:695) and the dialogue-end SLIDE (boot_runtime.c:2063). Cuts are guessed (gpu_hw.c:8285) and the shown frame is picked by display area (gpu_hw.c:8373). | ~83 (75 mapped plus 8 critic misses: boot_runtime.c 1873/2168-2227, gpu_hw_photo.inc:26/1017, gpu_hw.c:3265, bubble_native.inc:44, affected.toml) | 14.75 (+3 optional S9) | T5 frame-buffer slice and #89 before S6 | Classic Map and minimap turn continuously. The menu background fades smoothly. Limb leaders and target names glide. No smears across camera cuts. |
| T3 scanline budget (residue) | Deterministic, but game code still counts work and waits in NTSC lines (boot_runtime.c:2481-2493, cap 262; ENDING D4.c:1366; TITLE 22C.c:2781). | 4 | 0.5 | none | None |
| T4 GPU packets / ordering table (residue, row says done) | Items are lowered back to GP0 words and parsed (draw_items.c:1703 `lower_item`; boot_runtime.c:1720 `commands()`; boot_gpu_polygons.inc / boot_gpu_lines.inc). Draw order is still a 0x822-slot PS1 ordering table in the heap (game/battle/battle_exec.zig:125; INITBTL 18.c:493). | ~250 (nextPrim ~96, ot parameters in ~30 files, 21 `pc_frame_place` callers, render.h:352/387) | 4 after T8 S6 (the lowering itself is in T8 S6) | T8 S6, T8 S9 | Less CPU per frame. With a free camera, effects sort correctly. |
| T5 texture space | The game array and `rvram` are gone. Still present: a 1024x512 R16UI picture in the Vulkan image (vk_hw.h:88), `texel_at` (shaders/vulkan/vram.glsl:6) plus three more decoders (emissive.glsl:42, text_dist.glsl:75, GL string shaders gpu_hw.c:1061 and render.c:2882), render targets of 1024·s x 512·s (vk_hw.c:173), `present_vram` (vk_present.c:1573), drawn pixels written back into the VRAM picture (gpu_hw.c:5635/5791, vram_from_target.comp), and CPU mirrors (hw_calls.c:207, emissive.cpp:2943, engine_reload.c:114). | ~3200 word sites; lint undercounts by ~43 call lines, ~51 frame-buffer references, 11 drawModeWindow calls, ~40 env lines and 49 Python tools | 29 (+0.5 lint in phase 0) | owner D16-D19; frame-buffer slice shared with T6 V5 | Nothing while faithful. Later: HD texture and palette packs, larger sheets. |
| T6 320x224 / 4:3 | The record is native (view.c). Lint 0 is only because things were renamed (ps1_address_lint.py:135-142). Still present: the GTE squeeze (PsyX_GTE.cpp:556), the projection hash log (:62), `pc_gte_anchored` (40 hits in 15 files), the 2D placement guesses (gpu_hw.c:341, side_paint 4295), menu edge heuristics (menu_edges.h:40), and 4:3 game-side culls and clamps. | ~440 | 17.5 (+3 optional S8) | owner D11-D15; V5 with the T5 frame-buffer slice | At 16:9 and wider: damage and status labels, rain and sparkles stop popping or clamping at the 4:3 band. Fewer misplaced 2D elements. Menus slide from the true view edge. |
| T8 classic 2D | Typed items, records and text census are done. Still PS1-shaped: GP0 lowering, 2D replay in-betweens (gpu_hw.c:7483), records captured from items (pc_ui_cell tpage/clut), text found by sniffing texels (ui_text.c:657), the immediate DrawPrim path (77 `vs_now_*` calls, plus gim_text.cpp:533), rood.classic re-emitting packets with a parity gate, MENUF CLUT pulses (3B8.c:1371, 1409), the timer, SCREFF2 (0.c:23), and Map scanline spans (map_view.c, draw_area_map_screen.zig:64-194). | ~650 (inflated counts corrected: sprite_item ~114, vs_now_ 77) | 36 (S1/S2 are merged into T2) | T5 6d/6e for S9; T2 bridges for S8 | MENUF pulses smooth. The Map never drops to 30. Less CPU work. HD UI sprites become possible later. |
| T9/T10 disc queue, overlays | Reads go by asset. Still present: the 32-slot queue (main.c:7976) with UB when full (main.c:9576-9591); 3 dead Error checks (9929, 10419, 10737); disc adjacency (MAINMENU+MENUBG main.c:41 and 58EC.c:768 +0x9000; MCDATA+MCMAN TITLE 22C.c:382); sector words in data (main.c:9601, 9618); statics reset keyed to the read (main.c:9498). | ~100 | 10.75 | owner D2 | Load latency can drop by about 2 vsyncs if chosen. The queue-full UB goes away. |
| T12 heap / arenas | Original capacity 0xF2000 (psx_types.h:25) at a fixed 2 MB window. The port arena is 256 KB with a 1 KB object cap (port_arena.zig:12). Boot fails if 0x1_0000_0000 is taken, on Linux and on Windows (boot_runtime.c:1136, 1258). Truncated pointer identities: sequenceBase (25AC.c:2386, 2861) and animationTableToken (MAINMENU 224.c:343; actor_animation.zig:113). | ~62 (23 capacity lines, ~15 base encoders, guards, tools) | 6.75 | owner D1 | The Ashley model and bestiary viewer never refuse with "no heap". Plugin and data content no longer runs out of memory. Boot no longer fails on a taken address. |
| T13 PS1 layouts (residue) | 102 SDK layout asserts (psx_sdk_layout.c); scratch.h PS1 sizes (13, 30). | see N4/N5 | in N4/N5 | none | None |
| T15 naming | unnamed_symbol is 0 (commit e523ff693); PS1_Ties.md still says 699. Some records are still named by offsets (vs_field_finishRoomLoad.zig:69). | doc fix plus a few | in phase 0 | none | None |
| T16 SDK/BIOS | sdk_bios_entry is 50 (27 game calls, 23 host shims). All are thin. | 50 plus libspu/libsnd/libcd headers, psx_sdk_layout asserts | in T16/T18 row | audio last (owner) | None |
| T17 save states / rewind | Format 35 (snapshot.c:1639), keyed to the build. Raw images with 101 encoded roots. Stack states at the title, loads and mid-stream/effect. Relocation exists but no suite proves it (snapshot.c:2338). Game image pinned at 0x18000000 and linked no-PIE (build_boot.py:2794-2809, 2892). | ~200 (overlaps T12 by 41) | 12.5 (+6 optional S4) | T12 S1-S3 first; T17 S6 (tools) before S3 | Save states could be taken or refused cleanly anywhere. With optional S4, states survive updates. |
| T18 sound | Register page `pc_spu_regs` (25AC.c:175, hw.h:7), fixed SPU-RAM layout (sound_bank.c:24), software SPU core, CHUNK_SPU. Ticks run at 239.76 Hz on both the device and headless clocks. | ~140 | 11.25 (T16 and T18 together) | last (owner) | Only S6 (new engine) is audible: new reverb, cleaner mixing. |
| T19/T21 XA / movie | Native decoders. Still present: raw 2336-byte sectors at runtime, sector clocks (xa_audio.c:310, movie.c:154), a 1470-frame lead-in that re-arms after every underrun (xa_audio.c:289), intro audio fed from the game thread, St-ring mimicry (movie.c:24-38), CdMix via two routes (25AC.c:810, main.c:9522). extract_disc.py:19 skips the XA streams. | ~48 | 8 | small clocks (in flight); S6 waits for T18 | The intro no longer has sound gaps after a hitch. The ending music may start 33 ms sooner. |
| T20 controller | Native snapshot. Input is read before the field's wait (snapshot.c:470-480) and the SDL pump runs on the window thread (host_thread.c:308). Still present: the PS1 pad struct and libetc bits (654 PAD* uses, 36 includes, plus host UI writers container_bridge.c:2087 and data_bridge.c:569), dead analog and port-2 paths (main.c:9186, 9182). Latency has never been measured. | ~775 (mostly renames) | 7 (+2 optional T20-6) | T17 for the struct bump | Up to 1 field (about 8 ms average) less input lag. Optional analog targeting. |
| T22 native saves (residue) | Save list pictures are placed in VRAM at x 640 (save_picture.cpp:39, setting `save_picture_vram`). Tests still feed the game PS1 card images (memory_card.c:138, run.py:1785, checkpoints.py:143). | ~5 code sites, ~326 test refs | in N7 and T5 6e | T5 | None |
| T24 effects / sky / weather | Plugin particles and fades are done. Still present: the sky is a GTE screen disc (sky_native.inc:124) that steps between ticks (gpu_hw.c:7615); weapon and bone trails are screen quads (vs_effects_drawTrailSegment.zig:14) that sample the frame buffer (mapTrailFramebufferTexture.zig:30); effects are sorted by game-camera otz (prim_native.inc:205, 408) with 36 per-plugin `vs_gte_project` calls; weather culling is 320-px; a prim fallback (prim_native.inc:227); GI reads VRAM (environment.cpp:146-205). | ~180 | 13 | T5 naming for S2; owner D20 | Sky turns smoothly and follows a free camera. Trails become world ribbons. Correct effect sorting under a free camera. |
| N1-N9 new (section 2) | Not in PS1_Ties.md | see section 2 | ~26 | various | Mostly none. N3 makes host effects time-correct. |
| Phase 0 docs/lint/cull | (section 4) | | 2.5 | none | None |

Overlaps were removed once: T2/T8 (phase lists and ui_motion are counted in T2), T12/T17 (heap capacity uses counted in T12 S1/S4), T5/T6 (frame-buffer positions counted in the T5 frame-buffer slice).

## 2. New ties not in PS1_Ties.md

**N1. Draw items lowered to GP0 and decoded by an emulated FIFO** (T4 marks this done).
- draw_items.h:15-18 calls it "the transition's lowering".
- `lower_item` (draw_items.c:1703) writes a 20-word stride per item.
- `commands()` (boot_runtime.c:1720-1802) decodes E1-E6, 0x80 copies and no-op codes "as on hardware".
- The same path is fed by `pc_frame_table_draw` and `pc_draw_immediate_packet` (boot_sdk.c:256, 270), the `gpu_draw` RPC (dev_rpc.c:5500, used by flipped_sprite_smoke.py and ui_lines_smoke.py) and the stream digest (boot_runtime.c:1320, 1619).
- `pc_hw_set_flipped_uv` (gpu_hw.c:194) copies emulator texel rules.
- Slice: T8 S6.

**N2. The PS1 ordering table is still the draw-order model.**
- vs_render_legacyOrderingTables (0x822 entries, double-buffered, battle_exec.zig:125) and 0x20000-byte primitive arenas (vs_field_finishRoomLoad.zig:25).
- Marker packets with a GP0 tag (draw_items.c:2686; render.c:1396-1407).
- `pc_frame_move` at OT+0x2084 (draw_items.c:2751).
- Photo mode finds the 2D layer by slot index (boot_runtime.c:2097).
- Painter-order defaults `pc_native_actor_order` and `pc_native_room_order` = 1 (render.c:50, 59).
- Saved in states (snapshot.c:854, 1092).
- The lint reports `ordering_table` 0 only because the names were changed.
- Slice: N2 "layer keys" (4 days), after T8 S9.

**N3. Host time counted in NTSC fields.**
- About 20 sites convert `pc_vsync_count()/59.94`: particles.cpp:179, glows.c:673, atmosphere.cpp:202/851, fog_sim.cpp:29/422, lights.cpp:306, post_profile.cpp:1443, camera_stick.c (8 sites), savestate_slots.c:140.
- Others divide by 60, so two clocks disagree: material_graph.cpp:1151, gim_text.cpp:294, cutscene_panel.cpp:507.
- User and plugin durations are in vsyncs: project_settings.cpp:844 `qol_fast_travel_prompt_hold`; rood.hud main.lua:90; Lua `rood.vsync` (rood.lua:116).
- Slice: one host game-time clock in seconds, with settings converted (2 days).

**N4. Executable data imported by PS1 byte layout.**
- `pc_import_data_load` (pc/src/import_data.c:80-104) memcpys 83 regions, about 1.57 MB, from SLUS_010.40, BATTLE.PRG (one region is 521,576 bytes), TITLE, ENDING and PLGxxx.BIN at fixed offsets.
- 76 regions are raw copies and 7 are widened word by word. The manifest comes from build_boot.py:2556-2572.
- The globals must keep PS1 field order and padding. They are checked only by size and sha256.
- Slice: decode into named native records (6 days, after T17 S1 because it uses the same layout tables).

**N5. Disc formats consumed raw at runtime.**
- MPD/ZND headers are read at fixed offsets (BATTLE 146C.c:2176-2203). The 24 room parts rely on struct-field adjacency (load_mpd_room_section.zig:27-60).
- Room animation is done by byte edits of polygon records, which room_native.c:343 notices by diffing words every frame. There are 8 rewriters, for example vs_field_swapRoomGeometryRedGreen.zig:17 and vs_field_offsetRoomTextureIds.zig:28.
- Models and animations are decoded from packed streams every frame (native_model_formats.h:43; vs_actors_decodeAnimationTrack.zig:21).
- Effect packages are walked raw (effect_package.zig). About 159 Zig files use align(1) casts.
- Slice: decode once into native rooms with animated parameters, native meshes and clips, and named effect records (12 days). It overlaps T5 6a/6b.

**N5a. Rooms: animated parameters, not byte edits (scope 2026-12-30).**
- Measured (a timing build, 1200 frames each, no re-decode seen): the per-frame compare (`mesh_follow`) costs 0.007 ms in zone 48 room 10 (65 groups, 1199 polygons) and 0.006 ms in zone 9 room 17 (44 groups, 870, a save point); decoding the whole room once costs 0.04 and 0.02 ms. N5a buys no frame time. It buys one owner per room fact: the inference that reads UV offsets back out of the polygons, the word masks and the per-frame copy of every block go.
- The polygon writers (the bytes `mesh_follow` diffs for):
  - `vs_field_scrollRoomTextureCoordinates` (effect kind 2, ticked by `vs_field_updateRoomEffects` from `vs_field_drawRoomScene`): every save point's sigil and light column, 1590 effects in 372 rooms. room_effects.c models it, but reads the offset back from the UV bytes and un-models an effect whose bytes do not fit.
  - `vs_field_advanceRoomTextureFrames` (kind 0): no room uses it; modelled the same way.
  - `vs_field_swapRoomGeometryRedGreen`: the frozen tint of moving platforms (`swapsColorsWhenFrozen`, section 12), toggled by `vs_field_setPlatformFreezeAppearance` (script op 0xb7 sub-op 12; the 180-tick freeze of action-queue kind 7). Only the compare catches it (a whole-block re-decode); scene_capture does not follow it.
  - `vs_field_offsetRoomTextureIds(11)`: once at load, before any host decode; a constant of the decode, not an animation.
  - The trigger marker's quad (146C.c `vs_field_triggerMarkerBlock_t`): its own packed block, filled each frame.
- Not polygon writers: the group-record writers (hide/show 0x100, the camera's 0x1000, swapped flag words, the depth bias at +2, platform positions, rotations) write named fields of the 64-byte group record (mpd_geometry_group.zig), which the draw reads each frame without a decode. They stay. `vs_field_animateRoomTextureImages` (kind 1) copies texture memory only.
- The parameters already live in saved state: the effect records (tick, frame, current U and V) are section 0xC of the room's heap block, and the tint is `vs_field_isPlatformFreezeTintActive`. A save state needs nothing new; a save anywhere records no room geometry (it refuses a room whose parts changed after entry, room_state.c) and is untouched.
- Readers of the polygon bytes: room_native.c (meshes, black shells, save points, editor groups), room_geometry.c `pc_room_group_packets` (the semi-transparent polygons, every frame), scene_capture.c (the world triangles that ray tracing, path GI, probes, shadows, glows, emissives, lights, particles, occlusion, walls, the camera, the editor and `scene_dump` read), room_flames.c, and studio_stage.c (writes the format). Collision, the map, the room browser, room state and save safety read other sections or the disc.
- Passes, each one writer end to end with its byte path deleted in the same commit, snapshot format 63 for the first:
  1. UV effects (kinds 0 and 2): the writers keep their records and stop writing the polygon; room_effects.c reads the record's offset; mpd_polygon.zig, the read-back and un-model path and the word masks go. Gate: texture_animation_smoke, a save point room's states equal.
     - Done 2026-12-30 (format 63). The record's byte after the polygon's offset, which the room's setup sets for every kind, is `unstepped` for these two: the writer clears it at its first step, and until then the polygon is drawn with its own UVs (in 53 of the disc's 1590 effects they are not the base UVs plus any offset, so the base re-decoded those rooms' meshes at every step: 39 to 49 updates in zone 47 room 0 over 30 frames; now 2, the retag at the first step). A mesh is decoded again only when its own polygons' tags change. scene_capture keeps reading a polygon's own UVs before the first step (nothing writes them). The `ROOD_UV_EFFECTS=0` path and RPC `graphics uv_effects` are gone. Pictures equal frame by frame with the branch's base, raster and path-traced (24 to 30 frames each): zone 9 room 17 (the save point's sigil and light column, two texture copies), zone 22 room 0 (a scrolling texture copy and a scroll) and zone 47 room 0 (seven of the 53), from the room's entry too, with frame interpolation on and off.
  2. The frozen tint: a group parameter from section 12 and the tint flag, applied by the decoders; the swap's byte loop goes, and with it `mesh_follow`'s compare for room blocks. Gate: a freeze case in a platform room.
  3. One decode: room_native's native records serve scene_capture, `pc_room_group_packets` and room_flames; the texture-id offset folds into it (A7 turns the page into an image handle). The trigger marker draws from its fields.
     - Done 2026-12-31: the trigger marker draws from its place and shade (no block written); every reader (room_native's meshes, black shells, save points and editor groups, `pc_room_group_packets`, scene_capture, room_flames, studio_stage) reads one decode of a block's polygons (scene_capture.c `pc_room_polygons`, room_polygon.h), compared with the block's words once a frame in place of room_native's per-mesh compare. Pictures, `scene_dump`, flames and room groups equal the base's in 54 rooms visited in one run. Left: the texture-id offset (waits for A7).
- The packed polygons can be freed after the decode only once pass 3 lands and a resume rebuilds the room from its file (C8's spans); that is not in N5a.

**N6. Out-of-bounds reads whose results depend on memory layout.**
- hp_healed.zig:29, vs_battle_playSpellCastAnimation.zig:50, vs_render_updateGimImageSet.zig:37, vs_battle_drawEquipmentStatChange.zig:63, vs_actors_setRoomActorScale.zig:7, and table adjacency emulated in boot_sdk.c:371.
- The native neighbour data decides the result, so these are not faithful to the PS1 either.
- Slice: give each a defined value (1 day; prove with determinism and the affinity tables).

**N7. Tests and tools speak PS1 shapes.**
- Tests boot from PS1 card images (run.py:1785, card_fixtures.py; ~326 refs). Checkpoints are reached by vsync button scripts through the card menu (checkpoints.py:143).
- The `vram` digest is used as a state key (snapshot.c:2490; determinism_smoke.py:45).
- The `texmem` RPC tests read fixed VRAM spots (options_classic_smoke.py:483, ui_map_smoke.py:178).
- 320x224 and 2048x1024 asserts (rpc_smoke.py:37/44).
- The Lua API `rood.draw.image_store` takes VRAM rectangles (lua_api_hud.cpp:1463; docs rood_hud.lua:386).
- Slice: JSON save fixtures, digests by name, and the Lua API deprecated to named images (2.5 days). The rest goes with T5 and T8.

**N8. Stale PS1 vocabulary and dead code.**
- KSEG and scratchpad text: dev_rpc.c:479/1205/4519, battle_movement.c:84, player_bridge.c:25, map_view.c:5-48, classic_hook.h:6.
- Retired CPU rasterizer and `ROOD_SCALE=0`: draw_items.h:17, gpu_hw.c:233, ui_bubbles.c:18, dev_overlay.cpp:969.
- 17 `INCLUDE_RODATA` markers (2842C.c:276 and others).
- PORTING.md:106/314 still describes `psx_get`.
- CPU-Oracle.md:3 and Oracle.md:48.
- Dead `vram` reads: font_match.py:216, state_rewind.c:326.
- The psx_sdk_layout.c header still talks about 32-bit.
- 32-bit snapshot text (snapshot.c:38) and i386 asm (snapshot.c:251-288; state_rewind.c:491).
- Cull in phase 0.

**N9. GTE control registers written by number** (T7 residue): boot_sdk.c:221-231 (CTC2 24-30) and the Zig register contexts (weighted_sum.zig:9). Check whether this is only an API shape. If so, rename to a projection record (0.5 days).

## 3. Corrections to PS1_Ties.md

- **T2:** the section's Status paragraph (~166-169) says slice 4 is on t2-art and slice 5 is not started. Both have landed (4a-4d on 12-13, 5 on 12-17). The "Player feels" list is also stale: status, emote and ability icons, targeting markers, menu windows, gauges under menus (46a8d49ac), title items, texture animation and vertex morphs are all native or evaluated at t. Row 73's Status column is already current. Its stepping list should become: map rooms, minimap, menu background, limb leaders, target name, text fade, bubble grow, effect patches, cut inference.
- **T4:** "done" hides N1 and N2.
- **T5:** "no VRAM array on either side" is false. See the Vulkan R16UI rows 0-511, `present_vram`, the write-back and the CPU mirrors listed in the table. The T5 and T8 "Depends on" lines form a cycle. The correct order is T5 before T8 S9.
- **T6:** "mostly native" is wrong. Lint 0 comes from renaming. `pc_gte_anchored` has 40 hits in 15 files, not 33 in 14. PC_LAYER_PROJECTED and PC_ITEM_SCREEN already exist, so V3 and parts of V7 are partly done.
- **T8:** the "14 bridges" evidence refers to the modern menus. Replace it with N1, the replay, captured records, the immediate path, rood.classic packets, MENUF pulses, the timer and SCREFF2.
- **T9/T10:** there are 4 longjmp sites (main.c:8361, 8398, 8452, 8467), not one. The three direct ones defer `_enterPhase`'s resets rather than skip them, so routing them through `_enterPhase` would be a behaviour change. The T9 plan's MENU12 note is stale (MENU12 is read alone, 2D10.c:1170). The Error state is never set (3 dead checks). The queue-full UB is not documented.
- **T12:** the capacity decision is no longer "open": grow, keep the out-of-memory handlers, no virtual budget. Also fix PS1_Ties.md:590, off-the-ps1.md:68, t22-native-saves.md:20, memory-lane.md 2.2 items 1-2, and event-scripts-as-data-design.md:135/472. Boot failure on a taken address happens on Windows too. sequenceBase arithmetic works for any base; what breaks it is splitting heap and port more than 4 GB apart.
- **T15:** unnamed_symbol is 0, not 699 (rows :86 and :389).
- **T16:** libapi.h and libetc.h are not sound-only (~35 files include libetc.h). Only libspu.h, libsnd.h and libcd's CdlATV go with T16.
- **T17:** the format is 35, not 34. Relocation is opt-in and unproven. The pinned game image and no-PIE link are missing from the text.
- **T18:** 239.76 Hz is used by the device-clocked thread as well (audio_output.c:188), not only headless.
- **T19:** the credits are frame-timed (ENDING D4.c:1095), not XA-timed; only the movie needs the sector clock. The lead-in re-arms after any underrun. extract_disc.py does not extract the streams.
- **T20:** the input path includes the window-thread pump. "Not measured" still stands.
- **T22:** not fully native (save_picture.cpp:39; tests use card images).
- **T24:** plugin particles and fades are done (census 2026-12-20). Missing from the text: trails, 36 plugin projections, the prim fallback, platform shadows (effect_native.c:277, room_shadows.zig:68) and the GI VRAM reads.
- **T3:** Oracle.md:48 and Cutscene_Player.md:180 still describe the host-clock scanline estimate.

## 4. Ordered work plan

Three workers. Each landing follows the testing budget (build, Windows check, quick verify, lanes only for touched paths, shared CPU lock), and drawing, text and perf changes need real-play captures. Unblockers come first: T5 before T8 S9, T12 before T17, audio last.

### Phase 0: truth and honest counts (one worker, 2.5 days, first)
1. **Doc corrections (0.75).** Apply section 3 to PS1_Ties.md and the plans. Proof: review. Includes T2 S0, T6 S0, T8 S0, T12 S0, T19 S0 and T24 S0 doc parts.
2. **Lint made honest (1).**
   - T5 1b: add `pc_texture_copy`, `pc_surface_clear`, `vs_main_loadClutTransition`, `texturePageKey`, `pc_insert_tpage`, `drawMode`/`drawModeWindow`, `vs_texturePageKey`, `pc_draw_env`/`pc_display_env`/`setDisplay`/`setDrawArea`, a `framebuffer_in_texture_space` rule, and a Python rule.
   - T6 S0: `display_4x3` over the renamed mechanism.
   - New `phase_lists` and `ui_motion` counters, including the boot_runtime.c, gpu_hw_photo.inc and gpu_hw.c:3265 sites.
   - A T8 meter (`vs_now_`, `pc_frame_lower`, `M.at.`).
   - `pad_bits` (named and shifted forms; dev_rpc.c:1116, boot_controller.c:14).
   - A note that io_register and gpu_packet_writes skip hw.h and 25AC.c.
   - Proof: ps1_address_lint_test.py, with the baselines raised and the reason in the commit.
3. **Cull (0.75).**
   - TITLE libpress/VLC_C.s and the 22C.c:21 include (not the header itself: psx_sdk_layout.c and 25AC.c still use it).
   - The `INCLUDE_RODATA` markers.
   - The N8 stale text, dead `vram` reads, i386 snapshot asm and the 32-bit text.
   - Proof: build, Windows build, snapshot_equivalence, movie_smoke.

### Lane A: texture space, then the renderer's input (T5 → T8)
| # | Slice | Proof | Size | Needs |
|---|---|---|---|---|
| A1 | T5-2 image table. Extend the existing `images` RPC (dev_rpc.c:4005); do not add a second one. | build_compare --states digest equal, tex_provider_test, golden 0 differ | 1 | P0 |
| A2 | T5-3 palette bank and slots 14+ as palette objects, per-draw versions | palette anim smokes, screen/menu fade, fight lane 0 differ | 1.5 | A1 |
| A3 | T5-7 frame reads and frame-sampling draws as render targets: TITLE, MENU5, render_text_immediate, drawFramebufferEffect, draw_screen_transition, Gim fades, SCREFF2 (704,256), trail page (mapTrailFramebufferTexture.zig) | menu/title/transition/text fade smokes, title dissolve golden, captures | 2.5 | A1 |
| A4 | **T5-FB (new) together with T6 S7 (V5).** Render targets are sized to the view, not 1024·s x 512·s (vk_hw.c:173, gpu_hw.c:1205). `vs_main_setFrames`/`setDisplay`/`setDrawArea` hand over handles, not positions (main.c:8072; TITLE 22C.c:2228-2247, 2579, 2783). `present_vram` is removed (vk_present.c:1573, gl_present.c:2166). The own_from_colour write-back is retired (gpu_hw.c:5635, 5791, 7429). Screenshots stop reading `display_source` (boot_runtime.c:2321). The movie becomes its own layer. | golden at 4:3, present_dump 0 px, screenshot tests (rpc_smoke 320x224 assertions rewritten), movie fit/fill at 21:9, captures | 5 | A3 |
| A5 | T5-4 handles everywhere. Delete the R16UI rectangle, `texel_at`, emissive.glsl/text_dist.glsl/text_overlay decoders and the GL string copies. The texture window becomes a wrap box. | golden, build_compare menus/fight 0 differ, emissive/material keys equal (material_migration_check.py), PTGI paired frames, text-box frame capture | 4 | A2, A4 |
| A6 | T5-6d/6e menu, TITLE, ENDING, NOW LOADING, HUD, font, GIM sheets as images; save_picture.cpp:39. **Done 2026-12-26.** Images by name with fixed homes in read-only data (pc/src/image_homes.h; S1 MENUF's end screens, S2a the interface and the menus' draws by handle, S3a/S3b the title's copies, the save list's pictures and the card sheet; the save_picture_vram setting gone, S3c). The image tables are host memory, out of the saved state; the texture memory's state digest is by image name. S4a: images the host places (pc_image_alloc/free, generation handles, one walk for every lookup by name, `images` RPC lists them; design pc/docs/plans/2026-12-25-t5-image-allocator.md). The GIM screens (S4b) and effects, ETM and SHP (S4c) are placed with A7. | build_compare all 15 menu routes at 4:3 and 16:9, title/gim smokes | 5 | A5 |
| A7 | T5-5/6a/6b/6c room animation, models, rooms, effects allocate images (6a lands with T17 S1 encoding). **A7-4 (2026-12-28): the effects' package textures are placed images ("effect.<effect>.<n>", game/battle/effect_images.zig); what is left is inventoried in 2026-12-25-t5-image-allocator.md.** **A7-S20 (named step, after every upload is a placed image):** a slot-20 model's image that a shared image's claim moves (the help's and the card screens' sheets over page 31) takes a free place anywhere, not only a lent page: today only 0x19 can take it while the menus are up, and with 0x19 held the image is parked (A7-4b, 2026-12-29: the host keeps its texels and puts them back when the claimer gives the place up, boot_sdk.c pc_image_unpark), so the enemy draws the sheet's or an effect's texels only while the claimer holds its place, the original's result. The step keeps it whole during the claim too, and parking goes. Also with it: emissive content keys include the page word (emissive_editor.cpp content_key), so a moved slot-20 texture's authored emissive does not match while it is moved; keys by image, not page. **A7-S20 is done by taking the actors' textures out of the space (2026-12-29, 2026-12-29-actors-by-image-handle.md, slices S1-S6): the models', weapons' and ETMs' textures become host images drawn by handle; S1 is the host image store; S5 waits for B12 S3/S4.** **Lint (2026-12-29): texture_space_calls fell 102 to 101 (A7-4b) by gathering the four texture moves' pc_frame_move calls into one wrapper (model_images.zig move), and 101 to 100 (the ETM slice) by writing the ETM as a placed image: the copies into the space and the ETM's place remain, and go in S4 and S5.** | texture_animation_smoke, model_ids_smoke, casts 0 differ, room build_compare; A7-S20: texture_slots_smoke menus-reserved and menus-full expect the enemy's own texels and no mark | 6.5 | A5; 6a also C6 |
| A8 | T8-S9 records from state with named sprites (sprite_item ~114, spriteItem.h ~190). The actors' draws by image handle are 2026-12-29-actors-by-image-handle.md S2-S5. | T8 meter 0, texture_space_words falls, paired frames 4:3/16:9, captures | 10 | A6, B9, B11 |
| A9 | T5-8 host readers by id; T5-9 state by id (incl. engine_reload.c:114, state_rewind.c:436, recorder images gpu_hw.c:6261); T5-10 delete the space (GL path per D17) | full affected set, golden, Windows, lint at 0 | 5 | A7, A8, C6 |
| A10 | N2 ordering table out: layer and order keys, painter-order rule as data, photo 2D by kind, snapshot links | golden, effect sorting smoke, snapshot_equivalence | 4 | A8 |
| A11 | Texture packs as plugins (D16, decided 2026-12-27): a plugin replaces a named image (a model's, a room's, a menu sheet's, a glyph's) with its own picture at any size, and gives the material maps beside it. By image name and palette, never by upload rectangle or VRAM page. A converter for existing Beetle and DuckStation packs maps their hashes to the names once, offline. Off with the plugin; the original pictures stay the default. | a sample pack replaces one image of each kind and unloads cleanly, golden equal with no pack, save states equal with and without a pack, a 4,000 image pack's load and memory measured | 2-4 | A9 |

### Lane B: presentation and UI (T2 bridges → T8 → T6)
| # | Slice | Proof | Size | Needs |
|---|---|---|---|---|
| B1 | T2-S1 menu background fade as a published level; delete `M.at.menu_background` and fade_end (hud_bridge.c:1811) | menu/fade_present/screen_fade smokes, 144 Hz ≥0.9 pairs change, same memory, capture | 0.75 | P0 |
| B2 | T2-S4 dialogue text fade and box close through the presenter, **all** bubbles (default GROW ui_bubbles.c:400/695 and the dialogue_end SLIDE boot_runtime.c:2060-2068) | bubbles_native, text_present, fade_present dialogue, ui_bubbles original and vector, `pc_frame_text_opacity` grep 0, capture | 2 | P0 |
| B3 | T2-S3 limb leaders and target name as records (owner D9 on the model first) | status/window/hud_marker present, targeting_smoke, captures | 1.5 | P0, D9 |
| B4 | T2-S2 native classic Map rooms and minimap presenters (pc/src/ui/ui_map_render.cpp is a reference only; keep MENU5's look and culling) | map/minimap present, frame_cost not worse, captures of turning | 2 | P0 |
| B5 | T2-S5 delete the phase-list and ui_motion bridges, including boot_runtime.c 1873/2168-2227, photo mode 26/1017, gpu_hw.c:3265, present_path.h, PC_ITEM_BUBBLE motion ids, phase_robust_smoke and its run.py/affected.toml entries, ui_phases setting, and `at` per D5 | lint counters 0, present_pacing 90/144/varying, interpolation, snapshot_equivalence, Windows | 1.5 | B1-B4 |
| B6 | T8-S3 MENUF pulses as tint ramps, timer as a text record | new fade_present scenes, text census | 2 | P0 |
| B7 | T8-S5 immediate screens as frame items, including NOW LOADING (main.c:8236, gim_text.cpp:533) and boot_sdk.c:256 | window_present file_*, title_fade, loading scene, determinism on a quiet machine | 3 | P0 |
| B8 | T8-S4 printers publish text (independent of B3) | text_native, status_labels, census 0 free glyphs, golden diffs named, captures | 4 | P0 |
| B9 | T8-S6 renderer takes items: `pc_hw_item`, delete lowering and packet arena, replace `gpu_draw` RPC and its 2 tests, stream digest by item | snapshot_equivalence, golden, build_compare menus --present 0 differ, vk_validation, frame_cost, Windows, 4K captures | 6.5 | B7, B8 |
| B10 | T2-S6 explicit cut flag and frames by serial (after T5 FB and #89) | present_pacing, interpolation, fades, golden; first add instrumentation counting heuristic cuts vs flagged cuts | 2.5 | B5, A4, #89 |
| B11 | T2-S7 plus T8-S8 UI pass composed independently; 2D in-betweens from the item list; replay is 3D only | all *_present suites, golden, GPU time at 4K, captures | 5 | B9, B10 |
| B12 | T8-S7 rood.classic off packets (per D6); retire classic_parity (.c, RPC dev_rpc.c:4509-4553, probe, waivers) and replace it with a record-level check; delete B9's `classic_items_as_words` encoder and its lint allowance | golden plugin on/off, Lua hot reload, captures | 5 | B4, B9 |
| B13 | T8-S10 SCREFF2 blur, distortion and vignette as renderer passes; MENUF draw areas as clip rects | effect capture at 144 Hz, golden at tick | 2.5 | B9, A3 |
| B14 | T6-S1 delete widescreen toggles and legacy branches (retire the comparison smokes) | golden 4:3/16:9, view_aspect_smoke | 0.5 | P0 |
| B15 | T6-S4 background record replaces side_paint and screen_owner (retire screen_owner_smoke, rewrite scanline_sides_smoke) | widescreen_undrawn at 21:9, captures | 2 | B14 |
| B16 | T6-S3 projected 2D declared (extend PC_LAYER_PROJECTED); delete `pc_gte_anchored` (40 sites incl. scene_submit.inc, widescreen.h) and the projection log | narrowed_2d, wire_sphere, golden 4:3/16:9/21:9, determinism | 3 | B14 |
| B17 | T6-S2 edge culls and clamps per D11 (labels, status, locked, rain zig:52, screen weather 320x240 generator, target-row start x=320, menu row x<320), plus a new cross-aspect determinism check | new 21:9/32:9 edge smoke fails before and passes after, captures | 2 | B16, D11 |
| B18 | T6-S5 placement declared (transitions draw_screen_transition.zig:78, scanline wipe, GIM fade; screen quads already PC_ITEM_SCREEN); guess counter driven to 0, then delete the heuristics | guess counter 0 on tours, golden 4:3, captures at 16:9/21:9 | 4 | B15, B16 |
| B19 | T6-S6 classic menu edges as data (coordinate with Daemeous) | menu_edges suites rewritten, captures 4:3/16:9/21:9 | 4 | B18, B12 |

**B4 notes (12-23).** The Map's untextured rooms, lines and marker tiles are shape records: each image reprojects their world corners through the game's own projection at the camera between the two frames (yaw, zoom and pan), with each corner's rounding from the game kept, so tick images match the game's. The minimap has no camera hook and moves its corners on screen between frames. The Map's textured icons and door markers stay on the packet path, stepping at the game's rate, until Lane A's native texture objects can be drawn from (a record carries no page or palette words). The afterimage MENU5 draws from the other frame buffer reads that buffer's game frame as composed at its own moment with its records drawn in: a frame that makes such a copy is composed again at t = 1 when it is closed and kept, tied to its recording, so the trails are the same at any display rate and whatever was presented; the kept pictures are forgotten with the recordings and the targets. The Map's backdrop at full level (B, as before B1) is right: the darken averages the backdrop with the frame before, which B1's backdrop record had left black in the live target. Camera steps past rood.classic's look.map_rooms / look.minimap limits are jumps.

**B5 notes (12-23).** The phase lists are deleted: `pc_frame_variants_*` and their scratch, `phase_pick`, the phase tags on triangles, glyphs and text pieces, `present_path.h` (the damage and word labels' world shift takes the two points directly), the `ui_phases` setting and its slider, the `phases` cost section, rood.classic's empty `M.at`, and `phase_robust_smoke`. A claim's `at` is accepted and not used (D5). The ui_motion ids and the bubble motion ids had already gone in B1-B4. RPC `text_glyphs` records lose their phase column (nine values). A talk bubble's vector geometry is built once a game frame: the classic claim's copy of the box, the same box by the same routine, takes the game's build and only moves its packets.

**B6 steps (12-25, per D10).** (1) The pulses: MENUF's `_pulseTimeAttackEnd` and `_pulseCubePuzzleEnd` (3B8.c) cross-fade two of the
screen's 32-colour CLUTs into the third (896..927, 511) by a weight of 0..16 a game frame, and upload it. They publish the two sources and the
weight now and the frame before; the sprites that read the pulsed CLUT are claimed as screen art cells (`PC_UI_SCREEN_ART`, quads as well as
sprites), whose present pass makes the palette on the weight's line at the image's moment (`tex_pin_made_palette`, as the title's labels).
At a game frame the made palette is the game's own (the same integer blend), so the game's rate is unchanged. (2) The time attack's timer
(5BF94.c `_renderTimer`, `PC_HUD_TIMER`) is published as a text record, its string and place, and the typography sets it; its digits change
once a game step. Proof: `fade_present_smoke` scenes `menuf_time_end_pulse` and `menuf_cube_end_pulse` (every image pair of the pulsed
pixels changes at 144 Hz, the game's memory the same at the game's rate), the text census (the timer's glyphs are not loose glyphs), captures
at 144 Hz and at the game's rate.

**B7 steps (12-25).** The plan's line numbers drifted: NOW LOADING is main.c:8244 `_drawLoadingPicture` (SLUS_010.40) and
gim_text.cpp:533 `pc_gim_text_loading_draw`; boot_sdk.c:256 is now the GTE reset, and the immediate sites there are `pc_surface_upload` and
`pc_classic_immediate_*` (boot_sdk.c:60-75). (Correction, 12-25: the plan's boot_sdk.c:256 was `pc_draw_immediate_packet`, now boot_sdk.c:295,
the one sink every immediate draw ends in; B7 ends with it deleted.) (1) Census: every immediate screen (`pc_frame_immediate`, `vs_now_*`, the uploads drawn as a
picture) with its screen and what draws it now. (2) NOW LOADING as a frame item: the picture (or the pack's lines) is a screen item the
renderer composes, not an upload into both frame buffers; the loading scene proves it at 4:3 and 16:9. (3) The other immediate screens, one
screen a commit (the file screens first: `window_present file_*`, then the title's fades: `title_fade`). (4) Determinism on a quiet machine.

**B7 census (12-25).** Every immediate draw ends in `pc_draw_immediate_packet` (boot_sdk.c), which hands the packet to rood.classic's
claim (`pc_classic_immediate_draw`) or draws it into the frame buffer the draw area names, at once; the items are then dropped
(`pc_frame_rewind`). The frame buffer is the screen's memory: several screens draw once and are shown for many vsyncs, or add to what the
buffer holds (subtractive fades). The display-rate side is mostly published already (screen art, `pc_screen_fade_step` /
`pc_screen_fade_immediate`, the title menu record, rood.classic's file-screen claim); what is left PS1-shaped is the drawing itself.

**B6 notes (12-26).** Step (1) landed with 7978d35dd (the pulses as screen art with a ramp, the palette made at the image's moment).
Its scenes pass, and they can fail: with the made palette pinned to the newer frame's weight, `menuf_time_end_pulse` changes on 0.511 of
the image pairs (at least 0.9) and `menuf_cube_end_pulse` measures no change. Step (2) needed no new record: since B8 the text record holds
glyphs by their printer's tags, and it is the timer's one owner, claimed by rood.classic or drawn by the game (`pc_hud_timer` publishes
the timer's fields; `publish_native_ui` has no timer case, so no second path holds its glyphs). text_native_smoke's `timer` and
`timer_game` screens prove it: the timer's 8 glyphs are held by the text record in both, which fails when the game's timer glyphs are left out
of the text record. The font-vs-original and host state proofs run on the timer too. At the owner's settings the claimed and the game's
timer are the same picture.

**B8 notes (12-26).** Every glyph item carries what its printer set (`draw_items.h` `pc_item_text`: the character, its style, its string,
the game's advance, the printer's alignment; a font cell's glyph and strip), filled from the printer's own arguments only: the font
printers through `ui_text.c` `glyph_now` (by the command word's item, an arena item's or one of a packet drawn at once), the raw
printer's small capitals, `_renderDigit` (a `vs_battle_renderValue` number one string: `pc_frame_text_begin`/`_end`), the material
letters, and rood.classic's labels (`rood.draw.quad`'s `char`/`style`/`word`, the string in a space of its own). The tags are saved state
with their items; the string serial and the printer's pen are too. The consumers read them (`sweep_text`'s glyphs and words,
`hud_bridge.c` `font_glyph`, `pc_ui_text_piece_call` by the command's item); the (x, y, u, v) table of the printers' calls, its age,
its rewind copy and the state files' TEXT chunk are gone. Proof: the text census over every route has every glyph tagged, its code point
and style the ones the texels show; `text_native_smoke` holds that per screen and that state under `ui_text original` is the state under
`font` for 120 vsyncs (the Graphics page that shows that row left out); captures at the owner's settings are the same pixels before and
after. Left as before: the word pictures (`ui_labels.h`) are still found by their texels; the glyph metrics (`identify`) stay the
typography's. The Graphics page's 4 free font glyphs a frame in `text_native_smoke` predate B8 (the same on dabde38a9).

| Entry | Sites | Screen | Drawn now | Published for the present pass |
|---|---|---|---|---|
| `vs_now_end` (`pc_frame_immediate`) | TITLE 22C.c: 15 | logos (`_drawSprtWithFade`), title menu outlines and its buffer (`_drawTitleMenuItems`, `_drawTitleMenuBuffer`), the title's fade out (vs_title_exec), the save screen's exit (`_saveScreenExitScreen`), the title's file screen (`_drawHPMP`, `_fileProcessingAnim`, `_fileProcessingCompleteAnim`, `_printCharacter`, `_drawFileMenuElement`, `_drawFileMenu`: the message band and the screen fade) | packet at once into the draw area | logos: screen art; title menu: its record; fades: screen fade level; file screen: rood.classic's claim (`PC_HUD_FILE_MENU`, `_ELEMENT`) |
| `vs_now_end` | MENU7 260.c: 9 | the Data screen's file screen (the same functions as the title's copy) | the same | rood.classic's claim |
| `vs_now_end` | main.c: 1 | the reset's fade (`_drawResetFade`: subtract 24 from both buffers) | the same | screen fade step |
| `vs_now_words` (`pc_frame_immediate_words`) | 22C.c: 2, 260.c: 2 | the file screen's processing animations (raw GP0 words) | the same | the claim |
| `pc_frame_immediate_run`, `_command` | hud_bridge.c: 3 | rood.classic's file-screen packets (its own draw of the claim) | the same | the claim's records |
| `pc_gim_text_loading_draw` | gim_text.cpp: 1 | NOW LOADING with the modern fonts (the pack's lines) | carrier sprites at once, each a text record | the text records |
| picture uploads | main.c: 3 (`_drawLoadingPicture`, `_bufferLoadingScreen`) | NOW LOADING, classic | `pc_picture_upload` into both frame buffers, shown through the load's vblanks | nothing |
| screen uploads | 22C.c: 2 (title background, copyright) | the title | `pc_surface_upload` as screen pictures | (A3: frame reads) |

Order: NOW LOADING first (step 2): both of its paths draw into the frame buffers because a load streams textures anywhere else in the
texture space; as a frame item its picture needs a texture of its own the load cannot overwrite (a host image, as the text's glyph images
are), and the presenter shows the held record through the load's vblanks. Then the file screens (both copies, one change: their draws are
already claimed), the title's fades and logos, the reset fade, and last the sink itself.

**B9 census (12-27, local main f982a72db).** A throwaway build counted every packet the draw walk (`boot_runtime.c` `draw_packet`)
decodes, by how it came in, over three games: the title (menu, LOAD, a save loaded), the opening (2600 vsyncs) and the save room (the
main menu, MENU7's Data list, the map). After B7, nothing the game draws reaches the decoder as a game packet:
- Ordering tables (`pc_frame_table_draw`, chain 1): only item markers (room 75093 entries, title 5883). No raw GP0 packet is linked any
  more; the table is the order of item runs only (N2).
- Single packets (`pc_draw_packet(p, 0)`): none on these routes. Three callers remain:
  - rood.classic's non-primitive commands (`hud_bridge.c` `emit_command`: windows, bars, cursors written as GP0 into `packet_cursor`);
  - the classic layer's held packets (`classic_parity.c` `held_do`);
  - RPC `gpu_draw`.
- Items lowered to GP0 (`draw_items.c` `draw_one` into the 20-word arena slot, `pc_draw_item_packet`, chain 2): everything else. Room
  (by first word):
  - state words: E1 81525, E6 1493, E3 628, E2 18;
  - sprites and tiles: 64 50937, 66 33240, 60 6133, 62 110;
  - polygons: 38 4522, 30 3832, 2A 332, 28 254, 3A 80;
  - lines: 42 13502, 52 1256, 50 840;
  - native list markers 1655, translucent run markers 15944 (`PC_ITEM_NATIVE` lowered to a marker packet).
  The title and the opening have the same shape (opening: E1 218004, sprites 220438, polygons 9700, no table).
- Code that reads items as GP0 words without drawing (`pc_frame_lower` / `lower_item` callers):
  - `ui_text.c` `item_tag` (the popup placement keys pieces on lowered quads);
  - `classic_parity.c` `item_packets` (the capture);
  - `hud_bridge.c` (the capture of a claim's draw runs);
  - `bubble_native.inc` (a bubble's cells lowered and drawn);
  - `draw_items.c` `immediate_build` (the packet rood.classic's claim is given, and `vs_now_command`'s command word).
- Code keyed on the arena's addresses:
  - `pc_hwc_set_packet` (`gpu_hw.c` `current_packet`: a triangle is "keyed" for the display-rate replay);
  - `resolve_attr`'s registries (`pc_hw_resolve`, `pc_ui_precise_slot` by the tag);
  - `pc_frame_command_item` / `_any_item` / `_text` (`ui_text.c` glyph and word lookup by command word, the rectangle hook's game read:
    `pc_hwc_reads_game`).
- The stream digest hashes the GP0 words handed to `commands()` (`build_compare --stream`, `stream_smoke`).
- RPC `gpu_draw` has four tests now, not two: flipped_sprite_smoke, ui_lines_smoke, frame_space_smoke, effects_lighting_smoke.

**B9 slices (12-27).** Each slice lands on its own with the B9 gate (snapshot_equivalence, golden_frames, build_compare menus --present 0
no difference, vk_validation, frame_cost no worse, Windows, 4K captures). Each is a day or less.
1. RPC `item_draw` replaces `gpu_draw`. The request takes items as fields (kind, corners, texels, colours, mode, window, area, mask, copy,
   fill, the texture upload) and draws them through the frame's item walk. The four tests move to it; `gpu_draw` and its `packet_words` go.
   This comes first so that slices 2-5 change the path these tests exercise. Fail-before: each ported test checks a rule of its own
   (flipped texels, line ends, the frame-space area, a copy's effects record). Run against a build with that rule broken on the item path,
   it fails; it passes on the slice.
2. Draw state from items, not state words. `PC_ITEM_AREA`, `_MODE_SET`, `_MASK` and `_COPY`, and an item's own mode, `before`/`after` and
   window, set the walk's state directly (`draw_area_where`, the page and blend, the window box, the mask bits, `copy_texture_region`).
   No E1/E2/E3/E6 word is lowered. Where the state lives: the state the game asked for is in the items (the state kinds and each item's
   mode, `before`/`after` and window fields), which are saved in `pc_item_frame`. The walk's running state is the statics the decoder
   kept: `boot_runtime.c` `tpage`, `drawn_blend`, `texture_window`, `mask_set`/`mask_check` and `draw_area`. They are saved state as they
   are now, set in item order from those fields instead of from words, so they are deterministic and restored with the items. Fail-before: the commands decoded for items, by class
   (RPC `draw_state` `item_words`, new in this slice; item_state_smoke), show the state class at 0. It is about 83000 a room tour before.
   Done (12-27): `draw_one` calls `boot_runtime.c` `pc_draw_state_mode` / `_window` / `_mask` / `_area` / `_copy`; `lower` drawn gives the
   primitive's words alone; the modes a bracketed or AFTER item sets around its primitive go with its packet as values
   (`pc_draw_item_packet` lead and tail). The stream digest still takes each state as the word it was until slice 8: over the ending
   route every frame's words are the same as before; the one difference is the renderer's attribute note for a state-only packet, which
   no longer exists (the first frame's, carried by the chained digest). item_state_smoke also covers the
   inherited mode (in the walk, among a text record's items, in kept runs, at RPC `item_draw`) and the walk's state through a save state
   resumed in a new process.
3. Rectangles drawn as items (`pc_hw_item` for `PC_ITEM_TILE` and `_SPRITE`: `pc_hwc_rect` from the item's fields; the texture sample and
   2D bounds as the decoder made them). Fail-before: the same count, rectangles at 0. ui_text_snap and popup suites stay green.
   The rectangle hook's game read (`pc_hwc_reads_game`: the printers' strings found by the packet's command word) takes the item instead.
   Done (12-27): `draw_one` hands a tile or a sprite to `boot_runtime.c` `pc_draw_item_rect` (its place, size, texels, colour and command
   byte from the item's fields); the decoder's rectangle branch and the item path share `rect_draw`, and the decoder is not reached for
   them (item_state_smoke: rect 0, 37761 before). The item's lowered words are still written to the arena: they are its key (the
   registries, and the command word by which the rectangle hook finds the printers' strings and status words) until slice 6, and what
   the stream digest takes until slice 8. So the hook's read by command word moves with slice 6's keys, not here.
4. Polygons drawn as items (`PC_ITEM_POLY`, `_SCREEN`: `pc_hwc_triangle_effect` and text quads from the item; the flipped-texel rule in
   item terms). Fail-before: polygons at 0. flipped_sprite_smoke on `item_draw`. Also: `ui_text.c` `item_tag` (the popup placement keyed on
   an item's lowered textured quad) reads the item's corners, texels and page instead.
   Done (12-28): `draw_one` hands a polygon or a screen quad (as `traced_place` placed it) to `boot_runtime.c` `pc_draw_item_poly`, which
   draws the item itself (`polygon_draw`, in `boot_gpu_polygons.inc`); the decoder turns a polygon packet into the item it describes and
   draws that (item_state_smoke: poly 0, 2808 before). The popup placement classifies a piece from the item's fields (`popup_kind` takes
   an item; a packet is read as the item it describes); `item_tag` and its copies of lowered quads are gone. The lowered words stay as
   the key (slice 6) and the digest's words (slice 8), as for rectangles.
5. Lines and the composite kinds (`PC_ITEM_LINE`, and the cells `PC_ITEM_BUBBLE`, `_PRIM`, `_SKY`, `_WEATHER` make). `PC_ITEM_NATIVE` calls
   `pc_hwc_native_marker` / `_translucent` directly, not through a marker packet. Fail-before: every class at 0, and the walk decodes no
   word for an item (`commands()` is reached only from chains 0 and 1). Also: `bubble_native.inc` draws its cells as items, not
   `lower_item` words.
   Done (12-28): `draw_one` hands a line to `boot_runtime.c` `pc_draw_item_line` (`line_draw` in `boot_gpu_lines.inc`: the one segment
   `line_command` drew, its ends and colours from the item) and a native list's item to `pc_draw_item_native`, which calls
   `pc_hwc_native_marker` / `_translucent` with the item's list, first and count and records them to the stream as the marker packet
   did. The composite kinds' cells are items drawn by `draw_one`, so they take the same paths; every kind is now drawn from its fields.
   `pc_draw_item_packet`, chain 2 in `draw_packet` and the decoder's item modes are gone, so `commands()` is reached from chains 0 and 1
   alone. RPC `draw_state` reports the items drawn from their fields by class (`item_draws`: state, rect, poly, line, native) and the
   items no draw took (`undrawn`, 0) in place of `item_words` (line 1598 and other 14080 words before over item_state_smoke's route).
   `bubble_packet_words` still lowers a box's cells for the vector bubbles' shape check: a reader, not a draw, for slice 7.
6. Keys by item, not by arena address. The replay's keyed flag, the effect, span and precise-slot registries, the glyph and word lookup
   and the popup placement all take the item's key: its identity, its slot in the game's frame list (`pc_frame_item_key` and back,
   `pc_frame_key_item`, which tells an item's key from a game packet's word by a range check on the list). Chosen (12-28) over an index and
   a frame number through every signature: the handle that already travels from the printers (Zig and decomp), `gim_text`, the effect
   ranges and `pc_gpu_command` to ui_text keeps its type, so no caller that only passes it on changes, and no picture can change from a
   stale match newly refused; the frame number is added only to the records that outlive their frame. `pc_hwc_set_packet`'s address,
   `immediate_of` and `pc_frame_command_item` / `_any_item` / `_text` go. The glyph lookup (`ui_text.c`, `glyph_now`) and
   `vs_now_command` take the item's key. Fail-before: a build that moves the arena at every draw finds 4 of a closing bubble's 210
   recorded glyph corners (precise_quads_smoke); after the slice it changes nothing, because no key is an address.
   Done (12-28): `draw_items.h` `pc_frame_item_key` / `pc_frame_key_item` / `pc_frame_key_text` in place of the command words; `draw_one`
   passes the item's key to the four draws (a composite's cells with no slot of their own share one key that is no item); the popup,
   `pc_hwc_set_packet` and `pc_gpu_command` take the key drawn. The precise corners, ui_text's status strings and picture carriers (the
   records kept past their frame) hold the frame number; ui_text's status lookup never matches a key of the other domain. Text drawn at
   once (TITLE, MENU7) has its ○ / × exchanged on the item, not on words no draw reads; the English data has no ○ / × in such text, so no
   picture changes (button_roles_symbols_smoke covers the two texts that have one). precise_quads_smoke (new): a closing bubble's
   glyphs are recorded and each is placed from its corners (RPC ui_upscale `recorded`, new); the neighbour's key in `draw_one` fails it
   (0 of 210) and ui_text_smoke and damage_numbers_smoke. build_compare --present --stream dialogue, ending, fight, menuf and map: 0
   frames differ, the same streams; the 4K captures at the owner's settings are identical.
8. The stream digest by item. Each drawn item is hashed as its record (kind, corners, texels, colours, mode, window, area, flags,
   placement, opacity, fade, sub-pixel, text tag), together with the state and native records. rood.classic's and the held packets keep
   their words until B12. `build_compare --stream` and stream_smoke move to the new digest. Fail-before: a change in an item that leaves
   its GP0 words the same (its opacity, anchor or screen flag) changes the new digest; the word digest misses it. Two runs of the same
   build digest alike.
   Done (12-28): `boot_runtime.c` `stream_item` hashes the drawn item (`draw_items.c` `pc_frame_drawing_item`, as `traced_place` placed
   it) as two records: 0x200 its fields (kind, corners, flags and mode, palette and call, depth, corners, size, texels, colours, window,
   native list, after and before, opacity, fade, anchor and its span, sub-pixel) and 0x201 what was resolved for it (wire, span shape,
   text tag, placement, hidden, picture, sphere), with the modes it draws with and leaves as state words around them. The lowered words
   are no longer read by the digest. Fail-before: a menu row's edge fade changed (255 to 247) with its words the same, in the main menu:
   the word digest gives the same stream; the item digest differs (vsync 1814); each control run is alike. Proof: the pictures of dialogue
   against the slice-6 head (build_compare --present): 0 frames differ (the stream differs, as a new digest must); ending, fight, menuf
   and map through slice 7, whose pictures and stream equal 8's and whose pictures equal the slice-6 head's; in every compare the
   control (a second run of the new build) gives the same stream.
7. The lowering and the arena deleted: `lower_item` and `lower` as a draw path, the 20-word arena, `pc_draw_item_packet`, and chain 2 in
   `draw_packet`. Two readers still need packets until B12: rood.classic's claim and the classic capture. For them one function,
   `classic_items_as_words` in `classic_parity.c`, turns items into words. Its only callers are the claim (`immediate_build`'s packet),
   the capture (`hud_bridge.c`'s draw-run entries) and classic_parity's own `item_packets`. B12 deletes it. Lint (`ps1_address_lint`):
   the encoder's callers are counted and a new one fails. Every item-to-words reader named in the census (`lower_item`, `lower`,
   `pc_frame_lower`, `pc_frame_packet`, `immediate_of`, `pc_frame_command_item` and its two siblings) is checked absent. Fail-before: the
   rule fails on the slice-6 head and passes after.
   Done (12-28): the arena, `lower` / `lower_item`, `pc_frame_lower`, `pc_frame_packet`, `pc_frame_packet_words` and
   `bubble_packet_words` are gone; the four item draws (`pc_draw_item_rect`, `_poly`, `_line`, `_native`) take only the item's key; the
   popup is placed only from its items (`pc_ui_text_popup_place` and the walk's `next_packet` gone), and a draw item's precise corners
   are found by its key. The vector bubbles' shape check reads the markers' items (a box's cells: `pc_frame_bubble_cells`) and decodes
   only the game's own packets. Lint `item_encoder` 3 (a fourth caller fails: checked) and `item_lowering` 0 (21 on the slice-6 head).
   build_compare --present --stream dialogue, ending, fight, menuf and map against slice 8: 0 frames differ, the same streams; against
   the slice-6 head: 0 frames differ. ui_bubbles vector over rood.classic's frames: 10 verified, 0 mismatched. The 4K captures at the
   owner's settings (the duke's bubble, the save room) are identical. frame_cost_smoke, two runs each, ms a vsync (field, sphere,
   status): slice 6 1.73, 2.53, 1.06; slice 8 1.80, 2.58, 1.00; slice 7 1.71, 2.60, 1.01: no change beyond the run-to-run spread
   (up to 0.3 ms).
   Landed as one landing, 8 first, then 7: until 8 the digest took the lowered words, so 7 could not delete their last reader before 8
   moved it; and the new digest cannot be compared with the old one, so 8 is proven by the pictures against the slice-6 head, then 7
   by the same pictures and the same stream against 8.

B12. S1: the parity gate compares records (`classic_records.h`), not words. S2: a claim's range sees a draw at once as its items.
S3: both captures are records made straight from the items; `classic_items_as_words`, the words' decoder, the RPC `packets` (now
`items {kind}`) and `hud {stats}` `panel_packet_bytes` (now `panel_items`) are gone, and lint `item_lowering` holds the encoder's name at 0.
S4: a claim's draw at once is runs of the frame whatever makes it (`pc_frame_immediate_placed`), and `commands()`, the polygon and line
packets' decoders, the copied words of an adopted table and `ROOD_CLASSIC_ITEMS` are gone: the walk reads which run is placed where.

### Lane C: memory, state, I/O, input, effects; audio at the end
| # | Slice | Proof | Size | Needs |
|---|---|---|---|---|
| C1 | T12-S1 runtime capacity variable (in saved state, decided here), header records capacity | determinism, snapshot suites, gimmick_fall_heap via RPC | 0.5 | P0 |
| C2 | T12-S2 heap as one contiguous reserved range, port its own mapping, boot fallback on both OSes; **with** T12-S5b sequenceBase to a pointer/offset | port_arena, snapshot_resume, a test that pre-maps the address, Windows | 1.5 | C1 |
| C3 | T12-S3 heap grows on failure; guard buffer resized by current capacity (player_bridge.c:113); initHeap re-entry policy (INITBTL 18.c:490, ENDING D4.c:1501); rewind across growth; `heap` RPC | new heap_growth_smoke, determinism, ui_ashley (refusal still testable via model_heap_extra) | 2 | C2, D1 |
| C4 | T9/T10 S1 (dead Error checks, queue-full error, `vram`→`dest`; **drop** the longjmp change) + S3 (measure queue collisions) + S2 (per-file reads after auditing host callers room_catalog.c:60, event_import.cpp:57, sound_bank.c:600, boot_runtime.c:1166; keep sector padding) | build_compare --states, [disc] list diff explained, room_browser_smoke, sound-bank lane, captures of main menu background | 2.25 | P0 |
| C5 | T20-1 latency probe (SDL event via the window thread to the screen) → T20-2 read after the wait → T20-3 uncontroversial dead paths (keep the sphere/MENU4 reads until D23) → T20-4 button names incl. host UI and RPC tables, bit values frozen | input_latency_smoke, input/record/replay suites, analog/camera smokes, objdump-equal for T20-4 | 6.5 | P0 |
| C6 | T17-S0 code part (relocation variant + resume-kind counter) → T17-S1 pointer census incl. animationTableToken, draw-item book (draw_items.c:338) → T12-S4 = T17-S5 save by used extent, relocate by default, define the heap digest over a fixed logical extent (pc_snapshot_hash snapshot.c:2472) | census count to 0, relocation variant passes at all field checkpoints, digest gates migrated | 6 | C3 |
| C7 | T17-S6 tools by name (ownership, rpc, gimmick, zig_hotswap 0x100140000, snapshot_diff window, `packets` RPC; the raw RPC first kept for debugging, deleted in C7b: nothing used it once the port arena had a name; the layout test alone on the allowlist) + T12-S6 | lint tool_address_read 0 outside the allowlist | 1.5 | C6 |
| C8 | **Done 2026-12-27 (S4-S7, format 46), see the C8 notes.** T9/T10 S4 handle pool (incl. slot pointers in 146C.h:762-778, 5BF94.h:81/103, SCREFF2 0.h:12, main.h:99-108, snapshot_catalog.h:71, native_imports `_cdQueueCount`, ui_items_pickup_smoke rewrite; no `module` field) → S5 explicit module open → S6 sector words translated at import → S7 per D2 | build_compare states/casts, room_load, determinism, engine reload/rewind, the [disc] list | 8.5 | C4, C6 |
| C9 | **S2 and S2b done 2026-12-28 (refuse per D4, format 49; census legs, format 50); S3a done (format 60); S3b-c, see the C9 notes.** T17-S2 stack-free continuations (title loop 22C.c:3872, cdWait main.c:9632, effect payloads, stream position; cutscene take/repro callers) or refuse per D4 → T17-S3 address-free files, OS-chosen arenas, pinned image only for engine reload; folds in T12-S7 | resume-kind counter 0 stack, snapshot_equivalence at OS addresses, relink-at-different-address resume, Windows resume | 7 (4 if refuse) | C7, C8 |
| C10 | T24-S1 world sky dome (+ snapshot proof) → S3 trails as world ribbons (find a route first: opcode 0xAA or effect timing 3) → S4 sort by presenting camera (prim_native.inc:205/408, 36 plugin projections, platform shadows) → S5 weather → S6 fallbacks incl. prim_native.inc:227 → S2 panorama/backdrop + environment.cpp:146-205 (after A6 naming) | sky/weather/effects smokes --against main, census 0 screen polys, free-camera and 144 Hz checks, captures | 13 | P0; S2 after A6 |
| C11 | N3 host clock (2), N6 OOB reads (1), T1 constant in data (0.5), T3 units (0.5), N9 (0.5), N7 test fixtures (2.5). **T1 done 2026-12-26:** the field rate is data (pc/assets/game/clock.txt `field_rate` 59.94, D3), read once by game_clock; PC_FIELD_NS and boot_window.c's 59.94s are gone. **T3 done 2026-12-26:** the counter is the field's work counter in named work ticks (8 a read, 262 a field), the credits' decoder budget named, the title's beam wait (248) deleted, docs and the take hook renamed. **N9 done 2026-12-26:** vs_gte_reset_projection and the near depth cue set the projection record through setters; PsyCross's CTC2 no longer mirrors registers 24-30 (SetDQA/SetDQB set the record); the Zig register contexts are private per call, an API shape, left as they are. **N6 done 2026-12-26:** the battle formulas' affinity tables (hp_healed, the heal and trap panels) read 0 past their end instead of the next field; the spell cast's pose pair indexes by phase; a GIM's image table copies at most its 254 slots and logs more; the stat change panel skips text past its 4 slots. Reads inside a struct (PS1 offsets kept) and pc_root_table (already the original's neighbour bytes) left as they are; the queue*Label sprintf overflow writes are a separate fix. **N3 done 2026-12-26:** game time to seconds goes through game_clock (pc_clock_seconds, pc_clock_fields) at every host clock (effects, fog, lights, post, occlusion, camera stick, cutscene player, plugins' game_time, attack hold, save state notice); qol_fast_travel_prompt_hold and cutscene_dialogue_hold became _seconds settings with the old keys converted; Lua rood.clock.seconds. Audio's 44100 x 1001 / 60000 carry waits for T18. **Host time kept on purpose (2026-12-29):** the Option pages' help boxes turned on the host's seconds and set the information box's words on whatever vsync the machine reached; they now count fields (classic_options.c help.since), and the state proofs no longer mask them. Two places still follow the machine's speed on purpose. The load screen's delay (boot_sdk.c pc_load_clock_due, main.c _loadSkipsVSync: _loadShown, the load picture, the waits slept) measures a real load, and no state is taken during one. rood.crafting's search is sliced by time (main.lua step_job: rood.clock.budget, rood.clock.real) so its screen stays smooth on a slow machine, and what it finds sets two things in game memory on the tick it arrives: the stat panels' record (sync: ws.stats, MENUC pc_menuc_screen_stats, MAINMENU's stat page) and the footer crumb naming the focused result (sync_prompts: workshop_screen.c pc_ws_prompts_set). Both are what the screen shows, not an item or an outcome. A state proof on the Combine screen starts after the search has ended (it waits for the end; it does not mask the writes); none runs during one today. The display mode's Keep countdown, the key capture's pad timeout and the Lua call budgets stay on host time too: a real-time safety, a real-time input wait, and a fallback that draws without changing state. **N7 slices 1, 1b, 2 done 2026-12-26:** tests continue from native JSON saves (pc/build/test-saves, made once from the pinned card by the game's own import: test_saves.py), checkpoints keyed by the saves' hash; every suite's and tool's --card default is those saves; save fixtures are JSON edited by name (save_fixtures.py: the container fixture equals the card import's, crafting and render_thread_room use them). Card images stay for the card import's own tests (ui_data's second card, classic_parity's and ui_container's run-time import, the legacy sidecars). Digests by name and rood.draw.image_store by named image are open; the texmem and 2048 x 1024 parts go with T5 and T8 as the N7 entry says. | determinism, affected suites | 7 | P0 |
| C12 | T20-5 native input frame and rumble requests (needs C9 format) | rumble tests, record test with old fixture, capture | 1.5 | C5, C9 |
| C13 | N4 imported data as named records → N5 disc formats decoded once (rooms, models/clips, effect packages) | build_compare states/casts/rooms, golden, room_browser 419 rooms | 18 | C6, A7 |
| C14 | **Last (owner order):** T19 S1-S5 (coordinate with in-flight small clocks; S2 must first measure mid-stream re-arming and rewrite xa_clock/sound_bank sector asserts) → T16/T18 S1 clock → S2 names (narrowed headers, psx_sdk_layout asserts, sound.h:316 SpuVolume) → S3 typed voices (rewrite sample_replace_smoke) → S4 handles → S5 tick rate alone → S6 new engine → T19 S6 CD mix → T19 S7 native media (add XA extraction first) | audio_golden spans, stream_smoke --full, captures to listen to | 19.25 | everything else; D24 |

**C15 notes (typed heap, 2026-12-29).** Every heap block has a kind (pc/src/game_heap_kinds.h): its type, or a named kind
of bytes, and whether it holds plain words or pointers. S1 gave every allocation a kind. S2 made the pointer lint hold
a type's entry to its layout, and made the route census test each plain kind of bytes: the scan finds no address in
any of its blocks, live or freed. The census legs (loot, bestiary, manual and workshop among them) reach every kind of
bytes but these, still unproven: opmcimg_file (MENU7's card picture), rpc_hold (RPC heap hold, a test's own),
studio_file (the model studio), text_image (a battle text box drawn to an image) and tiled_background_file. S3 sends
the kinds that hold pointers through their codecs, matched by kind.

**S3 (format 60).** A save walks the heap by kind once the codecs are done. It refuses when a live block is of no
kind or of an id no kind has, or when an 8-aligned word of a block of a pointers kind still holds an address into a
saved region (the heap, the port's region, the statics, an overlay's data), the game stack or the image, and it names
the kind, the word and the range. All of them load where the system places them (the image is position-independent),
so a raw word into any of them reads the saving process's copy after a resume elsewhere. Only 8-aligned words count:
the port's pointers sit there, and two 4-byte fields read across that boundary can look like an address (a battle
actor's blade range and types, in zone 48 room 10, did). The walk itself is heap_kinds_walk.c, proved on made-up heaps
by the ctest heap_kinds_walk_probe. A load refuses a block the free list does not hold whose kind is none or unknown.
- The target sphere's labels (D_800EB9B8_t labels[24].limbName) and the battle menu's items (MenuHeap
  menuItems[40].subText, the body-part rows of Status's equipment list) point at vs_battle_limbNames texts, in
  BATTLE.PRG's data. Both were raw: a state saved with the target sphere naming a part, resumed elsewhere, crashed the
  game on its first frame (SIGSEGV). Both are places now. The census's sphere leg had no foe in reach, so its labels
  named nothing; it spawns a Bat, which comes to Ashley. Its status leg goes into the equipment list. The kinds that
  had no block seen:
- two_part_actor: a two-part enemy's fight. Its second part's model was missing from the actor codec (format 59).
- func_800FA76C_arg3 and vs_effects_ParticleState: Radial Surge's trails (PLG073) and Gaea Strike's untextured
  particles (PLG065), cast in the census's casts leg. Both are encoded, with no raw word.
- menu_text_rows: never live outside the call that makes it. Each of its eight sites frees the block before the same
  case returns: items2.h `_itemNavigation` (init, and the status command's rebuild), and MENUC's `_assembleBladeMenu`,
  `_assembleGripMenu`, `_attachGem`, `_selectBlade`, `_selectShields` and `_initUiArmor` (case 0, freed before its
  `break`). No frame boundary falls between the allocation and the free, so no census or save can see one.
- The bestiary's page of a foe drawn with two models (MENU9, list rows 10 and 11) holds both models in one
  model_objects block. A save there was refused because the companion's root points inside the block. It now saves
  that model too.

**Failing, parked (2026-12-29): the aseprite suite.** The materials tooling is parked, and its suite fails two checks.
First, the swatches are not all distinct colours: game_iron (102, 111, 153) and actor_plate_cast (69, 90, 100) are
near-gray, and actor_plate_polished and game_hagane differ by 26 where the check asks for more than 40. These presets
came in 82a3d5c7a and 0af372570. Second, the real-Aseprite round trip loses swatches 6, 42 and 107, probably for the
same reason. Fixing it means choosing new swatch colours for those presets; that waits for the tooling's return.

**C5 plan (T20): latency first, then the read after the wait, the dead paths, the names.** Read 2026-12-27 from main 9842720c1.
- Where input goes today. The window thread pumps SDL (host_thread.c, SDL_WaitEventTimeout) into a queue. Each field the game thread runs,
  in order (snapshot.c pc_snapshot_run_fields): `pc_window_poll_events` (drains the queue: keyboard bits, focus, the overlay;
  `pc_controller_poll` reads the gamepad's buttons and sticks from SDL's state), `pc_window_pace_field` (the field's wait, to its
  deadline), `pc_field_media`, `pc_field_present`, `pc_window_sample_pad` (writes `vs_main_padInput[0]` from what the poll took), then
  the game's field (`vs_main_processPadState`). Input that reaches the game thread during the wait is not read until the next field's
  poll, so the snapshot is one field older than it needs to be. Nothing measures this.
- What is left of the PS1 pad. The snapshot keeps the pad library's shape: two ports, sticks and an `analog` flag the host keeps at 0
  (owner, 2026-12-06), so `vs_main_processPadState`'s analog case and every reader of `vs_main_stickPosBuf` see a centred stick. Port 2
  is read (main.c `vs_main_readPad(1) << 16`, battle `vs_render_presentFieldFrame.zig` `stepPausePad`: the second controller's frame
  step) and is never connected. Buttons are libetc's `PAD*` macros (about 630 uses, `libetc.h` in 37 files, `PadInit`/`PadRead`
  prototypes of functions that are gone) and raw masks in the battle's Zig (about 25 sites in 18 files); the host has its own button
  tables (dev_rpc.c, boot_controller.c, the Lua APIs, ui_shell.cpp, input_record.c) and writes libetc bits into the game's pressed and
  repeat words (container_bridge.c, data_bridge.c, menu_bridge.c `pc_ui_map_buttons`).
- **T20-1. The probe (2 days).** RPC `input_latency`: `{probe: button}` asks the window thread to push a key event for the key bound to
  the button into SDL's own queue (SDL_PushEvent, so it takes the path a real key takes: SDL's queue, the pump, our queue, the poll).
  Per probe it records the SDL event's timestamp, the queue push, the game thread's take (and the field it was taken in), the first
  field whose pad snapshot holds the bit, and when that field's frame reaches the screen: the presenter's time of its first image, and on
  a simulated display (ROOD_PRESENT_SIM_HZ, the game's clock) that image's vblank. A release follows after a set hold. The game's own
  reaction (how many fields from the snapshot to the first frame that changes) is measured apart, by rewind: the same route from a mark
  with and without the press, the first field whose item list differs (the field walk on a direction, COMMAND on Triangle, a COMMAND
  row on Down, the camera stick for comparison). `input_latency_smoke`: realtime (not fast), 16:9, simulated 60 Hz and 144 Hz,
  probes at spread phases of the field; it reports event-to-screen in ms (min, mean, max) split into queue, wait-to-snapshot,
  snapshot-to-image and the game's fields, and checks the probe (every probe found its field; the window thread's part under 2 ms).
  Fail-before (the probe catches a known delay): with ROOD_TEST_PUMP_STALL=20:1 (the window thread's pump sleeps 20 ms each time
  it wakes) every probe's window part is at least 20 ms; and the snapshot field's frame is shown on the next field's first vblank.
  **Done 2026-12-27.** Before (main 5bdb6b49a, save room, real time, 32 probes, Up; ms after the press, min / mean / max):
  60 Hz: total 35.1 / 43.4 / 52.2 (window 0.5, take 9.6, take-to-snapshot 15.2, snapshot-to-screen 18.1 mean); 144 Hz: total
  33.4 / 44.2 / 54.4 (window 0.5, take 9.3, take-to-snapshot 15.1, snapshot-to-screen 19.4 mean). 30 of 32 presses at 60 Hz (28 at
  144) reached the queue during the field's wait and waited for the next field's snapshot (lag from the queue to the snapshot field's
  start 15.7 to 32.2 ms). The game's own part: Ashley first moves in the step of the field after the first snapshot holding Up (1
  field at both phases of the game's frame), so press to visible motion is the total plus one field (about 60 ms at either rate).
  The pump stall run saw 20.8 to 39.4 ms in the window part.
- **T20-2. Read after the wait (1 day).** The poll moves after `pc_window_pace_field`, so the field's snapshot holds everything that
  reached the game thread up to the field's start (focus, the overlay's events and window changes are then also handled just before
  the present, which is where they are used). Fail-before: `input_latency_smoke`'s new check, an event the game thread could take during
  the wait is in the next field's snapshot; on main every such probe lands a field later. Expected gain: the wait's share of the field
  (the plan's "up to 1 field, about 8 ms on average"); the after numbers at 60 and 144 Hz go here. Record and replay keep the bits per
  vsync, so old recordings replay the same; RPC input does not go through the poll.
  **Done 2026-12-27.** After (same route and probes; ms after the press, min / mean / max; before in brackets): 60 Hz total 18.0 /
  26.9 / 35.8 [35.1 / 43.4 / 52.2], take-to-snapshot 0.6 mean [15.2], snapshot-to-screen 17.7 [18.1]; 144 Hz total 18.3 / 29.1 /
  38.4 [33.4 / 44.2 / 54.4], take-to-snapshot 0.6 [15.1], snapshot-to-screen 19.4 [19.4]. No press waits for a second snapshot
  (was 29 of 32); the frame still lands on the next field's first vblank. A recording made by the build before the move (title to
  the opening, 21 button changes) replays to the same encoded state hashes at 12 points from vsync 600 to 3900, as it does on the
  old build.
- **T20-3. Dead paths (1.5 days).** Deleted: `vs_main_processPadState`'s analog case (`analog` is always 0; `vs_main_stickPosBuf` is
  still written centred), port 2 (`vs_main_readPad(1)`, `vs_main_padConnect(1)`, the port-2 bits in main.c and `stepPausePad`,
  `vs_main_padDisconnectAll`'s second port), the stick reset in `vs_main_readPad`, the map's stick paths in MENU5 4D8.c (the host's map
  stick owns the map) and the zone viewer's in MENU9 238.c (always centred). Kept until D23: the sphere's stick
  (`vs_battle_updateSphereTargetPosition.zig`) and MENU4 120.c's. The snapshot's layout (`[2]`, the sticks, `analog`) stays for C12
  (T20-5 changes the struct with the format). Fail-before: a new rule in ps1_address_lint, `pad_dead` (reads of `analog`, of port 2
  and of `vs_main_stickPosBuf` outside the two kept readers), counts the sites on main and goes to 0; build_compare --states equal over
  the menu routes and a fight (the deleted code never ran).
  **Done 2026-12-27.** `pad_dead` counted 71 sites on main (main.c 29, MENU5 22, MENU9 12, the battle's frame step 7, main.h 1)
  and counts 0. Gone: the analog case (the stick buffer is set centred in one assignment), port 2's reads and connects, the stick
  reset in `vs_main_readPad` (it and `vs_main_padConnect` lose their port), the frame step (`stepPausePad`,
  `vs_render_isFrameStepPaused`, the `pause_wait` and `room_pause_wait` phases; the later phases keep their numbers, so a save
  state's phase still means the same), and the map's and the enemy viewer's stick branches (their D-pad branches stay; the map's
  stick is the host's, pc_ui_map_pad). build_compare --states against the T20-2 build: every state equal (the fight's actors at 120
  steps, the 15 menu routes' drawing streams and end statics).
- **T20-4. Button names (2 days).** One table of the 16 buttons (pad_input.h: names and libetc's bit values, frozen by static asserts),
  used by the game's C and Zig (the `PAD*` macros and the battle's raw masks), the host's bridges that write the game's pressed and
  repeat words, and the host tables (RPC, controller bindings, Lua, ui_shell, input_record: their spelled names unchanged). `libetc.h`
  and its dead prototypes go. Fail-before: lint rule `pad_bits` (libetc `PAD*` uses and raw button masks) counts them on main and goes to
  0; objdump -d of every game object equal before and after (names only); RPC and record tests unchanged.
  **Done 2026-12-27.** `pad_bits` counted 586 sites on main (the `PAD*` macros in the game's C and the host's bridges, the raw masks on
  the button words in MENU5/8/B/C/D, TITLE, fast_travel and 13 battle Zig files, and the second tables: cutscene_panel.cpp's enum,
  map_pad.c's, battle_targeting.c's `CIRCLE`, the RPC's name/bit table, the workshop screen's, and the Lua name lists) and counts 0.
  The one table is pad_input.h `PAD_*` (each `1 << PC_PROMPT_*`, button_prompt_ids.h, which also holds the names, `PC_PROMPT_NAMES`:
  boot_controller's names, the RPC, Lua and the workshop screen take them), static-asserted to the frozen values there and to
  libetc's macros in psx_sdk_layout.c; the Zig names (game/common/buttons.zig) are checked against the C table at compile time in
  battle_exec.zig. No game or host source includes libetc.h any more (psx_sdk_layout.c's check only). objdump -d of all 593 objects
  against main: 591 equal (battle_zig.o equal but for the compiler's anonymous symbol numbers), dev_rpc.o and ui_workshop_screen.o
  differ by design (their own tables replaced by the shared names).
- Gate per slice: input_latency_smoke, the input/record/replay suites (input_record_test, input_replay_stick_smoke, save_input_test,
  the input: lanes), the analog and camera smokes, objdump-equal for T20-4, the Windows build. Unfocused windows still pause and no
  gamepad input reaches the game in the background (the poll's focus rules move with it unchanged). The host's sticks (analog walking,
  the camera stick, the map stick) are what the player keeps; nothing here goes back to the game's analog code.

**C6 plan: the pointer census (T17-S1).** T17-S0 gave the measure: `snapshot_relocation` (snapshot_equivalence.py --relocate) resumes every checkpoint with the heap, port arena and stack where the system places them, compares the two runs by encoded hashes (links as region and offset, RPC `snapshot hash` with `encoded`), and names the raw words in the end states. At its first run all nine checkpoints resume at the phase loop (field 6, effects 3, stack 0). Two pass (intro_movie, title). Three crash after the resume (opening, first_bubble, first_bubble_saved). The rest differ only in raw words: `_cdQueue[0].dest`, room geometry's drawn data, title-fade menu data, and about 200 words in the native statics at save_room.
- What the census counts: every aligned 8-byte word of a state as the file would hold it (after the LINK codecs) whose value is an address in a saved region (heap, port, state statics, overlay data), the game stack or the game image. Each such word is a pointer no codec encodes, so a resume anywhere else leaves it pointing at the old place. A free heap block's payload is saved as zero (blocks are handed out zeroed), so it holds no stale words. RPC `snapshot census` returns the count and the words. `snapshot_census_smoke` names them through the layout table at each checkpoint and after its frames, in the booting process at the fixed addresses, where every raw word is caught. `snapshot_route_census_smoke` takes it between the checkpoints too, where slots the game fills only on the way live: every 10 vsyncs through determinism's warps and every vsync through Game Over (S5 review: a door match, the collision workspace's actor and the Game Over screen's buffers were found there and nowhere else).
- How it reaches 0, word by word, and only the owner's code decides which fields are pointers:
  - A field that is a pointer gets a codec at its owner (a LINK root, or an entry in the owner's link visitor).
  - A pointer kept only as an identity or a token gets a non-address value. animationTableToken (MAINMENU 224.c:343, actor_animation.zig:113) becomes the table's region-and-offset id.
  - A stale slot is cleared in live memory by its owner when it dies, so the process that saved and a process resumed from the file agree byte for byte. Examples: a handed-out heap block's header links, a freed disc-queue slot's dest, draw-book markers dropped from the count, the heap past its blocks' end when vs_main_initHeap starts a grown heap over, and the menu's string and row-type buffers when the menu rows are released. A save checks these slots are clear and refuses otherwise. A stale slot is never kept as a place, because it can point outside every region (host memory, or past the heap's end after a soft reset).
  - The draw-item book (draw_items.c:338) has a visitor, and the census checks what it misses.
  - A false match (a number that looks like an address) is fixed by naming its field. There is no allowlist of addresses.
- Gate: the census count is 0 at every checkpoint and after its frames (`snapshot_census_smoke`) and on the way between them (`snapshot_route_census_smoke`), and `snapshot_equivalence`, which took in `snapshot_relocation`, resumes every field and effects checkpoint with the arenas where the system places them.
- **Done 2026-12-23 (S1).** The census counts the words into the heap, the port arena and the stack, the places a resume elsewhere moves. Pointers into the pinned image and its statics are counted apart, for C9: about 350 into the statics and 8,600 to 9,700 into the image per state (the first estimate, 300 to 600, counted the statics only; corrected 2026-12-28, S3a). `snapshot_census_smoke` boots each checkpoint with the arenas where the system places them, so a pointer's value cannot be confused with a pair of small numbers near the fixed addresses. The count went from 3817 to 0:
  - Owners name their pointer statics with one line each (snapshot.h `PC_SNAPSHOT_POINTERS`, `_FIELD_POINTERS`, `_ID_OR_POINTER`). This covers the title's card buffers and fade menu, the room's drawn data, the ordering table's top, the battle text boxes, the AI workspace, the field background and `_etmData`, the sound commands' first argument (an id or an address), and the actor transform block's two pointer slots.
  - The owners clear stale slots where they die: vs_main_freeCdQueueSlot clears dest; the frame's start, a frame rewind and a phase list's end clear the markers they drop; vs_main_initHeap clears past the new blocks' end; vs_menu_frameworkReleaseMenuRows clears the string and row-type pointers. A save checks the slots. The idle effect pool's free list and current instance are read while effects are idle, so they are kept as places. `snapshot_stale_slots_smoke` reads the Ashley tab's model into a grown heap, soft-resets, and requires the slots to be clear, every save (room, title, after Continue) to work and resume, and a planted host marker to make the save refuse.
  - The heap clears a handed-out block's header links (`heap_zeroed`).
  - animationTableToken is `rood_address_token`.
- The census scans 4-aligned words, because the PS1 layouts pack pointers into 4-byte slots.
- `snapshot_relocation` passes at all 9 checkpoints (field 6, effects 3); a stack-kind checkpoint fails it. On Windows the registry's section is kept by a linker script (`--gc-sections` dropped it), and the build fails if the registry is empty. Stale words in free heap blocks were counted apart at first; since S5 a free block's payload is saved as zero, so there are none.

- **Done 2026-12-23 (S5, format 39).**
  - The heap is saved by its used extent: up to the header of the free block that ends it. A resume zeroes the rest of the capacity, and a loader refuses an extent whose last free block does not end at the header's capacity.
  - The heap digest (`snapshot hash`) is over the same bytes.
  - Field and effects states resume with the heap, port arena and stack where the system places them, by default. `snapshot_relocation` is folded into `snapshot_equivalence`, which also fails a checkpoint that resumes on its saved stack. `ROOD_TEST_SNAPSHOT_RELOCATE` now only moves a plain boot (for the census).
  - The digest gates that compare a process with one resumed from a file use encoded hashes (snapshot_resume, engine_reload, heap_growth, plugin_images, snapshot_rename_check).
  - The map menu's heap pointers (MENU5 `buf`, `menuBgBackup`, `_roomNamesTable` and `vs_battle_sceneBuffer`) are registered. picture_state_smoke's map state crashed on resume elsewhere without them, and the checkpoints' census did not reach that state.
  - S5 review: the other menus' heap pointers are registered too (MENU7's card data, its message, the intro save and Game Over's picture; MENU9's zone model and monster files; MENUE's help; MENUF's score pictures; MENUC's and MENU2's lists), and each owner clears its slot where it frees the block. vs_main_initHeap clears every registered slot that still holds a place in the old heap, so a heap grown and then started over (a soft reset, INITBTL, the ending) leaves none past the new capacity. A save still refuses a registered slot outside the saved regions: snapshot_stale_slots_smoke reads the map, the Ashley tab's model and Game Over into a grown heap and saves after a soft reset.
**C4 (T9/T10 S1 + S3 + S2).** **Done 2026-12-26.**
- The code landed with T9 (31c42f458, then e683b804c for D2). That covers S1 (the queue's never-set Error state and its three checks gone, a 32nd waiting file a named error, a slot's `dest`), S2 (MAINMENU.PRG + MENUBG.BIN and MCDATA.BIN + MCMAN.BIN read each from its own file, `_readFiles`; pc_asset_read stops the game on a read past its file's last sector) and S3 (measured: at every enqueue in the room-load and load-screen traces the line was empty). The longjmp change was dropped as planned. This slice adds the proof that landing lacked, and the last names:
  - `vs_main_diskLoadAsset`'s parameter is `dest` in main.h too. The comments in asset_catalog.h and sound_bank.c that said a read past a file runs into the next one now say it stops the game.
  - Host callers audited (all read through pc_asset_read's past-end check): room_catalog.c `read_bytes` reads whole sectors from the file a record starts in; event_import.cpp `read_range` checks offset plus size against the file; sound_bank.c `restore_bank` reads the bank's padded whole sectors (sector padding kept); boot_runtime.c reads the executable's 2048-byte header; ui/item_names.c `pc_ui_disc_read_record` (hud_figure, studio) reads whole sectors sized from the header.
- build_compare --states, 31c42f458 against its parent: every state equal (fight 48,10: 120 steps, every named field of every actor; 15 menu routes: images and drawing stream equal, end statics equal).
- The [disc] list (disc_log_reads 1, both builds, every menu route): 34894 reads before, 34953 after. The only differences are the two pairs: MAINMENU.PRG 61440 bytes becomes MAINMENU.PRG 36864 + MENUBG.BIN 24576 (25 times), and MCDATA.BIN 8192 becomes MCDATA.BIN 4096 + MCMAN.BIN 4096 (34 times). Same sectors, same bytes, two files.
- The main menu background over the save room matches the parent's capture (183 pixels differ, all in the save point's animated light, which the two builds reach at a different frame).
- Gates: both builds with 0 warnings; ps1_address_lint and its test; asset_catalog, room_browser_smoke, sound_bank, heal_audio, sound_stream, room_entry_sound, movie, skip_intro, rpc smokes pass. audio_golden_smoke (4 md5s) and sample_replace_smoke (the battle did not key on the expected instrument) fail with the same results on main; left open.

**C7 (T17-S6 tools by name, with T12-S6).** **Done 2026-12-26.**
- The tools and tests that read or wrote game memory at an address now name it (RPC `field`):
  - rpc_smoke: the saved entry door and a write read back, by name.
  - ownership_smoke: pokes `vs_state_savedEntryDoor`, not a port arena byte. The page the digest finds is the range and offset that hold that name.
  - gimmick_fall_heap_smoke: a crate's mode, height, model and object info by member (`vs_field_gimmickInstances[n]->modelData.object.info.actorId`). The heap is walked by the game (RPC `heap`), not read raw from its base to its capacity (T12-S6: no tool assumes where the heap is or how big).
  - zig_hotswap_smoke: no longer writes 0x100140000, then the port arena's top. The edited Zig writes the host's witness bytes `pc_zig_probe` (ownership.c, host memory, exported to the game library), and the test reads them by name.
  - analog_interact_smoke and paired_frames.py store by name.
  - crafting_smoke: the classic panels' packets come from `packets {kind = "panels"}`. The `{start, end}` form (a raw range) is gone, and `hud {stats}` gives `panel_packet_bytes` in place of the range.
- snapshot_diff reads regions by name only. The fixed 4..8 GB window that found the stack in a format-3 state is gone, and states older than format 4 are refused.
- The layout table types a native import by the header's declaration when the definition is generic (anyopaque) and its symbol is padded past it. `vs_field_gimmickInstances` was untyped before this.
- The only RPC that takes an address is `raw` (it replaces `read` and `write`). It is for debugging by hand and answers only when the game was launched with `ROOD_RPC_RAW=1`. In the client these are `Game.raw_read` and `Game.raw_write`. The client's layout fallback for builds older than `field` is deleted: such a build has no `raw` either.
- Lint `tool_address_read` is 1 -> 0. It now counts every tool that reaches a running game through another module (checkpoints, classic_parity, ...), not only those that import the client, and it counts `raw_read`, `raw_write` and `call("raw"`. The allowlist has three entries:
  - layout_smoke: the table against the linker's symbols.
  - port_arena_smoke: the arena has no symbol. This test also covers `raw` and its refusals.
  - file_flash_smoke: its one write to the byte past `_cursorFileOpSaturation` that the game's out-of-range read reaches. No name reaches past an object. C11's N6 left this read alone: `qol_file_flash_fix 0` kept it on purpose, so the test planted a byte to show it. Later the setting was removed (a correct fade behind a toggle): the fade always ends at 0, the game never reads past the table, and file_flash_smoke left the allowlist (two entries now).
- C7b (2026-12-30): the port arena has a name, and `raw` is deleted.
  - psx_types.h types the arena as port_arena.zig lays it out (`rood_port_arena`: the header, its padding, the units; port_arena.zig checks its sizes against it), and `rood_port_base` points at one. port_arena_smoke reads `rood_port_base->header` and writes and rewinds its units by name.
  - `raw` went with its last user. It was kept for debugging by hand, but `field`, `data` and `store_data` reach every named place, the arena included, so nothing needed an address. The project removes what is not needed. The RPC method, ROOD_RPC_RAW, `Game.raw_read` and `Game.raw_write` are gone; rpc_smoke checks that `raw` is an unknown method, and the lint still counts the old spellings.
  - The allowlist is layout_smoke alone (it compares the table with the linker's symbols, offline).
  - T12-S6's last tool: ui_map_smoke's place of `vs_battle_sceneBuffer` takes the heap's start and size from `snapshot ranges`, not `rood_heap_base` and a copy of the reservation's size.
- Gates: both builds with 0 warnings; ps1_address_lint and its test; rpc, layout, port_arena, ownership, gimmick_fall_heap, analog_interact, crafting_screens, heap_growth, snapshot_resume, zig_hotswap, classic_panels and image_table smokes pass (the last two read `panel_packet_bytes` now). file_flash_smoke fails the same way on main (a jump of 14.2 at frame 51 and the fade ending 32 -> 44, with and without the planted byte): #151, the test's window, not this change.

**C9 (T17-S2, then T17-S3).** D4 is answered (refuse, no resumable title or load). Its "mid-spell" part is overtaken: effect states relocate since 7e39b4c99 and e5e7f50e8 (C12), so they keep working.
- Already landed by 2026-12-28: effect payloads (C12, every renderer has a shape or is refused), the disc wait (D2: reads are immediate, C8), the sound stream's position as named places (format 47), disc reads as handles. Measured with RPC `snapshot kind`'s new count of fields by kind: boot, title, Start, the opening, the save room, a warp, the main menu, Game Over and its load menu, DATA > SAVE, and the title's Continue reach no field outside the field wait.
- S2 (**done 2026-12-28**, format 49): no state is taken outside the field wait, and the saved-stack resume is gone. Gates: both builds; snapshot_field_wait_smoke (new); snapshot_route_census_smoke fails on any field outside the wait; snapshot_equivalence, census, cast windows, engine_rewind, snapshot_resume, save_state_keys.
- S2b (**done 2026-12-28**, format 50): snapshot_route_census_smoke has legs for the target sphere, the intro movie, the ending, a soft reset and a door with the load screen. Every leg has 0 fields outside the field wait. The new legs' censuses found pointers no codec held, at moments a state can be taken (field kind):
  - The target sphere: `vs_battle_targetSphere` (its heap block) and the block's two target-row lists. A state taken with the sphere open crashed on resume once the heap sat elsewhere (SIGSEGV at the next battle frame, on b347ba59e). sphere_present_smoke caught it: it compares two runs resumed from save_room. The block's layout is exported by its owner (`pc_snapshot_target_sphere_layout`), and snapshot.c encodes the static and the lists.
  - The ending: the credits' queued image and TIM, its 17 illustration slots and the results picture (`timData`) are registered pointers. The illustration slots and `timData` are cleared where their blocks are freed. The game never reads them after that.
  - A door's load (5 vsyncs): `vs_battle_objectDataSlots[].destination` (pointers) and `.dataAddr` (a heap address or another slot's number) are registered (new `PC_SNAPSHOT_FIELD_IDS_OR_POINTERS`). `vs_actors_pendingSpawn` and its actor block go through the actor codec as one more root.
  - Gate: snapshot_route_census_smoke, census, equivalence, sphere_present_smoke resumed and from a fresh boot, targeting, ending.
- S3a, address-free files: chunks keyed by region only (the "legacy address guard" field goes), and the pointers into the pinned image and its statics (about 350 into the statics and 8,600 to 9,700 into the image per state, counted apart by the census) get codecs. Gate: census pinned count 0, snapshot_equivalence.
  - In progress 2026-12-28 (branch c15-s3, format 51 for all of S3). The linker's relocations (a `-Wl,-q` relink) found 2,276 pointer slots in 189 symbols in the saved sections' initial data:
    - 1,124 slots in 170 symbols were const already (`.data.rel.ro*`). The state and overlay section renames were moving them into the saved sections, and now leave them in read-only data (build_boot.py `read_only`).
    - 1,151 slots in 18 function tables are const at their definitions and declarations. The build compiles with no write to them. build_boot.py `check_read_only_tables` fails a build where one is in writable data (ELF and PE). The snapshot.c codecs that checked these tables are deleted.
    - One slot is written: libgte's `currentMatrix`, registered.
  - The census counts the pinned words too (`pinned` lists them). Registered links name a place in the image by its offset (region 1). A chunk holds no address: snapshot_diff names a region's bytes from the binary's section bounds.
  - Done (format 60): the run-time words into the image (class B: handlers in heap records) have codecs, owner by owner; the census's pinned count is 0. A save walks the heap by kind and refuses a block of a pointers kind that still holds a raw word into the image or a saved region (the S3 notes).
- S3b, OS-chosen arenas for every boot (not only ROOD_TEST_SNAPSHOT_RELOCATE): heap, port and stack where the system places them. Gate: determinism, snapshot_equivalence, port_arena, Windows run.
  - In code 2026-12-28: no default addresses (psx_types.h), no boot mapping policy (snapshot.c), and `ROOD_TEST_SNAPSHOT_RELOCATE` is gone. address_taken_smoke is deleted, because no address can be taken now.
- S3c, the pinned image only for engine reload (folds in T12-S7): the static build links position-independent; `--engine-library` keeps the pin. Gate: snapshot_resume_smoke's relink resumes at a different image address, Windows resume.
  - In code 2026-12-28: `-pie` on Linux, and `--dynamicbase --high-entropy-va` on Windows. The pin script still orders the game's sections, now relative to the image's start. In the PIE link only the one registered slot has a dynamic relocation in the saved sections. `rood_address_token` gives a place in the image its offset (0x40000000 + offset). The layout table records its link base and dev_layout.c adds the load bias. The crash `[stack]` line prints addresses as linked, for addr2line.
- Done 2026-12-28 (S2):
  - pc_snapshot_point refuses outside the field wait (PC_SNAPSHOT_NOT_NOW, snapshot.h). F5 says "Can't save state here". An RPC save to a path is refused with the reason. The session's saves (RPC autosave, restart, a lost device, the bench) wait for the next field wait, up to 600 of the game's vsyncs, with nothing on screen. A quit with ROOD_AUTOSNAP leaves without one there. The in-process rewind and the cutscene ring are unchanged: they restore the stack in place.
  - The file holds no stack image and the header no saved registers or canary (the floating-point control only): format 49. The loader, the boot mapping and the in-process load lose the stack path; snapshot_diff reads format 49 and drops its stack comparison.
  - RPC `snapshot kind` returns `fields` (stack, field, effects since boot).

## 5. Decisions only the owner can make

**Answered 2026-12-22:** the owner approved every recommendation below as written. D9: the classic-menu Ashley model does not look stepped, so the limb leaders follow the model as drawn now. D24's reverb reference is still to come, when audio starts.

**D1. Heap growth: "in what way would it play differently?"** This is not about RNG. The game uses the same memory blocks in the same order until the moment the original would have run out of memory. Only then does growth change anything: a music load that would have retried now succeeds at once, a spell's effect slot that would have waited is granted, and a rare overloaded room that would have stopped with an error keeps going. In normal play the original fits its memory, so you would almost never see a difference. Recommendation: grow on demand, starting at the original size, inside a 256 MB reservation; drop the "exact original size" test profile; write a log line if even the reservation runs out.

**D2. Loading delay.** Today every disc load waits 2 screen refreshes, as the PS1 did. Making it immediate opens menus about 33 ms sooner and starts spells and spawns a frame or two earlier. The measured effect is one animation frame earlier in one fight; end results were the same. Recommendation: immediate by default after C8. Do not keep an "original timing" setting.

**D3. Game speed.** The game runs 29.97 steps a second (the old US TV rate). Recommendation: keep 29.97, but define it as a named value in data, not a TV constant.

**D4. Save states (F5/F9).** Should a save state survive a game update? Recommendation: no for now (skip T17 S4). Also: refuse a state with a clear notice on the title screen, during a load, or mid-spell rather than making those points resumable. That saves about 3 days. Revisit later. *(2026-12-28: "mid-spell" is overtaken. Effect states relocate since C12, so they keep working. The title and loads are refused; see C9.)*

**D5. Plugins' `at` hook.** Keep it as an accepted, ignored field so older plugins still load.

**D6. Classic UI plugin.** rood.classic copies the game's drawing word for word and is checked against it. Since matching the PS1 exactly is no longer a goal, the recommendation is to let it emit records and retire the word-for-word check, replacing it with a record check.

**D7. Vector talk bubbles.** Keep them and move them onto the native dialogue presenter. The default bubbles have to move there anyway.

**D8. Held animation poses.** Keep the current smoothing for now. Do true keyframe sampling (T2 S9) later if you notice uneven motion.

**D9. Ashley's 3D model in the classic menus.** Please check whether it looks stepped at a high refresh rate. If it does, the limb leader lines should follow a smooth model.

**D10. MENUF colour pulses and the time-attack timer.** Make the pulses smooth fades. Leave the timer digits changing once per game step, drawn as text.

**D11. Wide screens: labels.** Should damage numbers and status labels follow enemies into the wide sides? Recommendation: yes. The game itself should still always see the 4:3 picture, so play is identical at every screen shape.

**D12. Menu edges at ultrawide.** Use true edges up to 21:9 and a safe-area cap beyond that, as a data value.

**D13. `menu_slide` setting.** Retire it; menus always slide from the real edge.

**D14. Taller-than-4:3 windows.** Keep black bars. The 32:9 maximum is fine.

**D15. Movies.** Fit (pillarboxed) by default.

**D16. HD texture and palette packs.** Decided 2026-12-27: yes, as plugins, after T5 (A11). Order the T5 work so the parts T8 needs land first (A1-A6). The rest still has to happen to be fully off the PS1.

**D17. OpenGL.** When the texture space is deleted, the GL texture path breaks. Recommendation: do not port it. Leave GL to contributors, as decided on 11-06.

**D18. Decoded asset cache.** May pictures decoded from your disc be cached under the data folder? Recommendation: yes.

**D19. Old save states and rewind marks** become unusable after several slices. Recommendation: accept it, with no converter; they are per build already.

**D20. Sky and effects.**
- True 3D sky dome: yes, even though the colour bands sit slightly differently.
- Panorama sampled by view direction: yes.
- Snowfly sparkles: keep them attached to the screen.
- Rain and snow recycling moved to the world (only particle randomness changes): yes.
- Heat-haze trails: reproduce them as real refraction.
- Howl's size cut-off: keep it as a look rule in data.
- Effects never hidden by walls: keep as is.

**D21. Raw memory access by address in the dev RPC.** Keep it as debug-only.

**D22. Rewind** stays a fast in-process memory copy. That is fine; it is not a PS1 tie.

**D23. Analog targeting.** Offer it (any angle, speed by stick deflection), off by default until you have tried it. Menu auto-repeat: count it in game time so it stays even under slowdown. Rumble: allow scaled strength on the small motor. Second-controller frame step: remove it. The soft-reset button combination: keep it.

**D24. Audio (last).**
- Cull the classic chip sound once the new engine lands.
- Keep 24 voices.
- Switch to 240.0 Hz ticks (0.1% faster music, inaudible).
- Name the reverb you want as a reference.
- Ending music: drop the 33 ms silent lead-in and the one-frame start delay.
- Intro after a hitch: the picture catches up to the sound.
- Movie timing stays in game steps.
- Store the extracted streams as plain WAV plus a frame file.
- May T16 S1-S2 (inaudible, about 1.25 days) land early? Recommendation: yes, but only with your OK.

## 6. Total effort and critical path

| Block | Days |
|---|---|
| Phase 0 | 2.5 |
| T2 | 14.75 |
| T5 (incl. frame-buffer slice) | 29 |
| T6 (S7 folded into A4) | 15.5 |
| T8 | 36 |
| N2 ordering table | 4 |
| T9/T10 | 10.75 |
| T12 | 6.75 |
| T17 | 12.5 |
| T20 | 7 |
| T24 | 13 |
| T19/T21 | 8 |
| T16/T18 | 11.25 |
| N3, N6, N7, N9, T1, T3 | 7 |
| N4 + N5 | 18 |
| **Core total** | **≈196** |
| Optional (T2 S9 3, T6 S8 3, T17 S4 6, T20-6 2) | +14 |
| D4 "refuse" | −3 |

**Critical path (serial):** P0 (2.5) → A1 (1) → A3 (2.5) → A4 (5) → A5 (4) → A6 (5) → A8 (10) → A9 (5) → A10 (4) ≈ **39 agent-days**. Lane B must have B9 and B11 done by the time A6 ends (about day 20); its chain B7/B8 → B9 → B10 → B11 is about 21 days, so it fits.

**Wall-clock estimate:** throughput is the real limit. 196 / 3 workers ≈ 65 agent-days. The audio block (C14, about 19 days, mostly serial) goes at the end per your order, and the other workers will have finished by then. Expect about **70-75 agent-days of calendar time with three workers**. The earliest visible wins are B1-B4 (smooth Map, fades, leaders), C3 (heap never refuses) and C5 (less input lag), all within the first week.

**C8 (T9/T10 S4 to S7).**
- **S4 done: the disc reads are handles.** The game holds a read as `vs_main_DiscRead` (game_cd_queue.h): a 32-bit number, the pool slot plus one in the low byte and the slot's generation above it, bumped at each allocation; 0 is no read. Every holder that was a `vs_main_CdQueueSlot*` holds one: the sound files' reads (main.h soundData_t), the zone's ZND, MPD and ZUD reads (146C.h), the menu program's and the GIM set's (5BF94.h), SCREFF2's (0.h), the battle loaders' globals (the event file, the tiled background, the effect resources and the main menu reload, the weapon, shape, ETM and sequence files) and the menus' and title's statics. Reads are immediate (D2), so the pool keeps no destination: its slots hold no pointer, snapshot.c's queue destination codec is gone, and the sound file layout, the zone layout and the GIM layout lose their slot links. A handle of a read no longer held is not Loaded (as the original's freed slot was not), so a poll waits and menu_bridge.c's lost-load check (now by generation, `vs_main_cdSlotAsset`) starts the menu load over; enqueueing, dispatching, freeing or opening such a read stops the game by name. The event loader read the slot's state word directly (`[0] == 4`); it asks `vs_main_cdSlotLoaded`. The battle globals that held a slot are plain 4-byte imports now (import_candidates.tsv, import_regions.tsv); ENDING's `cdSlot` follows an unsized table, so it is D4.c's own static. `_cdQueueCount`'s stale row is gone. No `module` field. Snapshot format bumped.
- **S5 done: no overlay file is read.** A loader opens its module where the original's poll found its read done (in the same call or step: reads finish when queued), so every frame step is the same (`build_compare --states`, fight and the menu routes, equal). The program loads open TITLE, BATTLE, INITBTL and ENDING (`_openProgram`; the read slot and the field-wait handshake around it were never reached). `load_menu_prg.zig` opens the sub-program by `_loadedSubMenu`; the main menu's background is a read of MENUBG.BIN into a buffer of the program (`vs_main_menuBackground`, `vs_main_loadMenuBackground`), not the tail of a read of MAINMENU.PRG into a RAM slot. The main menu's reopen after a spell is a flag (`vs_effects_menuReloadPending`). EFFPURGE's and the effect plug-ins' loads take their two steps on `vs_effects_moduleLoadPending` (the plug-in's second opens its module); SCREFF2's load marks and clears its flag. EFFPURGE's load had read its 18432 bytes into a 16-byte buffer (slot 4) and on into the main menu's: no natively linked file is read now, and the queue refuses such a read by name. The loaders' tables hold files only: `_menuFiles` is the sub-programs' assets, EFFPURGE's `_plgFiles` the plug-ins' (`PLG_NONE` -1: no plug-in), and `_plgLoadContext` became `_plgLoadAsset` (`vs_battle_configurePlg` takes no size). Gone: `vs_overlay_slots` and overlay.h, `vs_main_openLoadedOverlay`, `vs_main_cdWait` and `vs_main_cdSlotAsset` (no callers), `PC_OVERLAY_MAINMENU`, and menu_bridge.c's lost-read restart with its RPC field and the pickup smoke's stall case (the main menu's load has no read to lose). Snapshot format 44.
- **S6 done: the disc's records of files are spans.** A file the disc's own data names (a zone's room MPD and enemy ZUD tables, a room's tiled background texture and layout) is recorded as the sector it starts at and its bytes; the reader turns each into `vs_main_FileSpan` (main.h: u16 asset, u16 sector in it, the bytes; the same 8 bytes) when it reads the zone or room file (asset_catalog.c `pc_asset_spans`, from main.c `_readSlot`). A record must start a file; an empty one becomes asset 0xFFFF, which no read takes; an asset or sector past 16 bits stops the game by name. The zone loader copies the tables as the original did (no 12-byte heap copies), and the tiled background and the room and enemy loads pass a span to `vs_main_allocateDataSlot`. An actor's sequence sector (`btSeqLbas`, `spSeqLbas`), known only when the actor is set up, is turned where it is taken (`vs_main_spanOfSector`), the one `pc_asset_at` call left in the game's units. `vs_main_CdFile`, `vs_main_DataFile` and `vs_main_dataFileOf` are gone. The host's parsers (room_catalog.c, enemy_spawn.c, the studio) read their own copies of the files as the disc has them; no host code reads the game's zone tables or its room's section 0x10. `asset_catalog_test` fails if a game unit holds or translates a disc record's sector (it did on the base); `asset_spans_smoke` runs the translation over every zone and room file (RPC asset_spans: 967 of the zones' 1388 records name a file, 421 are empty; the 6 tiled backgrounds' 12). Every state equal (`build_compare --states`), the [disc] read list equal (4559 reads). Left: the executable's model tables count sectors from a first file (`vs_main_assetAfter`), for N4's named records. Snapshot format 45.
- **S7 done: the reads' polls are gone (D2).** A read is in when it is queued, so every poll of one (`vs_main_cdSlotLoaded`, 39 calls in the battle loaders, the menus, the title, the ending and the sound files) was true where it was asked; it is gone, and so is the function. Where a poll stood in a state of its own the step stays (D2: only what keeps every frame step the same goes): the shape, weapon, ETM and sequence loaders' read state, the effect loader's second call, the event file's state 3, the GIM loader's state 1, the tiled background's two calls, the menus', title's and ending's read steps and the ending's illustration wait each still take their call or field, now freeing the read without asking. Where no step was taken the code went with the poll: the battle loop's zone and room read polls and their waits (`zone_load_poll`/`_wait`, `room_load_poll`/`_wait`: the zone and room files are finished in the call that queues them), the story scene's sound waits (`room_story_poll`/`_wait`, `story_wait`, `pc_story_frame_waiting`), the memory card screens' last poll, and the room load's "audible" waits under a music fade-out (`pc_room_load_audible`: they came between the zone read and its poll, which never waited). The phase numbers are kept (a saved game holds the phase). The sound files' frees (`vs_main_clearMusicLoadSlot`, `vs_main_freeSfxQueueSlot`, `vs_main_clearMusicLoadQueue`) return nothing: they told a caller to wait while a read was out, so the script opcodes that asked return 0 and the results screens go on. The event file's read is cleared when it is freed (the script's wait for it returns 0). Kept: the sound bank's `vs_main_cdSlotDispatched` (the sound chip's transfer, a real wait). The pool's Loaded state, set at each enqueue and read by nobody once the polls went, is gone (a held slot is Allocated until it is dispatched or freed). Closed: the steps the polls stood in (above) stay, per D2; taking them out would start loads a call or a field sooner and change the frame steps D2 kept. Snapshot format 46.
