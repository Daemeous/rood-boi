#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h> /* BSD integer aliases used by game headers. */
#undef LoadImage
#define RECT SaveSdkRect
#endif
#include "game_save.h"
#ifdef _WIN32
#undef RECT
#endif
#include "ui/container_store.h"

typedef struct {
    vs_Gametime_t playTime;
    uint16_t cumulativeSaveCount, currentGameSaveCount, currentHp, maxHp;
    uint8_t saveLocation, clearCount, mapCompletion, reserved;
    uint16_t currentMp, maxMp;
} card_summary;

typedef struct {
    uint32_t cardHeader;
    uint16_t titleGlyphs[32];
    uint8_t reserved44[28], iconPalette[32], iconPixels[128], reserved100[128];
    uint32_t key, slotState, generation, formatSignature;
    card_summary summary;
    uint8_t checksums[92];
    unsigned char scriptFlags[sizeof(vs_main_flags_t)];
    unsigned char learnedActions[32];
    vs_main_mapStatus_t visits;
    vs_main_settings_t settings;
    vs_state_AshleySnapshot ashley;
    vs_main_inventory_t inventory;
    vs_main_inventoryIndices_t inventoryIndices;
    _mpdRoomDoorSection_t entryDoor;
    vs_main_scoredata_t score;
    int roomCacheSlot;
    vs_state_RoomEnemyStates rooms[4];
    vs_main_artsStatus_t arts;
    vs_menu_cardContainer container;
    uint8_t reserved59e0[0x220];
} legacy_game_save;

_Static_assert(sizeof(legacy_game_save) == 0x5C00, "game save in a card");
_Static_assert(offsetof(legacy_game_save, slotState) == 0x184, "cipher offset");
_Static_assert(offsetof(legacy_game_save, scriptFlags) == 0x200, "script flags offset");
_Static_assert(offsetof(legacy_game_save, rooms) == 0x189C, "cached rooms offset");
_Static_assert(offsetof(legacy_game_save, container) == 0x1DE0, "card container offset");

/* Legacy room cache stores one forty-byte enemy record. The word at 0x1E
 * has no consumers. This record view is confined to that boundary. */
typedef struct {
    uint8_t spawnSlot, hidden;
    int16_t aiFlags, currentHp, maxHp, currentMp, maxMp;
    int16_t strength, intelligence, agility, limbHp[6], reserved;
    int32_t statuses;
    uint8_t tileX, surface, tileZ, facing;
} legacy_enemy;

_Static_assert(sizeof(legacy_enemy) == 0x28, "legacy enemy layout");

#define ENEMY_FIELDS(E) \
    E(spawnSlot) E(hidden) E(aiFlags) E(currentHp) E(maxHp) E(currentMp) E(maxMp) \
    E(strength) E(intelligence) E(agility) E(statuses) E(tileX) E(surface) E(tileZ) E(facing)

void pc_game_save_read_rooms(pc_saved_room to[4], const vs_state_RoomEnemyStates from[4])
{
    for (int room = 0; room < 4; ++room) {
        to[room].recency = from[room].recency;
        to[room].zone = from[room].zndId;
        to[room].room = from[room].mapId;
        to[room].nextSlot = from[room].nextSlot;
        for (int slot = 0; slot < 8; ++slot) {
            legacy_enemy enemy;
            memcpy(&enemy, from[room].actorStates[slot], sizeof enemy);
            pc_saved_enemy* out = &to[room].actors[slot];
#define READ_ENEMY(member) out->member = enemy.member;
            ENEMY_FIELDS(READ_ENEMY)
#undef READ_ENEMY
            for (int limb = 0; limb < 6; ++limb)
                out->limbHp[limb] = enemy.limbHp[limb];
        }
    }
}

void pc_game_save_write_rooms(vs_state_RoomEnemyStates to[4], const pc_saved_room from[4])
{
    for (int room = 0; room < 4; ++room) {
        to[room].recency = from[room].recency;
        to[room].zndId = from[room].zone;
        to[room].mapId = from[room].room;
        to[room].nextSlot = from[room].nextSlot;
        for (int slot = 0; slot < 8; ++slot) {
            legacy_enemy enemy = {0};
            const pc_saved_enemy* in = &from[room].actors[slot];
#define WRITE_ENEMY(member) enemy.member = in->member;
            ENEMY_FIELDS(WRITE_ENEMY)
#undef WRITE_ENEMY
            for (int limb = 0; limb < 6; ++limb)
                enemy.limbHp[limb] = in->limbHp[limb];
            memcpy(to[room].actorStates[slot], &enemy, sizeof enemy);
        }
    }
}
#undef ENEMY_FIELDS

/* The saved entry door uses the required flag ID bits for the scene ID.
 * See vs_save_captureAshleySnapshot and the battle entry in INITBTL. */
#define LOCATION_FIELDS(E) \
    E(zone, zndId) E(room, mpdId) E(doorId, doorId) \
    E(tileX, tileLocation.tileX) E(tileZ, tileLocation.tileZ) \
    E(floorLayer, tileLocation.floorLayer) E(entrySurface, tileLocation.entrySurface) \
    E(requiredFlagValue, requiredFlagValue) E(entryTileX, entryTileX) E(entryFacing, entryFacing) \
    E(hasEntryStep, hasEntryStep) E(scene, entryWord.entry.sceneId) E(entryTileZ, entryWord.entry.entryTileZ) E(walksIn, entryWord.entry.walksIn)

void pc_game_save_read_location(pc_saved_location* to, const _mpdRoomDoorSection_t* from)
{
#define READ_LOCATION(member, legacy) to->member = from->legacy;
    LOCATION_FIELDS(READ_LOCATION)
#undef READ_LOCATION
}

void pc_game_save_write_location(_mpdRoomDoorSection_t* to, const pc_saved_location* from)
{
    *to = (_mpdRoomDoorSection_t){0};
#define WRITE_LOCATION(member, legacy) to->legacy = from->member;
    LOCATION_FIELDS(WRITE_LOCATION)
#undef WRITE_LOCATION
}
#undef LOCATION_FIELDS

void pc_game_save_place_from_location(pc_game_save* save)
{
    save->place = (pc_saved_place) {
        .kind = save->saveLocation ? PC_SAVE_PLACE_POINT : PC_SAVE_PLACE_ROOM,
        .zone = save->location.zone,
        .room = save->location.room,
        .facing = save->location.entryFacing * 1024,
    };
    pc_game_save_no_room_state(save);
}

void pc_game_save_no_room_state(pc_game_save* save)
{
    save->roomState = (pc_saved_room_state) { .zone = save->place.zone, .room = save->place.room };
}

pc_game_save* pc_game_save_copy(const pc_game_save* from)
{
    pc_game_save* copy = malloc(sizeof *copy);
    if (copy)
        *copy = from ? *from : (pc_game_save){0};
    return copy;
}

unsigned pc_game_save_generation(const pc_game_save* save) { return save->fileIdentity.generation; }

int pc_game_save_goes_on_from(const pc_game_save* save, const pc_game_save* other)
{
    return save->settings.slotState == other->fileIdentity.slotState && save->settings.key == other->fileIdentity.key
        && save->settings.cumulativeSaveCount == other->fileIdentity.cumulativeSaveCount && save->settings.saveFileGeneration == other->fileIdentity.generation;
}

void pc_game_save_room(const pc_game_save* save, int* zone, int* room)
{
    *zone = save->place.zone;
    *room = save->place.room;
}

void pc_game_save_journey(const pc_game_save* save, unsigned* id, unsigned* clears)
{
    *id = save->settings.slotState;
    *clears = save->scriptFlags[offsetof(vs_main_flags_t, clearCount)];
}

void pc_game_save_as_auto(pc_game_save* save, unsigned generation, const unsigned char* png, size_t size)
{
    save->fileIdentity.generation = save->settings.saveFileGeneration = generation;
    save->picture = (pc_saved_picture){0};
    if (png && size >= 24) /* (its header's width and height) */
        save->picture = (pc_saved_picture){ .present = 1, .width = png[18] << 8 | png[19], .height = png[22] << 8 | png[23] };
}

static int room_order(const void* a, const void* b)
{
    const pc_saved_room *x = a, *y = b;
    return (x->zone << 16 | x->room) - (y->zone << 16 | y->room);
}

void pc_game_save_forget_moment(pc_game_save* save)
{
    const pc_saved_enemy nobody[8] = {0};
    save->playTime = (vs_Gametime_t){0};
    save->fileIdentity.key = save->settings.key = 0;
    save->fileIdentity.generation = save->settings.saveFileGeneration = 0;
    save->fileIdentity.cumulativeSaveCount = save->settings.cumulativeSaveCount = 0;
    save->settings.currentGameSaveCount = 0;
    save->picture = (pc_saved_picture){0};
    save->cardArt = (pc_saved_card_art){0};
    save->roomCacheSlot = 0;
    for (int i = 0; i < 4; ++i) {
        pc_saved_room* room = &save->roomCache[i];
        room->recency = 0;
        room->nextSlot = 0;
        if (!memcmp(room->actors, nobody, sizeof nobody))
            *room = (pc_saved_room){0};
    }
    qsort(save->roomCache, 4, sizeof save->roomCache[0], room_order);
}

static unsigned checksum(const unsigned char* bytes)
{
    unsigned value = 0;
    for (int i = 0; i < 256; ++i)
        value ^= bytes[i];
    return value;
}

static void cipher(legacy_game_save* save, size_t limit, int direction)
{
    unsigned char* bytes = (unsigned char*)save;
    uint32_t key = save->key;
    for (size_t i = offsetof(legacy_game_save, slotState); i < limit; ++i) {
        key *= 0x19660Du;
        bytes[i] += direction * (int)(key >> 24);
    }
}

static int decode_legacy(const void* bytes, size_t size, int intro, pc_game_save* save)
{
    legacy_game_save card = {0};
    size_t limit = intro ? 0x2000 : sizeof card;
    if (size != limit && (intro || size != PC_GAME_CARD_BYTES))
        return -1;
    memcpy(&card, bytes, limit);
    cipher(&card, limit, -1);
    if (card.formatSignature != 0x20000107u || (!intro && card.slotState < 3)
        || checksum((const unsigned char*)&card + 0x100))
        return -1;
    for (size_t block = 0; block < limit / 256; ++block)
        if (block != 1 && checksum((const unsigned char*)&card + block * 256) != card.checksums[block])
            return -1;

    *save = (pc_game_save){0};
    save->fileIdentity = (pc_saved_file_identity){
        .slotState = card.slotState,
        .key = card.key,
        .generation = card.generation,
        .cumulativeSaveCount = card.summary.cumulativeSaveCount,
    };
    save->playTime = card.summary.playTime;
    save->saveLocation = card.summary.saveLocation;
    save->mapCompletion = card.summary.mapCompletion;
    for (size_t i = 0; i < sizeof save->scriptFlags; ++i)
        save->scriptFlags[i] = card.scriptFlags[i];
    for (size_t i = 0; i < sizeof save->learnedActions; ++i)
        save->learnedActions[i] = card.learnedActions[i];
    save->visits = card.visits;
    save->settings = card.settings;
    save->ashley = card.ashley.stats;
    save->inventory = card.inventory;
    save->inventoryIndices = card.inventoryIndices;
    pc_game_save_read_location(&save->location, &card.entryDoor);
    pc_game_save_place_from_location(save);
    save->score = card.score;
    save->roomCacheSlot = card.roomCacheSlot;
    pc_game_save_read_rooms(save->roomCache, card.rooms);
    save->arts = card.arts;
    save->container = card.container;
    memcpy(save->cardArt.titleGlyphs, card.titleGlyphs, sizeof card.titleGlyphs);
    memcpy(save->cardArt.iconPalette, card.iconPalette, sizeof card.iconPalette);
    memcpy(save->cardArt.iconPixels, card.iconPixels, sizeof card.iconPixels);
    return 0;
}

int pc_game_save_from_card(const void* bytes, size_t size, pc_game_save* save)
{
    return decode_legacy(bytes, size, 0, save);
}

/* OPMCIMG in the original game data holds the opening battles' first
 * 32 sectors. It loads named game fields and carries no storage container. */
int pc_game_save_from_intro(const void* bytes, size_t size, pc_game_save* save)
{
    return decode_legacy(bytes, size, 1, save);
}

void pc_game_save_to_card(const pc_game_save* save, void* bytes)
{
    legacy_game_save card = {0};
    card.cardHeader = 0x03114353;
    memcpy(card.titleGlyphs, save->cardArt.titleGlyphs, sizeof card.titleGlyphs);
    memcpy(card.iconPalette, save->cardArt.iconPalette, sizeof card.iconPalette);
    memcpy(card.iconPixels, save->cardArt.iconPixels, sizeof card.iconPixels);
    card.key = save->fileIdentity.key;
    card.slotState = save->fileIdentity.slotState;
    card.generation = save->fileIdentity.generation;
    card.formatSignature = 0x20000107u;
    card.summary = (card_summary){
        .playTime = save->playTime,
        .cumulativeSaveCount = save->fileIdentity.cumulativeSaveCount,
        .currentGameSaveCount = save->settings.currentGameSaveCount,
        .currentHp = save->ashley.currentHP,
        .maxHp = save->ashley.maxHP,
        .saveLocation = save->saveLocation,
        .clearCount = save->scriptFlags[offsetof(vs_main_flags_t, clearCount)],
        .mapCompletion = save->mapCompletion,
        .currentMp = save->ashley.currentMP,
        .maxMp = save->ashley.maxMP
    };
    for (size_t i = 0; i < sizeof save->scriptFlags; ++i)
        card.scriptFlags[i] = save->scriptFlags[i];
    for (size_t i = 0; i < sizeof save->learnedActions; ++i)
        card.learnedActions[i] = save->learnedActions[i];
    card.visits = save->visits;
    card.settings = save->settings;
    card.ashley.stats = save->ashley;
    card.inventory = save->inventory;
    card.inventoryIndices = save->inventoryIndices;
    pc_game_save_write_location(&card.entryDoor, &save->location);
    card.score = save->score;
    card.roomCacheSlot = save->roomCacheSlot;
    pc_game_save_write_rooms(card.rooms, save->roomCache);
    card.arts = save->arts;
    card.container = save->container;

    for (size_t block = 0; block < sizeof card.checksums; ++block)
        if (block != 1)
            card.checksums[block] = checksum((const unsigned char*)&card + block * 256);
    card.checksums[1] = checksum((const unsigned char*)&card + 0x100);
    cipher(&card, sizeof card, 1);
    memcpy(bytes, &card, sizeof card);
    memset((unsigned char*)bytes + sizeof card, 0, PC_GAME_CARD_BYTES - sizeof card);
}

static uint32_t read_le32(const unsigned char* p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int pc_game_save_rsav_payload(const void* bytes, size_t size, const char* name,
    const unsigned char** payload, unsigned* length)
{
    const unsigned char* header = bytes;
    if (size < 128 || memcmp(header, "RSAV", 4) || read_le32(header + 4) != 1)
        return -1;
    unsigned offset = read_le32(header + 8);
    unsigned count = read_le32(header + 12);
    size_t name_bytes = strlen(name) + 1;
    if (offset < 128 || offset > size || count != size - offset
        || name_bytes > 24 || memcmp(header + 32, name, name_bytes))
        return -1;

    uint64_t digest = UINT64_C(0xCBF29CE484222325);
    for (unsigned i = 0; i < count; ++i)
        digest = (digest ^ header[offset + i]) * UINT64_C(0x100000001B3);
    uint64_t expected = read_le32(header + 16) | ((uint64_t)read_le32(header + 20) << 32);
    if (digest != expected)
        return -1;
    *payload = header + offset;
    *length = count;
    return 0;
}

pc_store pc_native_loaded_storage;

int pc_game_save_import_payload(const void* card, size_t size, const void* sidecar, size_t sidecar_size,
    unsigned char** json, size_t* length)
{
    pc_game_save save;
    if (pc_game_save_from_card(card, size, &save))
        return -1;
    pc_store* storage = calloc(1, sizeof *storage);
    if (!storage)
        return -1;
    unsigned long long digest;
    int wide = sidecar && !pc_store_deserialize(storage, sidecar, sidecar_size, &digest)
        && digest == pc_store_digest(&save.container);
    if (!wide)
        pc_store_from_card(storage, &save.container);
    int result = pc_game_save_encode_storage(&save, storage, json, length);
    free(storage);
    return result;
}

int pc_game_save_export_payload(const void* json, size_t length, void* card)
{
    pc_game_save save;
    pc_store* storage = malloc(sizeof *storage);
    if (!storage)
        return -1;
    int result = pc_game_save_decode_storage(json, length, &save, storage);
    if (result == PC_GAME_SAVE_OK && storage->valid)
        pc_store_to_card(storage, &save.container);
    free(storage);
    if (result != PC_GAME_SAVE_OK)
        return -1;
    pc_game_save_to_card(&save, card);
    return 0;
}
