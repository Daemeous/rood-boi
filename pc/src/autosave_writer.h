/* Writes an autosave off the game's thread: encoding it and the disk's flush take longer than a frame. A host unit: nothing of it is
 * in a save state (a state put back while one is written changes neither). */
#ifndef ROOD_AUTOSAVE_WRITER_H
#define ROOD_AUTOSAVE_WRITER_H
#include "game_save_io.h"
#ifdef __cplusplus
extern "C" {
#endif

/* The save and the container to fill in, then pc_autosave_start writes them among `files` autosaves (game_save_io.h
 * pc_native_save_auto_write). 0: one is being written, or its result is not taken yet. */
int pc_autosave_open(pc_game_save** save, pc_store** storage);
void pc_autosave_start(int files);
/* 1 once for each that ended: *result is a PC_AUTOSAVE_*, *file the number written. */
int pc_autosave_take(int* result, int* file);
unsigned pc_autosave_new_journey(void); /* an id for a journey never saved: the host's, no number of the game's own is drawn */
void pc_autosave_wait(void); /* until none is being written */
int pc_autosave_files(void); /* among how many the one being written goes, until it is taken; 0: none */

#ifdef __cplusplus
}
#endif
#endif
