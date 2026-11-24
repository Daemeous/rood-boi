/* The Room Browser's warp, game side (host side and design: room_catalog.c).
 * Compiled with the game headers; the src hooks (ROOD_PC) call these. */
#include "common.h"
#include <string.h>
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"

extern char vs_event_playbackPhase; /* an event script is running */
extern short vs_event_roomChangeState;
extern short _mpdScriptSection; /* 1: the room's entry script runs on entering */
extern void* _mpdClearedSection; /* the room's trigger table (u16 offsets, 0xFFFF ends it) */
extern _mpdRoomDoorSection_t vs_field_pendingDestinationDoor; /* where the player is (the last door's destination) */
int vs_field_beginRoomTransition(_mpdRoomDoorSection_t* door, int effect, int speed);
int vs_field_beginZoneTransition(_mpdRoomDoorSection_t* door, int effect, int speed);
void vs_actors_resetActorRunMomentum(int actor);
void vs_actors_setActorDisplayFlags(int actorId, int flags);
u_int vs_actors_actorStateFlags(int actorId);

/* room_catalog.c, the host's half */
int pc_room_warp_asked(void); /* PENDING, DONE or IDLE */
int pc_room_warp_take(int zone, int room, unsigned char door[12]);
void pc_room_warp_here(int zone, int room, int arrival);
void pc_room_warp_benched(int slot, int script_id);
void pc_room_warp_log(const char* text);
void pc_room_warp_forget(void);
extern int pc_room_warp_enemies, pc_room_warp_scripts, pc_room_warp_block_saves;
int pc_fast_travel_poll(void); /* fast_travel.c */
void pc_fast_travel_room_loaded(void);
#include "room_state.h"
#include "save_place.h"
#include "save_safe.h"
int pc_story_field_poll(void); /* story_boot.c */
void pc_encounter_room_loaded(void); /* encounter_lab.c */
void pc_encounter_room_spawned(void);
void pc_story_room_loaded(void);

/* savePointStates when a chain of warps started. A warp with scripts on runs
 * the room's entry script, and a Circle's room script records the Circle
 * (op 0x50: savePointStates[i] = 1), which would make a Room Browser visit a
 * fast travel destination. Put back once the warps end: back where they
 * started, or the warped state cleared ("keep this room" keeps the room, not
 * the Circles found while warped). */
#define POINTS sizeof vs_main_stateFlags.savePointStates

/* Whether this game was warped and from where: game state, in save states as this unit's statics are. A state loaded (in
 * another process, in this one, by a rewind) is as warped as when it was taken, and one taken while the room loads arrives
 * as it was asked to. */
enum { IDLE, PENDING, LOADING, ARRIVED, DONE }; /* pc_room_warp_phase; PENDING and DONE are the host's (room_catalog.c) */
static struct {
    int step; /* LOADING or ARRIVED: the warp under way; IDLE: none */
    int enemies, scripts; /* pc_room_warp_enemies, _scripts when it was taken */
    int warped; /* the game is in a room it was warped to */
    int origin_zone, origin_room;
    int points_held; /* points: savePointStates when the chain of warps started */
    unsigned char points[POINTS];
} chain = { .origin_zone = -1, .origin_room = -1 };

/* 0 idle, 1 requested, 2 loading, 3 arrived, 4 done (until acknowledged). */
int pc_room_warp_phase(void) { return chain.step ? chain.step : pc_room_warp_asked(); }

int pc_room_warp_warped(int* zone, int* room)
{
    if (zone)
        *zone = chain.origin_zone;
    if (room)
        *room = chain.origin_room;
    return chain.warped;
}

/* The player keeps this room (saving allowed again). */
void pc_room_warp_clear(void) { chain.warped = 0; }

int pc_room_warp_blocks_saving(void) { return chain.warped && pc_room_warp_block_saves; }

int pc_room_warp_points_held(void) { return chain.points_held; }

static void points_restore(void)
{
    if (!chain.points_held || chain.warped || chain.step)
        return;
    memcpy(vs_main_stateFlags.savePointStates, chain.points, POINTS);
    chain.points_held = 0;
    pc_room_warp_log("the chain of warps ended: savePointStates as before it");
}

/* The game's state is replaced (main.c: the jump to the title, a soft reset, game over, the ending, and the jump back into
 * BATTLE after a load): a chain of warps from the old game ends with it and its snapshot is dropped (put back into the loaded
 * game it would overwrite that save's Circles). */
void pc_room_warp_reset(void)
{
    if (chain.warped || chain.points_held || chain.step || pc_room_warp_asked())
        pc_room_warp_log(chain.points_held ? "the game's state was replaced: the warp state and its savePointStates snapshot dropped"
                                           : "the game's state was replaced: the warp state dropped");
    chain.warped = chain.points_held = chain.step = 0;
    chain.origin_zone = chain.origin_room = -1;
    pc_room_warp_forget();
}

static _mpdRoomDoorSection_t door; /* what vs_field_beginRoomTransition / vs_field_beginZoneTransition copy */
static vs_main_mapStatus_t map_before;

/* Enemies off. The room's enemies still spawn: its scripts (the entry event,
 * triggers, door scripts) address them by id or slot, and an id with no
 * actor resolves to slot 1 (vs_actors_findActorByModelId), which is empty, so a script's
 * actor ops (vs_actors_moveActorToTileAtRate, vs_actors_moveActorToPositionAtRate, ...) dereferenced NULL. Instead
 * they are benched whenever no event script runs, with the two halves of
 * what the scripts' own op 0x23 (vs_event_scriptSetActorGroupFlags) does to take an actor out
 * of a scene: unlinked from the combatants (vs_actors_setActorDetached: they engage no one), untargetable
 * (allegiance 0x8000, as a defeated actor's) and not drawn (vs_actors_setActorDisplayFlags with their
 * display flags less bit 1). Whether they are active and frozen stays the
 * game's: a script that moves them waits for them to arrive (13/6's door
 * script hung on benched actors that were also made inactive). A script
 * that shows one (op 0x23) has it shown until it ends; then it is benched
 * again. */
static int bench; /* this room was warped to with its enemies off */
static u_short occupied; /* actor slots in use before the room's spawn table ran */
static u_short benched; /* the slots its spawn table filled */

static int linked(vs_battle_actor* actor)
{
    int i;
    for (i = 0; i < 16; ++i)
        if (vs_battle_actors[i] != NULL && vs_battle_actors[i]->next == actor)
            return 1;
    return 0;
}

static void bench_enemies(void)
{
    int i;
    for (i = 1; i < 16; ++i) {
        vs_battle_actor* actor = vs_battle_actors[i];
        u_int flags;
        if (!(benched & (1 << i)) || actor == NULL || vs_actors_actorRecords[i] == NULL)
            continue;
        /* 1: active, 2: drawn, 4: frozen, 0x1800: weapon models drawn; 0x40
         * (soundEnabled) is not reported, so it is carried over as it is */
        flags = vs_actors_actorStateFlags(i);
        if (!(flags & 2) && !linked(actor))
            continue;
        pc_room_warp_benched(i, actor->modelId);
        vs_actors_setActorDetached(i, 1);
        /* the target screens (vs_battle_collectDirectActionTargets and the area ones) list any active actor of a
         * reachable allegiance: 0x8000, the game's own "untargetable" (vs_actors_setActorLogicEnabled), keeps a
         * benched one off them */
        actor->allegiance |= 0x8000;
        vs_actors_setActorDisplayFlags(i, (flags & 0x1805) | (vs_actors_recordAppearance(vs_actors_actorRecords[i])->instance.soundEnabled << 6));
    }
}

/* RPC ending (developer jump): play the ending from the field, as the final
 * event script's special op 1 does (vs_battle_script_specialOp). It loads
 * ENDING.PRG over BATTLE and returns to the title, so it does not return. */
volatile int pc_ending_request;

/* vs_battle_exec, the field (case 1), where doors are checked: start a
 * requested warp as a door does (1: the loop breaks out, as after a door). */
int pc_room_warp_poll(void)
{
    pc_save_safe_field_poll(); /* the frame a menu may open over (save_safe.c) */
    if (pc_story_field_poll()) /* the cutscene viewer's scene: its event (story_boot.c) */
        return 1;
    if (pc_ending_request && vs_battle_screenTransitionStep == 0 && vs_event_playbackPhase == 0 && vs_event_roomChangeState == 0
        && !vs_main_stateFlags.gameOver) {
        pc_ending_request = 0;
        vs_main_showEndingAndReturnToTitle();
    }
    if (bench && vs_event_playbackPhase == 0 && vs_event_roomChangeState == 0)
        bench_enemies(); /* (again, after an event script) */
    points_restore(); /* a chain of warps ended: the Circles as before it */
    pc_room_warp_here(vs_field_pendingDestinationDoor.zndId, vs_field_pendingDestinationDoor.mpdId, chain.step != 0);
    if (chain.step) {
        chain.step = IDLE;
        /* The first field frame there: the map screen keeps no trace of it. */
        vs_main_mapStatus = map_before;
        return 0;
    }
    if (pc_fast_travel_poll()) /* the Travel button on a Circle of Magic (fast_travel.c) */
        return 1;
    if (pc_room_warp_asked() != PENDING)
        return 0;
    if (vs_battle_screenTransitionStep != 0 || vs_event_playbackPhase != 0 || vs_event_roomChangeState != 0 || vs_main_stateFlags.gameOver)
        return 0;
    if (!pc_room_warp_take(vs_field_pendingDestinationDoor.zndId, vs_field_pendingDestinationDoor.mpdId, (unsigned char*)&door))
        return 0;
    if (!chain.warped) { /* a new chain, not its next hop */
        chain.origin_zone = vs_field_pendingDestinationDoor.zndId;
        chain.origin_room = vs_field_pendingDestinationDoor.mpdId;
        memcpy(chain.points, vs_main_stateFlags.savePointStates, POINTS);
        chain.points_held = 1;
    }
    /* Going back where the warps started ends the warped state. */
    chain.warped = door.zndId != chain.origin_zone || door.mpdId != chain.origin_room;
    chain.enemies = pc_room_warp_enemies, chain.scripts = pc_room_warp_scripts;
    chain.step = LOADING;
    map_before = vs_main_mapStatus;
    if (door.zndId == _zoneContext.zndId)
        vs_field_beginRoomTransition(&door, 0, 8);
    else
        vs_field_beginZoneTransition(&door, 0, 8); /* another zone: its file loads first */
    vs_actors_resetActorRunMomentum(0);
    return 1;
}

/* Scripts off: the trigger table keeps only the door scripts (event id bit
 * 0x8000: a script of the room's door section, vs_event_updateEventPlayback case 2), such
 * as 13/6's rusted door that won't budge; without them a scripted door can let
 * Ashley straight through. The room's own events go. */
static void keep_door_scripts(void)
{
    u_short* table = (u_short*)_mpdClearedSection;
    int i, kept = 0;
    if (table == NULL)
        return;
    for (i = 0; i < 16 && table[i] != 0xFFFF; ++i) { /* (vs_event_evaluateRoomEventTriggers reads 16 at most) */
        u_char* entry = (u_char*)table + table[i]; /* type, event id, conditions */
        if ((entry[1] | entry[2] << 8) & 0x8000)
            table[kept++] = table[i];
    }
    if (kept < 16)
        table[kept] = 0xFFFF;
}

static u_short actor_slots(void)
{
    u_short mask = 0;
    int i;
    for (i = 0; i < 16; ++i)
        if (vs_battle_actors[i] != NULL)
            mask |= 1 << i;
    return mask;
}

/* vs_field_finishRoomLoad: the room's sections are loaded; its enemies spawn
 * (vs_field_spawnRoomActors, then pc_room_warp_room_spawned) and its entry trigger
 * runs next. */
void pc_room_warp_room_loaded(void)
{
    pc_save_safe_room_loaded();
    pc_fast_travel_room_loaded(); /* a fast travel trip arrives (fast_travel.c) */
    bench = 0;
    benched = 0;
    if (chain.step != LOADING)
        return;
    chain.step = ARRIVED;
    bench = !chain.enemies;
    occupied = actor_slots();
    pc_encounter_room_loaded(); /* the encounter lab's enemies instead of the room's */
    if (!chain.scripts) {
        _mpdScriptSection = 0; /* no entry script (cutscene) */
        keep_door_scripts();
    }
}

/* A trigger of the entry kind (vs_event_evaluateRoomEventTriggers type 1) in the table. */
static int entry_trigger(void)
{
    u_short* table = (u_short*)_mpdClearedSection;
    int i;
    for (i = 0; table != NULL && i < 16 && table[i] != 0xFFFF; ++i)
        if (*((u_char*)table + table[i]) & 1)
            return 1;
    return 0;
}

/* vs_field_finishRoomLoad, right after vs_field_spawnRoomActors spawned the room's enemies and
 * objects. With no entry event to come they are benched now (before a
 * field frame runs); otherwise once the event ends. */
void pc_room_warp_room_spawned(void)
{
    int i;
    pc_save_place_apply();
    pc_room_state_apply();
    pc_encounter_room_spawned();
    if (!bench)
        return;
    benched = actor_slots() & ~occupied;
    for (i = 0; i < 16; ++i) /* the room's objects (mpdObjectSpawn) stay */
        if ((benched & (1 << i)) && vs_battle_actors[i]->allegiance == 0x10)
            benched &= ~(1 << i);
    if (!(_mpdScriptSection & 1) && !entry_trigger())
        bench_enemies();
}
