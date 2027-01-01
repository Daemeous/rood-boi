/* Whether the game can be saved now, game side (save_safe.h; the rules: save_safe_rules.c). Compiled with the game headers
 * (battle builds). Nothing here changes the game. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "fast_travel.h"
#include "room_state.h"
#include "room_warp.h"
#include "save_auto.h"
#include "save_safe.h"

extern int snprintf(char*, __SIZE_TYPE__, const char*, ...);
#ifdef VS_CALLO
int vs_mod_isCompanion(int slot); /* Merlose: on the enemies' team, and no enemy (mod/merlose.h) */
#endif
extern char vs_event_playbackPhase;     /* an event script is running */
extern short vs_event_roomChangeState;  /* a script's room change is pending */
extern u_int vs_battle_execMode;
u_int vs_actors_actorStateFlags(int actorId);

enum { EXEC_FIELD = 1, EXEC_CUTSCENE = 3, EXEC_MENU = 5, EXEC_SHORTCUTS = 6, EXEC_TRAP = 8 }; /* vs_battle_execMode */
enum { NO_MENU = 0x3F, PROLOGUE_OVER = 3 };
enum { FIRST_DUMMY = 203, LAST_DUMMY = 208 }; /* vs_battle_actor.modelId: the workshops' training dummies, one a class */
enum { ALLY_OR_FOE = 7, HOSTILE = 4, NEUTRAL = 8, NOT_THE_ROOMS = 0x80 }; /* vs_battle_actor.allegiance, roomSpawnIndex */
enum { MOTION_EVENT_HOLD = 0x2000, MOTION_AIRBORNE = 0x4000, MOTION_ON_PLATFORM = 0x70000, MOTION_CARRYING = 0x80000,
    MOTION_LEDGE = 0x100000, MOTION_ON_CRATE = 0x400000, MOTION_ACTION = 0x1000000 }; /* vs_actors_actorStateFlags */

/* The last free-field frame's answer (game state: a save state taken in a menu keeps it). */
static int field_reason = PC_SAVE_NO_ROOM;

/* The enemies still to fight, whether or not a script holds them now (allegiance 0x8000), a training spawn too: a load would
 * not have it. A neutral actor counts when it is one of the room's own spawns: a script or a hit turns it hostile
 * (vs_battle_setActorBattleMode). Allies, and actors a script brought in (roomSpawnIndex 0x80) that are not hostile, do not;
 * nor does a training dummy, which stands beside many save points and never acts. */
static int is_hostile(const vs_battle_actor* a)
{
    if (a->modelId >= FIRST_DUMMY && a->modelId <= LAST_DUMMY)
        return 0;
    if ((a->allegiance & ALLY_OR_FOE) == HOSTILE)
        return 1;
    return (a->allegiance & NEUTRAL) != 0 && a->roomSpawnIndex != NOT_THE_ROOMS;
}

/* (an actor with no HP at all is a script's stand-in) */
static int count(int down)
{
    int i, n = 0;
    for (i = 1; i < 16; ++i) {
        const vs_battle_actor* a = vs_battle_actors[i];
#ifdef VS_CALLO
        if (vs_mod_isCompanion(i))
            continue;
#endif
        if (a && is_hostile(a) && a->stats && a->stats->maxHP != 0 && (a->stats->currentHP == 0) == down)
            ++n;
    }
    return n;
}

int pc_save_hostiles(void) { return pc_fast_travel_room_live() ? count(0) : 0; }

/* vs_state_setSceneTimerPaused moves the mode to pausedMode, which nothing clears when the timer goes on or ends; the end
 * clears the time (vs_state_resetSceneTimer). */
static int timer_held(void)
{
    const vs_state_SceneTimer* t = &vs_state_sceneTimer;
    return t->pausedMode != 0 && (t->hours | t->minutes | t->seconds | t->frames) != 0;
}

static void fill(pc_save_state* s, int menu)
{
    const vs_battle_actor2* ashley;
    int phase = pc_room_warp_phase(); /* (1, asked for but not taken, is the host's, and the game has not left the room) */
    u_int motion, mode = vs_battle_execMode;
    *s = (pc_save_state) { 0 };
    if (!pc_fast_travel_room_live() || vs_battle_roomData.isLoaded != 1 || !vs_battle_roomData.collisionMapSection
        || !vs_battle_characterState || !vs_battle_actors[0]) {
        s->no_room = 1;
        return;
    }
    ashley = vs_battle_actorStats(vs_battle_characterState);
    motion = vs_actors_actorStateFlags(0);
    s->warped = pc_room_warp_warped(NULL, NULL) || phase == 2 || phase == 3;
    s->event = vs_event_playbackPhase != 0 || vs_event_roomChangeState != 0 || vs_battle_screenTransitionStep != 0
        || mode == EXEC_CUTSCENE || (motion & MOTION_EVENT_HOLD);
    s->game_over = vs_main_stateFlags.gameOver != 0 || ashley->currentHP == 0;
    s->disabled = vs_main_stateFlags.saveDisabled != 0 || vs_main_stateFlags.introState < PROLOGUE_OVER;
    s->menu = menu && (vs_battle_menuState.currentMenu != NO_MENU || mode == EXEC_MENU || mode == EXEC_SHORTCUTS);
    s->time_attack = vs_main_stateFlags.timeAttackActive != 0;
    s->timer = vs_state_sceneTimer.mode != 0 || timer_held() || vs_battle_lowerScreenUiState == 1;
    s->hostiles = count(0);
    s->falling = (motion & MOTION_AIRBORNE) != 0;
    s->climbing = (motion & MOTION_LEDGE) != 0;
    s->carrying = (motion & MOTION_CARRYING) != 0;
    s->on_crate = (motion & (MOTION_ON_CRATE | MOTION_ON_PLATFORM)) != 0;
    s->trap = mode == EXEC_TRAP;
    /* an enemy at 0 HP not yet removed: the room remembers it as defeated only then (vs_actors_rememberEnemy) */
    s->busy = (mode != EXEC_FIELD && mode != EXEC_MENU && mode != EXEC_SHORTCUTS) || ashley->actionRecoveryTimer != 0
        || (motion & MOTION_ACTION) || count(1) || pc_room_state_moving();
    s->kinds = pc_room_state_kinds();
    s->supported = pc_room_state_supported();
}

int pc_save_safe(int* reason)
{
    pc_save_state s;
    int r;
    fill(&s, 1);
    r = pc_save_rule(&s);
    if (reason)
        *reason = r;
    return r == PC_SAVE_OK;
}

int pc_save_safe_field(int* reason)
{
    pc_save_state s;
    int r;
    fill(&s, 0);
    r = pc_save_rule(&s);
    if (r == PC_SAVE_OK)
        r = field_reason;
    if (reason)
        *reason = r;
    return r == PC_SAVE_OK;
}

void pc_save_safe_field_poll(void)
{
    if (vs_event_playbackPhase == 0 && vs_event_roomChangeState == 0 && vs_battle_screenTransitionStep == 0)
        pc_room_state_settled();
    pc_save_safe(&field_reason);
    pc_save_auto_field(field_reason == PC_SAVE_OK);
}

void pc_save_safe_room_loaded(void)
{
    field_reason = PC_SAVE_EVENT; /* until the room's first field frame */
    pc_room_state_room_loaded();
    pc_save_auto_new_room();
}

void pc_save_safe_reset(void)
{
    field_reason = PC_SAVE_NO_ROOM;
    pc_room_state_room_loaded();
    pc_save_auto_new_room();
}

static int put_names(char* out, int size, const char* name, unsigned bits, const char* (*of)(unsigned))
{
    int n = snprintf(out, (__SIZE_TYPE__)size, ",\"%s\":[", name), first = 1;
    unsigned bit;
    for (bit = 1; *of(bit); bit <<= 1)
        if ((bits & bit) && n < size) {
            n += snprintf(out + n, (__SIZE_TYPE__)(size - n), "%s\"%s\"", first ? "" : ",", of(bit));
            first = 0;
        }
    if (n < size)
        n += snprintf(out + n, (__SIZE_TYPE__)(size - n), "]");
    return n;
}

int pc_save_safe_json(char* out, int size)
{
    pc_save_state s;
    int now, field, n;
    int ok = pc_save_safe(&now);
    pc_save_safe_field(&field);
    fill(&s, 1);
    n = snprintf(out, (__SIZE_TYPE__)size, "{\"ok\":%s,\"code\":\"%s\",\"field_code\":\"%s\",\"hostiles\":%d,\"room\":[%d,%d],"
        "\"save_point\":%d,\"autosave\":%d", ok ? "true" : "false", pc_save_reason_code(now), pc_save_reason_code(field), s.hostiles,
        vs_field_pendingDestinationDoor.zndId, vs_field_pendingDestinationDoor.mpdId, s.no_room ? 0 : vs_field_currentSavePointId(), pc_save_auto_pending());
    if (n < size)
        n += put_names(out + n, size - n, "kinds", s.kinds, pc_room_kind_name);
    if (n < size)
        n += put_names(out + n, size - n, "changes", s.no_room ? 0 : pc_room_state_changes(), pc_room_change_name);
    if (n < size)
        n += put_names(out + n, size - n, "supported", s.supported, pc_room_kind_name);
    if (n < size)
        n += snprintf(out + n, (__SIZE_TYPE__)(size - n), "}");
    return n < size ? n : -1;
}
