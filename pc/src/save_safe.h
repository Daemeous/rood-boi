/* Whether the game can be saved now, off a save point too, and why not (pc/docs/plans/2026-12-25-save-anywhere-design.md).
 * The rules: save_safe_rules.c (plain C, save_safe_probe). The game's side: save_safe.c, room_state.c (battle builds). */
#ifndef ROOD_SAVE_SAFE_H
#define ROOD_SAVE_SAFE_H
#ifdef __cplusplus
extern "C" {
#endif

/* The first that holds is the reason (enum order). */
enum pc_save_reason {
    PC_SAVE_OK,
    PC_SAVE_NO_ROOM,     /* no room is loaded (the title, a load) */
    PC_SAVE_WARPED,      /* a Room Browser warp */
    PC_SAVE_EVENT,       /* a cutscene, a script or a room change */
    PC_SAVE_GAME_OVER,
    PC_SAVE_DISABLED,    /* the game's own refusal, or the prologue */
    PC_SAVE_MENU,        /* a menu is open (pc_save_safe_field: over what) */
    PC_SAVE_TIME_ATTACK,
    PC_SAVE_TIMER,       /* a room's timer runs or is held */
    PC_SAVE_HOSTILE,     /* a living enemy in the room: a boss is one */
    PC_SAVE_FALLING,     /* or jumping */
    PC_SAVE_CLIMBING,    /* or hanging */
    PC_SAVE_CARRYING,
    PC_SAVE_ON_CRATE,    /* or on a moving platform */
    PC_SAVE_TRAP,        /* a trap goes off */
    PC_SAVE_BUSY,        /* an action, its recovery, an enemy's fall */
    PC_SAVE_DROPS,       /* loot not yet offered */
    PC_SAVE_ROOM_STATE,  /* the room holds state a save does not record */
    PC_SAVE_REASONS
};

/* What a room can hold that a load would put back as new. */
enum { PC_ROOM_KIND_CRATES = 1, PC_ROOM_KIND_TRAPS = 2, PC_ROOM_KIND_MECHANISMS = 4, PC_ROOM_KIND_DROPS = 8 };

typedef struct {
    int no_room, warped, event, game_over, disabled, menu, time_attack, timer, hostiles, falling, climbing, carrying, on_crate,
        trap, busy;
    unsigned kinds, supported; /* PC_ROOM_KIND_* in the room, and those a save records */
} pc_save_state;

int pc_save_rule(const pc_save_state* s);
const char* pc_save_reason_code(int reason); /* "ok", "no_room", "hostile", ... ("" out of range) */
const char* pc_room_kind_name(unsigned kind); /* "crates", ... ("" unknown) */

/* save_safe.c */
int pc_save_safe(int* reason) __attribute__((weak));       /* now: 1 safe; *reason is set either way */
int pc_save_safe_field(int* reason) __attribute__((weak)); /* the field a menu is open over: its last frame's answer and,
                                                             * the menu aside, now's */
int pc_save_hostiles(void) __attribute__((weak));
void pc_save_safe_field_poll(void); /* each free-field frame (room_warp.c) */
void pc_save_safe_room_loaded(void); /* a room's sections are loaded (room_warp.c) */
void pc_save_safe_reset(void) __attribute__((weak)); /* the game's state is replaced (main.c) */
int pc_save_safe_json(char* out, int size) __attribute__((weak)); /* RPC save_safe; -1 when it does not fit */

#ifdef __cplusplus
}
#endif
#endif
