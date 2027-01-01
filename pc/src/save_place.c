/* A save made in a room, off a save point (save_place.h). */
#include "common.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/146C.h"
#include "../../pc/src/game/BATTLE/BATTLE.PRG/5BF94.h"
#include "../../pc/src/game/SLUS_010.40/main.h"
#include "hud/game_query.h"
#include "save_place.h"
#include "save_safe.h"
#include "ui/vs_encode.h"
#include "vs_string.h"

extern int snprintf(char*, __SIZE_TYPE__, const char*, ...);

/* Game state: a save state taken between the load and the room keeps it. */
static pc_saved_place staged;

int pc_save_anywhere_status(pc_ext_status* out)
{
    pc_ext_def def;
    *out = (pc_ext_status) { 0 };
    if (pc_ext_defs(PC_EXT_DATA_SAVE, &def, 1) < 1 || !pc_ext_state(PC_EXT_DATA_SAVE, def.id, NULL, 0, 0, out))
        return 0;
    if (!pc_save_safe_field(NULL)) /* (whatever the plugin says) */
        out->enabled = 0;
    return 1;
}

int pc_save_anywhere_ok(void)
{
    pc_ext_status status;
    return vs_field_currentSavePointId() == 0 && !vs_main_stateFlags.saveDisabled && pc_save_anywhere_status(&status)
        && status.enabled;
}

const unsigned char* pc_save_room_text(int zone, int room, unsigned char text[PC_SAVE_ROOM_TEXT])
{
    char area[64], name[64];
    if (!pc_game_query_room_names || !pc_game_query_room_names(zone, room, area, sizeof area, name, sizeof name))
        name[0] = 0;
    vs_encode(name, text, PC_SAVE_ROOM_TEXT, NULL);
    return text;
}

const unsigned char* pc_save_auto_text(int file, unsigned char text[PC_SAVE_AUTO_TEXT])
{
    char name[PC_SAVE_AUTO_TEXT];
    if (!pc_native_save_is_auto(file))
        return NULL;
    snprintf(name, sizeof name, "Auto %d", file - PC_NATIVE_SAVE_AUTO_BASE);
    vs_encode(name, text, PC_SAVE_AUTO_TEXT, NULL);
    return text;
}

char* pc_save_overwrite_failed_text(char text[PC_SAVE_FAILED_TEXT])
{
    unsigned char* out = (unsigned char*)text;
    int n = vs_encode("Save failed.", out, PC_SAVE_FAILED_TEXT, NULL);
    out[n - 1] = vs_char_newline;
    vs_encode("The old save is as it was.", out + n, PC_SAVE_FAILED_TEXT - n, NULL);
    return text;
}

void pc_save_place_stage(const pc_saved_place* place) { staged = *place; }

void pc_save_place_apply(void)
{
    if (staged.kind == PC_SAVE_PLACE_ROOM && staged.zone == vs_field_pendingDestinationDoor.zndId
        && staged.room == vs_field_pendingDestinationDoor.mpdId)
        vs_actors_actorRecords[0]->instance.facing = staged.facing;
    staged = (pc_saved_place) { 0 };
}
