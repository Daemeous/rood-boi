/* The state of the room Ashley is in that a load would put back as new (save_safe.h PC_ROOM_KIND_*). */
#ifndef ROOD_ROOM_STATE_H
#define ROOD_ROOM_STATE_H

unsigned pc_room_state_kinds(void);     /* what the loaded room holds */
unsigned pc_room_state_supported(void); /* what a save records of it; never PC_ROOM_KIND_DROPS */

void pc_room_state_room_loaded(void);
void pc_room_state_settled(void); /* a field frame with no event: the room's entry is over */
void pc_room_state_changed(void); /* something changed the room and no save records it: a script (what it
                                    * shows and hides is seen without this), the Unlock spell */

#endif
