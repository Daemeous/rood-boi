/* What the loaded room holds that a load would put back as new, and the part of it a save records (room_state.h). Compiled with
 * the game headers (battle builds). When in doubt a kind is reported: a save is then refused, never loaded wrong. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "room_state.h"
#include "save_safe.h"

int* vs_field_findRoomGeometryGroup(int);
void vs_field_toggleDoorCollision(_mpdRoomSectionA*);
extern int printf(const char*, ...);

enum { SAVE_POINT = 16 };                 /* _mpdRoomSection9.kind: below it a trap (or a healing panel), 16 a Circle of Magic */
enum { TEXTURE_EFFECTS = 64, TURNS = 6 }; /* vs_field_roomEffectInstances: the first slots, and the kind that turns a part */
/* A part's flags: hidden; hidden by the camera, which it stands before, frame by frame; turned by an effect (nothing reads it). */
enum { HIDDEN = 0x100, HIDDEN_BY_CAMERA = 0x1000, TURNED = 0x6000 };
enum { RECORDED = PC_ROOM_CHANGE_PARTS | PC_ROOM_CHANGE_DOOR };

/* Game state (a save state keeps it): whether the room's entry is over, the parts it showed then, their other flags, and
 * whether something else changed since. What the entry script sets a load sets again, by the same flags; what a later script
 * sets it may not. */
static int settled;
static unsigned changed; /* PC_ROOM_CHANGE_* */
static u_int shown_at_entry, look_at_entry;
/* The save being loaded, from its load to the end of its room's entry (the same: a save state between the two keeps it). */
static pc_saved_room_state staged;

/* A digest of every part's flags within `mask`. */
static u_int parts_digest(u_int mask)
{
    u_int digest = 2166136261u;
    const int* flags;
    int part;
    for (part = 0; (flags = vs_field_findRoomGeometryGroup(part)) != NULL; ++part)
        digest = (digest ^ ((u_int)*flags & mask)) * 16777619u;
    return digest;
}
static u_int shown(void) { return parts_digest(HIDDEN); }
static u_int look(void) { return parts_digest(~(u_int)(HIDDEN | HIDDEN_BY_CAMERA | TURNED)); }

static _mpdRoomSectionA* inner_doors(int* count)
{
    _mpdRoomSectionA* door = vs_battle_roomData.sectionA;
    *count = door ? (int)(vs_battle_roomData.header.sectionALen / sizeof *door) : 0;
    return door;
}

/* Whether opening the door is turning its part (every door of the game but one): only then can a load put it as it was. */
static int door_turns(const _mpdRoomSectionA* door)
{
    int effect = door->trigger.lockState.lock.effectId;
    return effect >= 0 && effect < TEXTURE_EFFECTS && vs_field_roomEffectInstances[effect].kindOrObjectCount == TURNS;
}

/* The door open, or shut again, as its animation leaves it (vs_field_finishDoorAnimation), at once: what a skipped scene does. */
static void toggle_door(_mpdRoomSectionA* door)
{
    int effect = door->trigger.lockState.lock.effectId;
    vs_field_startRoomEffect(effect);
    vs_field_finishRoomDoorRotation(effect);
    vs_field_roomEffectInstances[effect].currentData->needsReset = 1; /* its next turn starts from here */
    vs_field_toggleDoorCollision(door);
    door->interaction.door.isOpen = !door->interaction.door.isOpen;
}

void pc_room_state_capture(pc_saved_room_state* out)
{
    const int* flags;
    int i, line, doors;
    const _mpdRoomSectionA* door = inner_doors(&doors);
    *out = (pc_saved_room_state) { .zone = vs_field_pendingDestinationDoor.zndId, .room = vs_field_pendingDestinationDoor.mpdId };
    for (i = 0; i < PC_SAVE_ROOM_PARTS && (flags = vs_field_findRoomGeometryGroup(i)) != NULL; ++i)
        out->partShown[i] = !(*flags & HIDDEN);
    out->partCount = i;
    for (i = 0; i < PC_SAVE_ROOM_DOORS && i < doors; ++i)
        out->doorOpen[i] = door[i].interaction.door.isOpen != 0;
    out->doorCount = i;
    for (line = 0; line < PC_SAVE_ROOM_SPAWNS && line < (int)_zoneContext.mpdEnemyCount; ++line) {
        out->spawnStanding[line] = _zoneContext.mpdEnemies[line].type != 0; /* (an object, any type but 0: by its flags alone) */
        for (i = 1; i < 16; ++i)
            if (vs_battle_actors[i] && vs_battle_actors[i]->roomSpawnIndex == line)
                out->spawnStanding[line] = 1;
    }
    out->spawnCount = line;
}

void pc_room_state_stage(const pc_saved_room_state* in) { staged = *in; }

static int is_staged(void)
{
    return staged.zone == vs_field_pendingDestinationDoor.zndId && staged.room == vs_field_pendingDestinationDoor.mpdId;
}

int pc_room_state_may_spawn(int line) { return !is_staged() || line >= staged.spawnCount || staged.spawnStanding[line]; }

void pc_room_state_apply(void)
{
    int i, doors, parts_set = 0, doors_set = 0;
    int* flags;
    _mpdRoomSectionA* door = inner_doors(&doors);
    if (!is_staged())
        return; /* (an entry script can lead through another room and back) */
    for (i = 0; i < staged.partCount && (flags = vs_field_findRoomGeometryGroup(i)) != NULL; ++i)
        if (!(*flags & HIDDEN) != staged.partShown[i]) {
            *flags ^= HIDDEN;
            ++parts_set;
        }
    for (i = 0; i < staged.doorCount && i < doors; ++i)
        if ((door[i].interaction.door.isOpen != 0) != staged.doorOpen[i]) {
            toggle_door(&door[i]);
            ++doors_set;
        }
    if (parts_set || doors_set)
        printf("[save] the room as it was saved%s: %d parts and %d doors put back\n",
            settled ? ", again after its entry" : "", parts_set, doors_set);
}

void pc_room_state_room_loaded(void) { settled = changed = 0; }

void pc_room_state_settled(void)
{
    if (settled)
        return;
    settled = 1;
    shown_at_entry = shown();
    look_at_entry = look();
    pc_room_state_apply();
    staged = (pc_saved_room_state) { 0 };
}

void pc_room_state_changed(unsigned change)
{
    if (settled)
        changed |= change;
}

int pc_room_state_moving(void)
{
    int i, doors;
    const _mpdRoomSectionA* door = inner_doors(&doors);
    for (i = 0; i < doors; ++i)
        if (door[i].isTriggered)
            return 1;
    return 0;
}

unsigned pc_room_state_changes(void)
{
    unsigned changes = changed;
    int i, doors;
    const _mpdRoomSectionA* door = inner_doors(&doors);
    if (vs_battle_roomData.section12 && vs_battle_roomData.header.section12Len)
        changes |= PC_ROOM_CHANGE_PLATFORM;
    for (i = 0; i < doors; ++i)
        if (door[i].interaction.door.isOpen || door[i].isTriggered)
            changes |= door_turns(&door[i]) ? PC_ROOM_CHANGE_DOOR : PC_ROOM_CHANGE_DOOR | PC_ROOM_CHANGE_EFFECT;
    if (settled && shown() != shown_at_entry)
        changes |= PC_ROOM_CHANGE_PARTS;
    if (settled && look() != look_at_entry)
        changes |= PC_ROOM_CHANGE_LOOK;
    return changes;
}

/* Whether a save has a place for all of the room (game_save.h): one cut short would be refused as it is written. Every room of
 * the disc fits (room_state_smoke limits). */
static int fits(void)
{
    int doors;
    inner_doors(&doors);
    return doors <= PC_SAVE_ROOM_DOORS && _zoneContext.mpdEnemyCount <= PC_SAVE_ROOM_SPAWNS
        && vs_field_findRoomGeometryGroup(PC_SAVE_ROOM_PARTS) == NULL;
}

unsigned pc_room_state_kinds(void)
{
    const _mpdRoomSection9* panel = vs_battle_roomData.section9;
    u_int i, count = panel ? vs_battle_roomData.header.section9Len / sizeof *panel : 0;
    unsigned kinds = 0;
    for (i = 0; i < 16; ++i)
        if (vs_field_gimmickInstances[i])
            kinds |= PC_ROOM_KIND_CRATES;
    for (i = 0; i < count; ++i) /* (found, sprung or neither: the panel's own state is not in a save) */
        if (panel[i].kind < SAVE_POINT)
            kinds |= PC_ROOM_KIND_TRAPS;
    if (pc_room_state_changes() & ~RECORDED || !fits())
        kinds |= PC_ROOM_KIND_MECHANISMS;
    if (_lootListHead) /* a defeated enemy's loot, until its menu opens; the room change frees it */
        kinds |= PC_ROOM_KIND_DROPS;
    return kinds;
}

const char* pc_room_change_name(unsigned change)
{
    switch (change) {
    case PC_ROOM_CHANGE_PARTS:
        return "parts";
    case PC_ROOM_CHANGE_DOOR:
        return "door";
    case PC_ROOM_CHANGE_TILE:
        return "tile";
    case PC_ROOM_CHANGE_EFFECT:
        return "effect";
    case PC_ROOM_CHANGE_PLATFORM:
        return "platform";
    case PC_ROOM_CHANGE_UNLOCK:
        return "unlock";
    case PC_ROOM_CHANGE_LOOK:
        return "look";
    }
    return "";
}

unsigned pc_room_state_supported(void) { return 0; }
