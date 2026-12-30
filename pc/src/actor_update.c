#include "pc/src/fixed_angle.h"
/* 7DDDC.s and 7C7E0.s: actor navigation frame preparation. Native C keeps
 * its own stack; scratchpad data layout and explicit missing callees remain. */
#include <string.h>
#include "psx_types.h"
#include "game/BATTLE/BATTLE.PRG/ai_state.h"
#include "game_heap.h" /* (the heap blocks the units on this module take: their kinds) */
extern unsigned char* vs_battle_aiActorAiStates[];
extern D_800F58BC_t* vs_battle_aiRoomAiState;
extern unsigned short (*vs_battle_roomNavigationFloorHeights)[32];
extern unsigned short (*vs_battle_aiTileFlagMap)[32];
extern unsigned char *vs_battle_roomNavigationOccupancy, *vs_battle_roomExitLinks;
extern unsigned vs_battle_aiSavedMovementRandomState;
extern unsigned vs_battle_aiMovementLookupWord0, vs_battle_aiMovementLookupWord1, vs_battle_aiMovementLookupWord2;
extern unsigned char vs_battle_aiDirectionDeltas[8]; /* the eight directions' packed steps (D_800F16EC_t) */
extern void pc_unimplemented(const char*);
extern int vs_core_elapsedFrameCounterTicks(void);
extern int vs_core_mathSquaredVectorLength(int, int, int);
extern void vs_battle_aiIssueActorCommand(void*, int);
extern void vs_battle_aiDispatchAiLocomotionMode(void*, int, int);
extern void vs_battle_aiSaveMovementRandomState(void);
extern void vs_main_freeHeapR(void*);
extern void vs_battle_aiUpdateNavigationAreaMovement(void*, int);
extern void vs_core_memoryClearAlignedWords(void*, unsigned);
extern void vs_battle_aiDisengageActor(void*);
extern void vs_battle_aiResetActorAwarenessIndicator(void*);
extern void vs_battle_aiUnlinkEngagedActor(void*);
extern void pc_route_continuation(void*, unsigned); /* battle_movement.c */

/* The fixed prefix of the shared room AI record. Zig's grid builder stores
 * the packed dimensions here before applying the room's navigation bounds. */
typedef struct {
    u_char maxX, maxZ, minX, minZ;
    u_short dimensions;
    u_char reserved[2];
} room_navigation_header;

_Static_assert(__builtin_offsetof(room_navigation_header, dimensions) ==
    __builtin_offsetof(D_800F58BC_t, unk4), "room navigation dimensions");
_Static_assert(__builtin_offsetof(room_navigation_header, reserved) ==
    __builtin_offsetof(D_800F58BC_t, unk6), "room navigation reserved bytes");
_Static_assert(sizeof(room_navigation_header) == __builtin_offsetof(D_800F58BC_t, unk8),
    "room navigation prefix size");

void pc_actor_scratch(void)
{
    for (int i = 16; i >= 0; --i)
        vs_nav.aiStates[i] = vs_battle_aiActorAiStates[i];
    vs_nav.floors = vs_battle_roomNavigationFloorHeights;
    vs_nav.cells = vs_battle_aiTileFlagMap;
    vs_nav.bitmap = vs_battle_roomNavigationOccupancy;
    vs_nav.exits = vs_battle_roomExitLinks;
    vs_move.randomState = vs_battle_aiSavedMovementRandomState;
    memcpy(vs_move.lookup, &vs_battle_aiMovementLookupWord0, 4);
    memcpy(vs_move.lookup + 4, &vs_battle_aiMovementLookupWord1, 4);
    memcpy(vs_move.lookup + 8, &vs_battle_aiMovementLookupWord2, 4);
    memcpy(vs_move.directions, vs_battle_aiDirectionDeltas, 8);
    room_navigation_header room = {0};
    if (vs_battle_aiRoomAiState)
        memcpy(&room, vs_battle_aiRoomAiState, sizeof room);
    vs_move.width = room.dimensions & 0xff;
    vs_move.depth = room.dimensions >> 8;
    vs_move.gap3DE[0] = room.reserved[0];
    vs_move.gap3DE[1] = room.reserved[1];
}
void vs_battle_aiCacheActorAiWorkingState(void);

void vs_battle_aiFreeActorNavigationOverride(unsigned id);

/* vs_battle_aiActorNavigationOverrideStatus: vs_battle_aiHasActorNavigationState with $a3 = 1. 0 when actor `id`'s route
 * record is on its target tile, 1 while it is elsewhere, 2 when there is no
 * navigation grid, state or route. (The game's C caller passes no argument;
 * the PS1 relied on $a0 still holding the actor id, see 146C.c.) */
int vs_battle_aiActorNavigationOverrideStatus(unsigned id);

/* vs_battle_aiCopyActorNavigationOverrideState: copy actor `id`'s navigation state into `route` and reset
 * its route fields. */
/* vs_battle_aiSetActorNavigationOverride: send actor `id` towards (x, z). Releases its reservations,
 * then allocates its route record on first use (0x484 bytes, heap 7) and
 * initializes it with the target. Returns 0 without a grid, state or memory.
 * As in the assembly, an existing route record is left alone: the state
 * record is copied onto itself and takes the target instead. */
int vs_battle_aiSetActorNavigationOverride(unsigned id, int x, int z);

void vs_battle_aiUpdateActorNavigationOverrides(void);

