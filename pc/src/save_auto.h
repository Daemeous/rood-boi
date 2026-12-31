/* Autosaves: a room's clear, and the one save a plugin asks for then, written when the moment is safe (save_safe.h). The game's side
 * (battle builds); the files: autosave_writer.c, memory_card.c. */
#ifndef ROOD_SAVE_AUTO_H
#define ROOD_SAVE_AUTO_H
#ifdef __cplusplus
extern "C" {
#endif

/* An autosave of this room among `slots` files (1..20), once the game can be saved: 1 asked for, 0 no room or not such a count. A
 * newer request replaces it; leaving the room drops it. */
int pc_save_auto_request(int slots) __attribute__((weak));
void pc_save_auto_cancel(void) __attribute__((weak));
int pc_save_auto_pending(void) __attribute__((weak));

/* save_safe.c: each free-field frame, whether the game can be saved then; a room's sections are loaded, or the state replaced. */
void pc_save_auto_field(int safe);
void pc_save_auto_new_room(void);
void pc_save_auto_loaded(void); /* game_save_live.h: a save became the game's state; its room is entered next */

#ifdef __cplusplus
}
#endif
#endif
