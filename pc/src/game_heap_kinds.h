#ifndef ROOD_GAME_HEAP_KINDS_H
#define ROOD_GAME_HEAP_KINDS_H

/* What a heap block holds: its header's kind (game_heap.h). An id is in saved states: an entry keeps its id, a new one
 * takes the next, and a removed one's id is not used again. Two entries with one id do not build (main.c).
 *
 * Removed: 52 (effect_timeline_file: the timeline is a vs_effects_EffectTimeline, whose tracks point into the package).
 *
 * X(name, id, holds, what). holds: plain (no address in it) or pointers (addresses a resume moves, which S3's codecs
 * walk). A type's entry is the type's own name (VS_HEAP_NEW, game/common/heap.zig): the pointer lint holds its holds
 * to the type's layout (any pointer member, nested or not, is pointers). A kind of bytes (VS_HEAP_BYTES) has no type:
 * its plain is a claim the heap census tests on every block it sees (RPC heap kinds scan, ROOD_HEAP_KIND_SCAN), and a
 * kind a word of which is an address goes to pointers. */
#define VS_HEAP_TYPE_KINDS(X) \
    X(_accessoryIntermediate, 1, plain, "a type") \
    X(ArenaOrbitState, 2, plain, "a type") \
    X(_armorIntermediate, 3, plain, "a type") \
    X(D_800EB9B8_t, 4, pointers, "a type") \
    X(D_800F1BAC_t, 5, plain, "a type") \
    X(D_800F4538_t, 6, pointers, "a type") \
    X(effectTrailState, 7, plain, "a type") \
    X(func_800D2904_t, 8, pointers, "a type") \
    X(func_800D4910_t, 9, pointers, "a type") \
    X(func_800FA098_arg3, 10, pointers, "a type") \
    X(func_800FA76C_arg3, 11, pointers, "a type") \
    X(func_800FD9A4_t, 12, plain, "a type") \
    X(gim_t, 13, pointers, "a type") \
    X(Grid, 14, pointers, "a type") \
    X(MenuHeap, 15, pointers, "a type") \
    X(_mpdEnemy, 16, plain, "a type") \
    X(PlanningWorkspace, 17, plain, "a type") \
    X(RoomEffectObject, 18, pointers, "a type") \
    X(SVECTOR, 19, plain, "a type") \
    X(System_dat_h, 20, plain, "a type") \
    X(_trail, 21, plain, "a type") \
    X(vs_actors_ShpModel, 22, plain, "a type") \
    X(vs_battle_actor2, 23, plain, "a type") \
    X(vs_battle_actor_dat, 24, pointers, "a type") \
    X(vs_battle_actor_dat2, 25, pointers, "a type") \
    X(vs_battle_aiState, 26, pointers, "a type") \
    X(vs_battle_cameraTransition_t, 27, plain, "a type") \
    X(vs_battle_lootListNode, 28, pointers, "a type") \
    X(vs_battle_shieldIntermediate, 29, plain, "a type") \
    X(vs_battle_weaponIntermediate, 30, plain, "a type") \
    X(vs_battle_wepModels_t, 31, pointers, "a type") \
    X(vs_closedRingState, 32, pointers, "a type") \
    X(vs_effects_EffectInstance, 33, pointers, "a type") \
    X(vs_effects_ParticleState, 34, pointers, "a type") \
    X(vs_event_CameraState, 35, plain, "a type") \
    X(vs_gridState, 36, plain, "a type") \
    X(vs_main_FileSpan, 37, plain, "a type") \
    X(vs_mesh10State, 38, pointers, "a type") \
    X(vs_mirrorSurfaceState, 39, pointers, "a type") \
    X(vs_ringState, 40, pointers, "a type") \
    X(vs_rotatingSurfaceState, 41, pointers, "a type") \
    X(vs_surfaceState, 42, pointers, "a type") \
    X(vs_tiledRingState, 43, pointers, "a type") \
    X(vs_trail9, 44, plain, "a type") \
    X(vs_trail9State, 45, pointers, "a type") \
    X(vs_transposedRingState, 46, pointers, "a type") \
    X(_wepModelOffsets, 47, plain, "a type") \
    X(_zndEnemy, 48, plain, "a type") \
    X(vs_effects_EffectTimeline, 99, pointers, "a type")

#define VS_HEAP_BYTE_KINDS(X) \
    X(action_state, 49, plain, "the battle action state (vs_battle_actionState, 0x2C10 bytes)") \
    X(arm_file, 50, plain, "a scene map file (.ARM, the map menu)") \
    X(effect_package_file, 51, plain, "an effect package file") \
    X(etm_file, 53, plain, "an ETM file (a weapon trail texture set)") \
    X(event_script, 54, plain, "an event script buffer") \
    X(event_skip_handlers, 55, pointers, "the copy of the event skip handler table (function pointers)") \
    X(gameover_file, 56, plain, "GAMEOVER.BIN") \
    X(gim_file, 57, plain, "a GIM image file") \
    X(help_image_file, 58, plain, "a help screen image file") \
    X(help_text_file, 59, plain, "a help screen text file") \
    X(inventory_work, 60, plain, "the inventory, its backup and two loot lists (the loot menus)") \
    X(label_positions, 61, plain, "the placed labels' positions") \
    X(map_background_file, 62, plain, "MAPBG.BIN") \
    X(menu_prg_file, 63, plain, "a menu program file") \
    X(menu_text_file, 64, plain, "MENU12.BIN (the workshop text)") \
    X(menu_text_rows, 65, pointers, "a menu's text rows, row types and a table of pointers to the rows") \
    X(model_geometry, 66, plain, "a copy of a model's geometry") \
    X(model_objects, 67, pointers, "model object regions (a model preview: actor objects)") \
    X(mon_file, 68, plain, "MON.BIN (the bestiary)") \
    X(mpd_file, 69, plain, "a room file (.MPD)") \
    X(mpd_file_table, 70, plain, "the zone's room file table") \
    X(mpd_section, 71, plain, "a room file section") \
    X(music_file, 72, plain, "a music file") \
    X(opmcimg_file, 73, plain, "OPMCIMG1.BIN") \
    X(ordering_table, 74, plain, "a legacy ordering table") \
    X(primitive_buffer, 75, plain, "a legacy primitive buffer") \
    X(room_palettes, 76, plain, "the room's palettes") \
    X(rpc_hold, 77, plain, "a block the heap RPC holds (tests)") \
    X(seq_file, 78, plain, "an animation sequence file") \
    X(sequence_work, 79, plain, "the sequence work buffer") \
    X(sfx_file, 80, plain, "a sound effect file") \
    X(shp_file, 81, plain, "a model file (.SHP)") \
    X(sound_file, 82, plain, "a sound file") \
    X(spmcimg_file, 83, plain, "SPMCIMG.BIN (a static points into it, _textTable: the file itself holds offsets)") \
    X(studio_file, 84, plain, "a file the studio loads") \
    X(temporary_pass, 85, plain, "the temporary heap pass's block") \
    X(text_image, 86, plain, "an immediate text image") \
    X(text_rows, 87, plain, "text rows") \
    X(texture_load, 88, plain, "the effects' texture load buffer") \
    X(tiled_background_file, 89, plain, "a tiled background file") \
    X(tim_file, 90, plain, "a TIM image file") \
    X(two_part_actor, 91, pointers, "a two-part enemy (its actor, stats, model and second part's object: they point at each other)") \
    X(vibration_patterns, 92, plain, "the event vibration patterns") \
    X(vram_backup, 93, plain, "pixels read back from VRAM") \
    X(wave_file, 94, plain, "a wave bank file") \
    X(weather_particles, 95, plain, "the weather particles") \
    X(wep_file, 96, plain, "a weapon file (.WEP)") \
    X(znd_file, 97, plain, "a zone file (.ZND)") \
    X(zud_file, 98, plain, "an enemy model file (.ZUD)")

#define VS_HEAP_KINDS(X) VS_HEAP_TYPE_KINDS(X) VS_HEAP_BYTE_KINDS(X)

enum vs_heap_kind {
    VS_HEAP_KIND_none = 0, /* a block from before the kinds, or free */
#define VS_HEAP_KIND_ENTRY(name, id, holds, what) VS_HEAP_KIND_##name = id,
    VS_HEAP_KINDS(VS_HEAP_KIND_ENTRY)
#undef VS_HEAP_KIND_ENTRY
};

/* What a kind's blocks hold (vs_main_heapKindHolds): 0 for none or an id no entry has. */
enum vs_heap_holds { VS_HEAP_HOLDS_plain = 1, VS_HEAP_HOLDS_pointers = 2 };

#endif
