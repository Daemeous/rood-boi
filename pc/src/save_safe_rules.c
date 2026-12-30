/* Save safety's rules (save_safe.h): plain C, no game headers. */
#include "save_safe.h"

int pc_save_rule(const pc_save_state* s)
{
    if (s->no_room)
        return PC_SAVE_NO_ROOM;
    if (s->warped)
        return PC_SAVE_WARPED;
    if (s->event)
        return PC_SAVE_EVENT;
    if (s->game_over)
        return PC_SAVE_GAME_OVER;
    if (s->disabled)
        return PC_SAVE_DISABLED;
    if (s->menu)
        return PC_SAVE_MENU;
    if (s->time_attack)
        return PC_SAVE_TIME_ATTACK;
    if (s->timer)
        return PC_SAVE_TIMER;
    if (s->hostiles)
        return PC_SAVE_HOSTILE;
    if (s->falling)
        return PC_SAVE_FALLING;
    if (s->climbing)
        return PC_SAVE_CLIMBING;
    if (s->carrying)
        return PC_SAVE_CARRYING;
    if (s->on_crate)
        return PC_SAVE_ON_CRATE;
    if (s->trap)
        return PC_SAVE_TRAP;
    if (s->busy)
        return PC_SAVE_BUSY;
    if (s->kinds & PC_ROOM_KIND_DROPS) /* never recorded, whatever `supported` says */
        return PC_SAVE_DROPS;
    if (s->kinds & ~s->supported)
        return PC_SAVE_ROOM_STATE;
    return PC_SAVE_OK;
}

const char* pc_save_reason_code(int reason)
{
    static const char* const codes[PC_SAVE_REASONS] = { "ok", "no_room", "warped", "event", "game_over", "disabled", "menu",
        "time_attack", "timer", "hostile", "falling", "climbing", "carrying", "on_crate", "trap", "busy", "drops", "room_state" };
    return reason >= 0 && reason < PC_SAVE_REASONS ? codes[reason] : "";
}

const char* pc_room_kind_name(unsigned kind)
{
    switch (kind) {
    case PC_ROOM_KIND_CRATES:
        return "crates";
    case PC_ROOM_KIND_TRAPS:
        return "traps";
    case PC_ROOM_KIND_MECHANISMS:
        return "mechanisms";
    case PC_ROOM_KIND_DROPS:
        return "drops";
    default:
        return "";
    }
}
