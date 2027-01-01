/* Autosaves, the game's side (save_auto.h). Compiled with the game headers (battle builds). The game goes on as if nothing was
 * written: the save's counters are the file's, not the journey's. Only the id a journey gets with its first save is its own from here on. */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/2842C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/573B8.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "autosave_writer.h"
#include "game_save_live.h"
#include "save_auto.h"
#include "save_safe.h"
#ifdef VS_BIG_INVENTORY
#include "bigbag.h"
#endif

extern char vs_event_playbackPhase;
extern short vs_event_roomChangeState;
/* The Lua host's events (lua_api_game.cpp). */
extern void pc_lua_room_clear(int zone, int room, const char* cause) __attribute__((weak));
extern void pc_lua_autosave_ended(int file) __attribute__((weak));

/* Game state: a save state keeps what is asked for and what was told of the room. */
static int wanted; /* the count of files, 0 none */
static int entered, enemies;
static int loaded; /* a save was loaded, and its room not yet told of */

void pc_save_auto_new_room(void) { wanted = entered = enemies = 0; }
void pc_save_auto_loaded(void) { loaded = 1; }
void pc_save_auto_cancel(void) { wanted = 0; }
int pc_save_auto_pending(void) { return wanted ? wanted : pc_autosave_files(); }

int pc_save_auto_request(int slots)
{
    int reason;
    pc_save_safe(&reason);
    if (slots < 1 || slots > PC_NATIVE_SAVE_AUTO_FILES || reason == PC_SAVE_NO_ROOM)
        return 0;
    wanted = slots;
    return 1;
}

static void tell_clear(void)
{
    int now;
    if (vs_event_playbackPhase != 0 || vs_event_roomChangeState != 0 || vs_battle_screenTransitionStep != 0)
        return; /* (a scene brings enemies in and takes them away) */
    now = pc_save_hostiles();
    if (now == 0 && (!entered || enemies != 0) && pc_lua_room_clear)
        pc_lua_room_clear(vs_field_pendingDestinationDoor.zndId, vs_field_pendingDestinationDoor.mpdId,
            entered ? "cleared" : loaded ? "loaded" : "entered");
    entered = 1;
    loaded = 0;
    enemies = now;
}

static int capture(pc_game_save* save, pc_store* storage)
{
    const pc_store* resident = pc_resident_get();
    if (!resident)
        return 0; /* (the journey's container is not known: a save without it would lose it) */
    if (!vs_main_settings.slotState) { /* (the player's first save would give it one: MENU7 keeps this) */
        vs_main_settings.slotState = pc_autosave_new_journey();
        pc_resident_rekey();
    }
    vs_save_captureAshleySnapshot();
    *save = (pc_game_save) { 0 };
    pc_game_save_capture_live(save, 0, vs_battle_getMapCompletion());
    save->place.facing = vs_actors_actorRecords[0]->instance.facing & 0xFFF;
#ifdef VS_BIG_INVENTORY
    resident = pc_bigbag_auto_storage(resident); /* the bag's second half after the journey's items (bigbag.h) */
#endif
    pc_store_to_card(resident, &save->container);
    pc_store_copy(storage, resident);
    return 1;
}

void pc_save_auto_field(int safe)
{
    int result, file;
    pc_game_save* save;
    pc_store* storage;
    if (pc_autosave_take(&result, &file) && result != PC_AUTOSAVE_UNCHANGED && pc_lua_autosave_ended)
        pc_lua_autosave_ended(result == PC_AUTOSAVE_WRITTEN ? file - PC_NATIVE_SAVE_AUTO_BASE : 0);
    tell_clear();
    if (!wanted || !safe || !pc_autosave_open(&save, &storage))
        return;
    if (capture(save, storage))
        pc_autosave_start(wanted);
    else if (pc_lua_autosave_ended)
        pc_lua_autosave_ended(0);
    wanted = 0;
}
