#ifndef ROOD_GAME_HEAP_KINDS_H
#define ROOD_GAME_HEAP_KINDS_H

/* What a heap block holds: its header's kind (game_heap.h). One entry per type a block holds (by the type's name: VS_HEAP_NEW,
 * game/common/heap.zig) and per kind of bytes with no type (VS_HEAP_BYTES). An id is in saved states: an entry keeps its id,
 * a new one takes the next, and a removed one's id is not used again. Two entries with one id do not build (main.c). */
#define VS_HEAP_KINDS(X) \
    X(_accessoryIntermediate, 1, "_accessoryIntermediate") \
    X(ArenaOrbitState, 2, "ArenaOrbitState") \
    X(_armorIntermediate, 3, "_armorIntermediate") \
    X(D_800EB9B8_t, 4, "D_800EB9B8_t") \
    X(D_800F1BAC_t, 5, "D_800F1BAC_t") \
    X(D_800F4538_t, 6, "D_800F4538_t") \
    X(effectTrailState, 7, "effectTrailState") \
    X(func_800D2904_t, 8, "func_800D2904_t") \
    X(func_800D4910_t, 9, "func_800D4910_t") \
    X(func_800FA098_arg3, 10, "func_800FA098_arg3") \
    X(func_800FA76C_arg3, 11, "func_800FA76C_arg3") \
    X(func_800FD9A4_t, 12, "func_800FD9A4_t") \
    X(gim_t, 13, "gim_t") \
    X(Grid, 14, "Grid") \
    X(MenuHeap, 15, "MenuHeap") \
    X(_mpdEnemy, 16, "_mpdEnemy") \
    X(PlanningWorkspace, 17, "PlanningWorkspace") \
    X(RoomEffectObject, 18, "RoomEffectObject") \
    X(SVECTOR, 19, "SVECTOR") \
    X(System_dat_h, 20, "System_dat_h") \
    X(_trail, 21, "_trail") \
    X(vs_actors_ShpModel, 22, "vs_actors_ShpModel") \
    X(vs_battle_actor2, 23, "vs_battle_actor2") \
    X(vs_battle_actor_dat, 24, "vs_battle_actor_dat") \
    X(vs_battle_actor_dat2, 25, "vs_battle_actor_dat2") \
    X(vs_battle_aiState, 26, "vs_battle_aiState") \
    X(vs_battle_cameraTransition_t, 27, "vs_battle_cameraTransition_t") \
    X(vs_battle_lootListNode, 28, "vs_battle_lootListNode") \
    X(vs_battle_shieldIntermediate, 29, "vs_battle_shieldIntermediate") \
    X(vs_battle_weaponIntermediate, 30, "vs_battle_weaponIntermediate") \
    X(vs_battle_wepModels_t, 31, "vs_battle_wepModels_t") \
    X(vs_closedRingState, 32, "vs_closedRingState") \
    X(vs_effects_EffectInstance, 33, "vs_effects_EffectInstance") \
    X(vs_effects_ParticleState, 34, "vs_effects_ParticleState") \
    X(vs_event_CameraState, 35, "vs_event_CameraState") \
    X(vs_gridState, 36, "vs_gridState") \
    X(vs_main_FileSpan, 37, "vs_main_FileSpan") \
    X(vs_mesh10State, 38, "vs_mesh10State") \
    X(vs_mirrorSurfaceState, 39, "vs_mirrorSurfaceState") \
    X(vs_ringState, 40, "vs_ringState") \
    X(vs_rotatingSurfaceState, 41, "vs_rotatingSurfaceState") \
    X(vs_surfaceState, 42, "vs_surfaceState") \
    X(vs_tiledRingState, 43, "vs_tiledRingState") \
    X(vs_trail9, 44, "vs_trail9") \
    X(vs_trail9State, 45, "vs_trail9State") \
    X(vs_transposedRingState, 46, "vs_transposedRingState") \
    X(_wepModelOffsets, 47, "_wepModelOffsets") \
    X(_zndEnemy, 48, "_zndEnemy") \
    X(action_state, 49, "the battle action state (vs_battle_actionState, 0x2C10 bytes)") \
    X(arm_file, 50, "a scene map file (.ARM, the map menu)") \
    X(effect_package_file, 51, "an effect package file") \
    X(effect_timeline_file, 52, "an effect timeline file") \
    X(etm_file, 53, "an ETM file (a weapon trail texture set)") \
    X(event_script, 54, "an event script buffer") \
    X(event_skip_handlers, 55, "the copy of the event skip handler table") \
    X(gameover_file, 56, "GAMEOVER.BIN") \
    X(gim_file, 57, "a GIM image file") \
    X(help_image_file, 58, "a help screen image file") \
    X(help_text_file, 59, "a help screen text file") \
    X(inventory_work, 60, "the inventory, its backup and two loot lists (the loot menus)") \
    X(label_positions, 61, "the placed labels' positions") \
    X(map_background_file, 62, "MAPBG.BIN") \
    X(menu_prg_file, 63, "a menu program file") \
    X(menu_text_file, 64, "MENU12.BIN (the workshop text)") \
    X(menu_text_rows, 65, "a menu's text rows, row types and the rows' text pointers") \
    X(model_geometry, 66, "a copy of a model's geometry") \
    X(model_objects, 67, "model object regions (a model preview)") \
    X(mon_file, 68, "MON.BIN (the bestiary)") \
    X(mpd_file, 69, "a room file (.MPD)") \
    X(mpd_file_table, 70, "the zone's room file table") \
    X(mpd_section, 71, "a room file section") \
    X(music_file, 72, "a music file") \
    X(opmcimg_file, 73, "OPMCIMG1.BIN") \
    X(ordering_table, 74, "a legacy ordering table") \
    X(primitive_buffer, 75, "a legacy primitive buffer") \
    X(room_palettes, 76, "the room's palettes") \
    X(rpc_hold, 77, "a block the heap RPC holds (tests)") \
    X(seq_file, 78, "an animation sequence file") \
    X(sequence_work, 79, "the sequence work buffer") \
    X(sfx_file, 80, "a sound effect file") \
    X(shp_file, 81, "a model file (.SHP)") \
    X(sound_file, 82, "a sound file") \
    X(spmcimg_file, 83, "SPMCIMG.BIN") \
    X(studio_file, 84, "a file the studio loads") \
    X(temporary_pass, 85, "the temporary heap pass's block") \
    X(text_image, 86, "an immediate text image") \
    X(text_rows, 87, "text rows") \
    X(texture_load, 88, "the effects' texture load buffer") \
    X(tiled_background_file, 89, "a tiled background file") \
    X(tim_file, 90, "a TIM image file") \
    X(two_part_actor, 91, "a two-part enemy (its actor, stats, model and second part's object)") \
    X(vibration_patterns, 92, "the event vibration patterns") \
    X(vram_backup, 93, "pixels read back from VRAM") \
    X(wave_file, 94, "a wave bank file") \
    X(weather_particles, 95, "the weather particles") \
    X(wep_file, 96, "a weapon file (.WEP)") \
    X(znd_file, 97, "a zone file (.ZND)") \
    X(zud_file, 98, "an enemy model file (.ZUD)")

enum vs_heap_kind {
    VS_HEAP_KIND_none = 0, /* a block from before the kinds, or free */
#define VS_HEAP_KIND_ENTRY(name, id, holds) VS_HEAP_KIND_##name = id,
    VS_HEAP_KINDS(VS_HEAP_KIND_ENTRY)
#undef VS_HEAP_KIND_ENTRY
};

#endif
