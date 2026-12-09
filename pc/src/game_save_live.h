#ifndef ROOD_GAME_SAVE_LIVE_H
#define ROOD_GAME_SAVE_LIVE_H

#include "game_save.h"
#include "room_state.h"
#include "save_auto.h"
#include "save_place.h"
#include "ui/container_resident.h"

#ifdef VS_BIG_INVENTORY
/* The Merlose mod's bigger bag (pc/src/big_inventory.c, pc/src/bigbag.h): the save's half of the bag, put in
 * order on a copy that keeps the second half for the storage the save carries (pc_bigbag_storage), and the
 * bag from a save's half (the second half joins it when the save's storage is resident: pc_bigbag_loaded). */
void pc_bigbag_capture(vs_main_savedInventory_t* bag, vs_main_savedInventoryIndices_t* order,
    unsigned char* scriptFlags);
void pc_bigbag_apply(const vs_main_savedInventory_t* bag, const vs_main_savedInventoryIndices_t* order);
#endif

/* Staged between the game's menu load and its apply step, in snapshot state. */
extern pc_store pc_native_loaded_storage;

static inline void pc_game_save_apply_container(const pc_game_save* save)
{
    pc_resident_loaded(&pc_native_loaded_storage, &save->container);
    /* A save menu that missed the journey's file marked a container with items as empty, and the container menu then shows none:
     * what the save holds decides. */
    for (int c = 0; vs_main_settings.containerEmpty && c < PC_STORE_CATEGORIES; ++c)
        vs_main_settings.containerEmpty = pc_store_count(pc_store_resident(), c) == 0;
}

/* Shared DATA and title game bindings. Capture runs after game save counters
 * and the saved entry door have been prepared. Apply runs after validation. */
static inline void pc_game_save_capture_live(pc_game_save* save, int location, int map)
{
    save->playTime = vs_main_gametime;
    save->saveLocation = location;
    save->mapCompletion = map;
    const unsigned char* flags = (const unsigned char*)&vs_main_stateFlags;
    for (size_t id = 0; id < sizeof save->scriptFlags; ++id)
        save->scriptFlags[id] = flags[id];
    for (size_t i = 0; i < sizeof save->learnedActions; ++i)
        save->learnedActions[i] = vs_main_actionsLearned[i];
    save->visits = vs_main_mapStatus;
    save->settings = vs_main_settings;
    save->fileIdentity.slotState = save->settings.slotState;
    save->fileIdentity.key = save->settings.key;
    save->fileIdentity.generation = save->settings.saveFileGeneration;
    save->fileIdentity.cumulativeSaveCount = save->settings.cumulativeSaveCount;
    save->ashley = vs_state_ashleySnapshot.stats;
#ifdef VS_BIG_INVENTORY
    pc_bigbag_capture(&save->inventory, &save->inventoryIndices, save->scriptFlags); /* (the flags: captured above) */
#else
    save->inventory = vs_main_inventory;
    save->inventoryIndices = vs_main_inventoryIndices;
#endif
    pc_game_save_read_location(&save->location, &vs_state_savedEntryDoor);
    pc_game_save_place_from_location(save);
    if (save->place.kind == PC_SAVE_PLACE_ROOM) {
        save->location.hasEntryStep = save->location.walksIn = 0; /* he stands where he saved: no step in from the door he came by */
        pc_room_state_capture(&save->roomState);
    }
    save->score = vs_main_scoredata;
    save->roomCacheSlot = vs_state_currentRoomStateSlot;
    pc_game_save_read_rooms(save->roomCache, vs_state_recentRoomEnemyStates);
    save->arts = vs_main_artsStatus;
}

static inline void pc_game_save_apply_state(const pc_game_save* save)
{
    unsigned char* flags = (unsigned char*)&vs_main_stateFlags;
    for (size_t id = 0; id < sizeof save->scriptFlags; ++id)
        flags[id] = save->scriptFlags[id];
    for (size_t i = 0; i < sizeof save->learnedActions; ++i)
        vs_main_actionsLearned[i] = save->learnedActions[i];
    vs_main_mapStatus = save->visits;
    vs_main_settings = save->settings;
    vs_state_ashleySnapshot = (vs_state_AshleySnapshot){ .stats = save->ashley };
#ifdef VS_BIG_INVENTORY
    pc_bigbag_apply(&save->inventory, &save->inventoryIndices);
#else
    vs_main_inventory = save->inventory;
    vs_main_inventoryIndices = save->inventoryIndices;
#endif
    pc_game_save_write_location(&vs_state_savedEntryDoor, &save->location);
    pc_save_place_stage(&save->place);
    pc_room_state_stage(&save->roomState);
    pc_save_auto_loaded();
    vs_main_scoredata = save->score;
    vs_state_currentRoomStateSlot = save->roomCacheSlot;
    pc_game_save_write_rooms(vs_state_recentRoomEnemyStates, save->roomCache);
    vs_main_artsStatus = save->arts;
    vs_main_gametime = save->playTime;
    vs_save_markAshleySnapshotValid();
    vs_main_setMonoSound(vs_main_settings.monoSound);
}

static inline void pc_game_save_apply_live(const pc_game_save* save)
{
    pc_game_save_apply_state(save);
    pc_game_save_apply_container(save);
}

#endif
