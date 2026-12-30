/* What the loaded room holds that a load would put back as new (room_state.h). Compiled with the game headers (battle builds).
 * When in doubt a kind is reported: a save is then refused, never loaded wrong. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/3A1A0.h"
#include "room_state.h"
#include "save_safe.h"

int* vs_field_findRoomGeometryGroup(int);

#define SAVE_POINT 16 /* _mpdRoomSection9.kind: below it a trap (or a healing panel), 16 a Circle of Magic */

/* Game state (a save state keeps it): whether the room's entry is over, the parts it showed then, and whether something else
 * changed since. What the entry script sets a load sets again, by the same flags; what a later script sets it may not. */
static int settled;
static unsigned changed; /* PC_ROOM_CHANGE_* */
static u_int shown_at_entry;

/* A digest of every part's flags (which are shown, and how), but the camera's: it hides what stands before it, frame by frame. */
static u_int shown(void)
{
    enum { HIDDEN_BY_CAMERA = 0x1000 };
    u_int digest = 2166136261u;
    const int* flags;
    int part;
    for (part = 0; (flags = vs_field_findRoomGeometryGroup(part)) != NULL; ++part)
        digest = (digest ^ ((u_int)*flags & ~HIDDEN_BY_CAMERA)) * 16777619u;
    return digest;
}

void pc_room_state_room_loaded(void) { settled = changed = 0; }

void pc_room_state_settled(void)
{
    if (!settled)
        shown_at_entry = shown();
    settled = 1;
}

void pc_room_state_changed(unsigned change)
{
    if (settled)
        changed |= change;
}

static int doors_moved(void)
{
    const _mpdRoomSectionA* door = vs_battle_roomData.sectionA;
    u_int i, count = door ? vs_battle_roomData.header.sectionALen / sizeof *door : 0;
    for (i = 0; i < count; ++i)
        if (door[i].interaction.door.isOpen || door[i].isTriggered)
            return 1;
    return 0;
}

unsigned pc_room_state_changes(void)
{
    unsigned changes = changed;
    if (vs_battle_roomData.section12 && vs_battle_roomData.header.section12Len)
        changes |= PC_ROOM_CHANGE_PLATFORM;
    if (doors_moved())
        changes |= PC_ROOM_CHANGE_DOOR;
    if (settled && shown() != shown_at_entry)
        changes |= PC_ROOM_CHANGE_PARTS;
    return changes;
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
    if (pc_room_state_changes())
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
    }
    return "";
}

unsigned pc_room_state_supported(void) { return 0; }
