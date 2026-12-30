/* The state of the room Ashley is in that a load would put back as new (save_safe.h PC_ROOM_KIND_*). */
#ifndef ROOD_ROOM_STATE_H
#define ROOD_ROOM_STATE_H

unsigned pc_room_state_kinds(void);     /* what the loaded room holds */
unsigned pc_room_state_supported(void); /* what a save records of it; never PC_ROOM_KIND_DROPS */

void pc_room_state_room_loaded(void);
void pc_room_state_settled(void); /* a field frame with no event: the room's entry is over */

/* What changed the room since its entry (PC_ROOM_KIND_MECHANISMS), for the readouts. */
enum {
    PC_ROOM_CHANGE_PARTS = 1,     /* a part shown or hidden */
    PC_ROOM_CHANGE_DOOR = 2,      /* a door inside the room opened */
    PC_ROOM_CHANGE_TILE = 4,      /* a script blocked or cleared a tile */
    PC_ROOM_CHANGE_EFFECT = 8,    /* a script ran a room effect */
    PC_ROOM_CHANGE_PLATFORM = 16, /* the room has moving platforms, or a script showed or hid one */
    PC_ROOM_CHANGE_UNLOCK = 32    /* the Unlock spell opened a lock */
};
unsigned pc_room_state_changes(void);
const char* pc_room_change_name(unsigned change); /* "parts", ... ("" unknown) */
void pc_room_state_changed(unsigned change); /* no save records it: a script, the Unlock spell (parts and doors are seen without this) */

#endif
