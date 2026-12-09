#ifndef ROOD_GAME_SAVE_H
#define ROOD_GAME_SAVE_H

#include "pc/src/game/SLUS_010.40/main.h"
#include "game_save_io.h"

/* Persistent game state used by DATA and title Continue. The JSON codec owns
 * the wire format. These records may change layout without changing JSON. */
typedef struct {
    unsigned char spawnSlot, hidden;
    short aiFlags, currentHp, maxHp, currentMp, maxMp;
    short strength, intelligence, agility;
    short limbHp[6];
    int statuses;
    unsigned char tileX, surface, tileZ, facing;
} pc_saved_enemy;

typedef struct {
    unsigned char recency, zone;
    unsigned short room;
    unsigned nextSlot;
    pc_saved_enemy actors[8];
} pc_saved_room;

typedef struct {
    unsigned char zone, room, doorId;
    unsigned char tileX, tileZ, floorLayer, entrySurface;
    unsigned char entryTileX, entryTileZ, entryFacing;
    unsigned char requiredFlagValue, hasEntryStep, walksIn;
    unsigned short scene;
} pc_saved_location;

/* Where the save was made: at a save point (a Circle of Magic or a chest: saveLocation says which), or in the room `location`
 * names, and which way Ashley looked (0..4095; the location keeps only the quarter turn). */
enum { PC_SAVE_PLACE_POINT = 0, PC_SAVE_PLACE_ROOM = 1 };
typedef struct {
    unsigned char kind, zone, room;
    unsigned short facing;
} pc_saved_place;

/* What a save made in a room (PC_SAVE_PLACE_ROOM) keeps of it past roomCache (room_state.c): each part of the room, by its
 * number, shown or not; each door inside it, by its index, open or not; and each line of its spawn table, by its number, with
 * or without its actor. A line without one was defeated, or its story flags did not call for it when the room was entered:
 * they may since. No parts: a save from before this record, and a save point's. The codec refuses another room's, and counts
 * the disc's room does not have. */
enum { PC_SAVE_ROOM_PARTS = 255, PC_SAVE_ROOM_DOORS = 16, PC_SAVE_ROOM_SPAWNS = 32 };
typedef struct {
    unsigned char zone, room, partCount, doorCount, spawnCount;
    unsigned char partShown[PC_SAVE_ROOM_PARTS], doorOpen[PC_SAVE_ROOM_DOORS], spawnStanding[PC_SAVE_ROOM_SPAWNS];
} pc_saved_room_state;

typedef struct {
    unsigned short titleGlyphs[32];
    unsigned char iconPalette[32];
    unsigned char iconPixels[128];
} pc_saved_card_art;

/* The file menu uses this identity to find a journey's current save.
 * A migrated card header can disagree with the settings it contains. */
typedef struct {
    unsigned slotState, key, generation;
    unsigned short cumulativeSaveCount;
} pc_saved_file_identity;

/* The picture of the room taken when the save was made: a PNG beside the
 * JSON (pc/src/save_picture.cpp). Only its presence and size are in the JSON;
 * a save without one shows the game's own picture of the place. */
typedef struct {
    unsigned char present;
    unsigned short width, height;
} pc_saved_picture;
enum { PC_SAVE_PICTURE_VERSION = 1 };

struct pc_game_save {
    pc_saved_file_identity fileIdentity;
    vs_Gametime_t playTime;
    unsigned char saveLocation, mapCompletion;
    /* Script flag IDs are byte indices in the game's event language. */
    unsigned char scriptFlags[sizeof(vs_main_flags_t)];
    unsigned char learnedActions[32];
    vs_main_mapStatus_t visits;
    vs_main_settings_t settings;
    vs_state_AshleyStatsSnapshot ashley;
    /* the original sizes also with the Merlose mod's bigger bag (VS_BIG_INVENTORY, which only the game's
     * units are compiled with): its second half travels in the storage (pc/src/bigbag.h) */
    vs_main_savedInventory_t inventory;
    vs_main_savedInventoryIndices_t inventoryIndices;
    pc_saved_location location;
    pc_saved_place place;
    pc_saved_room_state roomState;
    vs_main_scoredata_t score;
    int roomCacheSlot;
    pc_saved_room roomCache[4];
    vs_main_artsStatus_t arts;
    vs_menu_cardContainer container;
    pc_saved_card_art cardArt;
    pc_saved_picture picture;
};

#ifdef __cplusplus
extern "C" {
#endif

/* Legacy format I/O is restricted to conversion. The three-block transfer
 * unit contains a 23 KiB game save and deterministic zero padding. */
enum { PC_LEGACY_SAVE_CIPHER_BYTES = 0x5C00 - 0x184 };
int pc_game_save_from_intro(const void* bytes, size_t size, pc_game_save* save);
int pc_game_save_from_card(const void* bytes, size_t size, pc_game_save* save);
void pc_game_save_to_card(const pc_game_save* save, void* bytes);

void pc_game_save_read_location(pc_saved_location* to, const _mpdRoomDoorSection_t* from);
void pc_game_save_write_location(_mpdRoomDoorSection_t* to, const pc_saved_location* from);
/* The place as its location alone tells it, and no room state: saves from before `place`, and what the title saves. */
void pc_game_save_place_from_location(pc_game_save* save);
void pc_game_save_no_room_state(pc_game_save* save); /* the place's room, nothing recorded of it */
void pc_game_save_read_rooms(pc_saved_room to[4], const vs_state_RoomEnemyStates from[4]);
void pc_game_save_write_rooms(vs_state_RoomEnemyStates to[4], const pc_saved_room from[4]);

#ifdef __cplusplus
}
#endif

#endif
