/* The state of the room Ashley is in that a load would put back as new (save_safe.h PC_ROOM_KIND_*), and what a save made in the
 * room records of it (game_save.h pc_saved_room_state). Compiled with the game headers (battle builds): room_state.c. */
#ifndef ROOD_ROOM_STATE_H
#define ROOD_ROOM_STATE_H
#include "game_save.h"

unsigned pc_room_state_kinds(void);     /* what the loaded room holds that no save records */
unsigned pc_room_state_supported(void); /* the kinds of save_safe.h a save records whole; never PC_ROOM_KIND_DROPS */
int pc_room_state_moving(void);         /* a door inside the room is opening or closing */

void pc_room_state_room_loaded(void);
void pc_room_state_settled(void); /* a field frame with no event: the room's entry is over */

/* What changed the room since its entry, for the readouts. A save records the first two; any other is PC_ROOM_KIND_MECHANISMS. */
enum {
    PC_ROOM_CHANGE_PARTS = 1,     /* a part shown or hidden */
    PC_ROOM_CHANGE_DOOR = 2,      /* a door inside the room opened */
    PC_ROOM_CHANGE_TILE = 4,      /* a script blocked or cleared a tile */
    PC_ROOM_CHANGE_EFFECT = 8,    /* a script ran a room effect, or a door did that does not turn */
    PC_ROOM_CHANGE_PLATFORM = 16, /* the room has moving platforms, or a script showed or hid one */
    PC_ROOM_CHANGE_UNLOCK = 32,   /* the Unlock spell opened a lock */
    PC_ROOM_CHANGE_LOOK = 64      /* a part's flags changed otherwise than by showing or hiding it */
};
unsigned pc_room_state_changes(void);
const char* pc_room_change_name(unsigned change); /* "parts", ... ("" unknown) */
void pc_room_state_changed(unsigned change); /* no save records it: a script, the Unlock spell (parts and doors are seen without this) */

/* A save made in the room, and the load of one: staged with the game's state, asked as the room's actors spawn, applied before
 * its first frame, and again once its entry is over (an entry script runs in between). */
void pc_room_state_capture(pc_saved_room_state* out);
void pc_room_state_stage(const pc_saved_room_state* in);
void pc_room_state_apply(void);
/* Whether line `line` of the room's spawn table may bring its actor (vs_field_spawnRoomActors): not on the load of a save whose
 * room was without it. The room's next entry is the game's own. */
int pc_room_state_may_spawn(int line);

#endif
